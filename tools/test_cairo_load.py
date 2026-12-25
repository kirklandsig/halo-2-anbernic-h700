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

    def test_quad_fallback(self):
        rows = list(csv_rows("quad-fallback.csv"))
        self.assertEqual([(int(r["first_swap"]), r["reason"]) for r in rows],
                         [(n, k) for n in range(6120, 6630, 30)
                          for k in ("primitive", "query", "target")])
        quad = [r for r in rows if r["reason"] == "primitive"]
        for r in quad:
            self.assertEqual(int(r["calls"]) * 5712, int(r["vertices"]))
            self.assertEqual(r["vertices"], r["quad_vertices"])
            self.assertEqual([r["indexed_vertices"], r["bias_vertices"]], ["0", "0"])
        self.assertEqual(sum(int(r["calls"]) for r in quad), 494)
        self.assertEqual(sum(int(r["elapsed_ns"]) for r in quad), 3_806_725_802)
        self.assertEqual(sum(int(r["elapsed_ns"]) for r in rows), 4_493_805_082)

    def test_larger_quad_index_table(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("approach-draws.csv"), "approach")
        runs = shared({k: data[k] for k in ("campaign", "larger")})
        self.assertEqual([r["samples"] for r in runs.values()], [485, 525])
        self.assertEqual([r["weight"] for r in runs.values()], [319, 319])
        self.assertEqual([round(r["ms"], 2) for r in runs.values()], [45.79, 41.28])

    def test_large_batch_reports(self):
        samples = list(csv_rows("quad-table.csv"))
        self.assertEqual(len(samples), 11)
        before = [0, 0, 0, 0]
        for i, row in enumerate(samples):
            current = [int(row[k]) for k in ("swap", "attempts", "accepted", "fallback")]
            self.assertTrue(all(a >= b for a, b in zip(current, before)))
            self.assertEqual(current[1], 64 * i if i else 1)
            self.assertEqual(current[1], current[2] + current[3])
            self.assertIn(int(row["last_vertices"]), range(4100, 6145, 4))
            before = current
        self.assertEqual(before[1:], [640, 640, 0])

    def test_large_list_profiles(self):
        rows = list(csv_rows("quad-cpu.csv"))
        self.assertEqual(len(rows), 66)
        for name, section, n, expected, game, graphics in (
                ("original", "approach", 3, 384, 43.21, 32.36),
                ("larger", "approach", 3, 434, 37.68, 33.38),
                ("original", "tank", 30, 4236, 38.21, 34.65),
                ("larger", "tank", 30, 4399, 36.91, 34.65)):
            part = [r for r in rows if (r["profile"], r["section"]) == (name, section)]
            self.assertEqual([int(r["window"]) for r in part], list(range(1, n + 1)))
            count = sum(int(r["frames"]) for r in part)
            self.assertEqual(count, expected)
            for field, value in (("game_cpu_ns", game), ("graphics_cpu_ns", graphics)):
                self.assertEqual(round(sum(int(r[field]) for r in part) / count / 1e6, 2), value)

    def test_large_copy_groups(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("approach-draws.csv"), "approach")
        runs = shared({k: data[k] for k in ("larger", "packed")})
        self.assertEqual([r["samples"] for r in runs.values()], [525, 560])
        self.assertEqual([r["weight"] for r in runs.values()], [371, 371])
        self.assertEqual([round(r["ms"], 2) for r in runs.values()], [42.30, 43.34])

    def test_bridge_counters(self):
        cases = [('pixel_blocks', 3801088), ('prefetch', 2621440), ('borrow', 2752512)]
        for trial, stop in cases:
            rows = list(csv_rows("bridge-" + trial + ".csv"))
            prior = [0] * len(rows[0])
            for i, row in enumerate(rows):
                current = list(map(int, row.values()))
                step = [x - y for x, y in zip(current, prior)]
                self.assertGreaterEqual(min(step), 0)
                if trial == "pixel_blocks":
                    self.assertEqual(current[1], 65536 * i if i else 4096)
                    self.assertLessEqual(sum(step[2:5]), step[1])
                    self.assertEqual(current[5], 4096 + (current[1] - 4096) // 128)
                    self.assertEqual(current[6], 0)
                elif trial == "prefetch":
                    self.assertEqual(step[1], 262144)
                    self.assertLessEqual(step[2], step[1] * 16)
                else:
                    self.assertEqual(step[1], 65536)
                    self.assertEqual(sum(step[2:4]), step[1])
                    self.assertLessEqual(step[4], step[3])
                    self.assertEqual(current[5], 0)
                prior = current
            self.assertEqual(prior[1], stop)

    def test_bridge_draw_load(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("approach-draws.csv"), "approach")
        runs = shared({k: data[k] for k in ['larger', 'pixel_blocks', 'prefetch', 'borrow', 'repeat_table']})
        self.assertEqual([r["weight"] for r in runs.values()], [229, 229, 229, 229, 229])
        self.assertEqual([round(r["ms"], 2) for r in runs.values()], [41.32, 40.32, 40.13, 41.42, 40.38])
        self.assertEqual([round(r["cpu_ms"], 2) for r in runs.values()], [34.11, 34.03, 33.55, 33.87, 33.73])

    def test_tank_draw_load(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        self.assertEqual(set(data), set(['campaign', 'packed', 'larger', 'pixel_blocks', 'prefetch', 'borrow', 'repeat_table']))
        high_draws = {'larger': (4476, 10, 9, 9), 'pixel_blocks': (4006, 1614, 1608, 1601), 'prefetch': (4016, 1954, 1936, 1881), 'borrow': (4596, 0, 0, 0), 'repeat_table': (4257, 82, 82, 81)}
        for name, summary in high_draws.items():
            dense = [s for s in data[name] if s.draws >= 360]
            late = sum(s.elapsed_ns * 30 > 1_000_000_000 for s in dense)
            cost = sum(s.graphics_cpu_us * 30 > 1_000_000 for s in dense)
            self.assertEqual((len(data[name]), len(dense), late, cost), summary)
        original = shared({k: data[k] for k in ("campaign", "larger")})
        self.assertEqual([r["weight"] for r in original.values()], [1891, 1891])
        self.assertEqual([round(r["ms"], 2) for r in original.values()], [41.63, 40.11])
        runs = shared({k: data[k] for k in ['larger', 'pixel_blocks', 'prefetch', 'borrow', 'repeat_table']})
        self.assertEqual([r["weight"] for r in runs.values()], [550, 550, 550, 550, 550])
        self.assertEqual([round(r["ms"], 2) for r in runs.values()], [40.23, 41.77, 41.05, 40.97, 40.51])
        self.assertEqual([round(r["late_pct"], 2) for r in runs.values()], [89.04, 89.59, 87.55, 88.24, 89.42])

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
