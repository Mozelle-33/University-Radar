# Week 6 development record

This initial record describes the Week 6 implementation and its 27 October
recheck. Later one-board work is recorded separately in
[HARDWARE_BRINGUP.md](HARDWARE_BRINGUP.md); its results do not move the original
implementation evidence to a different course week.

## Provenance and dates

- Implementation session: **22 October 2026**, course **Semester 1 Week 6**.
- Source development conversation: **开发雷达软件多端支持**.
- Independent local recheck and preview preparation: **27 October 2026**.
- Scope: source implementation, host tests, build outputs and UI checks.
  This record is not participant-research evidence or proof of hardware operation.

## Implemented prototype

The web client has four core views, student/alumni mode, selectable matching tags,
same-school alumni gating, expiring discovery intent, local records and export.
Sharing is explicit; real-device records remain anonymous. The demo separately
labels invitations, simulated peer consent and withdrawal.

The BLE adapter implements version checks, 20-byte framing, configuration
acknowledgements, eight-record pagination, disconnect cancellation and merge
behaviour preserving local hide/block choices. Android and iOS project shells
are synchronised with the built web assets and BLE/FileSystem/Share plugins.

The bare-IC nRF52832 firmware implements local two-sided matching, sustained
presence gating, rotating tokens, short LED feedback, a 64-record Flash ring,
GATT transport encryption and an initial bonding window. Hardware reset, ADC and
LED definitions follow the supplied custom-board schematic rather than DK pinout.

## Recheck on 27 October

| Area | Executed check | Result |
| --- | --- | --- |
| App and BLE contracts | `npm test` | 18/18 passed, 3 files |
| Build and native sync | `npm run native:sync` | TypeScript, Vite and both project syncs passed |
| Shared constants | `python scripts/generate_protocol.py --check` | Passed |
| Firmware core | C11 compilation with `-Wall -Wextra -Werror`, then actual C assertions | Passed |
| ARM image | `firmware/tools/build.py` in the project tool environment | Full compile/link passed |
| Firmware artefacts | `python scripts/verify_artifacts.py` | 9,807 HEX records valid; BIN equal; image below NVS |
| Native files | Android manifest, iOS plist/privacy file and Xcode parser checks | Passed as metadata only |
| Dependency audit | `npm audit` after dependency repair | 0 known vulnerabilities |
| Browser | Default private fields, explicit demo invitation/acceptance, withdrawal and mobile search | Passed; fictional data only |

The image uses 156,732 bytes of Flash (31.36% of 488 KiB application space) and
36,510 bytes static SRAM (55.71% of 64 KiB). Those are build figures, not runtime
power measurements. The upper NVS region begins at `0x7a000` and is not overwritten
by the checked image.

## Changes made during release preparation

The audit identified development-tool advisories. Vitest was updated to the
patched 4.1.12 line, and the Xcode parser's indirect UUID dependency was pinned to
11.1.1 using an npm override. Unit tests, builds, native sync, Xcode project parsing
and UUID v4 generation were rechecked afterward. The lockfile records the versions.

The first Linux CI run also caught a signed/unsigned comparison warning in the
C test harness. Its frame-count comparison now uses `size_t` explicitly; the
assertion and production algorithm remain unchanged. The C checks were rerun
after this portability correction.

Advisories: [Vitest mock registration](https://github.com/advisories/GHSA-qxg6-89mg-rqv8),
[Vitest Windows path bypass](https://github.com/advisories/GHSA-xp26-3454-mjgp),
[UUID buffer bounds](https://github.com/advisories/GHSA-w5hq-g745-h8pq).

## Unverified and unimplemented scope as of 27 October

- No real board was programmed or used for RF, NVS power-loss, LED, ADC or runtime testing.
- Android APK and iOS IPA builds/signing were not run in this Windows environment.
- No Android/iPhone permissions, background BLE or native share-panel test was performed.
- No measured one-week battery life, calibrated battery curve or validated radio range.
- No cloud accounts, school/alumni verification, real messaging/consent exchange or reporting backend.

Acceptance procedures remain in [联调与验收.md](联调与验收.md). Further human review
and hardware/phone acceptance are required before calling this a fully verified product.

## AI assistance

The project lead supplied product scope and custom-board references. Codex assisted
with source implementation, tests, review, dependency repair, build execution and
this evidence record. Automated check results are recorded separately from human
review and participant feedback; this document does not assert human sign-off.

## Hardware follow-up, 29 October / 1 November

ST-LINK/V2 is now the confirmed probe. A read-only OpenOCD helper was added for
chip geometry and local Flash/UICR/FICR backups; it has no programming, recovery
or erase entry point. The IDE probe reference was changed from J-Link to ST-LINK.

Firmware v0.1.1 puts the service UUID and name directly in the primary setup
advertisement when discovery is inactive. This addressed the observed missing
name/service in the Windows scan. The active matching packet and matching rules
were preserved. A compile-time guard keeps the setup packet within 31 bytes.

On 29 October the original non-empty firmware was backed up, and v0.1.1 was
programmed and read-back verified on one nRF52832-QFAA. Windows received its
advertised name and service UUID. On 1 November the SWD identity was read again,
but Windows pairing still failed. A later cold-start check was followed by a
failed SWD reconnection; power/contact checks remain pending. No GATT status,
configuration sync, two-board matching or phone test is claimed as passing.

Validation rerun on 1 November:

- `npm test`: 18/18 passed (Vitest 4.1.12).
- Actual C core assertions: C11 with `-Wall -Wextra -Werror`, all passed.
- `probe_stlink.py --check-config`, HLA configuration check, Python syntax: passed
  without claiming a USB/target connection from those checks.
- Shared dictionary check and full ARM build: passed.
- `scripts/verify_artifacts.py`: 9,810 HEX records valid, BIN equality and NVS
  boundary passed. Image: 156,780 bytes; static SRAM: 36,510 bytes.
- The artifact verifier now labels its scope explicitly as build/metadata only;
  physical results are kept in [HARDWARE_BRINGUP.md](HARDWARE_BRINGUP.md).

Raw logs, device addresses, unique IDs, pairing information and original firmware
backups remain local and ignored by Git. Source-only publication does not include
the course evidence directories or change their Week 6 attribution.

### CI dependency repair on 1 November

The first follow-up CI run passed tests/build/native sync but failed its existing
dependency audit. New advisories affected `glob` <=14.0.1 and `minimatch` <11.0.1
through Capacitor CLI's `rimraf` dependency. A targeted `glob` 14.0.3 override
selects the patched dependency chain while retaining Capacitor 8 and the existing
Xcode UUID override. The audit threshold was not relaxed.

`npm ci`, all 18 tests, `npm run native:sync` and
`npm audit --audit-level=moderate` were rerun locally and passed; audit reports
zero known vulnerabilities at this check. This dependency-only repair does not
change the firmware image or establish a physical BLE connection.

References: [glob cancellation](https://github.com/advisories/GHSA-3g3m-2fjr-6pw4),
[minimatch amplification](https://github.com/advisories/GHSA-g3hv-75wg-m249).

### Additional physical-test limits on 1 November

The dependency repair passed the complete Linux CI. An isolated build of the
official Zephyr Device Information Service peripheral sample was prepared as a
GATT baseline after a phone scan result could not be obtained. SWD initialization
failed before programming that sample. A subsequent three-attempt 50 kHz
read-only check also failed. No baseline was written, no chip recovery/erase was
performed and no new pairing/GATT success is claimed. Stable wiring and actual
board-supply measurements are required before further device writes; see the
dated hardware record for the exact tested scope.

### Resumed after physical reset, 21:00 on 1 November

RST restored SWD access. The official DIS peripheral baseline was programmed,
connected on Windows and returned `Zephyr Model`; the project image was then
restored and read-back verified. After a temporary RAM-only commissioning
compatibility step on this already-enumerated computer, encrypted project GATT
commands passed: status, confirmed configuration writes, time sync, an empty
encounter page, and enabling/pausing discovery.

A normal reset restored project parameters and retained the binding/config.
The diagnostic client recovered one Database Out Of Sync response by reading
the GATT database hash before resubscribing. Later, the user manually granted
the Edge page access to UR-Radar; the actual web client connected and received
its configuration acknowledgement, clearing the time-sync warning.

These results apply to one board on this computer, with the documented setup
history. A pristine first-time pairing path on a new computer is not proven.
The device remains bound to this PC and discovery is paused; there are no real
two-board encounter records. Android/iPhone, long-duration power, battery
calibration and two-device acceptance remain pending. See HARDWARE_BRINGUP.md.

The Windows launcher now uses port 5174 to preserve the origin used for the
successful browser permission grant. No production firmware algorithm,
encryption setting or permanent identity-address policy changed in this resumed
test; temporary diagnostic parameters were removed by normal reset.

### Board 2 programmed on 5 November

After the user physically reconnected the ST-LINK in a different USB port,
the target was read as nRF52832-QFAA AAE1/E1, 512 KiB Flash and 64 KiB RAM.
Its FICR identity differs from board 1. Complete original Flash, UICR and FICR
backups passed length and SHA-256 checks and remain local and ignored.

The existing v0.1.1 image was programmed without source changes. OpenOCD
verification passed, and a full pre-boot read-back confirmed all 156,780
application bytes, erased page padding, unchanged data at/above 0x27000,
unchanged UICR and unchanged FICR. The target was reset to run. Requested SWD
speed was 1000 kHz; the probe selected 950 kHz. Earlier intermittent failures
remain a limitation, not evidence of long-term electrical stability.

The artifact verifier and shared protocol generator check passed again.
No new bonding, BLE/GATT acceptance, second-board configuration or two-board
encounter test was performed. No application or firmware source changed, so
the existing unit-test/build results were not relabelled as new executions.
See HARDWARE_BRINGUP.md for the dated scope; original course attribution is
unchanged.

### Stable maintenance serials added on 5 November

Firmware v0.1.2 derives a stable `UR-` plus 16-hex-digit serial from SHA-256
of a domain prefix and the chip's eight-byte hardware ID. Encrypted status
adds `serialNumber`; setup advertisements use an eight-character `UR` plus
six-digit suffix so flags, the service UUID and name still fit 31 bytes.
Active matching retains its rotating token and generic scan-response name.
The shared web/native BLE client validates the optional field, handles old
firmware explicitly and uses the live serial instead of an OS-cached name.
The device card and device dialog expose the full number.

`npm ci`, 26 client/domain/protocol tests, TypeScript/Vite build and native
resource sync passed. The actual C11 core assertions, full ARM build, protocol
dictionary check and artifact verification passed. Image size is 158,128 bytes,
static RAM is 36,542 bytes. After another full backup, board 2 was upgraded and
read-back verified; UICR and data beyond the programmed pages were unchanged
before boot. Runtime serial/name bytes matched an independent Python SHA-256
derivation before and after reset, without storage/radio fault flags; a Windows
scan found the expected numbered setup advertisement. Board 1 remains on v0.1.1.

Computer Use stopped UI verification because it could not establish the current
browser URL; no further UI automation was performed. Encrypted serial-status
receipt, actual connected UI display, phone runs and two-board matching remain
unverified. Raw identifiers, backups and the local inventory stay out of Git.

### Board 1 upgraded with retained storage on 5 November

The user reconnected board 1. Its AAE0/E0 geometry and FICR identity matched
the original backup. A fresh full Flash/UICR/FICR backup passed size/hash checks
before the existing v0.1.2 image was programmed. Application read-back and
OpenOCD verification passed; bytes at/above 0x27000, including NVS, plus UICR
and FICR remained unchanged before first boot.

Runtime serial/name values matched the independent derivation before and after
reset; storage/radio fault flags were false. Windows scanning found the numbered
setup advertisement. Using the existing PC bond with `pair=False`, encrypted
status returned the correct v0.1.2 serial and revision 1; the first encounter
page was empty. No new binding or configuration write was requested. The clock
remains unsynchronised after reset, as designed, and discovery was not enabled.

Both boards now run v0.1.2. The artifact and shared dictionary checks passed
again; no firmware or web source changed in this follow-up. Board 2 encrypted
serial receipt, actual web display, phone and dual-board matching acceptance
remain pending. The local inventory was updated without publishing device IDs,
backups or raw logs.

### Connection state cleanup on 5 November

The shared web and native UI now clears the previous device's last-sync time
and pagination indicator when a connection closes or a different connection
starts. After asynchronous connect and status operations, it confirms that the
same transport connection still exists before showing a connected device;
this prevents a late response from restoring a stale connected display.

The 26 existing client, domain and protocol tests passed. The TypeScript/Vite
production build, Capacitor Android/iOS resource sync, dependency audit and
shared protocol check passed. This is a UI state fix: no firmware was changed
or reflashed. Real disconnect timing, switching two boards and mobile device
acceptance remain to be exercised on hardware.

The same connection check also runs after configuration acknowledgement and
after each encounter-page response, before updating confirmation, storage or
pagination state. This closes the case where the disconnect callback runs just
before a pending response resumes. The existing tests and native sync passed
again after this adjustment.

### MuMu Android debug build on 5 November

The locally installed MuMu instance ran Android 15 / API 35 and connected over
ADB. A local JDK 21 and Android SDK 36 toolchain was prepared under the ignored
build directory; Android SDK licenses were accepted locally, including eight SDK
license categories, some unrelated to this build. Gradle 8.14.3 built the debug
APK successfully. Android's package manager accepted it and the app launched.

The four demo navigation screens and the device dialog were inspected in MuMu,
with a portrait layout check. Android's UI hierarchy dump exited with code 139
on one attempt while the app remained running; screenshot-based inspection was
used for the subsequent navigation checks. Bluetooth permission was granted in
the emulator for this test. MuMu exposed `android.hardware.bluetooth` but not
`android.hardware.bluetooth_le`, and plugin initialization returned `BLE is not
supported`. The client now translates that specific native error into an
actionable Chinese message while preserving other errors. The rebuilt APK was
reinstalled and that message was verified on the emulator.

At startup, the Capacitor SystemBars plugin logged two `Error injecting safe area
CSS` messages because `document.documentElement` was null when it tried to set
styles. The screens appeared usable in the inspected emulator layouts, but those
logs are not a passing safe-area test; startup and display-cutout/keyboard insets
need further investigation on real Android devices. Chromium also emitted MuMu
EGL shared-image diagnostics during rendering. These observations are recorded
separately from fatal app crashes rather than reported as a clean console.

All 28 existing/new web and BLE adapter tests, the Vite build, Android/iOS
Capacitor sync and Android `:app:assembleDebug` passed. The APK is debug-signed;
neither an Android phone, a release build nor a BLE connection was tested. One
board remains bound to the PC; changing its binding is separate from installing
the APK. Build and emulator screenshots remain local.

### Two-board automatic trigger diagnostic on 5 November

With one ST-LINK and independent power, the two identified nRF52832 boards were
backed up and loaded in turn with an isolated diagnostic build based on v0.1.2.
It starts matching automatically with a synthetic clock and test-only token
prefix, accepts only marked peers, keeps test encounters in RAM and holds the
green output on for two seconds. It does not persist the synthetic configuration
or test encounter records into the production store.

Board 2 reported 11 received, 11 matched and one saved RAM test event; board 1
reported 41 received, 41 matched and four saved RAM test events. Different runs
and restarts account for the differing counts; these are not reception rates.
The user observed both green LEDs illuminate twice on a repeated trigger. A
non-halting 50 ms GPIO-output sample on board 2 detected 42 low samples during
a restart trigger. Both boards were restored to v0.1.2, fully read-back verified,
with UICR/FICR and Flash beyond the programmed pages unchanged before boot.
Board 1's pre-existing PC bond and encrypted status worked after restoration.

This confirms two-way close-range matching and trigger behaviour in the temporary
diagnostic build. It does not verify production firmware's real-clock setup,
Flash persistence, range, power consumption, endurance or mobile apps. The
diagnostic image and raw identifiers/backups remain in the ignored build tree.

### Chinese / English interface on 5 November

The shared React interface now offers a Chinese/English control on onboarding
and in the main header. Application copy, navigation, device/error messages,
privacy controls, tag and university labels, known encounter context and intent
labels use a shared translation dictionary. Language is saved separately from
the profile and device configuration; switching language does not alter matching
IDs or stored profile values. The HTML language and title follow the selection.
The iOS Bluetooth purpose text contains both languages; iOS system permission
language is controlled by the operating system rather than the in-app toggle.

`npm ci`, 31 tests, TypeScript/Vite build, Capacitor Android/iOS sync, audit and
protocol/artifact checks passed. The translation coverage test checks static
copy, BLE/storage messages and shared labels. An isolated browser session
checked onboarding, all four desktop sections, privacy, tags, mobile layout,
language persistence and unchanged local profile data. The updated Android debug
APK was built, installed in the existing MuMu Android 15 instance, switched from
Chinese to English and back, and retained the previously selected language after
an update. The emulator does not expose BLE. iOS installation, physical phone
BLE and screen-reader/device-specific layout remain unverified.
The dictionary lookup only uses its own keys; tests cover custom values such as
`toString` and `__proto__` so user-entered text is not mistaken for a translation.
The translation lookup and dialog focus handling also avoid newer JavaScript
built-ins unavailable on some early iOS 15 WebViews; actual iOS testing is still
required. Dialog and page heights include `vh` fallbacks for WebViews without
dynamic viewport units. Vite's production target includes iOS/Safari 15, so
CSS minification retains the tested fallbacks rather than dropping them for
the newer default browser baseline. See [Safari 15.4 release notes](https://developer.apple.com/documentation/safari-release-notes/safari-15_4-release-notes)
and [Vite build targets](https://vite.dev/config/build-options.html#build-target).

### Remote software-only study preview on 15 November

An explicit `?study=1` entry gives participants an isolated local-storage space,
fictional encounters and visible Chinese/English explanations that no real
messages are sent and data is not automatically collected. The study entry
does not offer hardware setup. It is a usability prototype rather than a real
account or messaging service. An existing malformed or unsupported local profile
is now preserved against accidental overwrite. BLE protocol error translations
were completed and covered by the dictionary check.

`npm test` (36 tests), the production web build, Android/iOS asset sync and
dependency audit passed. The live HTTPS study entry was exercised in an isolated
mobile-sized browser context for language switching, local data separation,
reload, demo-only onboarding and absence of uncaught page errors. A separate
resource-limited Caddy service runs on the VPS HTTPS port 2053; certificate
HTTP-01 renewal requires port 80. Existing 443 and other listeners were not
reconfigured, and the existing x-ui and xray-clash services retained their
original running process IDs immediately after launch. This does not prove
long-term performance, mobile native BLE, iOS build or real-user messaging.

## Card hardware revision, 20 November 2026

Recorded and rechecked on **24 November 2026**. This entry covers the 85.60 ×
53.98 mm University Radar card edited in EasyEDA Pro 4.1.105. The delivered
fabrication variants use two layers, 1.2 mm finished thickness and 1 oz outer
copper. The fabrication specification omits impedance control.

### Power and charging

- Corrected the CJE3139K power-path MOSFET Q1. Its source now connects to
  `SYS_RAW`, its drain to `VBAT`, and R22 pulls its USB-controlled gate node
  low when USB is absent. The body diode now points from the battery toward
  the system rail, removing the previous direct USB-to-battery path through Q1.
- Connected the battery directly to the UMW TP4054 charge path. SW2 now drives
  the AO3401A system-load MOSFET Q3, so the slide switch carries gate-bias
  current. Changed R4 from 2 kΩ to 10 kΩ, which sets a nominal 100 mA charge
  current for this TP4054 variant. Battery charge current, switch-off charging
  and USB insertion/removal still need bench validation.
- Estimated battery-side idle current at 3.7 V with USB disconnected and
  indicators off. SW2 off gives about 8–12 µA from the charger and divider,
  before other leakage. Powered idle with radio activity stopped gives about
  0.09–0.11 mA if CH340N suspends or about 4.1 mA if it stays active. The firmware's
  15% passive scan duty cycle adds an estimated 0.8–1.0 mA of receive load,
  plus advertising and CPU activity. A 500 mAh battery at 80% usable capacity
  allows about 2.38 mA average for seven days. These are design estimates.

### BLE antenna and matching

Compared the original serpentine antenna with an inverted-F antenna in openEMS
0.37.0 over 2.402–2.480 GHz, using a 50 Ω reference at the antenna feed. The
1.2 mm finished-board model used a nominal 1.11 mm FR-4 core and two combined
core-thickness and permittivity cases. The original antenna with C6 at 1.2 pF
had worst-band S11 near 0 dB in the nominal model. The inverted-F candidate
with only a series 0.9 nH inductor yielded about −11.7 dB nominal worst-band
S11 and about −7.2 dB at the least favorable sampled corner.

Implemented the inverted-F as board copper. Gerber inspection confirmed a
20.5 mm arm, 1.0 mm arm width, a 4.0 mm offset between feed and shorting
branch, and a copper-free bottom layer under the radiating arm. The schematic
and PCB include three antenna-side matching positions. Fit L5 at 0.9 nH and
leave C6 and C20 unpopulated. A later layout pass moved C6 and C20 about 0.43 mm
away from L5, adjusted the local ground returns and teardrops, and separated
the annotations. The main feed and antenna copper geometry matched the
pre-spacing version. The sweep preceded that spacing adjustment and used
simplified planes and ideal matching elements in a bare-board model.

### Fabrication variants and validation

The full-board color version uses a navy front, a deep teal back and the
Group 01 University Radar artwork. It requires white soldermask, ENIG and
JLCEDA colorful silkscreen. The monochrome version uses standard white
silkscreen on matte black soldermask. The two versions have independent
EasyEDA project exports, Gerber ZIPs and front/back previews.
[JLCEDA colorful silkscreen guide](https://prodocs.lceda.cn/cn/pcb/other-draw-colorful-silkscreen/index.html)

| Check | Recorded result |
| --- | --- |
| EasyEDA rules and connectivity | Both variants have 0 ratlines and no new DRC markers. The 16 reported markers comprise four NFC footprint/trace clearance markers and twelve USB-C board-cutout clearance markers. On 24 November 2026, the project owner reviewed and accepted all 16 markers for this board revision. |
| Electrical and mechanical source comparison | 1,541 records match across the color, monochrome and restored active-board snapshots, excluding silkscreen objects. |
| Gerber and artifact recheck on 24 November | All six final artifacts matched the local manifest's byte counts and SHA-256 values. Both Gerber ZIPs passed CRC checks. The color package contains FCTS and FCBS. The monochrome package contains standard GTO and GBO. |
| Artwork placement | Both color faces were checked in the EasyEDA preview. Gerber-derived inspection of the monochrome faces confirmed that the new artwork clears exposed pads and reads correctly from each side. |

The six final artifacts and their checksums are in the local
`outputs/eda-card-silkscreen-variants/` directory. The RF sweep, earlier
manufacturing comparisons and edit backups are in the related local EDA
output directories. These files are outside the Git publish allowlist.

Physical acceptance remains open for charge current and USB power transitions,
CH340N behavior after USB disconnect, battery current during scanning, and RF
matching and range with the assembled enclosure and battery. The two physical
boards tested earlier are documented in [HARDWARE_BRINGUP.md](HARDWARE_BRINGUP.md).

## Independent 5 V COB card revision, 24 November 2026

Created a separate EasyEDA Pro 4.1.105 project for the COB revision. It contains
full-color and monochrome card boards, each with a COB power sheet. Verified
both boards at 1.2 mm finished thickness, two copper layers and 1 oz outer
copper. The earlier fabrication exports retained their original checksums.

J1 has two plated through-hole wire pads at 2.54 mm pitch. Pin 1 is
`COB_5V` and pin 2 is `GND`. The TPS2116 prioritizes USB and falls back
to the protected one-cell battery. The TPS61023 boost stage supplies the
nominal 5 V rail in battery mode. A 100 kΩ pull-down keeps the stage disabled
until P0.02, shared with H2 pin 1, is driven high. Firmware activation and
hardware acceptance are pending.
[TI power multiplexer data sheet](https://www.ti.com/lit/ds/symlink/tps2116.pdf)
[TI boost-converter data sheet](https://www.ti.com/lit/ds/symlink/tps61023.pdf)

The design target is 500 mA at the output. A 0.5 m strip must therefore
draw at most 5 W/m at 5 V. The stage can draw about 1 A from a 3.0 V cell at
that output and 85% assumed efficiency, before other card loads. The strip
rating, protected cell discharge capability, output voltage under load, and
simultaneous radio performance still need physical checks.

- Verified 103 PCB component designators and their pin nets against both
  schematic variants. Each PCB has 31 new teardrops on the COB routing and
  153 teardrops total after the editor rebuilt the inherited transitions in
  the copied project.
- Ran DRC after layout, teardrops and stackup changes. Each variant reports
  zero ratlines, the 16 previously accepted clearance markers, and one
  editor netlist diagnostic. The exported per-pin netlists agree across
  both schematics and both PCBs.
- Rechecked the project archive and both Gerber ZIPs. The copper, soldermask,
  outline and drill geometry match across the two Gerber packages. The color
  package includes the four JLC color-print files and the monochrome package
  uses standard silkscreen. The archive, Gerbers and checksum manifest are
  in the local `outputs/eda-card-cob-2026-11-24/` directory.

## Week 11 evidence and native phone layout, 28 November 2026

The public web study remained on the 24 November V2 build (`2b1e1e2`).
A fresh browser context rechecked the live study at 390 CSS px. The
62-second walkthrough shows opening the fictional A7F2 encounter, choosing
a sharing field, saving back to that encounter, issuing a demo invitation,
simulating consent and downloading a sample feedback note. Participant
testing is scheduled for Week 12. See the [experience improvements and
deployment record](UX_IMPROVEMENTS_2026-11-24.md).

The native app now opens the Radar tab with connection state and a primary
Connect or Sync action at the top. It offers encounter and intent shortcuts,
four persistent tabs, bottom sheets, and safe-area spacing. The shared app
retains its Chinese and English labels. The native-layout harness checked
320, 390 and 430 CSS px, including sharing settings and returning to the
same encounter. The web study retained its browser layout. All 37 automated
tests passed.

Android `:app:assembleDebug` produced a debug-signed APK. APK v2 signature
verification, ADB installation and a cold launch passed on MuMu Android 15.
Portrait checks covered the Chinese and English home screens, the encounter
shortcut and the device bottom sheet. The emulator reported no BLE feature.

[Xcode 26.5 on macOS](https://github.com/Mozelle-33/University-Radar/actions/runs/46118458680)
built the iPhone Simulator app and an unsigned arm64 iPhone device app. A
first launch capture was blank, so the simulator check was repeated and the
final screenshot was inspected for visible onboarding. The verified
Simulator capture shows the native welcome screen in portrait. Android and
both iOS packages contain identical compiled JavaScript and CSS for this
revision.

The supplier order screenshot supplied on 28 November shows order Y51,
placed on 20 November, for five double-sided 1.2 mm FR-4 card PCBs with white
finish and ENIG. The order is marked shipped. Receipt, assembly and
electrical acceptance are pending. The independent 24 November 5 V COB
revision remains in design verification.

The weekly report, architecture diagram, core-flow recording, build outputs
and evidence index are archived in
`outputs/Week11_Development_Evidence_2026-11-28/`.

## iPhone USB installation and first launch, 28 November 2026

Packaged the verified arm64 Week 11 build (`eb9fba4`) as an IPA.
After installing the Apple Windows components, restarting and completing
USB trust, Sideloadly 0.72 detected the connected iPhone. The device owner
completed Apple account verification locally. Sideloadly reported
`Done.` for the USB installation, and the device owner confirmed that
University Radar opened to its welcome screen on the iPhone.

Physical-device BLE pairing, settings sync and encounter retrieval
remain pending.

## Firmware v0.1.3 acceptance builds, 3 December 2026

The public web study returned HTTP 200 on the `?study=1` entry. The existing
Android emulator check and iPhone first launch remain the mobile baselines.
The new firmware targets the offline sequence from phone configuration and
clock sync through two-board matching, a saved encounter and BLE read-back.

- Checked the latest card netlists. The original and no-COB card share the
  active-low P0.25–P0.27 status LEDs and P0.04 battery input. The **standard**
  build covers those two boards. The **card-cob** build is for 5 V COB Rev A.
  It starts with P0.02 low and requests a 300 ms high pulse only after a
  successful record write, with at least one second between pulse starts.
  A timer clears the outputs while BLE sends a reply.
- An unbonded board opens pairing for 60 seconds after valid settings load.
  A bonded board accepts only its stored peer, including after a reboot.
  Controller failures trigger a retry, and invalid saved settings are held
  for inspection. Reconnection starts a new request assembly session.
  Notifications go to the encrypted link that submitted the request.
- Track each rotating token separately within a five-second observation
  window. Changed rules and ineligible observations restart accumulation.
  Save a record before giving feedback. Both builds use the existing v1
  wire format, maintenance serial algorithm and NVS layout at `0x7A000`.

| Build | Application bytes | Static RAM | Image verification |
| --- | ---: | ---: | --- |
| Standard | 159,356 | 36,870 | HEX checksum, BIN equality, boot vector and NVS boundary passed |
| 5 V COB Rev A | 159,548 | 36,870 | Same checks passed, with P0.02 active-high overlay |

Both nRF52832 ARM builds, the C11 regression suite, the shared protocol
dictionary check and all 37 client tests passed. The two images and a checksum
manifest are archived locally. No board was available during this pass.
SWD programming and read-back, phone pairing, the two-board real-clock and
Flash sequence, and the COB load and pulse measurements still need bench
acceptance. See [the acceptance checklist](联调与验收.md).

## No-COB card flash and startup, 6 December 2026

The owner confirmed the attached board was the new no-COB card. SWD
identified a 512 KiB nRF52832-QFAA AAE1. A verified backup preceded the
standard v0.1.3 upgrade. All 159,356 application bytes matched on
read-back. Programming touched the first 39 Flash pages. Flash from
`0x27000` onwards, UICR and FICR matched the original snapshot before launch,
and UICR matched again after boot.

The core was running and reported clear storage and radio fault flags.
Windows found the expected short name and v1 service UUID. The first
pairing window opened, then the card continued with a non-connectable
advertisement after the window closed. The NVS area was blank before the
upgrade. The first boot created only the GATT database hash. The allocation
checksums were valid and the phone bond slot was empty. Phone pairing and
sync and the two-card encounter sequence remain pending. See the
[hardware record](HARDWARE_BRINGUP.md).

### Windows bonding and encrypted GATT

Edge reported a connection failure after device selection. On the same PC,
Bleak's pre-discovery pairing connected to the standard v0.1.3 image and
found the v1 GATT service. The encrypted notification returned the expected
firmware version and a hardware-verified serial match. An NVS allocation
check found one bond after pairing and zero before it. A separate Windows
connection reused that bond and returned the same encrypted status without a
reset or another pairing request. Discovery was paused and the clock still
awaited configuration sync.

The stock firmware was restored after the comparison builds. A complete
read-back matched the pre-experiment Flash, UICR and FICR snapshots before the
successful pairing run.

### Edge sync on the no-COB card

Edge listed the bonded card, but the site initially reported a connection
error and later stalled while waiting for the card. A same-origin diagnostic
used Web Bluetooth directly and twice verified service discovery, encrypted
notifications and the v1 status response. After returning to the main
application and selecting the same bonded card, the device panel displayed
firmware v0.1.3 and the expected card name. The exact cause of the intermittent
failure remains undetermined.

The main application received both the configuration acknowledgement and
the encounter sync response. A read-only SWD check confirmed configuration
revision 1 and a synchronized clock. Discovery was paused, with clear
storage and radio fault flags.

## USB management and radio bench mode, 11 December 2026

Added a `usb-debug` image for the CH340N-equipped no-COB card. It uses
interrupt-driven UART on P0.06 and P0.08 at 115200, 8N1. The USB client
shares the BLE configuration, clock, status and encounter handlers. USB
also provides configuration read-back, discovery control and diagnostics.

The two-card tool uses distinct serial numbers and fresh peer tokens. One
test requires exactly one verified record and green LED GPIO trigger on
each card. The different-tag case requires reception on both cards and
zero records or triggers. The marked test advertisements use the same
radio intervals and matching logic, with test records in RAM and a
bounded lifetime.

COM7 was verified on the newer no-COB card. The first SWD attempt was
interrupted, and segmented read-back after reconnecting the probe
confirmed the preliminary application. The async UART prototype received
commands without returning bytes to the PC. The interrupt-driven build
passed a complete 41-page application read-back at 240 kHz. The remaining
Flash, UICR and FICR matched the pre-test backup. USB status, configuration
read and acknowledgement, clock, discovery-off, pagination and diagnostic
commands passed on the actual card. Configuration revision 2 kept the
existing profile and discovery stayed paused.

With a temporary Windows BLE test peer, the physical card completed both
radio checks. Matching tags produced one RAM record and one green LED
GPIO trigger. Different tags produced zero records and triggers while the
card continued to receive the expected test advertisements. Profile
read-back matched after each run.

The standard, card-cob and usb-debug ARM builds passed image verification.
The C core suite, protocol dictionary check and seven USB host tests passed.
After a GATT database cache mismatch, a standard Database Hash read let
the existing Windows bond reconnect and retrieve encrypted v1 status
with the expected serial number and synchronized clock.

### Second card programming and serial verification

The operator attached the second nRF52832-QFAA AAE0 card. Its factory
identity differed from the first USB management card. The verified
backup preceded programming of the same 165,692-byte USB management
image. A complete read-back matched the image and its page padding, and
the remaining Flash, UICR and FICR matched the backup. The blank NVS
acquired only the standard GATT database hash at startup.

The running application and COM7 returned the same serial number, which
matched an independent derivation from this card's factory identity.
The two serials differed. Windows exposed one COM port during this check.

### Two physical cards tested over USB

After the second card's power switch was turned on, the PC identified
card 1 on COM10 and card 2 on COM7 by their firmware serials. Both cards
ran `0.1.3-zephyr-usb` on USB power with the ST-LINK disconnected. The
USB tool controlled two 25-second rounds while the cards exchanged
real BLE advertisements.

In the same-tag round, the two cards received 7 and 14 peer advertisements
and each created one verified RAM record and one green LED GPIO trigger.
In the different-tag round, the cards received 14 and 15 advertisements
and produced zero records and triggers. Both cards exited bench mode.
Profile values and revisions matched the pre-test snapshots, and the
final diagnostics showed clear radio and storage fault flags.

### Board 1 buzzer check

The no-COB schematic and PCB netlist route P0.13 through R12 and Q2 to
the MLT-5020 buzzer. A temporary SWD diagnostic drove hardware PWM
while the card was powered over USB. The initial 50 percent duty test
lost SWD communication briefly and lacked a completion event. An unloaded
PWM control run completed.

At 4 kHz and 12.5 percent duty, both 100 ms bursts completed and stopped.
The operator heard both tones. The temporary register settings were restored
and both USB serial ports returned their application status afterwards.

### USB buzzer controls

Both cards produced audible tones in the temporary SWD check at 4 kHz,
12.5 percent duty and 100 ms. USB firmware v0.1.4 adds independent tone
and stop commands, saved frequency, duration and duty-cycle settings,
and a separate match-tone switch. The default match-tone setting is off.

The 167,380-byte image was programmed and read back on card 2. All data
beyond the 41 application pages, UICR and FICR matched the backup. COM7
accepted 4100 Hz, 300 ms and 10.5 percent duty. The operator heard the
USB-triggered tone. Early stop was verified and the settings survived a
reset. The firmware rejected an out-of-range frequency.

Two same-tag rounds confirmed the match-tone switch on card 2. Each
round produced one encounter record and one green GPIO trigger. The
tone completion counts were one with the switch on and zero with it off.
The default buzzer settings and the off position were restored after
testing. All three ARM builds, the C core, the protocol dictionary check
and nine host tests passed.

Card 1 was updated to the same verified `0.1.4-zephyr-usb` image. The
initial Flash backup was interrupted, and a second read at 100 kHz
completed it with a matching 4 KiB overlap. The 167,380-byte application
and padding matched on segmented read-back. Flash beyond the 41
application pages, UICR and FICR matched the backup. COM10 and COM7
reported the same firmware version after reboot. One USB-triggered
buzzer pulse completed on card 1, and both match-tone switches were off.

## Page and encounter transitions, 16 December 2026

The violet web and mobile layouts now keep the outgoing screen visible
during tab changes. The direction follows tab order. The entering page
uses one transition for the heading and its content, and the navigation
highlight moves with it. The native iOS glass controls ease out of the
way for sheets and return when the sheet closes.

Encounter details stay mounted through dismissal. Switching between the
detail and sharing form resizes the same panel, with separate scroll
positions and focus restoration. Reduced motion preferences apply to both
the shared interface and the native controls.

Edge checks covered all four tabs, the close button, the backdrop,
Escape, saving and cancelling sharing choices, and the return to the
original card. At 320 CSS pixels the scrolled detail returned to its
previous position. A 390-pixel browser preview of the mobile layout
confirmed the upward and downward sheet transitions. Device-level motion
review is pending. The 37 client tests and protocol dictionary check passed.

## Phone display refresh during interactions, 16 December 2026

The iPhone target now opts in to ProMotion. The iOS 26 Liquid Glass
controls request the display's peak rate for native highlight and
visibility animations on eligible screens. The highlight starts on tap
and continues from its displayed position if another tab is selected.
The app respects Reduce Motion and skips the hint in Low Power Mode.
The device workflow checks the opt-in in the compiled app.

On Android 15 and newer the WebView requests the high frame rate
category during touch. Android 12–14 use the current display mode and
its seamless alternatives. The prior preference returns 500 ms after
release, or immediately on cancellation or pause. Older versions keep
the system default.

The shared tab, sheet and sharing transitions use transforms and opacity.
The glass and the text move separately when the sheet changes size.
The glass material and animation durations are unchanged.

`npm ci`, all 37 client tests, the production build, Capacitor sync,
the protocol dictionary check, Android debug assembly and APK signature
verification passed. In three rounds at 390 CSS pixels in Edge, the
number of observed size changes for opening the sharing form and
returning fell from 106 to six. Two early dismissal checks exceeded
the timing threshold during a slow browser run. Follow-up checks
confirmed continuous exit motion, focus restoration, seven rapid tab
changes, and scroll restoration at 320 CSS pixels.

These are browser checks. Actual presentation rates in WKWebView,
Core Animation and Android WebView require physical high-refresh phones.
The OS chooses the frame rate. No simulator or phone test was run.

## No-COB card pairing and recorded encounters, 16 December 2026

Both physical nRF52832 cards now run the 161,548-byte USB 0.1.5 image.
The USB variant retains the original client and supports one additional
bond via an explicit, wired 60-second enrollment window. It continues
to allow one encrypted client at a time. Cold boot on a bonded card
does not enroll another client. Standard and COB builds keep one slot.

On a successful write of a new ordinary encounter, the no-COB cards
flash blue twice for 260 ms each and hold green for 2.2 seconds. The
entire cue lasts about 3.15 seconds. The independent match-tone option
adds two short pulses. The switch was enabled on both cards after
checking the original settings. The existing RAM bench mode uses a
different signal and was not used as evidence of a real encounter.

Before updating each card, we verified its identity and saved Flash,
UICR and FICR locally. An unstable debug link interrupted the first
update. After correcting the wiring, segmented writes and independent
512 KiB readbacks on both cards verified the new 40-page application
area and unchanged remaining Flash, including NVS, plus UICR and FICR.
The application booted on both cards, with the same configuration and
ordinary history each had before its update.

The first card kept its Windows bond and reported two bonds, an encrypted
iPhone session and a closed enrollment window after pairing. The second
card kept its original iPhone bond. Both started with zero ordinary
records. A paused configuration was acknowledged during preparation,
even though the operator expected discovery to be active. The client now
explains missing tags, broadcast consent, expiry or the separate discovery
switch before sync, and distinguishes active from paused acknowledgements.
Editing the intent or discovery switch preserves unsaved tag choices.

All three firmware builds passed HEX and binary verification. Direct C
core tests, ten host tests, the protocol check, 39 client tests, the
client build, Capacitor sync and Android signature verification passed.
The phones used their existing app builds. The updated interface and
the visible timing and sound of a new persisted encounter still require
physical acceptance.

## Remembered mobile card and field control, 16 December 2026

The two iPhones connected to their respective no-COB cards. The second
phone reconnected over an encrypted session after the firmware update
and synchronized the clock and photography profile. With both clients
disconnected, the cards ran ordinary discovery in student mode with a
one-tag threshold. In a 12.36-second observation each counted eight
ordinary nearby reports. The AI and photography profiles produced zero
new records, zero saved-encounter cues and zero completed tones on both
cards. These are report counts, not distinct peers. A same-tag run was
reserved for filming. The temporary pause used to check the second
card's setup name was reversed, retaining its photography tag.

In the previous iOS chooser both active cards appeared as UR-Radar.
The native apps now show only numbered setup advertisements for the
first selection. They save one platform device identifier and the
verified serial in Capacitor Preferences after encrypted status succeeds.
Later connections request only this identifier and verify the full serial
before sync. A missing card, invalid preference or identity mismatch
does not fall back to the public chooser. The Android app also checks
the system bond. The web chooser and the anonymous radio payload remain
unchanged.

The mobile UI masks the serial and provides an explicit confirmation
before changing the remembered card. This keeps the hardware bond and
encounter histories intact. Existing installations require one numbered
setup after upgrading because they did not persist the previous selection.
No board identifiers, private backups or connection traces are published.

Local validation covered npm ci, 60 client tests including simulated
BLE transport and preferences errors, the production build, Capacitor
sync and the protocol dictionary check. The original phone builds were
used for the physical control. Reopening the updated app on each iPhone
and on a physical Android device still needs on-device verification.

## Ten-second saved-encounter cue, 16 December 2026

The two no-COB cards were updated to USB 0.1.6. A successful ordinary
encounter write starts a ten-second sequence. The first five seconds
have ten blue flashes at 2 Hz, followed by five seconds of steady green.
The default is twenty 100 ms chirps at half-second intervals. Longer
configured tones use a one-second interval. The sound switch and stop
command remain independent of the LEDs. A second saved encounter during
the cue does not extend it. Bench mode retains its separate indicator.

Before the update each physical card had one stored encounter. We
backed up both boards and compared the complete 512 KiB Flash readbacks
with the 161,628-byte application and previous contents outside its
40 pages. Segmented retries recovered intermittent SWD errors. Both
boards passed verification, including FICR and UICR.

Card A retained its original phone bond, AI profile and one encounter.
Its clock was restored over USB. At the owner's request we subsequently
cleared only card B's 24 KiB settings partition, verified it blank before
boot, and checked zero bonds, zero tags and zero records at startup.
Both cards reported the new firmware, enabled automatic sound and no
radio, storage or buzzer fault.

Timing assertions cover the 5-second boundary, ten-second cutoff,
missed beats, cancellation and long-tone spacing. The C suite,
ten USB host tests, dictionary check and three ARM image checks passed.
No synthetic match was sent. Physical light and sound timing for 0.1.6
remains for the next real encounter during recording.

## Card A restart and history reset, 16 December 2026

Card A stored a second ordinary encounter in the same second as its
observed reboot. An isolated 100 ms tone at 12.5% duty reproduced a
restart on USB power without a battery. The reset flags were zero.
At 3% duty the same card completed one tone and a separate series of 20
USB tones in ten seconds without a reset. The test did not create an
encounter. The physical cause of the power interruption has not been
measured, and the full light and sound sequence needs field confirmation.

USB 0.1.7 on A supports a serial-, cursor- and count-checked history
clear. The application update preserved NVS and UICR. The command then
removed two encounters. After reboot A reported zero records, one bond,
the original AI profile and 3% duty. Card B retained its 0.1.6 image and
had its user partition reset separately at the operator's request.
Both cards reported zero encounters at handoff. Phone copies were
outside the scope of the hardware clear.
