# University Radar

**Development preview, 3 December 2026.** The v0.1.3 nRF52832 acceptance images
passed the build and integrity checks. The iPhone app opened on a physical
phone, and the Android preview ran in an emulator. See the
[current development record](docs/DEVELOPMENT_LOG.md).

University Radar explores offline, consent-based connections in university settings:
shared interests and research directions before graduation, and school, discipline,
research and career connections for alumni. The matching rules are prototype
hypotheses, not validated measures of compatibility.

## Preview scope

- React and TypeScript web app with Radar, Encounters, Network and Profile views.
- Chinese and English interface toggle, shared across web, Android and iOS;
  the language choice is stored locally without changing profile or device settings.
- Capacitor Android and iOS source projects, with BLE configuration and sync adapters.
- nRF52832-QFAA bare-IC firmware: local two-sided matching, short LED feedback,
  64 Flash encounter records, BLE configuration, pagination and first-phone bonding.
- Shared protocol dictionary in `shared/radar-v1.json`.
- Stable maintenance serials introduced in firmware v0.1.2: a numbered setup name for
  selecting a device and a full serial in the shared web/native device panel.
  Old firmware stays usable and is labelled as not providing a serial.

The app has a clearly labelled fictional demo. Demo invitations and simulated
acceptance do not send messages to real users or establish real mutual consent.
There is no account service, university identity verification, real messaging or
reporting backend in this preview.

![Desktop preview](docs/images/desktop.png)

## Run the web app

Use Node.js 24 (or a compatible Node.js version supported by the locked tooling):

```sh
cd software
npm ci
npm run dev
```

Open `http://127.0.0.1:5173`. To validate and build:

```sh
npm test
npm run build
npm run native:sync
npm audit
```

`software/dist` is a static web build. Native BLE uses the Capacitor projects;
browser BLE requires a secure context and a compatible browser.

For the Windows hardware-test space, use `npm run dev -- --port 5174` and open
`http://127.0.0.1:5174`, or run the root `启动雷达.cmd`. Port 5174 is the origin
used for the successful Edge permission grant and real-board sync. Browser
permissions/local data belong to their origin; the ordinary demo on port 5173
has its own local space.

## Firmware and native platforms

See [firmware build and pin configuration](firmware/README.md),
[BLE protocol](docs/BLE协议_v1.md) and [hardware acceptance checklist](docs/联调与验收.md).
Generate or check shared constants with `python scripts/generate_protocol.py --check`.
After a firmware build, `python scripts/verify_artifacts.py` checks its HEX/BIN image
and native project metadata. For the independent 5 V COB card, build and verify
with `--variant card-cob`.

The firmware starts at Flash address 0 and includes the Zephyr Bluetooth stack.
Do not combine it at address 0 with S132 or another bootloader. Confirm the custom
board's power path, exposed-pad ground, RF layout and SWD wiring before powering
or programming it. Vibration is not implemented; this revision uses LEDs.

Android APK compilation requires JDK 21 and Android SDK Platform 36. On Windows,
run `npm run native:sync` in `software`, then run `gradlew.bat :app:assembleDebug`
in `software/android` with `JAVA_HOME` and `ANDROID_HOME` configured. The output
is the debug-signed `software/android/app/build/outputs/apk/debug/app-debug.apk`.
The iOS native build uses Xcode on macOS. Its Week 11 device build was
development-signed and installed by USB from Windows. BLE checks on physical
Android and iPhone devices are pending.

## Validation status

Hardware follow-up on 29 October and 1 November: one nRF52832-QFAA board was
backed up, programmed and read-back verified using ST-LINK/V2. On this computer,
encrypted GATT commands, configuration/time sync, empty pagination and the Edge
web client's real-device sync passed. Initial commissioning used a documented
compatibility step after a standard DIS baseline; pristine new-host pairing is
not yet proven. See [the hardware record](docs/HARDWARE_BRINGUP.md).
Discovery is paused and this PC occupies the single bond slot on board 1. Production two-board matching,
real-phone tests and battery/runtime claims remain unverified.

On **5 November 2026**, board 2 was backed up and programmed with v0.1.2.
Full application read-back, the runtime maintenance serial before/after reset,
and scanning its numbered setup advertisement passed. The web/native client
passed 26 tests and resource sync; connected serial display and encrypted serial
receipt on board 2 remain unverified after UI automation stopped. Board 1 was
subsequently upgraded to v0.1.2 with its NVS preserved; runtime serial/reset,
numbered setup scanning and encrypted serial-status receipt over its existing PC
bond passed. Neither check establishes two-board matching or phone acceptance.
See the dated hardware record for scope and local-only data handling.

A later temporary two-board diagnostic confirmed both devices received and
matched test broadcasts and triggered their green LEDs at close range. Both
boards were restored and verified on v0.1.2 afterward. The diagnostic used a
synthetic clock and RAM-only records; the production two-board workflow and
physical phone BLE remain to be tested.

On **5 November 2026**, a debug APK was built, installed and launched on MuMu
Android 15 via ADB. The four demo navigation screens and the device dialog were
checked, including its portrait layout. MuMu reported no BLE feature and the
plugin returned `BLE is not supported`; the app now displays a Chinese explanation.
This emulator check does not establish Android-to-radar BLE connectivity.

Rechecked on **27 October 2026**, for implementation developed in course Week 6:

| Check | Result |
| --- | --- |
| Web business and BLE adapter tests | 18 passed across 3 files |
| TypeScript and production web build | Passed |
| Android/iOS Capacitor resource sync | Passed |
| C11 firmware core assertions with warnings as errors | Passed |
| Full nRF52832 ARM compile/link | Passed; 156,732-byte image |
| HEX checksums, vector table, BIN equality and NVS boundary | Passed |
| Native metadata and patched Xcode parser | Passed |
| npm dependency audit | 0 known vulnerabilities at the check date |
| Desktop and 390 × 844 web layout interactions | Checked; no observed console errors |
| Board flashing, RF, battery, 168-hour runtime, real-phone BLE | Not run |
| Android APK and iOS IPA build/signing | Not run |

Details and limitations: [development record](docs/DEVELOPMENT_LOG.md) and
[validation manifest](docs/VALIDATION_2026-10-27.json).

Broadcast tags/school/stage codes are not encrypted. Just Works bonding has no
MITM authentication. Local app storage is not encrypted. After power loss, the board
requires phone time sync before resuming expiring discovery. One-week battery
life remains an unmeasured target. These limitations are not hidden by passing
unit tests or a successful firmware build.

## Development workflow

See [DEVELOPMENT.md](DEVELOPMENT.md). After an authorised development task,
run relevant checks, update its development record and push the validated changes.
Keep real-device results separate from simulated or host-only checks.
