"""Check the Cairo Station worker samples without game files or device logs."""
import csv
from pathlib import Path
import unittest


PAGE_BYTES = 4096
SLOTS = 256
TASK_BYTES = 69120
COPY_BYTES = 1536 * 120
PERIOD = 262144


def series(rows):
    samples = {"per_slot": [], "per_worker": []}
    last_checks = dict.fromkeys(samples, 0)
    for run, jobs, task_pages, scratch_pages, checked, differences in rows:
        jobs, task_pages, scratch_pages, checked, differences = map(
            int, (jobs, task_pages, scratch_pages, checked, differences)
        )
        if run not in samples or jobs != (len(samples[run]) + 1) * PERIOD:
            raise ValueError("Unexpected run or sample number")
        if differences or not last_checks[run] < checked <= jobs * 1536:
            raise ValueError("Invalid verification counts")
        last_checks[run] = checked
        limit = SLOTS * (TASK_BYTES + (COPY_BYTES if run == "per_slot" else 0))
        if task_pages <= 0 or task_pages * PAGE_BYTES > limit:
            raise ValueError("Task pages exceed the queue size or are missing")
        if run == "per_slot" and scratch_pages != 0:
            raise ValueError("The original scratch space is inside the queue")
        if run == "per_worker" and not 0 < scratch_pages * PAGE_BYTES <= COPY_BYTES:
            raise ValueError("Invalid worker scratch page count")
        samples[run].append((task_pages + scratch_pages) * PAGE_BYTES // 1024)
    if not all(samples.values()):
        raise ValueError("Missing a comparison run")
    return samples


class WorkerMemoryTests(unittest.TestCase):
    def setUp(self):
        path = Path(__file__).resolve().parents[1] / "docs" / "cairo-pages.csv"
        with path.open(encoding="ascii", newline="") as file:
            table = csv.reader(file)
            self.assertEqual(next(table), "run jobs task_pages scratch_pages checked_vertices differences".split())
            self.rows = list(table)

    def test_control_and_worker(self):
        self.assertEqual((SLOTS - 1) * COPY_BYTES, 47001600)
        samples = series(self.rows)
        self.assertEqual(samples["per_slot"], [9556, 12044, 12044, 12044])
        self.assertEqual(samples["per_worker"], [7372, 9844, 9860, 9860])

    def test_invalid_samples(self):
        for col, bad_value in enumerate(("other", "3", "-1", "46", "0", "1")):
            with self.subTest(field=col), self.assertRaises(ValueError):
                sample = self.rows[-1].copy()
                sample[col] = bad_value
                series(self.rows[:-1] + [sample])
        with self.assertRaises(ValueError):
            series(self.rows[1:])
        with self.assertRaises(ValueError):
            series(self.rows[:1])


if __name__ == "__main__":
    unittest.main()
