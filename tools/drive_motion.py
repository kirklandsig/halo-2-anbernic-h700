"""Summarize moving and slow stretches of the RG CubeXX Metropolis drives."""
import argparse
from collections import defaultdict
from itertools import groupby

from cairo_load import csv_rows


def measure(gaps, ranges):
    """Join disjoint movement ranges to the original frame intervals of each drive."""
    groups = defaultdict(list)
    for row in gaps:
        if row["section"] != "advance":
            continue
        key = (row["run"], int(row["segment"]))
        ns = int(row["elapsed_ns"])
        if key[1] < 1 or ns <= 0 or int(row["interval"]) != len(groups[key]) + 1:
            raise ValueError(f"Invalid advance interval for {key}")
        groups[key].append(ns)
    by_run = {}
    used = set()
    for key, pieces in groupby(ranges, lambda r: (r["run"], int(r["segment"]))):
        if key in used or key not in groups:
            raise ValueError(f"Duplicate or unknown segment {key}")
        used.add(key)
        times = groups[key]
        results = by_run.setdefault(key[0], {"moving": [], "slow": []})
        pos = 0
        for row in pieces:
            start, stop = int(row["first"]), int(row["last"])
            label = row["motion"]
            if start != pos + 1 or stop < start or stop > len(times) or label not in results:
                raise ValueError(f"Invalid motion range for {key}")
            results[label].extend(times[pos:stop])
            pos = stop
        if pos != len(times):
            raise ValueError(f"Incomplete segment {key}")
    if not used or used != set(groups):
        raise ValueError("Unmatched advance segments")
    return by_run


def stats(ns):
    """Return frames, duration, fps, missed 30 fps deadlines and worst interval."""
    if not ns:
        return (0, 0.0, None, 0, None)
    return (len(ns), sum(ns) / 1e9, len(ns) * 1e9 / sum(ns),
            sum(t * 30 > 10**9 for t in ns), max(ns) / 1e6)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs="*", help="Optional run labels")
    args = parser.parse_args()
    runs = measure(csv_rows("renderer-gaps.csv"), csv_rows("advance-motion.csv"))
    if set(args.runs) - runs.keys() or len(set(args.runs)) != len(args.runs):
        parser.error("Select distinct drive labels from advance-motion.csv")
    print("run motion frames seconds fps late worst_ms")
    for run in args.runs or runs:
        for category, ns in runs[run].items():
            n, seconds, fps, late, worst = stats(ns)
            if n:
                print(run, category, n, f"{seconds:.2f}", f"{fps:.2f}", late, f"{worst:.2f}")
            else:
                print(run, category, 0, "0.00 - 0 -")


if __name__ == "__main__":
    main()
