import unittest

from cairo_load import Frame, csv_rows, frames, shared


def sample(draws, ns):
    return Frame(draws, ns, 0, 0, 0, 0)


class CairoDraws(unittest.TestCase):
    def test_all_observations_at_a_shared_count(self):
        runs = {"a": [sample(100, 10_000_000), sample(100, 50_000_000),
                      sample(200, 33_333_333), sample(300, 100_000_000)],
                "b": [sample(100, 20_000_000), sample(200, 33_333_334)]}
        a, b = shared(runs).values()
        self.assertEqual((a["samples"], a["weight"], a["draws"]), (4, 2, 150))
        self.assertAlmostEqual(a["ms"], (30 + 33.333333) / 2)
        self.assertEqual((a["late_pct"], b["late_pct"]), (25, 50))
        self.assertEqual(shared(runs, 200)["a"]["late_pct"], 0)
        self.assertEqual(shared(runs, 200)["b"]["late_pct"], 100)
        self.assertEqual(shared(runs), shared({k: list(reversed(v)) for k, v in runs.items()}))
        with self.assertRaises(ValueError):
            shared(runs, 201)
        with self.assertRaises(ValueError):
            shared({"a": runs["a"]})

    def test_counters_have_to_match(self):
        gap = dict(run="abc", section="cairo", interval="1", segment="1", elapsed_ns="2000000")
        draw = dict(run="abc", interval="1", queue_us="100", vertex_us="200",
                    gl_us="700", graphics_cpu_us="1200", draws="50")
        self.assertEqual(frames([gap], [draw])["abc"][0].draws, 50)
        for gaps, counters in (([gap], [draw, draw]), ([gap, gap], [draw]),
                               ([gap, dict(gap, interval="2")], [draw]),
                               ([gap], [dict(draw, vertex_us="-1")]),
                               ([gap], [dict(draw, gl_us="2000")]),
                               ([gap], [dict(draw, interval="2")])):
            with self.assertRaises(ValueError):
                frames(gaps, counters)

    def test_approach_frames(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("approach-draws.csv"), "approach")
        self.assertEqual(len(data["indices"]), 546)
        a, b = shared({k: data[k] for k in ("campaign", "early")}).values()
        self.assertEqual([a["samples"], b["samples"], a["weight"]], [485, 534, 323])
        self.assertAlmostEqual(a["draws"], b["draws"])
        self.assertEqual([round(v["vertex_ms"], 2) for v in (a, b)], [10.49, 2.28])
        self.assertEqual([round(v["queue_ms"], 2) for v in (a, b)], [2.84, 7.99])

    def test_bounds_and_completion_runs(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("approach-draws.csv"), "approach")
        labels = ("campaign", "bounds", "completed")
        metrics = shared({name: data[name] for name in labels})
        self.assertEqual([metrics[name]["samples"] for name in labels], [485, 505, 477])
        for name in labels:
            self.assertEqual(metrics[name]["weight"], 249)
            self.assertEqual(round(metrics[name]["draws"], 2), 241.97)
        self.assertEqual([round(metrics[name]["ms"], 2) for name in labels], [46.28, 47.06, 46.45])

    def test_memory_checks(self):
        columns = ("frames", "checks", "drains", "no_reference", "known_complete", "locked")
        previous = [0] * len(columns)
        drive = []
        for row in csv_rows("completion-checks.csv"):
            sample = [int(row[key]) for key in columns]
            delta = [b - a for a, b in zip(previous, sample)]
            self.assertGreaterEqual(min(delta), 0)
            self.assertEqual(delta[1], 8192)
            self.assertEqual(sum(delta[2:]), delta[1])
            if 6268 <= sample[0] <= 6745:
                drive.append(sample)
            previous = sample
        self.assertEqual(previous[1], 688128)
        self.assertEqual((drive[0][0], drive[-1][0]), (6269, 6677))
        self.assertEqual([b - a for a, b in zip(drive[0][1:], drive[-1][1:])],
                         [57344, 0, 5078, 52143, 123])

    def test_section_isolation(self):
        gap = dict(run="one", section="approach", interval="1", segment="1", elapsed_ns="40000000")
        draw = dict(run="one", interval="1", draws="220", queue_us="30",
                    vertex_us="20", gl_us="10", graphics_cpu_us="29000")
        second = dict(gap, section="cairo", elapsed_ns="30000000")
        first = frames([gap, second], [draw], "approach")
        self.assertEqual(first["one"][0].elapsed_ns, 40000000)
        self.assertEqual(frames([gap, second], [draw])["one"][0].elapsed_ns, 30000000)
        with self.assertRaises(ValueError):
            frames([gap], [draw], "cairo")

    def test_texture_comparison(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("cairo-draws.csv"))
        pair = {k: data[k] for k in ("rgba", "blocks")}
        a, b = shared(pair).values()
        self.assertEqual(a["weight"], 525)
        self.assertAlmostEqual(a["draws"], b["draws"])
        self.assertEqual((round(a["ms"], 2), round(b["ms"], 2)), (32.58, 31.35))
        self.assertEqual([r["samples"] for r in shared(pair, 280).values()], [74, 951])


if __name__ == "__main__":
    unittest.main()
