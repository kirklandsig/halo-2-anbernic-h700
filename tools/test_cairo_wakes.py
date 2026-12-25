"""Check how long the Cairo graphics worker waited for commands during each present interval."""
from collections import defaultdict
import unittest

from cairo_load import csv_rows, frames


def validate(rows, data, limit):
    totals = [0, 0, 0, 0, 0]
    for index, (row, sample) in enumerate(zip(rows, data, strict=True), 1):
        frame, batch, sleeps, signals, empty, held, returning = row
        if (frame != index or batch != limit or min(row) < 0 or signals > sleeps
                or (sleeps == 0 and (empty or held or returning or sample.queue_us))):
            raise ValueError(f"Invalid wake counts at interval {index}")
        # The three components and their sum are truncated independently.
        # A microsecond of extra tolerance covers floating-point clock subtraction.
        if not -1 <= sample.queue_us - empty - held - returning <= 3:
            raise ValueError(f"Waits do not add up at interval {index}")
        totals = [a + b for a, b in zip(totals, row[2:])]
    if not totals[0]:
        raise ValueError("Expected at least one sleep")
    return totals


class WakeTests(unittest.TestCase):
    def test_measurements(self):
        records = defaultdict(list)
        for row in csv_rows("cairo-wakes.csv"):
            records[row["run"]].append(tuple(int(row[k]) for k in (
                "interval", "limit", "sleeps", "signals", "empty_us", "batch_us", "return_us")))
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("cairo-draws.csv"))
        limits = {"wake_four": 4, "wake_twelve": 12}
        self.assertEqual(set(records), set(limits))
        for run, limit in limits.items():
            samples = data[run]
            sleeps, signals, *times = validate(records[run], samples, limit)
            ms = " ".join(f"{v / (1000 * len(samples)):.3f}" for v in times)
            late = [(s, r) for s, r in zip(samples, records[run], strict=True)
                    if s.elapsed_ns * 30 > 1_000_000_000]
            over = sum(s.graphics_cpu_us * 30 > 1_000_000 for s, r in late)
            self.assertGreater(len(late), 0)
            delays = [sum(s.graphics_cpu_us for s, r in late)]
            delays.extend(sum(r[i] for s, r in late) for i in (4, 5, 6))
            averages = " ".join(f"{v / (1000 * len(late)):.3f}" for v in delays)
            print(f"{run} had {len(late)} late frames, {over} over budget on graphics CPU, "
                  f"mean CPU, empty, batch and return time in ms {averages}")
            print(f"{run} had {sleeps} sleeps and {signals} signals, "
                  f"mean empty, batch and return time in ms per frame {ms}")

    def test_reject_invalid_rows(self):
        from cairo_load import Frame

        frame = Frame(215, 40_000_000, 2003, 1800, 15000, 23000)
        good = (1, 4, 2, 2, 1500, 450, 51)
        self.assertEqual(validate([good], [frame], 4), list(good[2:]))
        for invalid in ([], [good, good], [(2, *good[1:])], [(1, 12, *good[2:])],
                        [(1, 4, 1, 2, *good[4:])], [(1, 4, 2, 2, 1500, 450, 40)],
                        [(1, 4, 2, 2, 1500, 450, 65)], [(1, 4, 0, 0, *good[4:])]):
            with self.assertRaises(ValueError):
                validate(invalid, [frame], 4)


if __name__ == "__main__":
    unittest.main()
