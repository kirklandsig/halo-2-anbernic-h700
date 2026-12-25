"""Validate the cumulative handheld texture samples. Different builds count different things."""
import csv
from pathlib import Path
import unittest


DOCS = Path(__file__).resolve().parents[1] / "docs"


def read(name):
    with (DOCS / name).open(encoding="ascii", newline="") as source:
        return list(csv.DictReader(source))


def counts(rows, blocks):
    totals = {}
    for row in rows:
        name = row["run"]
        frame, errors = int(row["frame"]), int(row["errors"])
        last, previous, checked, count = totals.get(name, (0, 0, 0, 0))
        if blocks:
            levels, seen = int(row["levels"]), int(row["checked_levels"])
            if levels != (64 * count if count else 1) or seen != min(levels, 12) + levels // 37:
                raise ValueError("Invalid compressed-level sequence")
            n, verified = int(row["pixels"]), int(row["checked_pixels"])
            if n < levels or verified < seen:
                raise ValueError("Each texture level must contain at least one pixel")
        else:
            n, verified = int(row["channels"]), int(row["checked_channels"])
            if n % 4 or n // (1 << 21) <= previous // (1 << 21):
                raise ValueError("Invalid RGBA counter boundary")
        if (frame < last or errors or n <= previous or verified <= checked or
                verified - checked > n - previous):
            raise ValueError("Invalid or mismatched texture samples")
        totals[name] = frame, n, verified, count + 1
    return totals


class TestTextureCounters(unittest.TestCase):
    def test_records(self):
        starts = {r["run"] for r in read("cairo-startup.csv") if int(r["prepared"]) == 88}
        for mode, compressed in (("blocks", True), ("rgba", False)):
            data = counts(read(f"cairo-{mode}.csv"), compressed)
            self.assertIn(mode, data)
            self.assertEqual(set(data), {r for r in starts if r.startswith(mode)})
            for name, (frame, n, checked, samples) in data.items():
                self.assertGreater(samples, 3)
                unit = "pixels" if compressed else "channels"
                print(f"{name} at frame {frame} checked {checked} of {n} {unit}")

    def test_reject_damaged_samples(self):
        for mode in ("blocks", "rgba"):
            a, b = read(f"cairo-{mode}.csv")[:2]
            with self.assertRaises(ValueError):
                counts([a, a], mode == "blocks")
            with self.assertRaises(ValueError):
                counts([a, dict(b, errors="1")], mode == "blocks")


if __name__ == "__main__":
    unittest.main()
