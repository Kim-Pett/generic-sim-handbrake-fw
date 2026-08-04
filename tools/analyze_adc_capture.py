#!/usr/bin/env python3
"""Rank ADC channels from synchronized CDC ADC dumps (or legacy WATCH lines)."""

import argparse
import math
import re
import statistics
import sys

WATCH_RE = re.compile(r"WATCH t=(\d+) ch=(\d+) pin=(P[AB]\d+) avg=(\d+)")
DUMP_RE = re.compile(r"^ADC\s+(\d+)\s+(\d+)\s+([0-9a-fA-F]+)\s+" +
                     r"\s+".join([r"(\d+)"] * 10) + r"\s*$")


def correlation(xs, ys):
    if len(xs) < 2 or len(ys) != len(xs):
        return None
    mx, my = statistics.fmean(xs), statistics.fmean(ys)
    num = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    den = math.sqrt(sum((x - mx) ** 2 for x in xs) * sum((y - my) ** 2 for y in ys))
    return num / den if den else None


def parse(lines):
    values = {channel: [] for channel in range(10)}
    timed = {}
    pins = {}
    for line in lines:
        dump = DUMP_RE.match(line.strip())
        if dump:
            fields = dump.groups()
            timestamp = int(fields[0])
            mask = int(fields[2], 16)
            row = {}
            for channel, text in enumerate(fields[3:]):
                if mask & (1 << channel):
                    value = int(text)
                    values[channel].append(value)
                    row[channel] = value
                    pins[channel] = f"PA{channel}" if channel < 8 else f"PB{channel - 8}"
            timed[timestamp] = row
            continue
        match = WATCH_RE.search(line)
        if not match:
            continue
        timestamp, channel, pin, value = match.groups()
        channel, timestamp, value = int(channel), int(timestamp), int(value)
        values[channel].append(value)
        timed.setdefault(timestamp, {})[channel] = value
        pins[channel] = pin
    return values, timed, pins


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", nargs="?", help="captured terminal text; stdin if omitted")
    args = parser.parse_args()
    stream = open(args.capture, encoding="utf-8", errors="replace") if args.capture else sys.stdin
    values, timed, pins = parse(stream)
    if args.capture:
        stream.close()

    ranked = sorted(range(10), key=lambda ch: max(values[ch], default=0) - min(values[ch], default=0), reverse=True)
    print("rank ch pin samples min max range mean noise")
    for rank, ch in enumerate(ranked, 1):
        data = values[ch]
        if data:
            print(f"{rank:4} {ch:2} {pins.get(ch, '?'):>3} {len(data):7} {min(data):4} {max(data):4} "
                  f"{max(data)-min(data):5} {statistics.fmean(data):7.1f} "
                  f"{statistics.pstdev(data):6.1f}")
        else:
            print(f"{rank:4} {ch:2} {'?':>3} {0:7} {'-':>4} {'-':>4} {'-':>5} {'-':>7} {'-':>6}")

    a, b = ranked[:2]
    # CDC dump rows are synchronized. Legacy change-only WATCH captures are
    # aligned by observation order as a best-effort compatibility fallback.
    pair_count = min(len(values[a]), len(values[b]))
    corr = correlation(values[a][:pair_count], values[b][:pair_count]) if pair_count else None
    if corr is None:
        print(f"candidate pair ch{a}/ch{b}: insufficient simultaneous changed samples for correlation")
    else:
        relationship = "same-direction" if corr > 0.5 else "opposite-direction" if corr < -0.5 else "weak/nonlinear"
        print(f"candidate pair ch{a}/ch{b}: correlation={corr:.3f} ({relationship})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
