"""Synthetic logs only, with no files from the game or from testers."""
from contextlib import redirect_stderr, redirect_stdout
from io import BytesIO, StringIO
from pathlib import Path
import tempfile
import unittest

from slowdown import Run, analyze, main


def sample(frame, fps=3.5, gl=23.0, flags=(0, 0, 0)):
    bad, errors, sw = flags
    return (
        f"H2GPU frame={frame} fps={fps:.2f} mats=7 bad={bad} errors={errors} sw={sw} "
        f"draws=11 tris=150 lists=2 clears=0 reads=0 loads=0 hits=0 MB=12 ms/f "
        f"cross=0.0 compile=0.0 tex=0.0 pack=0.0 gl={gl:.1f} read=0.0\r\n"
    ).encode("ascii")


def logs(*rates):
    return b"".join(sample(i, rate) for i, rate in enumerate(rates, 1))


class Slowdowns(unittest.TestCase):
    def test_startup_and_isolated_dips(self):
        data = logs(.1, .4, .5, 14.99, 2, 3, 1, 15, 4, 2, 5, .1, .2)
        self.assertIsNone(analyze(BytesIO(data)).longest)

    def test_slow_run_with_unrelated_lines_and_recovery(self):
        data = (sample(3, 15) + sample(7, 4.99, 620.2)
                + b"other line\n" + sample(9, 0, 10) + sample(10, 2, 140)
                + sample(21, 20))
        self.assertEqual(analyze(BytesIO(data)).longest, Run(7, 10, 3, 0, 620.2))

    def test_counters_reset_after_restart(self):
        for number in (1, 3):
            data = logs(30, .4, .4) + sample(number) + sample(4) + sample(5)
            result = analyze(BytesIO(data))
            self.assertIsNone(result.longest)
            self.assertEqual(result.resets, 1)

    def test_bad_records_break_a_run(self):
        for damaged in (sample(9)[:75], sample(9).replace(b"3.50", b"nan"),
                        b"H2GPU " + b"x" * 32000, sample(9).rstrip() + b" junk"):
            data = logs(40, 1, 1) + damaged + b"\n" + sample(10) + sample(11) + sample(12)
            result = analyze(BytesIO(data))
            self.assertEqual((result.reports, result.invalid), (6, 1))
            self.assertIsNone(result.longest)

    def test_longest_streak_and_flags(self):
        data = (logs(36, 4, 4, 4, 29, 2, 2, 2, 2)
                + sample(10, 30, flags=(1, 2, 1)) + sample(11, 30, flags=(0, 0, 1)))
        result = analyze(BytesIO(data))
        self.assertEqual(result.longest, Run(6, 9, 4, 2, 23))
        self.assertEqual(result.flagged, 2)

    def test_cli_keeps_log_and_paths_private(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "private_name"
            stream = StringIO()
            with redirect_stdout(stream), redirect_stderr(stream):
                self.assertEqual(main([str(path)]), 2)
                path.write_bytes(b"private_text\xff\n")
                self.assertEqual(main([str(path)]), 1)
                original = path.read_bytes() + logs(20, 3, .1, 2).rstrip()
                path.write_bytes(original)
                self.assertEqual(main([str(path)]), 0)
            self.assertEqual(path.read_bytes(), original)
            self.assertNotIn("private", stream.getvalue())
            self.assertIn("lowest 0.10 fps", stream.getvalue())


if __name__ == "__main__":
    unittest.main()
