# USB dual-Hall handbrake firmware

Replacement Zephyr firmware for a generic STM32F103x8-compatible USB
handbrake. Development is intentionally staged so the verified original image
and SWD recovery path remain available.

## Current build instructions

Run commands from the repository root. The workspace Python environment is
located one directory above this repository:

```bash
source ../.venv/bin/activate
```

If that environment is not activated, replace `west` below with
`../.venv/bin/west`. A writable ccache directory can be selected when the
default cache is unavailable or read-only:

```bash
export CCACHE_DIR=/tmp/handbrake-fw-ccache
```

Build the production HID joystick, calibration interface, and NVS storage
support:

```bash
west build --pristine -b handbrake_f103 . \
  -d build/gamepad-release-settings -- \
  -DBOARD_ROOT="$PWD" \
  -DEXTRA_CONF_FILE=gamepad-release.conf \
  -DDTC_OVERLAY_FILE=gamepad-release.overlay
```

The production artifacts are:

```text
build/gamepad-release-settings/zephyr/zephyr.elf
build/gamepad-release-settings/zephyr/zephyr.bin
build/gamepad-release-settings/zephyr/zephyr.hex
```

Build the development image with HID plus the USB CDC ACM shell:

```bash
west build --pristine -b handbrake_f103 . \
  -d build/gamepad-debug-settings -- \
  -DBOARD_ROOT="$PWD" \
  -DEXTRA_CONF_FILE=gamepad-debug.conf \
  -DDTC_OVERLAY_FILE=gamepad-debug.overlay
```

The debug image is very close to both the 62 KiB application limit and the
20 KiB SRAM limit. It is intended only for diagnostics. The current measured
sizes are:

| Configuration | Flash used | Flash region | RAM used | RAM region |
|---|---:|---:|---:|---:|
| Production | 48,176 B | 62 KiB | 11,952 B | 20 KiB |
| HID + CDC shell debug | 63,328 B | 62 KiB | 20,056 B | 20 KiB |

The remaining two 1 KiB flash pages at `0x0800f800–0x0800ffff` are reserved
for Zephyr NVS settings and are excluded from the application linker region.

### Programming with J-Link

Connect SWDIO, SWCLK, GND, VTref/3.3 V sense, and preferably NRST. After
reviewing the production image, flash it with the Zephyr J-Link runner:

```bash
west flash -d build/gamepad-release-settings -r jlink
```

The board runner selects `STM32F103C8`, SWD, and a conservative 100 kHz
adapter speed.

### Programming with a Digilent JTAG-HS2

The repository's `tools/my-hs2.cfg` defines the HS2 FTDI wiring for SWD. The
adapter configuration does not provide a hardware reset signal
(`reset_config none`), so connect SWDIO, SWCLK, GND, and VTref and keep the
board powered normally. The configuration uses a conservative 100 kHz SWD
clock for reliable AP/memory access. Program and verify the production image
using the Zephyr OpenOCD runner:

```bash
west flash -d build/gamepad-release-settings -r openocd \
  --config tools/my-hs2.cfg \
  --config target/stm32f1x.cfg \
  --verify
```

`tools/my-hs2.cfg` selects SWD before the STM32F1 target configuration is
loaded. The runner uses the build's configured OpenOCD executable and script
search path, and programs the generated build artifact.

The equivalent direct OpenOCD command is useful for troubleshooting:

```bash
openocd \
  -f tools/my-hs2.cfg \
  -f target/stm32f1x.cfg \
  -c "init; halt; program build/gamepad-release-settings/zephyr/zephyr.elf verify reset exit"
```

Run this command from the repository root so the relative adapter
configuration and ELF paths resolve correctly.

This command erases/programs the flash pages covered by the ELF rather than
requesting a whole-chip mass erase. It therefore avoids intentionally erasing
the NVS partition at `0x0800f800–0x0800ffff`. Always verify calibration after
programming because probe/tool behavior and previously erased devices can
still leave that partition empty.

To program the debug image with west, use:

```bash
west flash -d build/gamepad-debug-settings -r openocd \
  --config tools/my-hs2.cfg \
  --config target/stm32f1x.cfg \
  --verify
```

For the direct OpenOCD command, substitute:

```text
build/gamepad-debug-settings/zephyr/zephyr.elf
```

for the production ELF path. Do not program both images in one OpenOCD
session.

No build command flashes automatically. Flashing behavior depends on the
runner and may erase stored calibration, so verify it after flashing:

```bash
python3 tools/handbrakectl.py info
python3 tools/handbrakectl.py settings show
```

Run the host utility tests with:

```bash
python3 -m unittest discover -s tests/host -v
```

These commands supersede the historical milestone build commands retained
later in this document for bring-up context.

## Calibration and persistent settings

The gamepad exposes a vendor-defined 32-byte HID Feature Report. This keeps
configuration available in the release build without adding CDC ACM or a
shell. Settings are stored by Zephyr's settings subsystem using NVS in the
final two 1 KiB flash pages (`0x0800f800` through `0x0800ffff`). The linker is
limited to the preceding 62 KiB application partition.

Install the host dependency and inspect the connected release device:

```bash
python3 -m pip install -r tools/requirements.txt
python3 tools/handbrakectl.py info
python3 tools/handbrakectl.py status
python3 tools/handbrakectl.py settings show
```

Settings changes are transactional: `set`, `defaults`, and calibration
`finish` only stage values. `settings commit` validates, saves, and activates
them. For example:

```bash
python3 tools/handbrakectl.py settings set deadzone_released=800 button_on=40000 button_off=35000
python3 tools/handbrakectl.py settings commit
```

To capture both Hall sensor endpoints, start capture, move the lever through
released -> fully pulled -> released at least once, then finish and inspect the
staged values before committing:

```bash
python3 tools/handbrakectl.py calibration start
python3 tools/handbrakectl.py monitor
# Press Ctrl-C after exercising the full travel.
python3 tools/handbrakectl.py calibration finish
python3 tools/handbrakectl.py settings commit
```

The current hardware has both sensors decreasing toward the pulled position,
so calibration assigns the observed maximum as released and minimum as pulled.
Calibration also assigns a 3.125% dead zone at both endpoints so normal Hall
and mechanical return variation still produces exact 0 and 65535 values.
Only Hall 0 currently drives the HID axis; Hall 1 is captured and persisted for
diagnostics and future fusion/redundancy work. Use `--pid 0x4847` with the
debug build, which retains the CDC shell alongside the HID configuration
interface.

### Browser configurator

The static WebHID configurator provides live feedback and the same staged
settings/calibration workflow as `handbrakectl.py`. Serve it from localhost
and open it in a WebHID-capable Chromium browser:

```bash
python3 -m http.server 8000 -d tools/handbrake-web
```

Then visit `http://localhost:8000` and select **Connect device**. WebHID uses
the existing unnumbered 32-byte Feature Report, so no firmware change or web
backend is required. Browser permission does not replace Linux hidraw access;
retain the udev rule used by the Python utility.

#### Linux hidraw permissions

Both WebHID and the Python utility run as the logged-in user and need
read/write access to the handbrake's `/dev/hidraw*` node. Install a persistent
udev rule for the production VID/PID:

```bash
sudo tee /etc/udev/rules.d/60-dual-hall-handbrake.rules >/dev/null <<'EOF'
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="4846", MODE="0660", TAG+="uaccess"
EOF

sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=hidraw
```

Unplug and reconnect the handbrake after installing the rule, then completely
restart the browser. Check the resulting ownership and desktop-session ACLs:

```bash
ls -l /dev/hidraw*
getfacl /dev/hidraw*
```

For diagnosis only, granting the specific handbrake node temporary access can
confirm a permissions problem:

```bash
sudo chmod 666 /dev/hidrawN
```

Replace `hidrawN` with the handbrake's actual node. This permission is lost on
reconnect and should not be used as the permanent setup. Avoid applying it to
every hidraw device. Once the udev rule works, both interfaces should run
without `sudo`:

```bash
python3 tools/handbrakectl.py info
python3 -m http.server 8000 -d tools/handbrake-web
```

Open `http://localhost:8000` in a WebHID-capable Chromium browser. A browser
installed in a container or Flatpak may have an additional device sandbox; use
a native distribution package if the correct hidraw ACL is present but the
browser still cannot open the device.

## Milestone 1 hardware model

- STM32F103x8-compatible Cortex-M3, device ID `0x410`
- flash: 64 KiB at `0x08000000`
- experimentally confirmed SRAM: 20 KiB at `0x20000000`
- PA13/PA14 reserved for SWD; NRST remains available
- confirmed 8.000 MHz HSE, PLL x9, 72 MHz system clock
- RTT logging; no UART pins are consumed
- USB, ADC, GPIO, and watchdog disabled

The SRAM limit was verified with debugger write/readback tests at
`0x20002800`, `0x20003000`, `0x20004000`, and `0x20004ffc`. Distinct patterns
at lower and upper addresses remained distinct, ruling out simple mirroring.
The original firmware's MSP value `0x20002800` was therefore a linker choice,
not a physical RAM boundary.

The USB disconnect/pull-up circuit, both Hall sensor MCU connections, and
future button pins remain unresolved. U1 and U4 are confirmed three-pin analog
Hall sensors powered from approximately 5 V; their outputs must be traced
through any attenuation/protection and proven to remain within the MCU's 3.3 V
ADC input range.

## Build milestone 1

```sh
west build -b handbrake_f103 -s . -d build/milestone1
```

This command only builds. Do not run `west flash` during bring-up.

## Dual-Hall bring-up boundary

The PCB has two SOT-23 Hall sensors. Neither is assumed unused, analog, or to
have the same polarity or range as the other. Milestone 2 will expose two
independent devicetree inputs named `hall0` and `hall1` only after continuity
and voltage measurements identify both output types and MCU pins. Final fusion
will require an explicit, evidence-based mode; it will not average raw counts.

The verified original 64 KiB backup must be located and its SHA-256 rechecked
before any first-flash or restoration command is finalized.

## ADC discovery USB stream

The optional diagnostic configuration scans ADC1 channels 0-9 individually:
PA0-PA7 and PB0-PB1. It uses the new USB device stack and a CDC ACM console;
the shell and HID subsystems are absent. Its devicetree and Kconfig are adapted
from the checked-out Zephyr `cdc-acm-console` snippet, with smaller explicit
CDC FIFOs. Keeping the CDC node in the application overlay allows those sizes
to be controlled, so do not also pass `-S cdc-acm-console`.

Build with the confirmed 20 KiB SRAM definition:

```sh
CCACHE_DIR=/tmp/handbrake-fw-ccache west build -p always \
  -b handbrake_f103 -s . -d build/diagnostic \
  -- -DCONF_FILE=diagnostic.conf \
     -DDTC_OVERLAY_FILE=diagnostic.overlay
```

The release-style diagnostic uses 44,468 bytes of 64 KiB flash (67.85%) and
8,440 bytes of 20 KiB SRAM (41.21%), leaving 12,040 bytes of linker-reported
RAM headroom. Runtime stack margins still need to be verified on hardware
before this configuration is treated as final.

The diagnostic USB identity is configurable in `diagnostic.conf` and currently
uses VID `0x1209`, PID `0x4844`, manufacturer `DIY Controls`, and product
`Dual Hall ADC Discovery`. It does not reuse the LeafLabs identity.

After the host asserts CDC DTR, the firmware emits a header followed by one
synchronized row at the configured period (50 ms by default):

```text
# ADC format: ADC <uptime_ms> <error_count> <valid_mask_hex> <ch0> ... <ch9>
ADC 1234 0 03ff 1742 1741 81 95 102 106 93 88 2100 2096
```

Each value is the average of 8 independent conversions by default. Sampling
count and period are build-time settings `APP_ADC_DUMP_SAMPLES` and
`APP_ADC_DUMP_PERIOD_MS`. On a Linux host:

```sh
dmesg -w
ls -l /dev/serial/by-id/
picocom -b 115200 --logfile adc-capture.txt /dev/ttyACM0
```

A discovery session consists of recording while moving the lever through its
full travel several times:

```text
# Start released and hold briefly
# Move released -> fully pulled -> released several times
# Stop picocom with Ctrl-A, Ctrl-X
```

Capture the terminal output and rank channels offline with:

```sh
python3 tools/analyze_adc_capture.py adc-capture.txt
```

The script reports range and noise for every channel, ranks likely Hall inputs,
and reports positive/same-direction or negative/complementary correlation for
the two leading channels. Final `hall0` and `hall1` devicetree names must not be
assigned until this capture has been reviewed.

## Interactive ADC discovery shell

The shell diagnostic is a separate image; it does not replace the lean CDC
streamer. It uses USB VID `0x1209`, PID `0x4845`, product `Dual Hall ADC Shell`,
and contains no HID interface. Build it with:

```sh
CCACHE_DIR=/tmp/handbrake-fw-ccache west build -p always \
  -b handbrake_f103 -s . -d build/diagnostic-shell \
  -- -DCONF_FILE=diagnostic-shell.conf \
     -DDTC_OVERLAY_FILE=diagnostic-shell.overlay
```

Measured usage with the working in-tree USB/CDC buffer defaults is 54,172
bytes of 64 KiB flash (82.66%) and 18,192 bytes of 20 KiB SRAM (88.83%),
leaving 2,288 bytes of linker-reported RAM headroom. In particular, the CDC
RX FIFO must be larger than one 64-byte full-speed packet; a nominal 64-byte
Zephyr ring buffer does not expose 64 bytes of writable space and permanently
throttles OUT transfers.

This stabilized diagnostic configures and exposes only ADC1 channel 6/PA6 and
channel 7/PA7. Watch mode runs on a dedicated workqueue so its shell output
cannot block the system workqueue used by USB transfers.
The minimal shell uses the CDC UART polling backend, does not gate startup or
transmission on CDC DTR, and emits a delayed `ADC shell ready` marker. It
provides:

```text
adc list
adc read <channel|all>
adc watch start [period_ms] [threshold]
adc watch stop
adc characterize [duration_ms]
adc status
```

Connect with `picocom -b 115200 /dev/ttyACM0`. A typical session is:

```text
adc read all
adc watch start 50 8
# Pull and release the lever several times
adc watch stop
adc characterize 10000
# Move released -> pulled -> released during the capture
adc status
```

After review, flash this specific build with:

```sh
west flash -d build/diagnostic-shell -r jlink
```

That command is documented only and has not been executed.

## Minimal CDC ACM self-test

This transport-isolation image contains no ADC, shell, console, logging, or
HID subsystem. It uses USB VID `0x1209`, PID `0x4846`, product
`CDC ACM Self Test`, emits `CDC SELFTEST TX; received bytes are echoed` once
per second, and echoes all received bytes through the CDC UART polling API.

```sh
CCACHE_DIR=/tmp/handbrake-fw-ccache west build -p always \
  -b handbrake_f103 -s . -d build/cdc-selftest \
  -- -DCONF_FILE=cdc-selftest.conf \
     -DDTC_OVERLAY_FILE=cdc-selftest.overlay
```

Measured usage is 38,492 bytes of 64 KiB flash (58.73%) and 9,264 bytes of
20 KiB SRAM (45.23%). After review, flash and connect with:

```sh
west flash -d build/cdc-selftest -r jlink
picocom -b 115200 --flow n /dev/ttyACM1
```

The ACM number may change after re-enumeration; verify PID `4846` before
opening it. These commands are documented only and have not been executed.

### Diagnostic flashing commands (for review only)

The diagnostic fits comfortably in the confirmed SRAM region. The exact flashing command for
the built ELF is below, but it has not been run and requires explicit approval:

```sh
openocd \
  -f interface/jlink.cfg \
  -c "transport select swd" \
  -f target/stm32f1x.cfg \
  -c "adapter speed 100; init; reset halt; program build/diagnostic/zephyr/zephyr.elf verify reset exit"
```

The original restoration command, after locating and verifying the backup
hash, is:

```sh
sha256sum handbrake-original-64k.bin
openocd \
  -f interface/jlink.cfg \
  -c "transport select swd" \
  -f target/stm32f1x.cfg \
  -c "adapter speed 100; init; reset halt; program handbrake-original-64k.bin 0x08000000 verify reset exit"
```

## Measurements required before milestone 2

Perform continuity tests only with USB and SWD power disconnected:

1. For each SOT-23 sensor, identify the pin continuous with board ground and
   the pin continuous with 3.3 V. Record resistance, rather than assuming the
   remaining pin is an analog output.
2. Trace each remaining sensor pin to an exact MCU package pin. Record any
   series resistor, pull-up, capacitor, transistor, or comparator in the path.
3. Check that each traced MCU pin is ADC-capable before creating an ADC
   devicetree assignment.

Then power the board normally without changing its flash and measure each
candidate output relative to ground using a high-impedance meter and,
preferably, an oscilloscope. Record released, mid-travel, fully pulled, and
return-travel behavior. Capture minimum/maximum voltage, direction, noise,
frequency/duty cycle if switching is present, and whether either output rails
or becomes high impedance. These observations distinguish analog, digital,
PWM, and open-drain outputs and determine whether ADC sampling is appropriate.

The confirmed board definition now names PA6/ADC1 channel 6 as `hall0` and
PA7/ADC1 channel 7 as `hall1`. Both channels are sampled independently; final
fusion remains disabled pending a deliberate redundancy/fusion design.

## Composite HID joystick debug application

The gamepad debug configuration exposes one USB HID joystick and one CDC ACM
shell. The HID input report is three bytes: one button bit, seven padding bits,
and one unsigned 16-bit slider axis. It uses the distinct debug identity VID
`0x1209`, PID `0x4847`, product `Dual Hall Handbrake Debug`.

PA6 (`hall0`) is the calibrated axis source. PA7 (`hall1`) is sampled,
calibrated, and reported for diagnostics, but is deliberately not fused into
the axis. Calibration and button thresholds use the same persistent HID
Feature Report/NVS settings as the production image.

Build without flashing using the current debug configuration:

```sh
west build --pristine -b handbrake_f103 . \
  -d build/gamepad-debug-settings -- \
     -DBOARD_ROOT="$PWD" \
     -DEXTRA_CONF_FILE=gamepad-debug.conf \
     -DDTC_OVERLAY_FILE=gamepad-debug.overlay
```

The current linked image uses 63,328 bytes of the 62 KiB application partition
and 20,056 bytes of 20 KiB SRAM. The remaining 2 KiB of flash is reserved for
NVS. Runtime stack margins are extremely tight, so this configuration is for
short diagnostic sessions only; production omits CDC ACM and the shell.

After reviewing the image, flash it with J-Link using:

```sh
west flash -d build/gamepad-debug-settings -r jlink
```

This command is intentionally not run automatically. After reconnecting USB,
verify the composite device and locate its dynamically assigned nodes:

```sh
lsusb -d 1209:4847
dmesg | tail -30
ls -l /dev/serial/by-id/
grep -A8 -B2 -i 'Dual Hall Handbrake' /proc/bus/input/devices
```

Open the CDC shell using the actual ACM node (for example `/dev/ttyACM1`):

```sh
picocom -b 115200 /dev/ttyACM1
```

Useful commands are `gamepad status`, `adc read all`, `adc watch start 200 80`,
and `adc watch stop`. Use `evtest` on the matching `/dev/input/eventX` node to
verify that the slider moves and the button changes state at the gated
threshold. The axis/button mapping is not considered calibrated until an
installed released-to-pulled-to-released capture has been reviewed.

## Later milestone: USB firmware update

Firmware-update support is intentionally deferred until the dual-Hall HID
application works and its release build size is measured. The device reports
only 64 KiB of internal flash; no design may rely on additional undocumented
flash. The current milestone-1 image remains linked at `0x08000000` and does not
reserve a bootloader region.

Before selecting or implementing an update architecture, build size-test
configurations in this order:

1. MCUboot with USB CDC ACM serial recovery and a standard `mcumgr` workflow.
2. Zephyr USB DFU with MCUboot and a standard `dfu-util` workflow.
3. A minimal permanent, single-slot USB DFU bootloader if the standard options
   do not fit without severely constraining the application.

Measure both flash and RAM for every buildable candidate. In particular, do
not assume that MCUboot plus primary and secondary application slots can fit in
64 KiB. A tentative 16 KiB bootloader at `0x08000000` and 48 KiB application at
`0x08004000` is only a size-test target, not an accepted partition boundary.
The final partition table must be based on the measured release application and
bootloader sizes, including deliberate growth margin.

### Required architecture review

Before bootloader implementation, report and review:

- release flash/RAM size of the complete HID handbrake application
- flash/RAM size of each feasible bootloader candidate
- proposed fixed partition table and maximum accepted application length
- update transport and standard host tool (`mcumgr` or `dfu-util`)
- image format and validation, including wrong-board rejection
- application-to-bootloader update-request mechanism
- physical recovery mechanism
- behavior after an interrupted or invalid update

If MCUboot fits, use its standard image format and signed images when
authenticity is required. Do not create a custom signature scheme. If it does
not fit, a minimal single-slot updater must validate, before booting, at least:

- image magic and board identity
- declared image length within the application partition
- initial stack pointer within the configured valid SRAM range
- Thumb reset vector within the application partition
- CRC32 over the complete declared application image

The bootloader must occupy a permanent fixed region beginning at `0x08000000`,
must never erase or program that region, and must reject oversized images. The
application must be linked at the selected partition address with correct
vector-table relocation. Normal HID and update modes must use different USB
PIDs and product strings.

An update request should use retained/no-init RAM or an STM32 backup register
with a magic value and integrity check. If supported cleanly by the selected
new USB stack, the application may also expose a DFU runtime interface so
`dfu-util --detach` requests update mode.

Physical recovery must not depend on a valid application. Evaluate a deliberate
fully-pulled-during-reset gesture only after both Hall sensors are characterized:
both readings must be plausible, agree with the calibrated fully-pulled state,
and satisfy debounce and hold-time requirements. One disconnected or failed
sensor must not trigger DFU. Also evaluate double-reset detection, but reject it
if retained-state behavior can cause unreliable boot loops. Invalid application
metadata or vectors must always keep the device in update mode.

### Update test plan

The eventual updater must be tested for:

- valid and same-version updates
- oversized, corrupted, and wrong-board image rejection
- USB disconnect during erase and during programming
- reset during programming
- invalid application vector table
- physical recovery and software-requested update entry
- automatic retry-capable DFU mode after interruption
- full original-firmware restoration through SWD

SWD and NRST must remain functional. No implementation or test may alter option
bytes, enable hardware write protection automatically, flash a bootloader
without review, or modify the verified original backup.
