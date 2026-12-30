# Halo 2 on Anbernic H700 handhelds

**Can the Anbernic RG CubeXX run Halo 2?** Yes. A native ARM build of the original Xbox game runs on the RG CubeXX with Knulli. The opening campaign is playable in testing. It reaches the Armory and the first firefight on Cairo Station with controller input and stereo output.

**Can I download it?** The [Halo 2 P1167 launcher update](https://github.com/kirklandsig/halo-2-anbernic-h700/releases/tag/p1167-launcher-20261230) is for an existing RG CubeXX installation with Knulli. It checks the player version, refreshes the Xbox shortcut and sets up the controls. You need the matching executable, runtime files and your own game data. A full game build, PortMaster package and complete build kit are unavailable here.

**Which version should I use for normal play?** The P1167 player uses the C1101 renderer and normal gamepad input. It reached Campaign on a new profile and returned to Knulli with **FN + Start**. The measurements below come from separate experimental builds. Combat can still fall below 30 fps.

[Device results](https://kirklandsig.github.io/halo-2-anbernic-h700/) · [Benchmark CSV](docs/cairo.csv) · [Development log](https://github.com/kirklandsig/h700-ports/tree/main/halo2) · [All H700 ports](https://github.com/kirklandsig/h700-ports#games)

**Help test Halo 2.** [Run the public checks or try a handheld test](TESTING.md) and [send a test report](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/new?template=test-report.yml). You can verify the benchmark data without a game build.

**How do I test a later mission?** P1167 keeps the 15 solo campaign entries from A500. Use a separate profile and follow the [mission selection instructions](TESTING.md#choose-a-campaign-mission) to protect your checkpoint. The [campaign menu helper](support/campaign_levels.c) is available here.

## How fast is Halo 2 on the RG CubeXX?

**Can Halo 2 hold 30 fps in combat?** The [Metropolis tank fight](BENCHMARKS.md#does-loading-the-combat-shader-early-keep-halo-2-at-30-fps) averaged **31.00 fps while moving** in the A1658 profiling run. In the hardest 60 firing frames away from screen captures, 58 missed the deadline. The game thread alone used more than 33.33 ms on 47. The [Cairo Station boarding fight](BENCHMARKS.md#how-does-halo-2-perform-at-the-cairo-station-boarding-door-with-hostile-targets) averaged **29.31 fps** in A1661. The slowest five seconds averaged **22.75 fps**. The main thread alone exceeded 33.33 ms on 87 of the 114 frames in that interval.

[Delta Halo at the first battle](BENCHMARKS.md#can-halo-2-hold-30-fps-in-the-first-delta-halo-battle) averaged **30.64 fps in busy views of the ruins entrance** in A1527. With 160 or more draws, 61 of 174 frames missed the deadline. The slowest 60 consecutive frames facing the entrance averaged **29.18 fps**, even away from screen captures.

Earlier [vertex tests](BENCHMARKS.md#can-faster-vertex-reads-keep-the-metropolis-tank-battle-at-30-fps) averaged **26.73 to 28.78 fps** on the first Scorpion approach. Even the fastest missed 50 of 60 deadlines in its slowest firing stretch. We used 480×360 with reduced model detail and effects on an RG CubeXX.

In earlier tests, [six Scorpion drives](BENCHMARKS.md#can-paired-stereo-mixing-and-inlined-draw-helpers-hold-30-fps-in-metropolis) averaged **27.48 to 29.46 fps** while moving. A1124 reached **29.44 fps**, but **53 of 60 frames** in its slowest firing stretch took longer than 1/30 second. All six tests used 480×360 with reduced detail and effects.

Across 21 experimental 480×360 tank runs, the fastest averaged **28.70 fps** over 172.37 seconds. Its slowest five seconds averaged **22.05 fps**, and 2,492 of 4,947 frame intervals exceeded 1/30 second. The tank stopped at a barrier and kept firing. The moving approach averaged **23.68 fps**. These tests use reduced model detail and lighting effects.

Earlier [Metropolis tank tests](BENCHMARKS.md#does-reusing-draw-settings-keep-halo-2-at-30-fps-in-the-metropolis-tank-fight) averaged **24.34 to 25.96 fps while moving** on the RG CubeXX. The [reference](BENCHMARKS.md#does-combining-more-halo-2-draws-keep-metropolis-at-30-fps) averaged **26.17 fps while moving**. The 26.55 fps overall result includes 96 seconds at low speed. All five runs dropped below 30 fps in combat.

In the [Metropolis work sharing tests](BENCHMARKS.md#can-halo-2-use-waiting-time-to-speed-up-the-metropolis-tank-fight), the fastest experimental run averaged **27.36 fps** while driving the Scorpion. Its slowest five seconds averaged **23.60 fps**. That run missed 2,975 of 4,290 deadlines across the fight.

In the [previous Metropolis code layout tests](BENCHMARKS.md#does-changing-code-layout-improve-halo-2-on-the-rg-cubexx), the fastest experimental build averaged **26.50 fps** while driving the Scorpion. Its slowest five seconds averaged **21.55 fps**. The [previous graphics scheduling tests](BENCHMARKS.md#can-graphics-scheduling-keep-the-metropolis-tank-fight-at-30-fps) reached **26.16 fps** over a shorter drive.

In the [moving Scorpion tests](BENCHMARKS.md#how-fast-is-the-metropolis-tank-while-it-is-moving), the **bridge_near** run spent 138 seconds moving at **26.12 fps** and 32 seconds at low speed. Its slowest five seconds averaged **21.25 fps**. [Compare queue and shader tests](BENCHMARKS.md#how-do-the-transform-queue-and-shader-precision-affect-the-scorpion-fight) · [Check how far the tank moved](BENCHMARKS.md#do-shorter-copies-and-compiler-profiles-help-the-scorpion-fight)

[Two Cairo boarding fights on the same experimental build](BENCHMARKS.md#how-consistent-is-halo-2-at-the-cairo-boarding-door-on-rg-cubexx) averaged **33.21 and 34.47 fps**. The slowest seconds fell to **16.85 and 18.40 fps**. Most busy frames missed the 33.33 ms budget in both runs.

[Cairo Station at the boarding door](BENCHMARKS.md#does-skipping-empty-command-buffers-help-halo-2-on-the-cubexx) averaged **33.44 fps** on the revised route. Its slowest second ran at **15.82 fps**. Skipping empty command buffers improved the five-second low from 18.77 to 20.08 fps, while more frames missed 30 fps in heavy combat.

[Cairo Station vertex tests](BENCHMARKS.md#can-vertex-reuse-or-fewer-output-copies-improve-cairo-station) measured **40.91 ms** on the original worker, **44.94 ms** with decoded input reuse and **42.98 ms** with direct output stores at matched heavy draw counts. The original worker remains the faster choice in this comparison.

[Checking pending texture use in Cairo Station](BENCHMARKS.md#does-keeping-unrelated-draws-together-help-cairo-station) improved the slowest five seconds from **17.93 to 22.83 fps**. At the same busy draw counts, 82.42% of frames still missed 30 fps.

[Cairo Station with two vertex workers](BENCHMARKS.md#can-a-second-vertex-worker-smooth-out-cairo-station) averaged **28.66 fps** during the boarding fight. Its slowest five seconds ran at **18.76 fps**. The helper reduced vertex waits, but 86.28% of frames at matched heavy draw counts still exceeded 33.33 ms. This remains an experiment.

The [Cairo texture table tests](BENCHMARKS.md#does-a-larger-texture-table-help-the-cairo-boarding-fight) compare the same fight twice with each cache size. **The larger table helped at the door.** With 896 slots the first 100 frames took 3.22 and 3.49 seconds, down from 4.51 and 4.23 seconds with 640 slots. Both larger-table runs also spent fewer frames above 33.33 ms. They encountered fewer busy frames, and the faster build at matched draw counts switched on the repeat. Neither size held 30 fps throughout the fight.

Earlier [Cairo texture tests](BENCHMARKS.md#how-much-does-direct-texture-decoding-help-at-the-cairo-breach) recorded worst frames of **155 ms** and **81 ms** at the breach. The second run had fewer heavy combat frames. Both still missed the 30 fps target and reached two later checkpoints. These are development builds.

In two experimental [moving Cairo Station tests](BENCHMARKS.md#does-preparing-more-materials-fix-the-cairo-station-hitch), the worst frame took **1.33 seconds** with 84 startup materials and **0.37 seconds** with 96. Both runs reached two later autosaves. The fight still drops below 30 fps. These measurements are separate from the tester results below.

In the December 24 A500 build, the first **Cairo Station** firefight averaged **33.25 fps** after playing through the Armory on a fresh profile. The slowest five seconds averaged **26.57 fps**. Loading a checkpoint in a new process gave **31.44 fps** with a five-second low of **23.06 fps**. Peak sampled space in the temporary map cache fell from **245.2 MiB to 11.8 MiB** in the checkpoint test. [Compare both routes and the freezing report](BENCHMARKS.md#cairo-station-map-cache).

On December 23, 2026, the longer campaign route averaged **34.72 fps** during scripted control. Its first Cairo Station fight averaged **26.59 fps**. Starting a new process and loading a checkpoint produces a different workload. The standard r1635 build averaged **24.07 fps** in that test.

| Test on one RG CubeXX | Time measured | Mean fps | Five-second range | Intervals at 30 fps or higher |
| --- | ---: | ---: | ---: | ---: |
| Campaign route including the approach | 185.8 s | 34.72 | 15.79–60.16 | 26 of 37 |
| First firefight within that route | 60.3 s | 26.59 | 20.25–37.29 | 4 of 12 |
| First firefight from a save, r1635 | 60.3 s | 24.07 | 14.42–33.88 | 2 of 12 |

The first two rows describe the same run on [revision b2a2f901](https://github.com/kirklandsig/halo2-decompiled/commit/b2a2f9013a48934f46a22cab5818cfc42f5df550). The separate save test used [r1635](https://github.com/kirklandsig/halo2-decompiled/commit/1be8096b6eefaa13ae3335cb2aac0fced04a3f92). Combat still slows down. The first target is a sustained 30 fps in gameplay, followed by 60 fps.

See [all 76 checkpoint runs](BENCHMARKS.md) for tests of resolution, vertex processing and shader preparation. On December 24, the RG CubeXX averaged 26.69 fps at 480×360 in the Cairo Station checkpoint test with game code from 803d34d0. The slowest five-second interval averaged 17.42 fps. Of 1,609 frame intervals, 880 exceeded the 33.33 ms budget for 30 fps.

Four shoreline firefights on Delta Halo averaged 15.37 fps over 48.13 seconds of control. The slowest five seconds averaged 13.76 fps. The Metropolis bridge route on foot averaged 23.08 fps over 86.06 seconds. [Compare combat builds](BENCHMARKS.md#how-much-did-combat-frame-times-improve) · [Outdoor frame times and test method](BENCHMARKS.md#how-does-the-port-handle-outdoor-battles)

## What works today?

- **Campaign** — The test route includes The Heretic, first-person movement in the Armory and combat on Cairo Station. Separate hardware tests reached Delta Halo and Metropolis. A full campaign playthrough remains unverified.
- **Profiles and saves** — Automated controller input created and reopened a named profile. The game resumed a Normal checkpoint at the same player position.
- **Audio** — The test build produces stereo output. Listening quality during extended manual play still needs review.
- **Other devices** — The RG35XX H, RG40XX H and RG34XX SP also use the Allwinner H700. These numbers come from one RG CubeXX. Other models and firmware need device tests.

## How does the native port work?

The project builds on [the Halo 2 decompilation](https://github.com/kirklandsig/halo2-decompiled). The test build runs 32-bit ARM code on the four Cortex-A53 cores to preserve the game's pointer layout. It uses OpenGL ES on the Mali-G31. The normal internal resolution is 480×360, presented at 720×540 on the handheld's square screen. The game runs without an Xbox emulator.

The renderer queues graphics work separately from the game thread. A worker transforms vertices. The GL thread submits the draws. The test suite checks the optimized paths against reference calculations and tracks simulation speed separately from displayed frames.

## Reproduce the benchmark summaries

Python 3.10 or newer is sufficient for the following commands. They do not need game files or a handheld.

```sh
python3 tools/cairo.py
python3 -B -m unittest discover -s halo2
python3 -B -m unittest discover -s tools
```

[How the measurements work](BENCHMARKS.md) explains the checkpoint, the 72 report intervals and the limits of comparing builds. The [full-route measurements](https://github.com/kirklandsig/h700-ports/tree/main/halo2#full-route-comparison) include the approach to the fight.

## Developer files

| Path | Purpose |
| --- | --- |
| [halo2/cubexx_pad.py](halo2/cubexx_pad.py) | Translate the CubeXX SDL button layout for the Linux input backend |
| [halo2/check_pad.py](halo2/check_pad.py) | Check a recorded sequence of 24 controller actions |
| [halo2/h2-fb.c](halo2/h2-fb.c) | Optional Linux framebuffer presenter |
| [halo2/h2-native.c](halo2/h2-native.c) | Standalone ARM64 math and timing helpers used in earlier experiments |
| [tools/cairo.py](tools/cairo.py) | Recalculate frame rates and compare the checkpoint runs |
| [support/campaign_levels.c](support/campaign_levels.c) | Choose between the full solo campaign list and normal progression in a tester build |
| [UPSTREAM_COMMIT](UPSTREAM_COMMIT) | Exact upstream revision used for the r1635 measurement |

See [source and scope](NOTICE.md) for the origin of the device helpers. Please keep game files, private logs and saves out of issues and pull requests.

## Related Anbernic ports

[Halo: Combat Evolved](https://github.com/kirklandsig/halo-ce-anbernic-rg35xx) · [Halo 3](https://github.com/kirklandsig/halo-3-anbernic-h700) · [H700 Ports](https://github.com/kirklandsig/h700-ports)
