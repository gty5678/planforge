"""Combine the P1 and P1.1 offscreen QtTest logs. No third-party modules."""
import argparse
import csv
import math
from pathlib import Path


def samples(version, path):
    refresh = None
    for line in path.read_text(encoding="utf-8").splitlines():
        if " P11REFRESH " in line:
            refresh = int(line.split()[-1])
        elif " P1DATA " in line:
            values = list(map(int, line.split(" P1DATA ")[1].split()))
            yield [version, *values, refresh, None, None, None]
            refresh = None
        elif " P11DATA " in line:
            name, *values = line.split(" P11DATA ")[1].split()
            k, size, count, us, beat, peak = map(int, values)
            yield [version, "workload", k, size, count, *([None] * 8), peak, None, name, us, beat]
        elif " BOUNDARY " in line:
            n, k, size, count, us, peak = map(int, line.split(" BOUNDARY ")[1].split())
            yield [version, "boundary", k, size, count, *([None] * 8), peak, None, f"replace{n}", us, None]


def stats(values):
    values = sorted(x for x in values if x is not None)
    if not values:
        return "-"
    return "/".join(str(values[math.ceil(len(values) * p) - 1]) for p in (.50, .95, 1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rows = [*samples("P1", args.base), *samples("P1.1", args.current)]
    header = ("version sample round bytes records open_ms index_ms input_us validate_ms "
              "apply_ms tail_diff_ms window_ms validation_poll_ms peak_kib refresh_us "
              "operation elapsed_us heartbeat_gap_us").split()
    if not rows or any(len(row) != len(header) for row in rows):
        parser.error("Missing or malformed timing samples")
    with args.output.open("w", newline="", encoding="utf-8") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(header)
        writer.writerows(rows)
    for version, sample in dict.fromkeys((r[0], r[15] or r[1]) for r in rows):
        group = [r for r in rows if r[0] == version and (r[15] or r[1]) == sample]
        cols = [5, 6, 7, 8, 9, 10, 11, 13, 14] if isinstance(sample, int) else [16, 17]
        print(version, sample, len(group), *(stats(r[i] for r in group) for i in cols))


if __name__ == "__main__":
    main()
