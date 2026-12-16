"""Manage a no-COB card and run a two-card radio test over CH340N USB serial."""
import argparse
from contextlib import ExitStack
from decimal import Decimal, InvalidOperation
import json
from pathlib import Path
import re
import secrets
import sys
import time

import serial
from serial.tools import list_ports

PROTOCOL = "radar-usb-v1"
BAUD_RATE = 115200
MAX_REPLY = 4096


class Board:
    def __init__(self, connection):
        self.connection = connection
        self.request_id = 0
        self.connection.reset_input_buffer()

    @property
    def port(self):
        return self.connection.port

    def request(self, command, **args):
        self.request_id += 1
        message = {"id": self.request_id, "cmd": command, **args}
        self.connection.write(json.dumps(message, separators=(",", ":")).encode("ascii") + b"\n")
        deadline = time.monotonic() + 2
        pending = bytearray()
        while time.monotonic() < deadline:
            pending.extend(self.connection.read_until(size=MAX_REPLY - len(pending)))
            if not pending.endswith(b"\n"):
                if len(pending) == MAX_REPLY:
                    pending.clear()
                continue
            try:
                response = json.loads(pending)
            except (ValueError, UnicodeError):
                pending.clear()
                continue
            pending.clear()
            if not isinstance(response, dict) or response.get("id") != self.request_id:
                continue
            if response.get("ok") is not True:
                raise RuntimeError(f"{self.port}: {command} rejected ({response.get('error', 'unknown')})")
            if response.get("protocol") != PROTOCOL:
                raise RuntimeError(f"{self.port}: unexpected USB debug protocol")
            if command in ("status", "benchStatus") and not re.fullmatch(
                r"UR-[0-9A-F]{16}", str(response.get("serialNumber", ""))
            ):
                raise RuntimeError(f"{self.port}: unexpected card serial")
            return {**response, "port": self.port}
        raise TimeoutError(f"{self.port}: no {command} reply from the USB debug firmware")


def test_cards(boards, seconds, different_tags=False):
    seen = [board.request("benchStatus") for board in boards]
    if seen[0]["serialNumber"] == seen[1]["serialNumber"]:
        raise RuntimeError("Both ports resolve to the same card serial")
    for status in seen:
        if not status["radioReady"] or not status["ledReady"] or status["running"]:
            raise RuntimeError(f"{status['port']}: radio or LED is unavailable, or a test is already active")

    tokens = [secrets.token_hex(8), secrets.token_hex(8)]
    while tokens[0] == tokens[1]:
        tokens[1] = secrets.token_hex(8)
    epoch = int(time.time())
    attempted = []
    cleanup_errors = []
    try:
        for index, board in enumerate(boards):
            attempted.append((board, tokens[index]))
            status = board.request(
                "start", epoch=epoch, seconds=seconds, tags=1 << index if different_tags else 1,
                token=tokens[index], peer=tokens[1 - index],
            )
            if not status["running"]:
                raise RuntimeError(f"{board.port}: card did not enter the radio test")

        deadline = time.monotonic() + seconds + 4
        while True:
            states = [board.request("benchStatus") for board in boards]
            if not any(state["running"] for state in states):
                break
            if time.monotonic() >= deadline:
                raise TimeoutError("Cards did not stop when the test duration elapsed")
            time.sleep(0.4)
    finally:
        for board, token in attempted:
            try:
                status = board.request("stop", token=token)
                if status["running"] or status["radioError"]:
                    cleanup_errors.append(f"{board.port}: radio error {status['radioError']} during stop")
            except (OSError, RuntimeError) as error:
                cleanup_errors.append(str(error))
        for error in cleanup_errors:
            print(error, file=sys.stderr)

    expected_records = 0 if different_tags else 1
    for index, status in enumerate(states):
        expected_buzzer = expected_records if status.get("buzzerOnMatch", True) else 0
        status["observedExpectedPeer"] = status["received"] > 0
        if different_tags:
            status["recordVerified"] = status["records"] == 0 and not status["recordPeer"]
        else:
            status["recordVerified"] = (
                status["records"] == 1
                and status["recordPeer"] == tokens[1 - index]
                and epoch <= status["recordTime"] < epoch + seconds
            )
        status["passed"] = (
            status["observedExpectedPeer"] and status["recordVerified"]
            and status["ledTriggers"] == expected_records and status["radioError"] == 0
            and status.get("buzzerTriggers", expected_buzzer) == expected_buzzer
        )
    return {
        "test": "different-tags" if different_tags else "matching-tags",
        "seconds": seconds,
        "passed": all(state["passed"] for state in states) and not cleanup_errors,
        "cards": states,
    }


def duration(value):
    seconds = int(value)
    if not 5 <= seconds <= 120:
        raise argparse.ArgumentTypeError("test duration must be 5–120 seconds")
    return seconds


def duty_permille(value):
    try:
        scaled = Decimal(value) * 10
    except InvalidOperation as error:
        raise argparse.ArgumentTypeError("use a percentage such as 12.5") from error
    if not scaled.is_finite() or not 10 <= scaled <= 125 or scaled != scaled.to_integral_value():
        raise argparse.ArgumentTypeError("use 1–12.5 percent with at most one decimal place")
    return int(scaled)


def configure_buzzer(board, frequency, duration_ms, duty, on_match):
    current = board.request("getBuzzer")
    updates = {"frequencyHz": frequency, "durationMs": duration_ms, "dutyPermille": duty,
               "onMatch": None if on_match is None else on_match == "on"}
    if all(value is None for value in updates.values()):
        return current
    requested = {key: current[key] if value is None else value for key, value in updates.items()}
    response = board.request("configureBuzzer", **requested)
    if any(response.get(key) != value for key, value in requested.items()):
        raise RuntimeError(f"{board.port}: card did not acknowledge the requested buzzer settings")
    return response


def pairing_control(board, action):
    if action not in ("status", "open", "close"):
        raise ValueError("unknown pairing action")
    if action == "status":
        return board.request("pairingStatus")
    result = board.request("pairingWindow", enabled=action == "open")
    remaining = result.get("extraWindowMs")
    if (type(remaining) is not int or not 0 <= remaining <= 60000
            or (remaining > 0) != (action == "open")):
        raise RuntimeError(f"{board.port}: pairing window not acknowledged")
    return result


def read_encounters(board, cursor):
    records = []
    while True:
        page = board.request("encounters", cursor=cursor, limit=8)
        records.extend(page["records"])
        next_cursor = page["nextCursor"]
        if not page["hasMore"]:
            return {"port": board.port, "records": records, "nextCursor": next_cursor}
        if int(next_cursor) <= int(cursor or "0"):
            raise RuntimeError(f"{board.port}: encounter pagination did not advance")
        cursor = next_cursor


def configure(board, fixture_path):
    document = json.loads(fixture_path.read_text(encoding="utf-8-sig"))
    config = document.get("config", document) if isinstance(document, dict) else None
    if not isinstance(config, dict):
        raise ValueError("configuration must be a JSON object")
    info = board.request("status", protocolVersion=1)
    revision = info["appliedRevision"] + 1
    if revision > 2147483647:
        raise RuntimeError(f"{board.port}: configuration revision is exhausted")
    reply = board.request("configure", protocolVersion=1, dictionaryVersion=info["dictionaryVersion"],
                          revision=revision, config={**config, "time": int(time.time())})
    if reply.get("appliedRevision") != revision:
        raise RuntimeError(f"{board.port}: card did not acknowledge the requested configuration")
    return reply


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("ports", help="list serial ports")
    probe = commands.add_parser("probe", help="read the serial number and status of one or more cards")
    probe.add_argument("ports", nargs="+", metavar="PORT")
    test = commands.add_parser("test", help="run a radio test with two connected cards")
    test.add_argument("ports", nargs=2, metavar="PORT")
    test.add_argument("--seconds", type=duration, default=25)
    test.add_argument("--different-tags", action="store_true", help="verify reception without a match")
    config = commands.add_parser("config", help="read the current profile and its revision")
    edit = commands.add_parser("configure", help="apply a JSON profile and set the device clock")
    clock = commands.add_parser("clock", help="set the device clock from this PC")
    discover = commands.add_parser("discover", help="turn discovery on or off")
    encounters = commands.add_parser("encounters", help="download encounter records")
    encounters.add_argument("--after", default="", metavar="CURSOR")
    diagnostics = commands.add_parser("diagnostics", help="read radio, storage, buzzer and test state")
    pairing = commands.add_parser("pairing", help="check clients or request a 60-second second-client window over USB")
    pairing.add_argument("ports", nargs=1, metavar="PORT")
    pairing.add_argument("action", nargs="?", choices=("status", "open", "close"), default="status")
    buzzer = commands.add_parser("buzzer", help="play one short buzzer tone")
    buzzer_stop = commands.add_parser("buzzer-stop", help="stop an active buzzer tone")
    buzzer_config = commands.add_parser("buzzer-config", help="read or save buzzer settings")
    for command in (config, edit, clock, discover, encounters, diagnostics, buzzer, buzzer_stop, buzzer_config):
        command.add_argument("ports", nargs=1, metavar="PORT")
    edit.add_argument("file", type=Path)
    discover.add_argument("state", choices=("on", "off"))
    buzzer_config.add_argument("--frequency", type=int, metavar="HZ")
    buzzer_config.add_argument("--duration", type=int, metavar="MS")
    buzzer_config.add_argument("--duty", type=duty_permille, metavar="PERCENT")
    buzzer_config.add_argument("--on-match", choices=("on", "off"))
    args = parser.parse_args()
    if args.command == "ports":
        print(json.dumps([{"port": port.device, "description": port.description}
                          for port in list_ports.comports()], ensure_ascii=False, indent=2))
        return 0

    if len({port.casefold() for port in args.ports}) != len(args.ports):
        parser.error("use a distinct serial port for each card")

    try:
        with ExitStack() as stack:
            boards = [
                Board(stack.enter_context(serial.Serial(port, BAUD_RATE, timeout=0.2, write_timeout=1)))
                for port in args.ports
            ]
            if args.command == "probe":
                states = [board.request("status", protocolVersion=1) for board in boards]
                print(json.dumps(states, indent=2))
                return 0
            if args.command == "test":
                result = test_cards(boards, args.seconds, args.different_tags)
            elif args.command == "config":
                result = boards[0].request("getConfiguration")
            elif args.command == "pairing":
                result = pairing_control(boards[0], args.action)
            elif args.command == "configure":
                result = configure(boards[0], args.file)
            elif args.command == "clock":
                result = boards[0].request("clock", epoch=int(time.time()))
            elif args.command == "discover":
                result = boards[0].request("discovery", enabled=args.state == "on")
            elif args.command == "encounters":
                result = read_encounters(boards[0], args.after)
            elif args.command == "buzzer":
                result = boards[0].request("buzzer")
            elif args.command == "buzzer-stop":
                result = boards[0].request("stopBuzzer")
            elif args.command == "buzzer-config":
                result = configure_buzzer(boards[0], args.frequency, args.duration, args.duty, args.on_match)
            else:
                result = boards[0].request("diagnostics")
    except (OSError, RuntimeError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0 if result.get("passed", True) else 1


if __name__ == "__main__":
    sys.exit(main())
