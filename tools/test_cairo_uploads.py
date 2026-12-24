"""Match each Cairo submission to an interval. Analyze only counters inside that fight."""
from collections import defaultdict
import csv
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1] / "docs"


def rows(filename):
    with (ROOT / filename).open(encoding="ascii", newline="") as source:
        yield from csv.DictReader(source)


def savings(samples, first, last):
    """Delta between the first and last complete counter samples in the fight."""
    inside = []
    previous = (0, 0, 0)
    for index, (frame, total, saved) in enumerate(samples, 1):
        f, n, s = previous
        if (frame <= f or total // 65536 != index or total % 65536 >= 768
                or not 0 <= saved - s <= total - n):
            raise ValueError("Missing, unordered or inconsistent range counters")
        previous = (frame, total, saved)
        if first < frame <= last:
            inside.append(previous)
    if len(inside) < 2:
        raise ValueError("Need two counter samples during control")
    f, n, s = inside[0]
    g, m, t = inside[-1]
    return f, g, m - n, t - s


def flight():
    durations = defaultdict(list)
    for row in rows("renderer-gaps.csv"):
        if row["section"] == "cairo":
            durations[row["run"]].append(int(row["elapsed_ns"]))
    details = defaultdict(list)
    for row in rows("cairo-draws.csv"):
        run = row["run"]
        fields = [int(row[k]) for k in ("interval", "new_materials", "draws", "queue_us",
                                        "vertex_us", "gl_us", "graphics_cpu_us")]
        number, count, draws, queue, vertex, gl, cpu = fields
        if number != len(details[run]) + 1 or min(fields) < 0:
            raise ValueError(f"Invalid measurement in {run}")
        ns = durations[run][number - 1]
        if 1000 * (queue + vertex + gl) > ns + 20000:
            raise ValueError(f"Stage times exceed frame duration in {run}")
        details[run].append((ns, count, draws, queue, vertex, gl, cpu))
    counters = defaultdict(list)
    for row in rows("cairo-uniforms.csv"):
        counters[row["run"]].append(tuple(int(row[k]) for k in ("frame", "total_ranges", "omitted_ranges")))
    output = {}
    for row in rows("cairo-startup.csv"):
        run = row["run"]
        n, ms, first, last = (int(row[k]) for k in ("prepared", "prepare_ms", "start_present", "end_present"))
        data = details[run]
        if (min(ms, n, first) <= 0 or run in output or not data
                or len(data) != len(durations[run]) or last - first != len(data)):
            raise ValueError(f"Incorrect boundaries in {run}")
        peak = max(data, key=lambda x: x[0])
        number = data.index(peak) + 1
        new_materials = sum(x[1] for x in data)
        output[run] = n, new_materials, number, peak[1]
        print(f"{run} prepared {n} in {ms / 1000:.3f} s, {new_materials} new in combat, "
              f"longest interval {number} at {peak[0] / 1e6:.2f} ms with {peak[1]} new")
        if run in counters:
            f, g, total, saved = savings(counters[run], first, last)
            print(f"{run} frames {f} to {g} omitted {saved} of {total} ranges ({saved / total:.2%})")
    if set(output) != set(details) or set(counters) != {key for key in output if key.startswith("uniforms")}:
        raise ValueError("Mismatched run labels")
    return output


class TestUploads(unittest.TestCase):
    def test_combat(self):
        data = flight()
        self.assertEqual(data["swap"], (84, 3, 1032, 2))
        self.assertEqual(data["selector"][:2], (84, 1))
        self.assertEqual(data["swap_repeat"][:2], (84, 1))
        for name in ("prepared_cairo", "uniforms"):
            self.assertEqual(data[name][0], 88)

    def test_boundaries(self):
        samples = [(5, 65536, 10), (9, 131075, 15), (15, 196608, 24), (19, 262144, 26)]
        self.assertEqual(savings(samples, 5, 15), (9, 15, 65533, 9))
        for bad in (samples[1:], samples[::2], samples[:1], [(1, 65536, 12), (2, 131072, 8)]):
            with self.assertRaises(ValueError):
                savings(bad, 0, 25)


if __name__ == "__main__":
    unittest.main()
