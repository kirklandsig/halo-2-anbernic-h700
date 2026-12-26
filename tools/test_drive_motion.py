"""Exercise motion accounting and the measured bridge data."""
import unittest
from collections import defaultdict

from cairo_load import csv_rows, frames, shared
from drive_motion import measure, stats


def interval(segment, index):
    return {"run": "sample", "segment": str(segment), "interval": str(index),
            "elapsed_ns": "25000000", "section": "advance"}


def span(segment, first, last, motion="moving"):
    return {"run": "sample", "segment": str(segment), "first": str(first),
            "last": str(last), "motion": motion}


class DriveMotionTests(unittest.TestCase):
    def test_restart_has_no_intervening_frame(self):
        gaps = [interval(1, 1), interval(1, 2), interval(2, 1)]
        ranges = [span(1, 1, 1), span(1, 2, 2, "slow"), span(2, 1, 1)]
        data = measure(gaps, ranges)["sample"]
        self.assertEqual(stats(data["moving"]), (2, 0.05, 40.0, 0, 25.0))
        self.assertEqual(stats(data["slow"]), (1, 0.025, 40.0, 0, 25.0))
        self.assertEqual(stats([]), (0, 0.0, None, 0, None))

    def test_partial_and_ambiguous_ranges(self):
        gaps = [interval(1, 1), interval(1, 2), interval(2, 1)]
        for bad in [
            [], [span(1, 1, 2)], [span(1, 1, 1), span(2, 1, 1)],
            [span(1, 1, 2), span(1, 2, 2), span(2, 1, 1)],
            [span(1, 1, 2), span(2, 1, 1), span(1, 1, 2)],
            [span(1, 1, 3), span(2, 1, 1)], [span(1, 1, 2, "unknown"), span(2, 1, 1)],
        ]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                measure(gaps, bad)
        with self.assertRaises(ValueError):
            measure([interval(1, 2)], [span(1, 1, 1)])

    def test_motion_totals(self):
        gaps = list(csv_rows("renderer-gaps.csv"))
        runs = measure(gaps, csv_rows("advance-motion.csv"))
        expected = {
            "bridge_84": [(2767, 111.43, 24.83, 2310, 347.89), (53, 2.01, 26.35, 51, 54.27)],
            "bridge_96": [(2714, 106.21, 25.55, 2159, 93.28), (1798, 66.19, 27.16, 1292, 88.94)],
            "bridge_repeat": [(2853, 108.24, 26.36, 2035, 89.58), (38, 1.98, 19.15, 38, 94.66)],
            "bridge_long_copy": [(3120, 120.6, 25.87, 2348, 134.7), (917, 38.3, 23.95, 871, 137.09)],
            "bridge_near": [(3613, 138.33, 26.12, 2884, 115.49), (819, 32.11, 25.51, 694, 73.57)],
            "bridge_overlap": [(3083, 124.59, 24.75, 2641, 93.36), (189, 6.08, 31.07, 90, 82.81)],
            "bridge_wake_four": [(3048, 118.31, 25.76, 2421, 89.73), (0, 0.0, None, 0, None)],
            "bridge_disjoint": [(1574, 60.16, 26.16, 1127, 87.49), (3095, 112.16, 27.59, 2222, 78.29)],
            "bridge_grouped": [(3322, 128.35, 25.88, 2640, 94.24), (536, 20.15, 26.6, 356, 89.52)],
            "bridge_density": [(4194, 160.6, 26.11, 3084, 96.07), (0, 0.0, None, 0, None)],
            "bridge_neighbors": [(3241, 122.3, 26.5, 2388, 89.65), (0, 0.0, None, 0, None)],
            "bridge_output": [(1736, 66.26, 26.2, 1330, 89.61), (2967, 105.85, 28.03, 1872, 90.97)],
            "bridge_sleep": [(3566, 130.33, 27.36, 2489, 74.73), (724, 26.04, 27.81, 486, 82.51)],
            "bridge_assist": [(1831, 70.25, 26.06, 1423, 86.95), (2658, 100.26, 26.51, 2160, 113.73)],
            "bridge_uv": [(2166, 90.51, 23.93, 1878, 110.57), (71, 1.92, 36.9, 14, 54.57)],
            "bridge_uv_repeat": [(2705, 110.32, 24.52, 2363, 88.18), (0, 0.0, None, 0, None)],
            "bridge_uv_color": [(3365, 128.2, 26.25, 2463, 79.11), (53, 2.01, 26.36, 39, 62.1)],
            "bridge_uv_join": [(3012, 116.21, 25.92, 2329, 88.42), (165, 6.01, 27.48, 100, 66.44)],
            "bridge_material_108": [(3672, 146.47, 25.07, 3075, 86.63), (353, 12.01, 29.4, 124, 119.84)],
            "bridge_seed_table": [(1848, 70.1, 26.36, 1336, 79.96), (2764, 102.2, 27.05, 1968, 112.72)],
            "bridge_clip_groups": [(1816, 72.34, 25.1, 1579, 105.71), (2516, 100.3, 25.08, 2321, 115.04)],
            "bridge_pixel_slot": [(1953, 76.33, 25.58, 1476, 88.21), (85, 1.99, 42.78, 2, 35.29)],
            "bridge_cpu_vertices": [(3290, 128.37, 25.63, 2537, 90.99), (393, 16.06, 24.47, 365, 70.64)],
            "bridge_shared_state": [(3516, 136.41, 25.77, 2724, 97.81), (200, 8.03, 24.92, 178, 65.67)],
            "bridge_sampler_ranges": [(1984, 76.44, 25.96, 1599, 113.94), (2598, 96.12, 27.03, 2038, 79.52)],
            "bridge_index_upload": [(2931, 120.4, 24.34, 2583, 88.38), (1164, 50.28, 23.15, 1146, 73.17)],
            "bridge_tail_math": [(3147, 120.24, 26.17, 2344, 94.48), (65, 2.02, 32.24, 13, 40.92)],
            "bridge_tail_table": [(2863, 114.32, 25.04, 2429, 97.98), (0, 0.0, None, 0, None)],
            "bridge_seed_math": [(2889, 120.34, 24.01, 2386, 80.13), (102, 4.02, 25.35, 89, 57.74)],
            "bridge_material_109": [(1893, 74.29, 25.48, 1621, 107.34), (2503, 96.15, 26.03, 2276, 119.42)],
            "bridge_texture_table": [(3170, 122.36, 25.91, 2466, 88.28), (51, 1.99, 25.66, 46, 56.75)],
            "bridge_registers": [(3133, 120.33, 26.04, 2473, 97.56), (83, 1.97, 42.07, 2, 34.84)],
            "bridge_indices": [(2304, 88.26, 26.1, 1606, 86.81), (69, 1.96, 35.23, 14, 48.96)],
            "bridge_color": [(4024, 160.77, 25.03, 3129, 95.94), (0, 0.0, None, 0, None)],
            "bridge_early_left": [(3604, 144.86, 24.88, 2939, 169.83), (377, 14.14, 26.67, 275, 118.25)],
        }
        self.assertEqual(set(runs), set(expected))
        for name, values in expected.items():
            for key, standard in zip(("moving", "slow"), values):
                result = stats(runs[name][key])
                self.assertEqual(tuple(round(v, 2) if isinstance(v, float) else v for v in result),
                                 standard)

    def test_full_detours(self):
        counters = list(csv_rows("advance-draws.csv"))
        data = frames(csv_rows("renderer-gaps.csv"), counters, "advance")
        times = defaultdict(list)
        for r in csv_rows("renderer-gaps.csv"):
            if r["section"] in ("barricade", "advance"):
                times[r["run"], r["section"], int(r["segment"])].append(int(r["elapsed_ns"]))
        for name, parts, n, late, cold in [
            ("bridge_near", [4432], 4432, 3578, 0),
            ("bridge_overlap", [739, 2533], 3272, 2731, 0),
            ("bridge_wake_four", [3048], 3048, 2421, 0),
            ("bridge_disjoint", [4669], 4669, 3349, 0),
            ("bridge_grouped", [3858], 3858, 2996, 0),
            ("bridge_density", [2862, 1332], 4194, 3084, 0),
            ("bridge_neighbors", [3241], 3241, 2388, 0),
            ("bridge_output", [4703], 4703, 3202, 0),
            ("bridge_sleep", [4290], 4290, 2975, 0),
            ("bridge_assist", [4489], 4489, 3583, 0),
            ("bridge_uv", [2237], 2237, 1892, 0),
            ("bridge_uv_repeat", [2705], 2705, 2363, 0),
            ("bridge_uv_color", [3418], 3418, 2502, 0),
            ("bridge_uv_join", [3177], 3177, 2429, 0),
            ("bridge_material_108", [1152, 2873], 4025, 3199, 0),
            ("bridge_seed_table", [4612], 4612, 3304, 0),
            ("bridge_clip_groups", [4332], 4332, 3900, 0),
            ("bridge_pixel_slot", [2038], 2038, 1478, 0),
            ("bridge_cpu_vertices", [3683], 3683, 2902, 0),
            ("bridge_shared_state", [3487, 229], 3716, 2902, 0),
            ("bridge_sampler_ranges", [4582], 4582, 3637, 0),
            ("bridge_index_upload", [4095], 4095, 3729, 0),
            ("bridge_tail_math", [3212], 3212, 2357, 0),
            ("bridge_tail_table", [2863], 2863, 2429, 0),
            ("bridge_seed_math", [2991], 2991, 2475, 0),
            ("bridge_material_109", [4396], 4396, 3897, 0),
            ("bridge_texture_table", [3221], 3221, 2512, 0),
            ("bridge_registers", [3216], 3216, 2475, 0),
            ("bridge_indices", [2373], 2373, 1620, 0),
            ("bridge_color", [2120, 1904], 4024, 3129, 0),
            ("bridge_early_left", [2404, 1577], 3981, 3214, 0),
        ]:
            self.assertEqual(len(data[name]), n)
            self.assertEqual(sum(v.elapsed_ns * 30 > 10**9 for v in data[name]), late)
            self.assertEqual(sum(int(r["new_materials"]) for r in counters if r["run"] == name), cold)
            for k, length in enumerate(parts, 1):
                approach = times[name, "barricade", k]
                drive = times[name, "advance", k]
                self.assertTrue(approach)
                self.assertEqual(len(drive), length)
                self.assertEqual(approach, drive[:len(approach)])
        names = ("bridge_96", "bridge_repeat", "bridge_near")
        costs = shared({k: data[k] for k in names})
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [38.84, 38.22, 38.51])

    def test_early_turn_matched_draws(self):
        names = (
            "bridge_early_left",
            "bridge_texture_table",
            "bridge_registers",
            "bridge_indices",
            "bridge_color",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1884)
            self.assertEqual(round(costs[key]["draws"], 2), 262.38)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [39.71, 38.89, 38.29, 38.39, 39.83])

    def test_graphics_queue_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_overlap",
            "bridge_wake_four",
            "bridge_disjoint",
            "bridge_grouped",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1935)
            self.assertEqual(round(costs[key]["draws"], 2), 268.62)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [39.24, 40.0, 39.37, 37.36, 38.22])

    def test_game_layout_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_density",
            "bridge_neighbors",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 2575)
            self.assertEqual(round(costs[key]["draws"], 2), 257.41)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [38.54, 38.93, 37.84])

    def test_producer_wait_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_output",
            "bridge_sleep",
            "bridge_assist",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1676)
            self.assertEqual(round(costs[key]["draws"], 2), 270.08)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [39.32, 37.37, 36.83, 37.87])

    def test_texture_coordinate_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_uv",
            "bridge_uv_repeat",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1264)
            self.assertEqual(round(costs[key]["draws"], 2), 279.00)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [40.0, 39.81, 39.12])

    def test_color_and_texture_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_uv_color",
            "bridge_uv_join",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1873)
            self.assertEqual(round(costs[key]["draws"], 2), 271.47)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [39.43, 37.69, 37.46])

    def test_expanded_material_matched_draws(self):
        names = (
            "bridge_texture_table",
            "bridge_material_108",
            "bridge_material_109",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 685)
            self.assertEqual(round(costs[key]["draws"], 2), 295.18)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [41.13, 38.07, 38.12])

    def test_reciprocal_estimates_matched_draws(self):
        names = (
            "bridge_material_109",
            "bridge_seed_table",
            "bridge_seed_math",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1664)
            self.assertEqual(round(costs[key]["draws"], 2), 339.50)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [38.67, 38.72, 41.13])

    def test_deterministic_constants_matched_draws(self):
        names = (
            "bridge_seed_math",
            "bridge_seed_table",
            "bridge_tail_math",
            "bridge_tail_table",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1455)
            self.assertEqual(round(costs[key]["draws"], 2), 335.20)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [40.91, 38.47, 39.56, 40.91])

    def test_clip_and_slot_matched_draws(self):
        names = (
            "bridge_tail_math",
            "bridge_clip_groups",
            "bridge_pixel_slot",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1238)
            self.assertEqual(round(costs[key]["draws"], 2), 314.83)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [38.28, 38.96, 39.98])

    def test_sampler_and_buffer_matched_draws(self):
        names = (
            "bridge_tail_math",
            "bridge_cpu_vertices",
            "bridge_shared_state",
            "bridge_sampler_ranges",
            "bridge_index_upload",
        )
        data = frames(csv_rows("renderer-gaps.csv"), csv_rows("advance-draws.csv"), "advance")
        costs = shared({k: data[k] for k in names})
        for key in names:
            self.assertEqual(costs[key]["weight"], 1668)
            self.assertEqual(round(costs[key]["draws"], 2), 328.57)
        self.assertEqual([round(costs[k]["ms"], 2) for k in names], [39.06, 40.77, 39.59, 37.6, 39.34])


if __name__ == "__main__":
    unittest.main()
