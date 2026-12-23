# Measuring Halo 2 on the RG CubeXX

These runs use one Anbernic RG CubeXX with the Allwinner H700, Mali-G31 and Knulli. All results here are from hardware. The CPU can change frequency during play. We did not overclock it.

## Two routes answer different questions

The [longer route](https://github.com/kirklandsig/h700-ports/tree/main/halo2#full-route-comparison) measures scripted control across several scenes. It reaches the first Cairo Station encounter after the Armory. The average across that route includes quieter periods.

The [CSV](docs/cairo.csv) covers six checkpoint runs recorded on December 23, 2026. Each starts a fresh process, reopens the same test profile and resumes the same checkpoint on Normal at tick 1,669. The player remains at the same position during the fight. Enemies, effects, animation and geometry can still differ.

The benchmark accepts a run only if the profile, campaign checkpoint, player, position, difficulty, internal resolution and control checks pass. We exclude the menu and loading. We include shader preparation and streaming that occur during the fight. We also check graphics errors and return to the handheld menu.

## Results from the checkpoint

| Upstream | Change tested | Resolution | Mean fps | Low–high | At least 30 fps | Simulation speed |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| b9154fb3 | Record material use | 480×360 | 23.30 | 13.88–30.95 | 1/12 | 96.64% |
| b9154fb3 | Prepare 66 materials at startup | 480×360 | 25.48 | 15.27–36.26 | 3/12 | 97.99% |
| 414993ee | Standard settings | 480×360 | 23.24 | 14.31–26.98 | 0/12 | 96.44% |
| 414993ee | NEON vertex decoding | 480×360 | 25.09 | 13.92–36.11 | 4/12 | 95.90% |
| 414993ee | Reduced resolution | 400×300 | 22.88 | 14.39–30.16 | 1/12 | 96.70% |
| 8a960420 | Standard settings | 480×360 | 22.93 | 14.25–31.77 | 1/12 | 96.49% |

Preparing materials took 5.82 seconds at launch. During the encounter, shader translation and compilation fell from about 0.82 seconds to 0.06 seconds. The prepared run drew about 9% fewer triangles per frame, so the change in mean fps cannot be attributed entirely to shader preparation.

At 400×300 the scene contains 31% fewer pixels. The test gained no speed with similar geometry. The standard test resolution remains 480×360. Each row is a single run. The lows and highs are interval averages. A short stutter can be worse.

## Recalculate the numbers

Run `python3 tools/cairo.py` from the repository root. The script uses the Python standard library and reads only the published data. Run `python3 -B -m unittest discover -s tools` to verify all six means and check how it handles incomplete or invalid records.

The recorder selects complete reporting intervals between game ticks 2,000 and 3,950. Each row represents roughly five seconds. The tick columns identify the nearest preceding game observations, which arrive separately from frame reports. They are useful for locating a moment in the fight.

- `revision`, `variant` and `resolution` identify the upstream commit, the local test and its internal pixel dimensions.
- `frames` is the change in the presented frame counter. `fps` is the rate in that interval rounded to two decimals. Elapsed time is the sum of the twelve frame counts divided by their respective rates. The mean is total frames divided by that elapsed time.
- `draws_per_frame` and `triangles_per_frame` describe the renderer workload. Use frame counts as weights to compare geometry.
- `run_clock_percent` repeats the simulation speed for the whole run. It uses the change in game ticks divided by 30 times the corresponding wall time. A game clock near 100% can coincide with a low display rate.

The public data contains numeric summaries only. Game files and individual profiles remain local.
