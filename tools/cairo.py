"""Summarize complete intervals in the public Cairo Station benchmark CSV."""
import argparse
import csv
import math
from collections import defaultdict
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[1] / "docs" / "cairo.csv"
FIELDS = ("revision variant resolution interval start_tick end_tick frames fps "
          "draws_per_frame triangles_per_frame run_clock_percent").split()


def summarize(rows):
    """Use elapsed time, accounting for each reported rate being rounded to 0.01 fps."""
    frames = 0
    seconds = 0.0
    rates = []
    clock = None
    last = None
    for number, row in enumerate(rows, 1):
        first, end = int(row["start_tick"]), int(row["end_tick"])
        count, fps = int(row["frames"]), float(row["fps"])
        speed = float(row["run_clock_percent"])
        if (int(row["interval"]) != number or not 2000 <= first < end <= 3950
                or (last is not None and last != first)):
            raise ValueError("Expected consecutive intervals within the first fight")
        if count < 1 or fps <= 0 or not math.isfinite(fps):
            raise ValueError("Invalid frame count or rate")
        if not 4.5 <= count / fps <= 5.6:
            raise ValueError("Interval duration outside the five-second sampling range")
        if speed <= 0 or not math.isfinite(speed) or (clock is not None and clock != speed):
            raise ValueError("Invalid run clock")
        if int(row["draws_per_frame"]) < 0 or int(row["triangles_per_frame"]) < 0:
            raise ValueError("Negative workload")
        clock = speed
        frames += count
        seconds += count / fps
        rates.append(fps)
        last = end
    if len(rates) != 12:
        raise ValueError("Expected twelve complete intervals")
    return {"seconds": seconds, "fps": frames / seconds, "low": min(rates),
            "high": max(rates), "at30": sum(x >= 30 for x in rates), "clock": clock}


def read_runs(filename=DEFAULT):
    groups = defaultdict(list)
    with Path(filename).open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        if reader.fieldnames != FIELDS:
            raise ValueError("Unexpected CSV header")
        for row in reader:
            key = (row["revision"], row["variant"], row["resolution"])
            groups[key].append(row)
    if not groups:
        raise ValueError("No measurements")
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, nargs="?", default=DEFAULT)
    args = parser.parse_args()
    print("Revision  Variant        Size       Time  Mean fps   Low   High   >=30    Clock")
    for (sha, name, size), rows in read_runs(args.csv).items():
        r = summarize(rows)
        print(f"{sha}  {name:13}  {size:8} {r['seconds']:5.1f}s   {r['fps']:6.2f} "
              f"{r['low']:6.2f} {r['high']:6.2f}   {r['at30']:2}/12  {r['clock']:.2f}%")


if __name__ == "__main__":
    main()
