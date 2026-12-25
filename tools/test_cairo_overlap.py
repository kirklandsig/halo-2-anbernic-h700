"""Check counters for early draw submission between two samples inside combat."""
from collections import defaultdict
import unittest

from cairo_load import csv_rows


def combat(rows, first, last):
    inside = []
    previous = (0, 0, 0, 0, 0, 0)
    for sample in rows:
        frame, waits, lists, draws, ready, us = sample
        f, n, l, d, r, t = previous
        if (frame <= f or waits - n != 4096 or not 0 <= ready - r <= lists - l <= 4096
                or draws - d < 6 * (lists - l) or us < t
                or (lists == l) != (us == t) or (lists == l and draws != d)):
            raise ValueError("Invalid submission counts")
        if first < frame <= last:
            inside.append(sample)
        previous = sample
    if len(inside) < 2:
        raise ValueError("Need two samples inside the fight")
    return tuple(b - a for a, b in zip(inside[0], inside[-1]))


def idle_progress(rows):
    previous = (0, 0, 0, 0, 0)
    for current in rows:
        frame, count, draws, ready, us = current
        f, n, d, r, t = previous
        if (frame <= f or count - n != 256 or draws - d < 6 * 256
                or not 0 <= ready - r <= 256 or us <= t):
            raise ValueError("Invalid idle submission counts")
        previous = current
    return previous


class EarlyLists(unittest.TestCase):
    def test_idle(self):
        records = defaultdict(list)
        for row in csv_rows("cairo-idle.csv"):
            records[row["run"]].append(tuple(int(row[k]) for k in
                                       ("next_present", "lists", "draws", "ready", "submit_us")))
        self.assertEqual(set(records), {"overlap_idle", "overlap_idle_repeat"})
        for name, rows in records.items():
            result = idle_progress(rows)
            self.assertGreater(result[1], 0)
            with self.assertRaises(ValueError):
                idle_progress(rows + [rows[-1]])
            with self.assertRaises(ValueError):
                idle_progress([(1, 256, 1536, 257, 100)])
            print(f"{name} reached {result[1]} batches with {result[3]} commands available immediately")

    def test_boundaries(self):
        a = (10, 4096, 3, 19, 2, 130)
        b = (20, 8192, 5, 33, 4, 230)
        c = (30, 12288, 6, 39, 5, 335)
        self.assertEqual(combat([a, b, c], 10, 30), (10, 4096, 1, 6, 1, 105))
        for bad in ([a, c], [b, c], [a, a], [a, (20, 8192, 5, 30, 4, 230)],
                    [a, (20, 8192, 4, 33, 4, 230)], [a, (20, 8192, 3, 20, 2, 130)]):
            with self.assertRaises(ValueError):
                combat(bad, 0, 30)
        with self.assertRaises(ValueError):
            combat([a, b, c], 10, 29)

    def test_samples(self):
        bounds = {r["run"]: (int(r["start_present"]), int(r["end_present"]))
                  for r in csv_rows("cairo-startup.csv") if r["run"].startswith("overlap")}
        samples = defaultdict(list)
        for row in csv_rows("cairo-overlap.csv"):
            samples[row["run"]].append(tuple(int(row[k]) for k in
                                      ("next_present", "waits", "lists", "draws", "ready", "submit_us")))
        self.assertIn("overlap", samples)
        self.assertEqual(set(samples), set(bounds))
        for run, rows in samples.items():
            frames, waits, lists, draws, ready, us = combat(rows, *bounds[run])
            self.assertGreater(lists, 0)
            print(f"{run} across {frames} intervals had {waits} waits, {lists} early lists "
                  f"with {draws} draws, {ready} ready after submission and {us/1000:.2f} ms in submission")


if __name__ == "__main__":
    unittest.main()
