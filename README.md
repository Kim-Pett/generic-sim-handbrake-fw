# Dual Hall USB handbrake firmware
## Slop disclaimer
Although I do embedded SW-development for a living, this repo was mainly done using vibe-coding.
This was done to provide two things:
- Provide me with a USB-handbrake that worked on linux (And didn't present itself as a 32-button controller)
- Throw a project-idea at an LLM and see what kind of slop would come out at the other end.
- (and to save some of my spare time)

## Info
Zephyr firmware for an STM32F103-based USB handbrake with two analog Hall
sensors. The release image presents a USB HID game controller with one analog
handbrake axis and one threshold-controlled button. Calibration and settings
are available through a vendor HID feature report and are stored persistently
in flash.

The supported configurations are:

- `gamepad-release`: HID gamepad and persistent settings.
- `gamepad-debug`: HID gamepad plus a USB CDC ACM diagnostic shell.

![Example USB handbrake](boards/handbrake/handbrake_f103/doc/images/handbrake.png)

![Handbrake controller PCB](boards/handbrake/handbrake_f103/doc/images/board.png)

## Hardware

- STM32F103x8-compatible MCU 
- 64 KiB flash and 20 KiB SRAM
- 8 MHz HSE, 72 MHz system clock and 48 MHz USB clock
- Hall inputs on ADC1 channels 6 and 7 (`PA6` and `PA7`)
- USB D-/D+ on `PA11` and `PA12`
- SWD on `PA13` and `PA14`

The final two 1 KiB flash pages, `0x0800f800–0x0800ffff`, are reserved for
Zephyr NVS settings. Application linking is limited to the preceding 62 KiB.

## Building

Run commands from the repository root in an initialized Zephyr west
workspace. Activate the workspace Python environment if applicable:

```bash
source ../.venv/bin/activate
```

Build the release image:

```bash
west build --pristine -b handbrake_f103 . \
  -d build/gamepad-release -- \
  -DBOARD_ROOT="$PWD" \
  -DEXTRA_CONF_FILE=gamepad-release.conf \
  -DDTC_OVERLAY_FILE=gamepad-release.overlay
```

Build the debug image:

```bash
west build --pristine -b handbrake_f103 . \
  -d build/gamepad-debug -- \
  -DBOARD_ROOT="$PWD" \
  -DEXTRA_CONF_FILE=gamepad-debug.conf \
  -DDTC_OVERLAY_FILE=gamepad-debug.overlay
```

Firmware artifacts are written below the selected build directory in
`zephyr/` as `zephyr.elf`, `zephyr.hex`, and `zephyr.bin`.

## Programming

Programming is never performed automatically by the build commands.

With J-Link:

```bash
west flash -d build/gamepad-release -r jlink
```

With the Digilent JTAG-HS2 and the repository OpenOCD configuration:

```bash
west flash -d build/gamepad-release -r openocd \
  --config tools/my-hs2.cfg \
  --config target/stm32f1x.cfg \
  --verify
```

Replace `gamepad-release` with `gamepad-debug` to program the debug image.
The HS2 configuration uses SWD and expects SWDIO, SWCLK, GND, and VTref to be
connected. It does not provide a hardware reset signal.

## Linux permissions

The configuration utilities require access to the handbrake's hidraw device.
Install a persistent udev rule for the release VID/PID:

```bash
sudo tee /etc/udev/rules.d/60-dual-hall-handbrake.rules >/dev/null <<'EOF'
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="4846", MODE="0660", TAG+="uaccess"
EOF
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=hidraw
```

Unplug and reconnect the device after installing the rule. The debug build
uses PID `0x4847` and may need a corresponding additional rule.

## Configuration and calibration

Install the host dependency and inspect the device:

```bash
python3 -m pip install -r tools/requirements.txt
python3 tools/handbrakectl.py info
python3 tools/handbrakectl.py status
python3 tools/handbrakectl.py settings show
```

Calibrate by capturing at least one complete released-to-pulled-to-released
movement:

```bash
python3 tools/handbrakectl.py calibration start
python3 tools/handbrakectl.py monitor
# Exercise the full travel, then press Ctrl-C.
python3 tools/handbrakectl.py calibration finish
python3 tools/handbrakectl.py settings show
python3 tools/handbrakectl.py settings commit
```

Calibration is staged until `settings commit` is run. The release dead zones
ensure that normal sensor and mechanical variation still reaches the exact
axis endpoints.

## Browser configurator

Serve the static WebHID configurator locally:

```bash
python3 -m http.server 8000 -d tools/handbrake-web
```

Open `http://localhost:8000` in a WebHID-capable Chromium browser and select
**Connect device**. The browser requires the same hidraw permissions as the
Python utility.

## Tests

Run the host utility tests with:

```bash
python3 -m unittest discover -s tests/host -v
```

The ADC statistics unit tests are under `tests/adc_stats/` and can be run with
Zephyr Twister.
