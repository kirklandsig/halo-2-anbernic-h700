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
        expected = {'campaign', 'packed', 'larger', 'pixel_blocks', 'prefetch', 'borrow', 'repeat_table'}
        self.assertTrue(expected.issubset(data))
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


    def test_separate_drives(self):
        first = dict(run="split", segment="1", interval="1", section="tank", elapsed_ns="25000000")
        second = dict(first, segment="2", elapsed_ns="40000000")
        draw = dict(run="split", interval="1", draws="250", queue_us="0",
                    vertex_us="50", gl_us="70", graphics_cpu_us="80")
        counters = [draw, dict(draw, interval="2")]
        values = frames([first, second], counters, "tank")["split"]
        self.assertEqual([v.elapsed_ns for v in values], [25000000, 40000000])
        for broken in (dict(second, segment="3"), dict(second, interval="2"), first):
            with self.assertRaises(ValueError):
                frames([first, broken], counters, "tank")

    def test_decoder_counters(self):
        expected = {
            "float_streams": ([(6241, 10528)], 1572864, 121260632, 9517, 178145),
            "combat_streams": ([(6142, 10928)], 1572864, 126883343, 1529409, 125257591),
            "full_groups": ([(6293, 7360), (7659, 10694)], 786432, 68681069, 765906, 67286807),
        }
        all_rows = list(csv_rows("stream-selection.csv"))
        self.assertEqual({row["run"] for row in all_rows}, set(expected))
        for name, (ranges, *delta) in expected.items():
            previous = [0] * 5
            inside = [[] for _ in ranges]
            for row in all_rows:
                if row["run"] != name:
                    continue
                current = [int(row[k]) for k in ("frame", "jobs", "vertices", "selected_jobs", "selected_vertices")]
                step, jobs, vertices, hits, selected = [b - a for a, b in zip(previous, current)]
                self.assertGreater(step, 0)
                self.assertEqual(jobs, 262144)
                self.assertTrue(0 <= hits <= jobs)
                self.assertTrue(hits <= selected <= 1536 * hits)
                self.assertTrue(jobs - hits <= vertices - selected <= 1536 * (jobs - hits))
                for segment, (lo, hi) in zip(inside, ranges):
                    if lo <= current[0] < hi:
                        segment.append(current[1:])
                previous = current
            totals = [0] * 4
            for group in inside:
                if len(group) >= 2:
                    for i, (a, b) in enumerate(zip(group[0], group[-1])):
                        totals[i] += b - a
            self.assertEqual(totals, delta)

    def test_decoder_delivery(self):
        counters = list(csv_rows("tank-draws.csv"))
        data = frames(csv_rows("renderer-gaps.csv"), counters, "tank")
        names = ("larger", "repeat_table", "float_streams", "combat_streams", "full_groups")
        runs = shared({k: data[k] for k in names})
        self.assertEqual([row["interval"] for row in counters
                          if row["run"] == "float_streams" and int(row["new_materials"])], ["3748"])
        self.assertEqual({v["weight"] for v in runs.values()}, {324})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()], [41.11, 40.91, 40.51, 39.5, 40.88])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()], [34.46, 34.08, 33.69, 33.02, 33.9])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()], [5.13, 5.48, 5.55, 5.19, 5.35])

    def test_immediate_records(self):
        rows = list(csv_rows("immediate-state.csv"))
        runs = {"direct_bytes": 131072, "direct_inputs": 65536}
        self.assertEqual({r["run"] for r in rows}, set(runs))
        for name, step in runs.items():
            prior = (0, 0, 0, 0)
            for row in (r for r in rows if r["run"] == name):
                current = tuple(int(row[k]) for k in ("frame", "attempts", "reused", "checked"))
                frames_seen, attempted, reused, checked = [a - b for a, b in zip(current, prior)]
                self.assertGreater(frames_seen, 0)
                self.assertEqual(attempted, step)
                self.assertTrue(0 <= reused <= attempted)
                self.assertTrue(0 <= checked <= attempted)
                self.assertEqual(row["errors"], "0")
                prior = current
            self.assertGreater(prior[3], 0)

    def test_immediate_delivery(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "direct_bytes", "direct_inputs")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {738})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()], [39.92, 40.05, 38.74])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()], [33.62, 32.43, 32.79])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()], [4.92, 5.72, 4.63])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()], [83.25, 80.68, 77.05])

    def test_drive_counters(self):
        rows = list(csv_rows("drive-counters.csv"))
        self.assertEqual({r["run"] for r in rows}, {"both_inputs", "shader_colors"})
        for name in ("both_inputs", "shader_colors"):
            prior = (0, 0, 0, 0, 0)
            for row in (r for r in rows if r["run"] == name):
                current = tuple(int(row[key]) for key in
                                ("frame", "attempts", "reused_records", "skipped_colors", "checked"))
                elapsed, count, records, colors, checked = [a - b for a, b in zip(current, prior)]
                self.assertGreater(elapsed, 0)
                self.assertEqual(count, 65536)
                self.assertTrue(0 <= records <= count and 0 <= colors <= count * 18)
                self.assertEqual(colors if name == "both_inputs" else records, 0)
                self.assertTrue(0 <= checked <= count)
                self.assertEqual(row["errors"], "0")
                prior = current
            self.assertGreater(prior[2] + prior[3], 0)
            self.assertGreater(prior[4], 0)

    def test_drive_cost_at_shared_draw_counts(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "direct_inputs", "both_inputs", "warm_drive",
                 "release_queue", "shader_colors")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {536})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [40.07, 38.74, 38.57, 39.89, 38.69, 43.65])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [33.74, 32.94, 31.71, 33.77, 32.86, 34.58])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [0.83, 0.52, 0.87, 0.69, 0.59, 1.76])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [4.96, 4.5, 5.51, 4.62, 4.67, 6.93])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [84.17, 76.9, 75.94, 82.85, 79.77, 91.65])

    def test_advance_past_barrier(self):
        counters = list(csv_rows("advance-draws.csv"))
        data = frames(csv_rows("renderer-gaps.csv"), counters, "advance")
        names = ("bridge_84", "bridge_96", "bridge_repeat")
        for name in names:
            elapsed = [int(row["elapsed_ns"]) for row in csv_rows("renderer-gaps.csv")
                       if row["run"] == name and row["section"] == "barricade"]
            self.assertGreater(len(elapsed), 0)
            self.assertEqual(elapsed, [frame.elapsed_ns for frame in data[name][:len(elapsed)]])
        self.assertEqual([len(data[k]) for k in names], [2820, 4512, 2891])
        compiled = [sum(int(row["new_materials"]) for row in counters if row["run"] == k)
                    for k in names]
        self.assertEqual(compiled, [7, 0, 0])
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {2198})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [40.51, 38.66, 38.03])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [29.69, 29.36, 28.8])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [4.63, 3.06, 3.55])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [6.0, 6.24, 5.59])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [85.1, 78.9, 72.41])

    def test_tank_workers_at_shared_draw_counts(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "both_inputs", "release_queue", "scratch", "reuse_queue",
                 "sample_ranges", "two_colors", "burst_states", "burst_scratch", "scratch_states",
                 "scratch_ranges", "worker_load", "warm_scratch")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {323})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [39.98, 39.53, 38.85, 38.89, 39.13, 38.97, 41.28, 39.59, 40.15, 39.02, 39.02, 40.64, 40.04])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [33.32, 32.17, 32.55, 29.55, 31.79, 32.22, 33.44, 32.24, 30.15, 28.32, 28.77, 29.68, 29.86])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [0.84, 1.03, 0.75, 2.57, 1.1, 0.64, 1.42, 1.14, 3.26, 3.46, 3.26, 4.06, 2.87])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [5.33, 5.86, 5.03, 6.5, 5.91, 5.54, 5.91, 5.53, 6.54, 7.27, 6.93, 6.63, 7.26])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [82.09, 79.26, 76.21, 80.93, 75.45, 79.95, 87.2, 82.0, 87.93, 82.22, 81.48, 87.3, 85.88])

    def test_single_worker_vertex_copies(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "scratch", "warm_scratch", "pad_tail",
                 "long_copy", "omit_outside", "ready_poll")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {383})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [40.14, 39.0, 39.58, 39.63, 38.23, 38.53, 40.66])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [33.4, 29.59, 29.65, 29.71, 29.38, 29.56, 30.35])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [0.9, 2.61, 2.72, 3.5, 2.51, 2.49, 3.18])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [5.33, 6.58, 7.12, 6.49, 6.19, 6.28, 7.06])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [82.73, 82.2, 84.8, 84.3, 71.81, 76.01, 88.1])

    def test_vertex_buffers_and_profile_at_shared_draw_counts(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "scratch", "long_copy", "index_blocks", "shared_spans",
                 "near_slots", "branch_copy")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {496})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [39.91, 38.15, 37.97, 39.49, 39.21, 37.93, 37.67])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [33.39, 29.4, 29.48, 29.8, 29.76, 29.61, 29.34])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [0.84, 2.27, 2.33, 2.47, 2.95, 2.42, 2.19])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [5.19, 6.23, 5.99, 7.23, 6.44, 5.66, 6.0])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [82.79, 77.47, 71.49, 82.01, 79.47, 72.5, 72.55])

    def test_shader_pair_has_more_common_draws(self):
        for section, weight, intervals in [
            ("tank", 1951, [37.76, 38.63]),
            ("approach", 419, [40.07, 40.57]),
        ]:
            data = frames(csv_rows("renderer-gaps.csv"), csv_rows(section + "-draws.csv"), section)
            runs = shared({k: data[k] for k in ("warm_copy", "warm_color")})
            self.assertEqual({v["weight"] for v in runs.values()}, {weight})
            self.assertEqual([round(v["ms"], 2) for v in runs.values()], intervals)

    def test_queue_and_shader_options_at_shared_draw_counts(self):
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("tank-draws.csv"), "tank")
        names = ("combat_streams", "scratch", "long_copy", "near_slots", "branch_copy",
                 "warm_copy", "warm_color", "queue_space")
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {424})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [39.89, 38.25, 37.95, 37.82, 37.77, 39.24, 39.07, 38.53])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [33.41, 29.46, 29.35, 29.39, 29.41, 29.63, 29.64, 29.3])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [0.85, 2.27, 2.35, 2.42, 2.28, 2.55, 2.59, 2.52])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [5.11, 6.25, 6.05, 5.82, 5.98, 7.03, 6.74, 6.55])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [82.1, 77.2, 70.44, 72.66, 72.43, 81.26, 80.73, 73.45])

    def test_bridge_long_copy(self):
        counters = list(csv_rows("advance-draws.csv"))
        data = frames(csv_rows("renderer-gaps.csv"), counters, "advance")
        names = ("bridge_84", "bridge_96", "bridge_repeat", "bridge_long_copy")
        name = names[-1]
        self.assertEqual(len(data[name]), 4037)
        times = [r for r in csv_rows("renderer-gaps.csv") if r["run"] == name]
        for segment, length, prefix, fps in [("1", 3007, 984, 25.32), ("2", 1030, 1030, 25.65)]:
            part = [r for r in times if r["segment"] == segment]
            full = [int(r["elapsed_ns"]) for r in part if r["section"] == "advance"]
            start = [int(r["elapsed_ns"]) for r in part if r["section"] == "barricade"]
            self.assertEqual(len(full), length)
            self.assertEqual(len(start), prefix)
            self.assertEqual(start, full[:prefix])
            self.assertEqual(round(1e9 * len(full) / sum(full), 2), fps)
        runs = shared({k: data[k] for k in names})
        self.assertEqual({v["weight"] for v in runs.values()}, {2001})
        self.assertEqual([round(v["ms"], 2) for v in runs.values()],
                         [40.37, 38.57, 38.09, 39.23])
        self.assertEqual([round(v["cpu_ms"], 2) for v in runs.values()],
                         [29.59, 29.31, 28.82, 29.68])
        self.assertEqual([round(v["queue_ms"], 2) for v in runs.values()],
                         [4.56, 2.99, 3.58, 3.09])
        self.assertEqual([round(v["vertex_ms"], 2) for v in runs.values()],
                         [6.06, 6.26, 5.61, 6.43])
        self.assertEqual([round(v["late_pct"], 2) for v in runs.values()],
                         [84.92, 78.31, 72.03, 79.28])

    def test_moving_boarding_replays(self):
        counters = list(csv_rows("boarding-draws.csv"))
        runs = frames(csv_rows("renderer-gaps.csv"), counters, "boarding")
        self.assertEqual(set(runs), {
            "boarding_84", "boarding_96", "direct_blocks", "direct_palette",
            "linear_640", "linear_896", "repeat_640", "repeat_896",
            "single_worker", "second_worker",
            "decoded_inputs", "fused_stores",
            "boarding_aim", "empty_commands",
            "boarding_tail", "boarding_tail_repeat",
            "flush_before_delete", "flush_if_used",
        })
        for name, count, new, peak in [
            ("boarding_84", 2048, 10, 7), ("boarding_96", 1906, 0, 0),
            ("direct_blocks", 2149, 0, 0), ("direct_palette", 2336, 0, 0),
            ("single_worker", 1588, 0, 0), ("second_worker", 1727, 0, 0),
            ("decoded_inputs", 1613, 0, 0), ("fused_stores", 1550, 0, 0),
            ("boarding_aim", 2015, 0, 0), ("empty_commands", 1952, 0, 0),
            ("boarding_tail", 2000, 0, 0), ("boarding_tail_repeat", 1903, 0, 0),
            ("flush_before_delete", 1605, 0, 0), ("flush_if_used", 1734, 0, 0),
        ]:
            materials = [int(row["new_materials"]) for row in counters if row["run"] == name]
            longest = max(range(count), key=lambda i: runs[name][i].elapsed_ns)
            self.assertEqual((len(runs[name]), sum(materials), materials[longest]), (count, new, peak))
        busy = shared({k: runs[k] for k in ("boarding_84", "boarding_96")}, 300)
        for name, duration in [("boarding_84", 37.22), ("boarding_96", 42.54)]:
            self.assertEqual(busy[name]["weight"], 346)
            self.assertEqual(round(busy[name]["ms"], 2), duration)


    def test_boarding_texture_intervals(self):
        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        groups = {name: runs[name] for name in ("boarding_96", "direct_blocks", "direct_palette")}
        matched = shared(groups, 300)
        for name, first, peak, late, heavy, duration in [
            ("boarding_96", 5072.43, 370.61, 595, 442, 42.28),
            ("direct_blocks", 3557.47, 155.36, 390, 246, 34.52),
            ("direct_palette", 3164.19, 80.62, 248, 24, 49.60),
        ]:
            times = [f.elapsed_ns for f in runs[name]]
            self.assertEqual(round(sum(times[:100]) / 1e6, 2), first)
            self.assertEqual(round(max(times) / 1e6, 2), peak)
            self.assertEqual(sum(t * 30 > 10**9 for t in times), late)
            self.assertEqual(sum(f.draws >= 300 for f in runs[name]), heavy)
            self.assertEqual(matched[name]["weight"], 19)
            self.assertEqual(round(matched[name]["ms"], 2), duration)


    def test_texture_table_repeats(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("linear_640", "linear_896", "repeat_640", "repeat_896")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, first, peak, late, streak, heavy, duration in [
            ("linear_640", 1949, 4507.73, 122.19, 588, 34, 435, 41.48),
            ("linear_896", 2112, 3215.98, 83.99, 456, 66, 249, 37.26),
            ("repeat_640", 1914, 4232.71, 115.66, 637, 64, 816, 38.41),
            ("repeat_896", 2098, 3489.52, 100.62, 424, 26, 135, 42.69),
        ]:
            sample = runs[name]
            times = [frame.elapsed_ns for frame in sample]
            misses = [t * 30 > 10**9 for t in times]
            self.assertEqual(len(times), count)
            self.assertEqual(round(sum(times[:100]) / 1e6, 2), first)
            self.assertEqual(round(max(times) / 1e6, 2), peak)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(sum(frame.draws >= 300 for frame in sample), heavy)
            self.assertEqual(matched[name]["weight"], 50)
            self.assertEqual(round(matched[name]["ms"], 2), duration)


    def test_second_vertex_worker(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("single_worker", "second_worker")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, late, streak, peak, expected in [
            ("single_worker", 1588, 962, 129, 81.56, [942, 486, 338.61, 42.96, 84.95, 2.81, 6.77, 33.30]),
            ("second_worker", 1727, 871, 119, 87.93, [570, 486, 338.61, 41.89, 86.28, 3.95, 4.70, 32.39]),
        ]:
            gaps = [r.elapsed_ns for r in runs[name]]
            misses = [ns * 30 > 10**9 for ns in gaps]
            self.assertEqual(len(gaps), count)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(round(max(gaps) / 1e6, 2), peak)
            keys = ("samples", "weight", "draws", "ms", "late_pct", "queue_ms", "vertex_ms", "cpu_ms")
            self.assertEqual([round(matched[name][k], 2) for k in keys], expected)


    def test_texture_flush_rules(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("flush_before_delete", "flush_if_used")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, late, streak, peak, expected in [
            ("flush_before_delete", 1605, 927, 109, 90.86, [927, 493, 344.40, 40.90, 79.56, 2.01, 5.16, 33.32]),
            ("flush_if_used", 1734, 855, 93, 80.31, [626, 493, 344.40, 40.66, 82.42, 1.87, 4.80, 33.64]),
        ]:
            gaps = [r.elapsed_ns for r in runs[name]]
            misses = [ns * 30 > 10**9 for ns in gaps]
            self.assertEqual(len(gaps), count)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(round(max(gaps) / 1e6, 2), peak)
            keys = ("samples", "weight", "draws", "ms", "late_pct", "queue_ms", "vertex_ms", "cpu_ms")
            self.assertEqual([round(matched[name][k], 2) for k in keys], expected)


    def test_vertex_inputs_and_outputs(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("single_worker", "decoded_inputs", "fused_stores")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, late, streak, peak, expected in [
            ("single_worker", 1588, 962, 129, 81.56, [942, 345, 332.84, 40.91, 82.41, 2.26, 5.88, 32.51]),
            ("decoded_inputs", 1613, 931, 210, 91.73, [657, 345, 332.84, 44.94, 90.56, 2.53, 7.60, 34.67]),
            ("fused_stores", 1550, 1101, 104, 82.54, [774, 345, 332.84, 42.98, 86.49, 2.64, 6.14, 33.90]),
        ]:
            gaps = [r.elapsed_ns for r in runs[name]]
            misses = [ns * 30 > 10**9 for ns in gaps]
            self.assertEqual(len(gaps), count)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(round(max(gaps) / 1e6, 2), peak)
            keys = ("samples", "weight", "draws", "ms", "late_pct", "queue_ms", "vertex_ms", "cpu_ms")
            self.assertEqual([round(matched[name][k], 2) for k in keys], expected)


    def test_empty_command_buffers(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("boarding_aim", "empty_commands")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, late, streak, peak, expected in [
            ("boarding_aim", 2015, 573, 102, 89.65, [357, 189, 323.56, 41.85, 78.99, 2.85, 5.14, 33.13]),
            ("empty_commands", 1952, 619, 90, 102.19, [280, 189, 323.56, 45.52, 86.70, 4.42, 7.06, 33.81]),
        ]:
            gaps = [r.elapsed_ns for r in runs[name]]
            misses = [ns * 30 > 10**9 for ns in gaps]
            self.assertEqual(len(gaps), count)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(round(max(gaps) / 1e6, 2), peak)
            keys = ("samples", "weight", "draws", "ms", "late_pct", "queue_ms", "vertex_ms", "cpu_ms")
            self.assertEqual([round(matched[name][k], 2) for k in keys], expected)


    def test_repeat_material_constants(self):
        import itertools

        runs = frames(csv_rows("renderer-gaps.csv"), csv_rows("boarding-draws.csv"), "boarding")
        names = ("boarding_tail", "boarding_tail_repeat")
        matched = shared({name: runs[name] for name in names}, 300)
        for name, count, late, streak, peak, expected in [
            ("boarding_tail", 2000, 572, 59, 98.47, [349, 122, 352.25, 38.57, 79.05, 1.11, 2.33, 34.28]),
            ("boarding_tail_repeat", 1903, 398, 65, 117.88, [170, 122, 352.25, 46.38, 97.27, 3.49, 6.46, 36.14]),
        ]:
            gaps = [r.elapsed_ns for r in runs[name]]
            misses = [ns * 30 > 10**9 for ns in gaps]
            self.assertEqual(len(gaps), count)
            self.assertEqual(sum(misses), late)
            self.assertEqual(max(len(list(g)) for k, g in itertools.groupby(misses) if k), streak)
            self.assertEqual(round(max(gaps) / 1e6, 2), peak)
            keys = ("samples", "weight", "draws", "ms", "late_pct", "queue_ms", "vertex_ms", "cpu_ms")
            self.assertEqual([round(matched[name][k], 2) for k in keys], expected)


if __name__ == "__main__":
    unittest.main()
