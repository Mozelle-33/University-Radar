import collections
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

from firmware.tools.usb_match_test import (
    Board, PROTOCOL, configure, configure_buzzer, duty_permille, pairing_control, read_encounters, test_cards as run_card_test,
)


class TestSerial:
    port = "COM7"

    def reset_input_buffer(self):
        pass

    def write(self, message):
        self.request = json.loads(message)
        status = json.dumps({
            "id": self.request["id"], "ok": True, "protocol": PROTOCOL,
            "serialNumber": "UR-0123456789ABCDEF",
        }).encode() + b"\n"
        self.fragments = collections.deque([b"unexpected line\n", b'{"id":91}\n', status[:18], status[18:]])

    def read_until(self, size):
        return self.fragments.popleft()


class SimulatedCard:
    def __init__(self, port, serial_number, *, receives=True, matches=True, loses_start_ack=False):
        self.port = port
        self.serial_number = serial_number
        self.receives = receives
        self.matches = matches
        self.loses_start_ack = loses_start_ack
        self.started = None
        self.stopped = False
        self.buzzer_triggers = None
        self.buzzer_on_match = True

    def request(self, command, **args):
        if command == "start":
            self.started = args
            if self.loses_start_ack:
                raise TimeoutError("start acknowledgement lost")
            return {"running": True}
        if command == "stop":
            assert args["token"] == self.started["token"]
            self.stopped = True
        match = bool(self.started and self.receives and self.matches)
        response = {
            "port": self.port, "serialNumber": self.serial_number, "radioReady": True,
            "ledReady": True, "radioError": 0, "running": False,
            "received": 8 if self.started and self.receives else 0,
            "records": int(match), "recordPeer": self.started["peer"] if match else "",
            "recordTime": self.started["epoch"] + 2 if match else 0, "ledTriggers": int(match),
        }
        if self.buzzer_triggers is not None:
            response["buzzerTriggers"] = self.buzzer_triggers
            response["buzzerOnMatch"] = self.buzzer_on_match
        return response


class UsbMatchTests(unittest.TestCase):
    def test_pairing_is_read_only_by_default_and_bounded_on_request(self):
        board = Mock(port="COM1")
        board.request.return_value = {"bondCount": 1, "extraWindowMs": 0}
        self.assertEqual(pairing_control(board, "status")["bondCount"], 1)
        board.request.assert_called_once_with("pairingStatus")
        board.request.return_value = {"extraWindowMs": 60000}
        pairing_control(board, "open")
        board.request.assert_called_with("pairingWindow", enabled=True)
        board.request.return_value = {"extraWindowMs": 0}
        pairing_control(board, "close")
        board.request.assert_called_with("pairingWindow", enabled=False)
        for invalid in (0, True, None, 60001):
            board.request.return_value = {"extraWindowMs": invalid}
            with self.assertRaises(RuntimeError):
                pairing_control(board, "open")

    def test_reads_only_correlated_complete_serial_response(self):
        connection = TestSerial()
        response = Board(connection).request("status")
        self.assertEqual(response["port"], "COM7")
        self.assertEqual(connection.request, {"id": 1, "cmd": "status"})

    def test_requires_evidence_from_both_peers(self):
        a, b = SimulatedCard("COM7", "A"), SimulatedCard("COM8", "B")
        result = run_card_test([a, b], 5)
        self.assertTrue(result["passed"])
        self.assertEqual(a.started["token"], b.started["peer"])
        self.assertTrue(a.stopped and b.stopped)
        b.receives = False
        result = run_card_test([a, b], 5)
        self.assertFalse(result["passed"])
        self.assertFalse(result["cards"][1]["observedExpectedPeer"])

    def test_different_tags_require_reception_and_zero_records(self):
        a, b = SimulatedCard("COM7", "A", matches=False), SimulatedCard("COM8", "B", matches=False)
        self.assertTrue(run_card_test([a, b], 5, different_tags=True)["passed"])
        self.assertNotEqual(a.started["tags"], b.started["tags"])
        b.receives = False
        self.assertFalse(run_card_test([a, b], 5, different_tags=True)["passed"])

    def test_checks_buzzer_triggers_when_a_card_reports_them(self):
        a, b = SimulatedCard("COM7", "A"), SimulatedCard("COM8", "B")
        b.buzzer_triggers = 1
        self.assertTrue(run_card_test([a, b], 5)["passed"])
        b.buzzer_triggers = 0
        self.assertFalse(run_card_test([a, b], 5)["passed"])
        b.buzzer_on_match = False
        self.assertTrue(run_card_test([a, b], 5)["passed"])
        a.matches = b.matches = False
        self.assertTrue(run_card_test([a, b], 5, different_tags=True)["passed"])
        b.buzzer_triggers = 1
        self.assertFalse(run_card_test([a, b], 5, different_tags=True)["passed"])

    def test_buzzer_configuration_keeps_fields_not_selected(self):
        board = Mock(port="COM7")
        initial = {"frequencyHz": 4000, "durationMs": 100, "dutyPermille": 125, "onMatch": False}
        changed = {**initial, "frequencyHz": 4100, "dutyPermille": duty_permille("10.5")}
        board.request.side_effect = (initial, changed)
        self.assertEqual(configure_buzzer(board, 4100, None, 105, None), changed)
        board.request.assert_called_with("configureBuzzer", **changed)

    def test_same_card_is_rejected_before_any_test_starts(self):
        a, b = SimulatedCard("COM7", "A"), SimulatedCard("COM8", "A")
        with self.assertRaisesRegex(RuntimeError, "same card serial"):
            run_card_test([a, b], 5)
        self.assertIsNone(a.started)
        self.assertIsNone(b.started)

    def test_stops_both_cards_when_second_start_ack_is_lost(self):
        a = SimulatedCard("COM7", "A")
        b = SimulatedCard("COM8", "B", loses_start_ack=True)
        with self.assertRaisesRegex(TimeoutError, "acknowledgement lost"):
            run_card_test([a, b], 5)
        self.assertTrue(a.stopped and b.stopped)

    def test_configuration_uses_current_revision_and_pc_clock(self):
        board = Mock()
        board.request.side_effect = [{"appliedRevision": 4, "dictionaryVersion": 1}, {"appliedRevision": 5}]
        with TemporaryDirectory() as directory:
            path = Path(directory) / "profile.json"
            path.write_text(json.dumps({"config": {"discovery": False, "tags": [1], "time": 1}}),
                            encoding="utf-8")
            with patch("firmware.tools.usb_match_test.time.time", return_value=1797012300):
                self.assertEqual(configure(board, path)["appliedRevision"], 5)
        board.request.assert_called_with("configure", protocolVersion=1, dictionaryVersion=1, revision=5,
                                         config={"discovery": False, "tags": [1], "time": 1797012300})

    def test_encounters_follow_the_card_cursor_and_reject_a_stall(self):
        board = Mock(port="COM7")
        board.request.side_effect = [
            {"records": [{"id": "1"}], "nextCursor": "1", "hasMore": True},
            {"records": [{"id": "2"}], "nextCursor": "2", "hasMore": False},
        ]
        self.assertEqual([record["id"] for record in read_encounters(board, "")["records"]], ["1", "2"])
        board.request.assert_called_with("encounters", cursor="1", limit=8)
        board.request.side_effect = [{"records": [], "nextCursor": "2", "hasMore": True}]
        with self.assertRaisesRegex(RuntimeError, "pagination did not advance"):
            read_encounters(board, "2")
