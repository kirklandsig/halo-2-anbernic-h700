import unittest

from cairo import read_runs, summarize


class Cairo(unittest.TestCase):
    def setUp(self):
        self.runs = read_runs()
        self.rows = self.runs[("8a960420", "baseline", "480x360")]

    def test_published(self):
        self.assertEqual(len(self.runs), 76)
        expected = [23.3, 25.48, 23.24, 25.09, 22.88, 22.93, 27.33, 24.96, 21.59, 25.79, 24.07, 26.43, 26.67, 26.58, 24.79, 26.59, 25.12, 27.1, 27.36, 26.27, 27.38, 25.29, 26.33, 27.43, 27.13, 26.63, 25.49, 27.13, 26.13, 27.03, 24.84, 26.73, 24.85, 26.35, 25.72, 27.67, 27.09, 25.32, 25.69, 26.8, 27.29, 26.77, 27.4, 25.14, 23.93, 27.28, 26.21, 25.34, 25.84, 22.39, 25.48, 25.52, 27.7, 24.6, 28.05, 28.33, 25.07, 27.83, 26.13, 26.91, 27.69, 26.72, 23.6, 27.25, 23.78, 25.6, 25.44, 26.64, 28.16, 25.37, 25.99, 27.83, 27.57, 24.12, 28.81, 26.69]
        self.assertEqual([round(summarize(v)["fps"], 2) for v in self.runs.values()], expected)
        r = summarize(self.rows)
        self.assertEqual((r["low"], r["high"], r["at30"], r["clock"]), (14.25, 31.77, 1, 96.49))

    def test_missing_interval(self):
        with self.assertRaises(ValueError):
            summarize(self.rows[:-1])

    def test_integrity(self):
        for field, value in (("start_tick", "1912"), ("end_tick", "2700"), ("fps", "nan"),
                             ("frames", "0"), ("interval", "2"), ("run_clock_percent", "1")):
            with self.subTest(field=field):
                bad = [row.copy() for row in self.rows]
                bad[0][field] = value
                with self.assertRaises(ValueError):
                    summarize(bad)


if __name__ == "__main__":
    unittest.main()
