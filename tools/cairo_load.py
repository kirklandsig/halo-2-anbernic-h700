"""Compare Halo 2 frame costs at a shared distribution of draw counts."""
import argparse
import csv
from collections import defaultdict
from pathlib import Path
from typing import NamedTuple

DOCS = Path(__file__).resolve().parents[1] / "docs"


class Frame(NamedTuple):
    draws: int
    elapsed_ns: int
    queue_us: int
    vertex_us: int
    gl_us: int
    graphics_cpu_us: int


def csv_rows(name):
    with (DOCS / name).open(encoding="ascii", newline="") as stream:
        yield from csv.DictReader(stream)


def frames(gaps, counters, section="cairo"):
    counters = list(counters)
    selected = {row["run"] for row in counters}
    durations = defaultdict(list)
    cursors = {}
    for row in gaps:
        if row["section"] != section or row["run"] not in selected:
            continue
        run = row["run"]
        ns = int(row["elapsed_ns"])
        current = (int(row["segment"]), int(row["interval"]))
        segment, previous = cursors.get(run, (1, 0))
        continued = current == (segment, previous + 1)
        restarted = previous > 0 and current == (segment + 1, 1)
        cursors[run] = current
        if ns <= 0 or not (continued or restarted):
            raise ValueError(f"Invalid {section} interval for {run}")
        durations[run].append(ns)
    results = defaultdict(list)
    for row in counters:
        run = row["run"]
        k = len(results[run])
        if k >= len(durations[run]) or int(row["interval"]) != k + 1:
            raise ValueError(f"Unmatched draw counter for {run}")
        item = Frame(int(row["draws"]), durations[run][k], int(row["queue_us"]),
                     int(row["vertex_us"]), int(row["gl_us"]), int(row["graphics_cpu_us"]))
        if min(item) < 0 or (item.queue_us + item.vertex_us + item.gl_us) * 1000 > item.elapsed_ns + 20000:
            raise ValueError(f"Invalid stage timing for {run}")
        results[run].append(item)
    for run, samples in results.items():
        if len(samples) != len(durations[run]):
            raise ValueError(f"Incomplete counters for {run}")
    return dict(results)


def shared(runs, minimum=0):
    """Weight each draw count by the smallest frequency it has across all selected runs."""
    groups = {}
    for name, samples in runs.items():
        buckets = defaultdict(list)
        for sample in samples:
            if sample.draws >= minimum:
                buckets[sample.draws].append(sample)
        groups[name] = buckets
    if len(groups) < 2 or minimum < 0:
        raise ValueError("Select at least two distinct runs and a nonnegative threshold")
    counts = sorted(set.intersection(*(set(b) for b in groups.values())))
    if not counts:
        raise ValueError("No shared draw counts in this selection")
    weights = {n: min(len(b[n]) for b in groups.values()) for n in counts}
    total = sum(weights.values())
    results = {}
    for name, buckets in groups.items():
        def mean(measure):
            return sum(weights[n] * sum(map(measure, buckets[n])) / len(buckets[n])
                       for n in counts) / total
        results[name] = {
            "samples": sum(map(len, buckets.values())),
            "weight": total,
            "draws": mean(lambda x: x.draws),
            "ms": mean(lambda x: x.elapsed_ns) / 1e6,
            "late_pct": 100 * mean(lambda x: x.elapsed_ns * 30 > 1_000_000_000),
            "queue_ms": mean(lambda x: x.queue_us) / 1000,
            "vertex_ms": mean(lambda x: x.vertex_us) / 1000,
            "gl_ms": mean(lambda x: x.gl_us) / 1000,
            "cpu_ms": mean(lambda x: x.graphics_cpu_us) / 1000,
        }
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs="*", help="Run labels for the selected section (default all)")
    parser.add_argument("--section", choices=("cairo", "boarding", "approach", "tank", "advance"), default="cairo")
    parser.add_argument("--min-draws", type=int, default=0)
    args = parser.parse_args()
    runs = frames(csv_rows("renderer-gaps.csv"), csv_rows(args.section + "-draws.csv"), args.section)
    if args.runs:
        if len(set(args.runs)) != len(args.runs) or set(args.runs) - runs.keys():
            parser.error("Use unique run names from " + ", ".join(runs))
        runs = {k: runs[k] for k in args.runs}
    try:
        results = shared(runs, args.min_draws)
    except ValueError as exc:
        parser.error(str(exc))
    print("run", *next(iter(results.values())))
    for name, result in results.items():
        print(name, *(f"{v:.2f}" if isinstance(v, float) else v for v in result.values()))


if __name__ == "__main__":
    main()
