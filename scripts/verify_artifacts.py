"""Check built firmware and native metadata without implying real-device validation."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import struct
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE_BUILDS = {'standard': 'nrf52832', 'card-cob': 'nrf52832-cob', 'usb-debug': 'nrf52832-usb-debug'}


def verify(variant='standard'):
    image = ROOT / 'firmware/build' / FIRMWARE_BUILDS[variant] / 'zephyr/zephyr.hex'
    binary = image.with_suffix('.bin')
    memory, base, eof, records = {}, 0, False, 0
    for line in image.read_text(encoding='ascii').splitlines():
        assert not eof and line.startswith(':'), 'Invalid record after EOF'
        record = bytes.fromhex(line[1:])
        assert len(record) == record[0] + 5 and sum(record) % 256 == 0, 'HEX checksum'
        address, kind, data = int.from_bytes(record[1:3], 'big'), record[3], record[4:-1]
        if kind == 0:
            for i, value in enumerate(data):
                target = base + address + i
                assert target not in memory or memory[target] == value, 'Conflicting HEX data'
                memory[target] = value
        elif kind == 1:
            assert len(data) == 0
            eof = True
        elif kind in (2, 4):
            assert len(data) == 2
            base = int.from_bytes(data, 'big') << (4 if kind == 2 else 16)
        else:
            assert kind in (3, 5) and len(data) == 4, 'Unknown HEX record'
        records += 1
    assert eof and min(memory) == 0 and max(memory) < 0x7a000, 'Application overlaps NVS'
    stack, reset = struct.unpack('<II', bytes(memory[i] for i in range(8)))
    assert 0x20000000 <= stack <= 0x20010000 and reset & 1
    assert (reset & ~1) in memory, 'Reset vector outside firmware'
    expected = bytes(memory.get(i, 255) for i in range(max(memory) + 1))
    assert binary.read_bytes() == expected, 'BIN differs from HEX'
    config = set(image.with_name('.config').read_text().splitlines())
    required = ['CONFIG_FLASH_SIZE=512', 'CONFIG_FLASH_LOAD_OFFSET=0x0',
                'CONFIG_FLASH_LOAD_SIZE=0x7a000', 'CONFIG_NVS=y', 'CONFIG_BT_SETTINGS=y', 'CONFIG_BT_PERIPHERAL=y']
    if variant == 'usb-debug':
        required.extend(['CONFIG_SERIAL=y', 'CONFIG_UART_0_INTERRUPT_DRIVEN=y', 'CONFIG_BT_OBSERVER=y',
                         'CONFIG_BT_MAX_PAIRED=2', 'CONFIG_BT_MAX_CONN=1',
                         'CONFIG_BT_SMP_APP_PAIRING_ACCEPT=y', 'CONFIG_BT_FILTER_ACCEPT_LIST=y'])
        assert 'CONFIG_BT_KEYS_OVERWRITE_OLDEST=y' not in config, 'Existing bonds must not be evicted'
        assert 'CONFIG_GPIO_AS_PINRESET=y' not in config, 'USB debug must preserve UICR reset configuration'
    else:
        required.append('CONFIG_BT_MAX_PAIRED=1')
        assert 'CONFIG_SERIAL=y' not in config, 'Production UART must stay disabled'
    for setting in required:
        assert setting in config, f'Missing {setting}'
    dts = image.with_name('zephyr.dts').read_text(encoding='utf-8')
    if variant == 'usb-debug':
        uart = re.search(r'\buart0:\s+[^{}]*\{([^{}]*)\}', dts)
        assert uart and re.search(r'\bstatus\s*=\s*"okay"', uart[1]), 'Debug UART is disabled'
        pins = re.findall(r'(tx-pin|rx-pin|current-speed)\s*=\s*<\s*(0x[\da-fA-F]+|\d+)\s*>', uart[1])
        assert {key: int(value, 0) for key, value in pins} == {'tx-pin': 6, 'rx-pin': 8, 'current-speed': 115200}
        assert 'hw-flow-control' not in uart[1], 'CH340N uses TX/RX alone'
    cob = re.search(r'cob_enable:\s+cob-enable\s*\{([^}]*)\}', dts)
    assert bool(cob) == (variant == 'card-cob'), 'Wrong COB board overlay'
    if cob:
        assert re.search(r'gpios\s*=\s*<\s*&gpio0\s+(?:0x0*2|2)\s+(?:0x0+|0)\s*>', cob[1]), 'COB enable must be P0.02 active high'
    ns = '{http://schemas.android.com/apk/res/android}'
    manifest = ET.parse(ROOT/'software/android/app/src/main/AndroidManifest.xml').getroot()
    permissions = {p.attrib[ns+'name']: p.attrib for p in manifest.findall('uses-permission')}
    assert permissions['android.permission.BLUETOOTH_SCAN'][ns+'usesPermissionFlags'] == 'neverForLocation'
    assert permissions['android.permission.ACCESS_FINE_LOCATION'][ns+'maxSdkVersion'] == '30'
    assert manifest.find('application').attrib[ns+'allowBackup'] == 'false'
    ios = ROOT/'software/ios/App/App'
    info = plistlib.loads((ios/'Info.plist').read_bytes())
    assert info.get('NSBluetoothAlwaysUsageDescription'), 'Missing iOS BLE purpose'
    privacy = plistlib.loads((ios/'PrivacyInfo.xcprivacy').read_bytes())
    assert isinstance(privacy, dict)
    return {
        'board_variant': variant, 'cob_output_configured': bool(cob),
        'hex_records': records, 'hex_checksum': 'PASS', 'binary_matches_hex': True,
        'application_start': 0, 'highest_address': max(memory), 'nvs_start': 0x7a000,
        'initial_stack': hex(stack), 'reset_handler': hex(reset),
        'firmware_bytes': len(expected), 'native_metadata': 'PASS',
        'firmware_sha256': hashlib.sha256(image.read_bytes()).hexdigest(),
        'verification_scope': 'build artefacts and native metadata only',
        'real_device_tests': 'NOT PERFORMED BY THIS SCRIPT; see docs/HARDWARE_BRINGUP.md',
        'android_apk_build': 'NOT RUN', 'ios_ipa_build': 'NOT RUN',
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--out', type=Path)
    parser.add_argument('--variant', choices=FIRMWARE_BUILDS, default='standard')
    args = parser.parse_args()
    result = verify(args.variant)
    text = json.dumps(result, indent=2)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(text+'\n', encoding='utf-8')
    print(text)
