#!/usr/bin/env python3
"""Configure and calibrate the Dual Hall Handbrake over HID feature reports."""

import argparse
import struct
import sys
import time

DEFAULT_VID = 0x1209
DEFAULT_PID = 0x4846
WIRE_SIZE = 32
VERSION = 1
CAL_FORMAT = "<8HBBHI"

COMMANDS = {
    "info": 1, "get": 2, "stage": 3, "commit": 4, "defaults": 5,
    "status": 6, "cal-start": 7, "cal-finish": 8, "cal-cancel": 9,
}
STATUS = {
    0: "ok", 1: "unsupported protocol version", 2: "unknown command",
    3: "bad length", 4: "invalid settings", 5: "busy",
    6: "storage error", 7: "calibration is not active or has too few samples",
}
FIELDS = (
    "hall0_released", "hall0_pulled", "hall1_released", "hall1_pulled",
    "deadzone_released", "deadzone_pulled", "button_on", "button_off",
    "processing_mode", "flags", "reserved", "generation",
)


def parse_number(value):
    return int(value, 0)


def unpack_settings(data):
    values = struct.unpack(CAL_FORMAT, data[:struct.calcsize(CAL_FORMAT)])
    return dict(zip(FIELDS, values))


def pack_settings(settings):
    return struct.pack(CAL_FORMAT, *(settings[name] for name in FIELDS))


def print_settings(settings):
    for name in FIELDS:
        print(f"{name:20s} {settings[name]}")


class Handbrake:
    def __init__(self, vid, pid, serial=None, path=None):
        try:
            import hid
        except ImportError as exc:
            raise RuntimeError("Python package 'hidapi' is required: python3 -m pip install hidapi") from exc
        self.dev = hid.device()
        if path:
            self.dev.open_path(path.encode() if isinstance(path, str) else path)
        else:
            self.dev.open(vid, pid, serial)

    def close(self):
        self.dev.close()

    def command(self, name, payload=b""):
        request = bytes((VERSION, COMMANDS[name], 0, 0)) + payload
        request = request.ljust(WIRE_SIZE, b"\0")
        # Report ID zero is required by HIDAPI but is not part of the wire payload.
        sent = self.dev.send_feature_report(b"\0" + request)
        if sent <= 0:
            raise RuntimeError("feature report write failed")
        response = bytes(self.dev.get_feature_report(0, WIRE_SIZE + 1))
        if len(response) == WIRE_SIZE + 1:
            response = response[1:]
        if len(response) != WIRE_SIZE:
            raise RuntimeError(f"short feature response ({len(response)} bytes)")
        if response[0] != VERSION:
            raise RuntimeError(f"device protocol version {response[0]}, expected {VERSION}")
        if response[1] != COMMANDS[name]:
            raise RuntimeError(f"stale response for command {response[1]}")
        if response[2] != 0:
            raise RuntimeError(STATUS.get(response[2], f"device error {response[2]}"))
        return response


def print_status(response):
    raw0, raw1, axis = struct.unpack_from("<HHH", response, 4)
    samples = struct.unpack_from("<I", response, 12)[0]
    min0, max0, min1, max1 = struct.unpack_from("<HHHH", response, 16)
    storage_error = struct.unpack_from("<i", response, 24)[0]
    print(f"raw0={raw0} raw1={raw1} axis={axis} calibrating={bool(response[10])}")
    print(f"samples={samples} hall0_range={min0}..{max0} hall1_range={min1}..{max1}")
    print(f"storage_error={storage_error} stored_settings_loaded={bool(response[3])}")


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vid", type=parse_number, default=DEFAULT_VID)
    parser.add_argument("--pid", type=parse_number, default=DEFAULT_PID)
    parser.add_argument("--serial")
    parser.add_argument("--path", help="HIDAPI device path, for disambiguation")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("info")
    sub.add_parser("status")
    monitor = sub.add_parser("monitor")
    monitor.add_argument("--period", type=float, default=0.25)
    settings = sub.add_parser("settings")
    settings_sub = settings.add_subparsers(dest="settings_command", required=True)
    settings_sub.add_parser("show")
    set_parser = settings_sub.add_parser("set")
    set_parser.add_argument("values", nargs="+", metavar="FIELD=VALUE")
    settings_sub.add_parser("commit")
    settings_sub.add_parser("defaults")
    calibration = sub.add_parser("calibration")
    calibration.add_argument("action", choices=("start", "finish", "cancel", "status"))
    return parser


def run(args):
    dev = Handbrake(args.vid, args.pid, args.serial, args.path)
    try:
        if args.command == "info":
            r = dev.command("info")
            print(f"protocol={r[0]} settings_format={r[4]} settings_size={r[5]} feature_size={r[6]}")
            print(f"Hall channels={r[7]} stored_settings_loaded={bool(r[3])}")
        elif args.command == "status":
            print_status(dev.command("status"))
        elif args.command == "monitor":
            if args.period < 0.05:
                raise RuntimeError("monitor period must be at least 0.05 seconds")
            while True:
                r = dev.command("status")
                raw0, raw1, axis = struct.unpack_from("<HHH", r, 4)
                print(f"raw0={raw0:4d} raw1={raw1:4d} axis={axis:5d}", flush=True)
                time.sleep(args.period)
        elif args.command == "settings":
            if args.settings_command == "show":
                print_settings(unpack_settings(dev.command("get")[4:]))
            elif args.settings_command == "set":
                current = unpack_settings(dev.command("get")[4:])
                for assignment in args.values:
                    if "=" not in assignment:
                        raise RuntimeError(f"expected FIELD=VALUE, got {assignment!r}")
                    field, value = assignment.split("=", 1)
                    if field not in FIELDS or field in ("reserved", "generation"):
                        raise RuntimeError(f"setting {field!r} is not editable")
                    current[field] = parse_number(value)
                print_settings(unpack_settings(dev.command("stage", pack_settings(current))[4:]))
                print("Staged only; run 'settings commit' to save and activate.")
            elif args.settings_command == "commit":
                dev.command("commit")
                # Saving runs in the application's main loop, so read status after a short delay.
                time.sleep(0.1)
                r = dev.command("status")
                print_status(r)
                if struct.unpack_from("<i", r, 24)[0] == 0:
                    print("Settings saved and activated.")
            elif args.settings_command == "defaults":
                print_settings(unpack_settings(dev.command("defaults")[4:]))
                print("Defaults staged only; run 'settings commit' to save and activate.")
        elif args.command == "calibration":
            if args.action == "start":
                dev.command("cal-start")
                print("Calibration capture started. Move released -> fully pulled -> released.")
            elif args.action == "finish":
                r = dev.command("cal-finish")
                print_settings(unpack_settings(r[4:]))
                print("Calibration staged only; inspect it, then run 'settings commit'.")
            elif args.action == "cancel":
                dev.command("cal-cancel")
                print("Calibration capture cancelled.")
            else:
                print_status(dev.command("status"))
    finally:
        dev.close()


def main():
    try:
        run(build_parser().parse_args())
    except KeyboardInterrupt:
        return 130
    except (OSError, RuntimeError, ValueError, struct.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
