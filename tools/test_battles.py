"""Check the published outdoor samples independently of the private device logs."""
import bisect
import csv
from pathlib import Path
from statistics import mean
import unittest


def collect(rows):
    segments = {}
    for row in rows:
        scene = row["mission"], row["game_revision"], row["section"]
        groups = segments.setdefault(scene, [])
        segment, index, delta = (int(row[key]) for key in ("segment", "interval", "elapsed_ns"))
        if segment == len(groups) + 1:
            groups.append([0])
        if segment != len(groups) or not groups or len(groups[-1]) != index or delta <= 0:
            raise ValueError("Invalid frame interval")
        groups[-1].append(groups[-1][-1] + delta)
    return segments


def rolling_low(groups):
    rates = []
    for times in groups:
        for i, t in enumerate(times):
            j = bisect.bisect_left(times, t + 5_000_000_000)
            if j == len(times):
                break
            rates.append((j - i) * 1_000_000_000 / (times[j] - t))
    if not rates:
        raise ValueError("No continuous sample of five seconds")
    return min(rates)


class OutdoorTests(unittest.TestCase):
    def setUp(self):
        path = Path(__file__).resolve().parents[1] / "docs" / "battles.csv"
        with path.open(encoding="ascii", newline="") as f:
            self.rows = list(csv.DictReader(f))

    def test_shore(self):
        groups = collect(self.rows)[("Delta Halo", "803d34d0", "shore")]
        self.assertEqual([len(g) - 1 for g in groups], [195, 162, 161, 222])
        self.assertEqual(sum(g[-1] for g in groups), 48_130_116_772)
        self.assertEqual(round(rolling_low(groups), 2), 13.76)
        gaps = [end - start for g in groups for start, end in zip(g, g[1:])]
        self.assertEqual(sum(n > 50_000_000 for n in gaps), 649)
        self.assertTrue(all(n * 30 > 1_000_000_000 for n in gaps))

    def test_bridge_on_foot(self):
        groups = collect(self.rows)[("Metropolis", "6f2a777c", "bridge")]
        self.assertEqual([len(g) - 1 for g in groups], [954, 983, 49])
        self.assertEqual(sum(g[-1] for g in groups), 86_063_029_875)
        self.assertEqual(round(rolling_low(groups), 2), 16.55)
        gaps = [end - start for g in groups for start, end in zip(g, g[1:])]
        self.assertEqual(sum(n > 50_000_000 for n in gaps), 386)
        self.assertEqual(sum(n * 30 > 1_000_000_000 for n in gaps), 1769)

    def test_scorpion(self):
        times, = collect(self.rows)[("Metropolis", "6f2a777c", "tank")]
        self.assertEqual(len(times) - 1, 3050)
        self.assertEqual(times[-1], 176_809_328_334)
        self.assertEqual(times[475], 38_963_590_810)
        for run, expected, low in (
            (times, 17.25, 10.44),
            (times[:476], 12.19, 10.44),
            (times[475:], 18.68, 15.75),
        ):
            rate = (len(run) - 1) * 1_000_000_000 / (run[-1] - run[0])
            self.assertEqual(round(rate, 2), expected)
            self.assertEqual(round(rolling_low([run]), 2), low)

    def test_scorpion_approach(self):
        path = Path(__file__).resolve().parents[1] / "docs" / "bridge.csv"
        with path.open(encoding="ascii", newline="") as f:
            groups = collect(csv.DictReader(f))
        expected = {
            "reference": (336, 29_480_254_806, 11.40, 10.44),
            "lower_resolution": (375, 31_860_697_598, 11.77, 10.62),
            "compact_rejected": (337, 30_164_158_264, 11.17, 10.11),
            "tiles_first": (395, 26_545_008_721, 14.88, 13.19),
            "tiles_repeat": (382, 22_753_245_344, 16.79, 15.56),
            "defer_surface": (443, 25_895_528_095, 17.11, 14.92),
            "spread_checks": (419, 23_444_374_053, 17.87, 15.18),
        }
        self.assertEqual(len(groups), len(expected))
        for label, (count, elapsed, mean, low) in expected.items():
            with self.subTest(run=label):
                times, = groups[("Metropolis", "6f2a777c", label)]
                self.assertEqual((len(times) - 1, times[-1]), (count, elapsed))
                self.assertEqual(round(count * 1_000_000_000 / times[-1], 2), mean)
                self.assertEqual(round(rolling_low([times]), 2), low)

    def test_periodic_texture_checks(self):
        path = Path(__file__).resolve().parents[1] / "docs" / "texture-checks.csv"
        with path.open(encoding="ascii", newline="") as f:
            rows = list(csv.DictReader(f))
        expected = {
            "together": (5927, 3834, 56.93, 38.85, 21.41, 14.31),
            "spread": (5915, 3590, 39.71, 39.84, 20.42, 12.73),
        }
        self.assertEqual({row["schedule"] for row in rows}, set(expected))
        for name, (start, count, periodic, other, rate, low) in expected.items():
            with self.subTest(schedule=name):
                run = [row for row in rows if row["schedule"] == name]
                self.assertEqual(len(run), count)
                times = [0]
                cpu = {True: [], False: []}
                for frame, row in enumerate(run, start):
                    self.assertEqual(int(row["frame"]), frame)
                    delay = int(row["present_gap_ns"])
                    cost = int(row["render_cpu_us"])
                    self.assertGreater(min(delay, cost), 0)
                    times.append(times[-1] + delay)
                    cpu[frame % 32 == 0].append(cost)
                self.assertEqual(round(mean(cpu[True]) / 1000, 2), periodic)
                self.assertEqual(round(mean(cpu[False]) / 1000, 2), other)
                self.assertEqual(round(count * 1_000_000_000 / times[-1], 2), rate)
                self.assertEqual(round(rolling_low([times]), 2), low)

    def test_separate_lives(self):
        with self.assertRaises(ValueError):
            rolling_low([[0, 3_000_000_000], [0, 4_000_000_000]])

    def test_invalid_frames(self):
        for field, value in (("interval", "2"), ("segment", "0"), ("elapsed_ns", "0")):
            with self.subTest(field=field), self.assertRaises(ValueError):
                collect([{**self.rows[0], field: value}])


if __name__ == "__main__":
    unittest.main()
