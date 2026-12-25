"""Check frame pacing on either side of the 30 fps deadline and across breaks."""
from pathlib import Path
import runpy
import unittest


renderer = runpy.run_path(str(Path(__file__).resolve().parents[1] / "docs" / "check_renderer.py"))
pacing = renderer["pacing"]


class FramePacing(unittest.TestCase):
    def test_deadline(self):
        times = [0]
        for gap in [33_333_334, 33_333_334, 33_333_333] * 11:
            times.append(times[-1] + gap)
        self.assertEqual(pacing([times])[1], 2)

    def test_streaks_stop_at_breaks(self):
        self.assertEqual(pacing([[0, 500_000_000, 1_000_000_000], [0, 600_000_000]]), (2.0, 2))

    def test_short_segments_cannot_create_a_window(self):
        with self.assertRaises(ValueError):
            pacing([[0, 500_000_000], [0, 600_000_000]])

    def test_invalid_interval(self):
        with self.assertRaises(ValueError):
            pacing([[0, 1_000_000_000, 1_000_000_000]])

    def test_cairo(self):
        rows = renderer["read"]("renderer-gaps.csv", "run section segment interval elapsed_ns")
        groups = renderer["intervals"]([row for row in rows if row[1] == "cairo"])
        for run, rate, streak in [("scratch_player", "19.49", 23),
                                  ("near_player", "19.77", 29),
                                  ("profile_player", "21.83", 27)]:
            with self.subTest(run=run):
                low, longest = pacing(groups[run, "cairo"])
                self.assertEqual((f"{low:.2f}", longest), (rate, streak))


if __name__ == "__main__":
    unittest.main()
