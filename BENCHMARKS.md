# Measuring Halo 2 on the RG CubeXX

Gameplay measurements use one Anbernic RG CubeXX with the Allwinner H700, Mali-G31 and Knulli, at its normal clocks.

## How did Halo 2 get to 30 fps?

Version v1.0.0 holds 30 fps in the two fights that were the slowest before, the tank fight on the Metropolis bridge and the boarding party on Cairo Station. Each picture is timed by the screen itself: how many of its refreshes (16.67 ms) the picture was seen. A level shows one picture for every step of the game's rules, for two refreshes, as the console did. A picture that stayed longer is late.

| Fight | Time | Average | Late pictures | Longest |
| --- | ---: | ---: | ---: | ---: |
| Cairo Station, the boarding fight | 85 s | 29.99 fps | 0 | 35 ms |
| Metropolis, the tank fight on the bridge | 271 s | 29.99 fps | 0 | 37 ms |

The same fights ran at 23 to 29 fps with the last test builds of December 30. The game's own work had become fast enough by then. What made pictures late was how the work met the graphics driver:

- **Nobody waits for the screen.** The driver shows a finished picture with a call that returns at the next refresh, and it makes that call on the thread that also feeds the GPU. While it waited, for up to 31 of 33 ms, the GPU got nothing new. The call is made by a thread of its own now.
- **One thread makes all calls of the driver, another prepares them.** The driver takes about 20 ms for the pictures of a fight. That used to stand in the way of everything else.
- **Pictures begin in time.** The game begins a picture when the third last one has appeared, so a long one is covered by the time the others saved.
- **Meshes that are not in the picture end early.** The corners of the box around a mesh tell, before its vertices are worked out.
- **The game's 356 vertex programs get code of their own**, made on the handheld from the player's disc, in 2 ms each. It needs 41 % of the time that a compiler's code for them needed.
- **Textures are known by what they hold.** One that the game loads again, or to another place, is not sent to the GPU again.
- **The pixel programs are shorter.** What cannot change the picture is left out: a hundred limits that no value reaches, and divisions by one.
- **The light on the walls is in one large texture.** Nearly every wall of a level has its baked light in a small texture of its own, and every change of a texture means another call to the driver. Copies of the small ones lie side by side in a large one now: of some 450 calls in the busiest view, about 100 are left.
- **What a mesh is made of is gathered once** and kept for as long as the game keeps the mesh.
- **Maps are not copied any more, and are read from the card itself.** On these systems a program stands between the games and the card's exFAT partition, and a megabyte on its way through it costs up to 45 ms of the processor's time. The port looks up where a map lies, compares samples, and then reads the partition directly, straight into the game's memory. It never writes there.
- **A checkpoint does not stop the game.** It writes 4 MB to the card. The game does that in the background, but waited for it when its texture cache had no room for the copy, for 150 ms in the middle of a fight. The copy has a place of its own now.
- **Finished pixel programs are kept in a file**, and the list of those that the campaign needs comes with the game.
- **All code stays in memory.** The first explosion of a mission used to stop the picture for 100 ms and more, as the driver's code for it was read from the SD card.

And every mission was visited: the player was put at 380 places in all 14 of them, with the enemies and allies who belong there, for six seconds each. Of 57,212 pictures 56 were late (0.10 %). [The table](README.md#how-fast-is-it) has each mission.

Everything below is the journal of the tests up to December 30, 2026: many experiments with builds that were never published, most of which did not help.

## Cairo Station map cache

On December 24, a player reported a freeze near the first boarding party. The last recorded frame report showed **0.04 fps**. The previous build had carried a Metropolis-specific map filter into the campaign. Loading Cairo Station could duplicate most of a map in the handheld's temporary filesystem, which uses RAM. Both scratch slots now compare incoming pages with the original campaign maps and reuse only byte-for-byte matches. Changed data stays in the temporary cache.

The first three runs loaded the same Normal checkpoint. A fourth test used **the same A500 executable** and started with an empty profile. It played through the Armory into Cairo Station, passed the boarding party and advanced through two further checkpoints. The game kept running for over 12 minutes from launch and returned to the handheld menu on exit. The freeze did not recur in that run. These tests confirm the memory savings. The exact cause of the reported freeze remains open.

The [local log checker](TESTING.md#check-for-a-sustained-slowdown) found **17 consecutive reports below 5 fps** in the original session, from report frame 15,538 through 15,592. The previous report averaged 40.58 fps. The largest reported time in GL calls was 13,387.5 ms per frame. All 114 reports had zero bad material, error and software fallback flags. We found no matching slowdown across 301 reports from the four runs below, including the earlier build.

| Build | Peak map cache | Lowest available RAM | Fight time | Mean fps | Low 5 s | Longest frame interval | Over 33.33 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Previous player (A494) | 245.2 MiB | 168.9 MiB | 60.22 s | 31.06 | 23.95 | 94.28 ms | 627 / 1,870 |
| Cache change (A498) | 11.8 MiB | 398.5 MiB | 65.21 s | 32.36 | 23.52 | 111.45 ms | 570 / 2,110 |
| Cache and [mission selection](TESTING.md#choose-a-campaign-mission) (A500) | 11.8 MiB | 398.0 MiB | 65.23 s | 31.44 | 23.06 | 123.95 ms | 631 / 2,051 |
| New profile through the Armory (A500) | 12.8 MiB | 241.3 MiB | 60.18 s | 33.25 | 26.57 | 86.30 ms | 500 / 2,001 |

Each row covers one process on the same RG CubeXX at 480×360 with reduced detail and effects. We sampled allocated space in the temporary map directory and Linux `MemAvailable` every ten checks across the run, including loading. These are sampled extremes. Frame rates cover the fight alone, measured between returns from the primary display call. The slowest window starts at a frame and ends at the first frame at least five seconds later. A500 still drops below 30 fps.

The fight window uses complete reports between simulation ticks 2,000 and 3,950 on Cairo Station. The renderer counts an initial screen copy before its first display return. We aligned each report with the completed return count and corrected the first and last interval of the three checkpoint samples. The correction changed the A498 mean by 0.02 fps. Both A500 routes still fall below 30 fps at times.

Run `python docs/check_renderer.py` to recalculate the frame statistics from [individual intervals](docs/renderer-gaps.csv). The [results](docs/renderer-results.csv) label the rows `previous`, `cache`, `selector` and `opening` under `cairo`. The memory figures come from separate device samples.

### Where does the A500 renderer wait?

We matched each interval in the [Cairo timing data](docs/renderer-gaps.csv) to the counters at the end of that interval. The graphics thread can wait for another command or for transformed vertices. The table shows mean times in milliseconds. A late interval exceeds 1/30 second.

| Route | Frames | Count | Total | Waiting for commands | Waiting for vertices | Display swap |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Checkpoint | On time | 1,420 | 27.73 | 0.04 | 1.31 | 0.26 |
| Checkpoint | Late | 631 | 40.97 | 2.21 | 6.91 | 0.33 |
| New profile | On time | 1,501 | 26.73 | 0.28 | 2.63 | 0.34 |
| New profile | Late | 500 | 40.11 | 4.07 | 7.14 | 0.32 |

In the new profile run the graphics thread spent an extra 8.30 ms waiting for commands and vertices on late frames. Those frames also had more draws. These differences help prioritize work on command delivery and vertex processing. They cannot tell us how much time changing the scheduling would save.

#### Should the transform worker start large jobs earlier?

The current player wakes its transform worker after four jobs accumulate or when the graphics thread asks for a result. In the fresh-profile fight, 13,323 of 393,216 sampled transform jobs had more than 512 vertices. That is 3.39% of the jobs and 33.07% of their vertices. The checkpoint replay had 12,854 such jobs among 458,752, or 2.80% of jobs and 26.57% of vertices. The samples use the first and last complete large-job counter reports inside each fight. They span 1,618 and 1,582 frame intervals respectively.

The [experimental policy](TESTING.md#test-when-the-vertex-worker-wakes) also signals a sleeping worker as soon as a job above that threshold arrives. The standalone queue check passed with GCC, with Clang's address and undefined behavior sanitizers, and under emulated ARM32 and ARM64. Compiling the public helper into the ARM32 transform worker produced a byte-for-byte match with the experimental worker object. That worker and the original each delivered 500,017 ordered synthetic results on the host and on emulated ARM32. Extra wakeups can cost CPU time.

We replayed the Cairo Station checkpoint on Normal with the same profile, controller sequence, renderer, resolution and sound. The rebuilt A500 executable matched the player byte for byte. We changed only the transform worker object for A504. Times for the two waits are averages across the entire fight.

| Build | Seconds | Mean fps | Low 5 s | P95 ms | Max ms | Command wait ms | Vertex wait ms | Late frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Player (A500) | 65.23 | 31.44 | 23.06 | 46.41 | 123.95 | 0.71 | 3.03 | 631 / 2051 |
| Earlier wake (A504) | 60.20 | 30.92 | 22.84 | 48.52 | 112.41 | 0.84 | 2.99 | 578 / 1861 |

We kept A500 as the player build. On late frames the average wait for vertices went from 6.91 ms to 7.42 ms. The earlier wakeup had a shorter worst pause, but both its mean and five-second low were slightly lower. A504 averaged 269.30 draws per frame against 262.71 for A500, and the fights reached different checkpoints. One run per build cannot isolate a small scheduling effect. Neither held 30 fps throughout the fight.

#### How much memory does one verification buffer save?

On Cairo Station, one shared buffer reduced sampled resident memory for the vertex queue and its verification storage by **2.13 MiB** after 1,048,576 jobs. The two builds used the same checkpoint, controls, 480×360 viewport, sound and original four-job wake policy. Both passed the boarding fight and reached two more checkpoints. Both still dropped below 30 fps.

| Storage | Reserved MiB | Resident MiB | Vertices checked | Differences | Mean fps | Low 5 s | Late frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Per slot (A506) | 61.88 | 11.76 | 106,396 | 0 | 34.51 | 27.30 | 391 / 2,079 |
| Per worker (A508) | 17.05 | 9.63 | 112,262 | 0 | 32.99 | 25.62 | 469 / 1,985 |

The original queue sets aside 1,536 vertices of 120 bytes each for a reference copy in each of 256 slots. The single worker owns a draw's output until it signals completion. A508 copies the reference into one reusable buffer immediately before recalculating the draw. This frees **44.82 MiB of virtual address space**. Many of the original pages were never resident. The [page samples](docs/cairo-pages.csv) use Linux `mincore` on the page-aligned arrays every 262,144 jobs. The table uses the last common sample. It excludes memory elsewhere in the process.

The frame rates cover the fight alone. A508 averaged 255.22 draws per frame against 245.88 for A506. One run of each cannot separate workload variation from the change in storage. We kept A500 as the player build. Run `python docs/check_renderer.py` for the frame statistics and `python -B -m unittest discover -s tools` for the [memory checks](tools/test_cairo_pages.py).

In a separate emulated ARM32 test, each worker processed 8,195 synthetic jobs containing 6,328,198 vertices. We deliberately changed the last reference vertex of the last job. Both workers detected the difference, restored the reference before submitting the result and disabled further asynchronous draws. Neither handheld run reported a mismatch.

### Does Halo 2 hold 30 fps when facing the Cairo Station boarding door?

The new renderer brought busy frames closer to 30 fps on the RG CubeXX. **57% of the matched frames still exceeded 33.33 ms.** Both tests used the same door-facing controls, tracked nearby units by team number, fired the weapon and reached two later checkpoints. Neither recorded a new material during the fight.

| Boarding test | Mean fps | Slowest 1 s / 5 s in fps | Late frames | Longest late streak | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control | 32.01 | 21.78 / 25.30 | 725 of 1,928 | 49 | 71.26 ms |
| Combined renderer | 30.33 | 21.77 / 24.95 | 824 of 1,978 | 28 | 69.70 ms |

The combined run faced the doorway more often (45 of 55 sampled directions after approach, versus 38 of 58 within 30 degrees). It included 802 frames with at least 300 draws, compared with 519 in the control. This difference makes the overall averages difficult to compare.

To compare similar loads, we grouped busy frames by exact draw count and weighted each group by the smaller sample. Across 60 shared draw counts with a total weight of 439, frame time fell from **38.26 to 35.54 ms**, graphics thread CPU time from 34.50 to 31.53 ms, and the late share from 81.39% to 57.11%. Enemies and effects can still vary within a group.

The combined build batches compatible rectangles and reuses graphics state. Its CPU buffer optimization for the bridge never triggered here. Sampled vertex checks found zero differences in either run. These are temporary development builds.

### Can startup preparation and smaller uploads smooth out the boarding fight?

The [Cairo Station tests](docs/cairo-startup.csv) start from the same Normal checkpoint and replay the same inputs with 17 matching player settings. Preparation time covers shader compilation at startup. The remaining columns cover combat. A late interval exceeds one thirtieth of a second.

| Trial | Prepare s | New materials | Mean fps | Low 5 s | P95 ms | Longest ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A500 player | 7.180 | 1 | 31.44 | 23.06 | 46.41 | 123.95 | 631 / 2,051 |
| A510 worker | 7.572 | 3 | 30.64 | 23.65 | 47.25 | 382.75 | 613 / 1,844 |
| A510 repeat | 7.213 | 1 | 31.32 | 24.00 | 46.85 | 139.81 | 610 / 1,887 |
| A516 startup | 7.663 | 0 | 32.61 | 25.56 | 44.60 | 78.67 | 505 / 1,963 |
| A520 uniforms | 7.654 | 0 | 33.14 | 24.06 | 44.18 | 152.02 | 508 / 2,162 |
| A520 repeat | 7.670 | 0 | 31.54 | 24.44 | 47.34 | 83.11 | 521 / 1,899 |

**A510** changes the order of ARM register operations when the vertex worker writes four results. The worker shrank from 10,276 to 3,412 bytes. All 327,680 synthetic vertices matched the player. The new worker also passed the 8,195-job queue test. The first run encountered two new materials in interval 1,032, which lasted 382.75 ms. Its repeat never encountered that pair. This variation makes the cause of the full pause uncertain.

**A516** restores the A500 worker and prepares four additional materials before play. Two had appeared in earlier Cairo runs. The remaining pair came from the long A510 interval. The original renderer matched A500 byte for byte before we expanded its list from 84 to 88.

**A520** keeps those 88 materials and [reuses adjacent uniform data](TESTING.md#check-repeated-shader-data) within each batch. Only the first draw in a run of identical 992-byte ranges needs a fresh binding. Each skipped range saves a 1,024-byte upload slot. The first run skipped 119,848 of 458,739 ranges (26.13%) between frames 2,648 and 4,416. Its repeat skipped 109,298 of 458,778 ranges (23.82%) between frames 2,860 and 4,550. We use differences between [complete counter samples](docs/cairo-uniforms.csv) inside each fight.

The [draw measurements](docs/cairo-draws.csv) record counts between primary display returns. Time spent waiting for commands, waiting for vertices and making GL calls is measured in microseconds. Graphics thread CPU time can overlap those stages. Run `python tools/test_cairo_uploads.py` to match the counters to the [frame intervals](docs/renderer-gaps.csv). The result labels are `selector`, `swap`, `swap_repeat`, `prepared_cairo`, `uniforms` and `uniforms_repeat`.

All three runs with 88 prepared materials recorded zero new materials during the fight. The two A520 runs omitted about a quarter of the uniform uploads in the measured spans. Their five-second lows were both below A516. The battles reached different checkpoints and the draw counts varied. We kept A500 as the player build. Sustained 30 fps remains open.

### How fast is texture conversion during the Cairo fight?

Two experimental builds kept A516's 88 startup materials, A500's worker and the original 480×360 rendering settings. The **A524** build converts groups of 16 color channels into bytes with NEON. **A528** also decodes eligible DXT1, DXT3 and DXT5 blocks directly into RGBA bytes. It uses the original path for volume textures and unsupported layouts. Neither build uses A520's uniform compaction.

| Trial | Prepare s | New materials | Mean fps | Low 5 s | P95 ms | Longest ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A524 conversion | 8.012 | 0 | 34.67 | 26.78 | 41.53 | 78.57 | 406 / 2,086 |
| A528 blocks | 7.645 | 0 | 30.86 | 23.87 | 47.63 | 80.04 | 597 / 1,858 |

The first run averaged 242.75 submitted draws per frame during combat and the second averaged 277.61. The second run averaged 319.44 draws per frame in its slowest five seconds. The frame data covers entire fights, including time when no new texture needed conversion. It cannot isolate the cost of decoding. Neither build sustained 30 fps.

Both experiments compared samples to the previous implementation on the handheld. The last [A524 counter](docs/cairo-rgba.csv) recorded 3,006 channel comparisons through 113,259,148 converted channels. A528 sampled the first 12 compressed levels and then every 37th. Its last [block counter](docs/cairo-blocks.csv) recorded 342,024 pixels across 62 checked levels out of 1,856 levels. All samples matched. The counters include loading and stop at the last reported threshold. They cover different units.

The [standalone tests](TESTING.md#test-texture-conversion) cover color rounding, partial blocks, transparent pixels and buffer lengths. A separate comparison with the port's decoder matched 3,737,910 pixels across 12,288 synthetic images on the host and emulated ARM32 and ARM64. Run `python docs/check_renderer.py` to recalculate the `rgba` and `blocks` rows.

### Can the graphics thread use time spent waiting for vertices?

We tested two changes to A524 at the same Cairo checkpoint. **A532** hands off a finished list of six or more draws when the next native draw is still waiting for its vertices. **A536** also hands off a finished list when the command queue empties. Both leave open visibility queries alone. They keep the same 480×360 image settings, controller inputs, sound, startup materials and save. We repeated A524 between these trials and ran A536 twice.

| Trial | Prepare s | New materials | Mean fps | Low 5 s | P95 ms | Longest ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A532 early lists | 7.987 | 0 | 34.25 | 26.72 | 41.18 | 88.57 | 419 / 2,062 |
| A524 repeat | 7.654 | 0 | 31.10 | 24.84 | 45.67 | 68.81 | 635 / 1,872 |
| A536 plus idle queue | 7.637 | 0 | 31.67 | 25.90 | 43.70 | 73.98 | 530 / 1,906 |
| A536 repeat | 7.682 | 0 | 31.04 | 25.32 | 45.26 | 95.92 | 571 / 1,868 |

During 1,553 intervals between complete [A532 counter samples](docs/cairo-overlap.csv), the renderer found 12,288 draws waiting for vertices. It submitted 7,297 earlier lists, covering 186,955 draws. In 7,061 of those cases the vertices were ready when submission returned. That tells us how often the tasks overlapped. The cost of splitting a list still counts toward the frame.

#### Comparing fights with similar draw counts

The two A524 runs had 74 and 1,041 frames with at least 280 draws. Comparing their averages alone can make the same binary look faster or slower. Run `python tools/cairo_load.py rgba overlap rgba_repeat overlap_idle overlap_idle_repeat` from the repository root to compare their [frame times](docs/renderer-gaps.csv) and [graphics counters](docs/cairo-draws.csv) at the same mix of draw counts.

For each exact draw count shared by all five runs, the tool takes the mean of **all** matching frames in each run. It weights those means by the smallest number of frames at that count across the runs. A count that occurs 8, 12, 6, 10 and 9 times gets a weight of 6 in each run. The table reports milliseconds per frame. The CPU column overlaps the graphics work. A late frame takes longer than 1/30 second.

| Trial | Interval | Command wait | Vertex wait | Graphics calls and setup | Graphics CPU | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A524 | 32.55 | 1.08 | 4.63 | 15.58 | 26.19 | 38.88% |
| A532 | 32.58 | 3.31 | 1.24 | 16.87 | 26.95 | 39.52% |
| A524 repeat | 32.55 | 1.11 | 4.03 | 15.75 | 26.82 | 37.28% |
| A536 | 32.20 | 2.74 | 1.06 | 17.25 | 27.30 | 29.78% |
| A536 repeat | 32.46 | 2.11 | 1.18 | 17.54 | 27.88 | 29.02% |

The total weight is 400, with 257.37 draws per frame. Both A536 trials had fewer late frames at this mix. Vertex waits dropped by about 3 ms while time in graphics calls and setup rose. At 280 or more draws the total weight shrinks to 66 and A536 varies from 27.26% to 48.54% late. Both full A536 runs still fell below 26 fps for five seconds. **We kept the existing player build.**

The [idle queue counters](docs/cairo-idle.csv) include startup and loading. Use `python -B -m unittest discover -s tools` to check the counter sequences and the draw weighting. Add `--min-draws 280` to narrow the comparison. Matching the draw count leaves differences in vertex count, effects, game logic and enemy behavior. The full fight and the slowest continuous five seconds remain the tests for a steady 30 fps.

### Does waking the graphics thread sooner help in Cairo Station?

The A536 graphics thread can submit a finished list while it waits for another command. If it still has no work, it sleeps. We compared a signal after four queued commands (A540) with the usual twelve (A542). Both builds signal immediately for screen copies, query results and producer waits. Both kept A536's other settings and added the same clocks.

| Trial | Prepare s | New materials | Mean fps | Low 5 s | P95 ms | Longest ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A540 four | 7.899 | 0 | 33.10 | 25.59 | 42.07 | 93.53 | 401 / 1,991 |
| A542 twelve | 7.654 | 0 | 32.65 | 26.63 | 43.34 | 82.66 | 462 / 1,967 |

The [sleep counters](docs/cairo-wakes.csv) cover the same fight intervals as the table above. Times are milliseconds per frame, including frames with zero waits. **Empty** runs from the start of the wait until the first command arrives. **Batch** runs from there to the signal. **Return** covers the time until the graphics thread reacquires its lock. If the producer requests an immediate wake with no new command, the empty period ends at that signal.

| Commands | Frames | Sleeps | Signals | Empty ms | Batch ms | Return ms |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 1,991 | 4,069 | 4,069 | 0.829 | 0.537 | 0.072 |
| 12 | 1,967 | 1,532 | 1,532 | 0.748 | 0.606 | 0.106 |

On late frames, the **CPU over** column counts how often the graphics thread itself used more than 1/30 second of CPU time. The CPU clock also covers work outside the draw calls. The wall clock keeps running during waits, and the thread clock excludes time asleep. These times should be read separately.

| Commands | Late frames | CPU over | Graphics CPU ms | Empty ms | Batch ms | Return ms |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 401 | 63 | 30.433 | 2.964 | 1.532 | 0.284 |
| 12 | 462 | 79 | 31.003 | 2.484 | 1.711 | 0.348 |

Run `python tools/cairo_load.py wake_four wake_twelve` to compare both fights at matching draw counts. At 262.24 draws per frame with a total weight of 1148, the four-command trial averaged 31.27 ms with 24.82% late. The twelve-command trial averaged 31.73 ms with 28.97% late. The [counter tests](tools/test_cairo_wakes.py) check the three parts against the original command wait for every interval.

The four-command run needed 2.66 times as many wake-ups in a fight of similar duration. It spent 0.069 ms less per frame waiting for a batch, but the longer wait for the first command offset most of that difference. The slowest five seconds were 1.04 fps slower with four commands. We kept the existing twelve-command setting. Both trials still dropped below 30 fps.

## What has been checked against the latest upstream changes?

### Can the CubeXX use the new mobile shaders?

[Upstream PR 2420](https://github.com/kirklandsig/halo2-decompiled/pull/2420) adds a lighter Vulkan shader path. The H700 port uses OpenGL ES and already delegates filtering, blending and much of the depth work to the GPU. To see how the generated work compares, we used 49 ordinary 2D material descriptions out of 94 distinct records from six runs. This excludes cube, volume, shadow and more complex texture modes. The comparison uses standard depth behavior for the original upstream path and hardware depth for the two mobile paths.

| Shader generator | Total SPIR-V instructions | Instructions inside functions | Relaxed precision annotations |
| --- | ---: | ---: | ---: |
| Upstream standard | 242,239 | 186,638 | 0 |
| Upstream mobile | 31,719 | 17,224 | 10,398 |
| H700 before OpenGL ES translation | 28,239 | 21,732 | 0 |

The counts sum the 49 fragment programs once each. The function column excludes declarations, parameters, labels and function ends. Static counts cannot predict the GPU time or establish equal image quality. Both upstream generators produced identical binaries across emulated ARM32 and ARM64 for each of 98 fragment and two vertex programs. All passed Vulkan 1.1 validation. The H700 generator's optional color setting added 6,815 relaxed precision annotations. Removing those annotations left identical words, and alpha-tested programs were unchanged. The player settings stayed the same.

The [upstream revision](https://github.com/kirklandsig/halo2-decompiled/commit/728c6c848e99f3aad3acb8e2ec29199d81b70ab1) also passed 20 of 20 ARM64 vertex checks. ARM32 passed 16 of 19 by default and 19 of 19 in each of the two controls described below.

### Vertex precision checks

We ran the upstream [vertex program checks at f82f2d49](https://github.com/kirklandsig/halo2-decompiled/commit/f82f2d49d8da1c8342363e94be396f40357b16cb) on December 25. Each run used emulation and a separate graphics test harness. These checks cover vertex math. They do not measure game performance.

| Execution mode | Checks passed | Checks failed |
| --- | ---: | ---: |
| ARM64 | 20 | 0 |
| ARM32 with NEON, default scalar settings | 16 | 3 |
| ARM32 with NEON and scalar flush to zero | 19 | 0 |
| ARM32 with scalar VFPv4, default scalar settings | 19 | 0 |

The ARM64 test generated 8,000 programs and processed 51,919 blocks without a vertex difference. In the default ARM32 run, 257 of 389 unequal output words in the row comparison were tiny values or zero. Some other outputs differed by more, including 0 versus 1. Both ARM32 control runs passed. We left the player settings unchanged. [Upstream PR 2409](https://github.com/kirklandsig/halo2-decompiled/pull/2409) also touches ARM rounding in vehicle ground contact. The bridge measurements use the earlier game revision.

We reviewed [the December 25 native port update](https://github.com/kirklandsig/halo2-decompiled/pull/2407) through [73ad9ad8](https://github.com/kirklandsig/halo2-decompiled/commit/73ad9ad86ae74432f4d74e26b71e8624340ae6c2). It separates vertex stream handling from other drawing code, changes the ARM build script and updates Linux gamepad support. The timing comparisons here use the earlier ARM32 campaign code. The new upstream revision has yet to run on this handheld.

The [33 commits through 44f9be85](https://github.com/kirklandsig/halo2-decompiled/compare/d3421231733fddd9f248253a838fb4910f55ceaf...44f9be852f25e37cdcc32962977a1388136a43a7) include Apple Silicon support, [ARM64 vertex math](https://github.com/kirklandsig/halo2-decompiled/commit/8484ddf9), Vulkan and runtime changes. We reviewed the changed files. These commits have yet to run on the CubeXX. The Metropolis comparisons below keep the same ARM32 campaign revision.

[Four more commits through dee4afab](https://github.com/kirklandsig/halo2-decompiled/compare/7a267f2fc588195c357092d58e8aa8307735ac5b...dee4afab150cc08869e6de0f38d65aa2edd326e1) changed how map writes reach storage. A background thread now flushes unbuffered files. A failed flush can surface on the write that would mark the map complete.

We retested the handheld map cache with this version's file and save code. On the host and under emulated ARM32 and ARM64, each run passed 24 synchronous error cases and six background failures. The background tests covered the original file path and both temporary map paths. They simulated a failed flush using a shared file descriptor and a separate descriptor. In all six cases the next write reported the error and wrote zero bytes. The following retry succeeded. The tests used simulated storage calls. Both ARM targets also passed the slow-frame reporting checks and matched the 38 exported symbols of the unmodified file and save objects.

The on-device Cairo measurements above still use A500's runtime. These component tests leave full integration and a campaign save and reload on hardware open.

[Four upstream commits through 7a267f2f](https://github.com/kirklandsig/halo2-decompiled/compare/b5f5d91cb0f9f81162a5413e2671110b141c86b1...7a267f2fc588195c357092d58e8aa8307735ac5b) moved save operations into a separate source file. We adapted the map cache to share the extended file record with both modules and keep save paths out of the map cache. The original and adapted file and save objects exported the same 38 symbols on both Linux ARM targets. We left the upstream save implementation unchanged.

The updated slow-frame tests passed under emulated ARM32 and ARM64. The write and flush callbacks passed 24 simulated cases per target and on x86-64. The cases included disk-full, read-only and I/O failures. These checks cover individual components. The campaign runs above still use the A500 runtime.

We checked the Linux heap allocator again after [six upstream commits through b5f5d91c](https://github.com/kirklandsig/halo2-decompiled/compare/badd2e02be3156860ed131a9d477e40e77f2f325...b5f5d91cb0f9f81162a5413e2671110b141c86b1) added Android support. For each revision we compiled `port/compat/not_x86/low_memory.c` with Clang 22, `-O3 -mcpu=cortex-a53 -fno-builtin -DPORT_LOW_HEAP` and the Linux target's own headers. The two ARM32 objects matched byte for byte at 3,176 bytes. Both ARM64 objects matched at 4,968 bytes. This comparison covers the Linux heap code alone. The Android app uses a separate allocation path.

On December 24 we tested parts of [upstream badd2e02](https://github.com/kirklandsig/halo2-decompiled/commit/badd2e02be3156860ed131a9d477e40e77f2f325) separately from the A500 player. The [slow-frame diagnostics](https://github.com/kirklandsig/halo2-decompiled/commit/37d2d46a) passed all 16 upstream checks on each of emulated ARM32 and ARM64. The handheld uses a different renderer. Its existing logs use the periodic GPU reports described above.

The [file changes](https://github.com/kirklandsig/halo2-decompiled/commit/7bf23f39) compiled with the two handheld cache slots on both ARM targets. The adapted file object kept all 28 public symbols on each target. We then exercised the write and flush routines with simulated storage callbacks. All 24 cases passed on x86-64 and on each emulated ARM target. After a failed flush, the next unbuffered write returned an error and wrote zero bytes. This keeps that write from marking an incomplete map copy ready.

The tests used synthetic data. They did not include an actual power cut or a campaign run on the newer revision. Keep the handheld powered off when changing cards.

## Can the ARM64 build run the menu?

On December 24 we tested a separate 64-bit Linux build against [upstream fce3866](https://github.com/kirklandsig/halo2-decompiled/commit/fce3866ce789297354a493b064fc4124fce19f5e). This used OpenGL ES on the same RG CubeXX with a 480×360 viewport. The campaign measurements above use the 32-bit player.

| ARM64 menu test | Materials prepared at startup | Materials seen by the final report | Failed materials | GL errors |
| --- | ---: | ---: | ---: | ---: |
| Initial build | 84 | 115 | 6 | 6 |
| Smaller heap allocation classes | 84 | 115 | 6 | 5 |
| Detach shader objects after linking | 84 | 115 | 6 | 6 |
| Compile on demand | 0 | 31 | 0 | 0 |

All three runs with startup preparation first failed at material 110, reporting `GL_OUT_OF_MEMORY` during program linking. Reducing allocation sizes or detaching the shader objects after linking left the failure in place. These observations do not establish a device limit.

Compiling on demand completed profile selection and a controller exit without any reported graphics errors or software fallback. Its last menu report averaged 4.23 fps. The test exercised 31 materials.

On December 25 the same on-demand ARM64 build reached **Cairo Station gameplay** from a private checkpoint. A capture shows the first-person view and HUD. The last complete graphics report counted 100 materials, zero failed materials, zero GL errors and no software fallback. The memory guard stopped the test when available RAM fell below 125,000 KiB. The menu returned normally. We could not verify the full boarding fight, so this run is excluded from the campaign timing tables. The 32-bit build remains the tester version.

## How much did combat frame times improve?

On December 24, the **combined** build averaged **22.37 fps** while driving the Scorpion toward the first Metropolis roadblock, up from **17.87 fps**. The slowest five seconds improved from 15.18 to 20.57 fps. The longest pause fell from 469 to 74 ms. Even so, **530 of 539 intervals** ran over budget for 30 fps.

We used the same [game revision](https://github.com/kirklandsig/halo2-decompiled/commit/6f2a777c18b306d80a09c280986099bd4c818baf), Normal difficulty, sound, 480×360 viewport and automated inputs on Knulli. A separate test profile enters the mission directly. The **approach** measures driving under fire. The **tank** window includes that approach and a longer stretch firing at the obstacle. Count the two windows separately because they overlap.

### Can Halo 2 hold 30 fps in the first Delta Halo battle?

#### Does the first firefight stay above 30 fps while facing the ruins?

**Frames still run late.** Climb from the landing, take the left hairpin, then walk straight until the ramp and the upper openings come into view. Look for incoming plasma fire at the entrance. The climb itself is lighter.

| RG CubeXX test | Fights | Combat fps | Late frames | Slowest 5 s (fps) | Facing entrance (fps) | Late while facing entrance | Slowest 60 facing entrance (fps) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1311 Indexed draw | 9 | 32.00 | 917 of 3,333 | 29.25 | 30.77 | 157 of 444 | 28.34 |
| A1325 Reuse materials with a verified palette | 9 | 34.96 | 602 of 3,987 | 30.19 | 33.87 | 102 of 528 | 29.56 |
| A1329 Shorter pause at the wall, same renderer as A1325 | 4 | 35.83 | 187 of 1,340 | 32.83 | 34.30 | 97 of 441 | 30.64 |
| A1347 Same route as A1329, refreshed index storage | 9 | 34.70 | 654 of 4,057 | 30.65 | 33.67 | 423 of 2,018 | 27.11 |
| A1349 Smaller batches while waiting for vertices | 3 + 1 partial | 33.28 | 263 of 1,155 | 30.92 | 33.09 | 160 of 634 | 29.42 |
| A1434 Skip resource searches in unused memory regions | 9 | 32.66 | 671 of 2,908 | 28.57 | 31.02 | 370 of 1,137 | 26.12 |
| A1436 Repeat A1434 after cooling at the menu | 11 | 32.71 | 893 of 3,736 | 29.03 | 30.79 | 552 of 1,596 | 27.10 |
| A1527 Group vertex work and command notifications | 6 | 34.77 | 415 of 2,583 | 31.68 | 35.36 | 189 of 1,222 | 29.18 |

The combat clock runs from the courtyard crossing until the last active sample in each attempt. The entrance column includes only intervals between two camera samples near the ramp that both point within 20 degrees of the entrance horizontally, with a vertical aim component no greater than 0.25 in magnitude. Captures confirm enemies and incoming fire in that view. The camera check cannot guarantee a clear line of sight on every frame. The figures include capture time. The 60-frame windows stay inside one uninterrupted view.

**How close is the newer build in a busy view?** A1527 brought the newer vertex and command workers to the same climb and left turn. The camera faced the entrance for 1,222 frames, but only 174 contained at least 160 draws. Those 174 frames averaged 30.64 fps, with 61 late. The slowest uninterrupted 60 frames facing the entrance averaged 29.18 fps, with 28 late and no overlap with screenshots.

A1434 had 941 frames with at least 160 draws while facing the entrance. That difference helps explain the higher overall average in A1527. Grouping by ten draws and excluding screenshots gave a common weight of 173 busy frames. Mean frame times were 31.19 ms in A1434, 31.67 ms in A1436 and 32.60 ms in A1527. When we also matched position, camera direction within ten-degree bins and enemy counts, the common weight fell to six frames. That is too little to establish a speedup.

**How steady is the first fight with the whole entrance in view?** Two runs of the same executable produced similar dips. In A1434, the slowest uninterrupted 60 frames outside screen captures averaged **28.54 fps** with 37 late. A1436 averaged **28.59 fps** over its slowest 60 outside captures with 33 late. Both runs showed enemies firing from the ramp and lower entrance as the player's shields dropped. The clock stops at a break in player control. Death screens and checkpoint reloads do not join two attempts into one stretch.

For frames with at least 160 draws while facing the entrance, A1434 averaged 30.47 fps with 339 of 941 frames late. A1436 averaged 30.31 fps with 512 of 1,344 late. The CPU cooling indicator was active in five readings during A1434 and one during A1436. The reported CPU and GPU clocks were unchanged at those readings. These measurements cannot isolate a temperature effect.

**Did skipping unnecessary resource searches help?** A1434 added a check for memory regions that have never held a registered graphics resource. We compared 162 frames per run at matching draw counts of 160 or more, looking toward the entrance and excluding captures. Average frame time was 33.63 ms in A1349, 31.53 ms in A1434 and 32.01 ms in A1436. Once we also matched position, view angle and nearby enemy counts, there was no group shared by all three runs. The lower times warrant further testing before changing the player build.

A1349 reached the battle after the climb, sharp left and straight walk to the ruins. The climb alone averaged 45.29 fps. We saw an enemy at the foot of the ramp, fire from the entrance and a second attacker on the right. The three complete fights covered 1,135 frames at 33.31 fps with 257 late. The recording ended 20 frames into another fight, with six late. The table includes those frames.

Facing the entrance, **82 of 174 frames with at least 160 draws ran late**. Excluding screen captures, 77 of 168 frames ran late at 29.64 fps. Across all loads outside captures, the slowest 60 consecutive entrance frames averaged 29.56 fps with 27 late. The longest streak was seven late frames.

A1349 submitted smaller groups of queued draws while the CPU prepared vertices. It recorded 9,172 extra submissions by the last report. All 178,791 sampled vertex checks matched. We compared A1347 and A1349 outside captures by draw count, position, camera angle, nearby enemies and enemies ahead. The 26 shared groups had a combined weight of 371 frames using the smaller count in each group. Frame time rose from 28.90 to 29.33 ms and the late share from 16.4% to 21.1%. This test gave us no reason to ship the change.

A1347 spent **59.93 seconds facing the entrance**. The view included incoming fire from the balcony and enemies near the ramp. The slowest uninterrupted 60 frames averaged 27.11 fps with 31 late. Thirteen of those frames overlapped a screenshot capture. Keeping only continuous stretches outside captures, the slowest 60 averaged 30.33 fps with 23 late. Nine consecutive frames still missed the deadline during the fight.

The entrance view averaged **30.04 fps** on the 423 frames with at least 160 draws, with 170 late. Excluding captures left 385 of those frames at 30.91 fps, with 143 late. A1329 had only 56 frames at that load. Different enemies, effects and time spent in view make the two runs hard to compare. On A1347, the first climb alone averaged 44.70 fps. All nine fights are in the table. All 227,252 sampled vertex comparisons matched. One thermal sample showed CPU cooling active.

The A1329 route spent **12.86 seconds** facing the entrance across four fights. Its slowest continuous 60 frames there averaged 30.64 fps, yet 21 missed the deadline. Among the 56 frames in that view with at least 160 draw calls, 28 were late and the average was 28.40 fps. Those frames came from several bursts.

A1325 used the original route. It averaged 144 draws per combat frame compared with 160 in A1311. After excluding captures and matching groups of ten draw counts at 160 or above, mean frame time fell from 31.33 to 29.32 ms across a common weight of 978 frames. The comparison cannot control for every enemy or effect. A1329 changed the test controller, so its higher average does not establish another renderer improvement. All three used 128 preloaded materials. The installed build is unchanged.

#### Did the large draw at the ruins cause the long stalls?

It explains one kind of stall. At 480 x 360 on the original RG CubeXX, the control had a burst of **27 consecutive frames above 66.67 ms** away from screen captures. The revised builds had isolated frames that slow, with no consecutive pair. **None held 30 fps throughout combat.** These are development tests. The installed build has not changed.

| Test | Fights | Live combat | Mean fps | Late frames | Longest late streak | Slowest 5 s (fps) | 99th percentile | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1305 control | 4 | 48.97 s | 30.34 | 528 of 1,486 | 27 | 24.78 | 72.40 ms | 85.86 ms |
| A1309 CPU buffer | 3 | 40.81 s | 31.02 | 423 of 1,266 | 14 | 27.58 | 56.38 ms | 71.60 ms |
| A1313 repeat of A1309 | 9 | 129.22 s | 33.85 | 915 of 4,374 | 26 | 28.52 | 53.84 ms | 90.08 ms |
| A1311 indexed draw | 9 | 104.17 s | 32.00 | 917 of 3,333 | 15 | 29.25 | 53.43 ms | 96.68 ms |

From the landing, climb the hill, turn sharply left and continue straight until the courtyard fight comes into view. We counted every displayed interval during live combat, including short attempts and screen captures. Deaths and reloads separate attempts. A frame is late above 1/30 second. Five-second windows stay within one fight.

**What changed?** The same 1,421 vertices supply 5,376 corners. The original fallback read vertices back from a mapped graphics buffer to assemble the quads. A1309 and A1313 kept them in ordinary CPU memory until upload. A1311 also let the renderer reuse each vertex by index. It checked all 832 indexed lists through the last report, covering 4,472,832 corners. All checks passed. Resolution and effects stayed the same.

**How much time did that save?** In a separate diagnostic run, A1307, submitting the expanded draw averaged 29.68 ms across three regularly sampled calls in combat. A1313 took 6.98 ms for submission plus 1.00 ms for expansion across four such calls. We excluded extra samples triggered by slow calls. Across the entire run, including loading, submission averaged 30.06 ms in A1307, 5.99 ms in A1309 and 6.78 ms in A1313. These timings cover one draw within a frame.

**Which version should we use?** The fights differ. Near the ruins we matched camera angles, firing state and draw counts in groups of ten, excluding captures. Fourteen groups appeared in all four tests. Weighting each by its smallest sample gave mean frame times of 34.99 ms for the control, 31.42 and 32.33 ms for the CPU buffer, and 32.86 ms for the indexed draw. That small overlap supports keeping the CPU buffer for further testing. It leaves the choice between expansion and indexing open.

#### Do eight more native vertex programs keep the courtyard at 30 fps?

**No.** The same executable averaged between 29.22 and 31.32 fps in three runs on an original RG CubeXX at 480 x 360. The slowest five seconds ranged from 11.79 to 26.98 fps. Even the longest stretch without a late frame lasted just 1.20 seconds.

| Test | Fights | Live combat | Mean fps | Late frames | Longest late streak | Slowest 5 s (fps) | 99th percentile | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1289 | 7 | 87.27 s | 29.65 | 1,124 of 2,588 | 66 | 25.56 | 54.74 ms | 88.98 ms |
| A1295 | 7 | 73.70 s | 29.22 | 579 of 2,154 | 58 | 11.79 | 93.01 ms | 112.32 ms |
| A1297 | 9 | 114.96 s | 31.32 | 1,107 of 3,601 | 18 | 26.98 | 56.97 ms | 90.06 ms |
| A1299 | 9 | 96.06 s | 30.81 | 1,035 of 2,960 | 39 | 24.29 | 74.82 ms | 96.29 ms |

A1289 is the control. The route climbs the hill, turns sharply left and goes straight into the courtyard. We counted every displayed frame between the live combat markers, including short attempts and screen captures. We kept separate fights apart and excluded deaths and reloads. A frame is late if it takes more than 1/30 second. A1297 and A1299 included extra CPU readings once a second during part of the fight.

**Where did it help?** Near the ruins we grouped frames by camera direction, firing state and draw count, excluding screen captures. Eight groups overlapped across all four runs. Weighting each by its smallest sample gave 30 frames per test. Mean frame time in that small comparison fell from 41.51 ms in A1289 to 36.88, 35.07 and 38.29 ms. The graphics thread waited 10.78, 6.98, 3.98 and 5.85 ms for commands respectively. Enemy positions and timing varied between fights.

**Where did it stall?** During the slowest 60 frames of A1295, the graphics thread waited 53.75 ms per frame for commands and used 25.76 ms of CPU time. The simulation advanced two ticks per displayed frame but managed only 23.26 ticks per second between the recorded positions. A separate stretch of 34 consecutive late frames averaged 84.11 ms with no screen capture. A1297 did not reproduce the sustained slowdown. A1299 had a shorter stretch of nine frames with two simulation ticks per frame. They averaged 76.85 ms, including 55.62 ms waiting for commands, with no capture in progress.

A1291 recorded 1,415 live combat frames with CPU sampling enabled. The slowest 60 consecutive frames averaged **42.07 ms**. The game thread used **38.00 ms** of CPU time per frame, including 15.18 ms before the first draw. It exceeded 33.33 ms on 49 of the 60 frames. In parallel, the graphics thread used 26.36 ms and spent 12.39 ms waiting for commands. About 10 ms of the wait came before the first draw. We excluded this profiling run from the speed comparison.

The game thread still interpreted some vertex programs one instruction at a time. In five complete reporting intervals during A1289 combat, only 8,949 of 1,143,382 groups processed on that thread used native ARM code. The count excludes work already assigned to vertex workers.

A1293 recorded ten programs missing from the native set. Eight accounted for all 4.34 million groups in the capture, including 1.74 million within complete combat intervals. Two of those programs accounted for 80% of the combat sample. We compiled the eight active programs for ARM, keeping all 120 existing programs and the interpreter fallback. All 34,560 output checks against the interpreter passed on emulated ARM. All 227 changed inputs fell back as expected.

Through the final reports the worker compared 195,383 results in A1295, 198,849 in A1297 and 187,889 in A1299. All matched. The separate game-thread counters did not report a complete interval inside combat in these runs, so we cannot give a native coverage percentage for that part of the fight.

#### What happens when the courtyard slows down?

For A1301 we started the climb once the player was alive and the mission had reached tick 30. The older route waited for a fixed time after launch, so one run began moving at tick 544. We used the same turn and approach to the fight. This run included CPU sampling and a different start trigger, so it is separate from the speed comparison.

Of 2,789 combat frames, 887 missed the deadline. The slowest five seconds averaged 18.17 fps. Across three stretches totaling 42 frames with two simulation ticks per frame and no screen captures, each frame took **82.48 ms** on average. The game thread used 79.58 ms of CPU time, split between 16.63 ms before the first draw and 62.95 ms from there onward. The graphics thread spent 57.02 ms waiting for commands in parallel.

Samples put about **25.7 ms per frame** in `port_assemble`, concentrated in the loop that converts four corners into two triangles. Another 20.4 ms fell outside the executable and could not be assigned to a specific function. These are estimates from sampling. They do not tell us how much time a rewrite would save.

#### Does reusing texture palettes help?

**The first test with palette reuse averaged 30.34 fps across eight courtyard fights. The follow-up averaged 29.65 fps across seven.** The slowest five seconds averaged 25.38 and 25.56 fps respectively. A1289 missed 66 deadlines in a row even after excluding screen captures.

| Courtyard test | Time | Mean fps | Late frames | Longest late streak | 99th percentile | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1283 Preloaded materials | 98.21 s | 29.49 | 1,378 of 2,896 | 23 | 55.02 ms | 70.97 ms |
| A1285 Upload timing enabled | 87.32 s | 28.66 | 1,312 of 2,503 | 43 | 58.82 ms | 92.19 ms |
| A1287 Reuse texture versions | 93.60 s | 30.34 | 1,122 of 2,840 | 43 | 56.09 ms | 68.97 ms |
| A1289 Reuse plus one startup material | 87.27 s | 29.65 | 1,124 of 2,588 | 66 | 54.74 ms | 88.98 ms |

We used the same route, graphics settings and audio. We timed the courtyard fight while the player was alive, excluding deaths and reloads. A1283 is the baseline. A1285 recorded extra timings. A1287 enabled texture reuse. A1289 kept reuse and prepared one additional material at startup. Checkpoints, enemies and camera angles vary between fights.

A texture can keep the same image data while switching between color palettes. The renderer was discarding the previous version on each switch. In A1285, **18,886 of 18,901 indexed texture uploads** in the fight matched one of the eight most recent distinct versions in our tracking list. We compared every byte for versions up to 32 KiB, including the palette. Two larger uploads counted as misses. Uploading those repeats took an average of **5.95 ms per frame**. That includes time spent finishing queued draws and can overlap work on the game thread.

The reuse build keeps up to 16 alternate versions within the existing texture budget. It checks the layout, image data and entire palette before reusing a version. Through their final reports, A1287 recorded 34,003 reuses and A1289 recorded 27,430. All 783 additional byte checks in A1287 and 680 in A1289 passed. The player release is unchanged.

In A1283, 11 complete five-second reports inside the fight covered 1,646 frames and 13,124 uploads. In A1287, 11 such reports covered 1,648 frames and 254 uploads. That is **7.97 down to 0.15 uploads per frame**. Across 12 full reports in A1289 we saw 2,189 uploads in 1,796 frames, or **1.22 uploads per frame**. The same measure was already 0.05 for Cairo boarding and 0.09 to 0.10 on the two Metropolis drives. We have no evidence of a similar saving there.

**Did the same view get faster?** We compared the first three builds near the same spot in the courtyard. We excluded captures and quick camera turns, then grouped frames by aim direction in 15-degree steps, trigger state and draw count in steps of ten. Each group had the weight of its smallest sample. Only 22 groups overlapped, with a total weight of 145. In that smaller comparison, the graphics thread used 26.0 ms per frame in A1283 and 24.0 ms in A1287. The display intervals were 35.26 and 35.52 ms, respectively. We can confirm the reduction in uploads, but these samples don't establish a speedup for the same view.

The climb had a **393 ms hitch** in A1287, outside the courtyard measurement. It coincided with first use of a material missing from the 127 prepared at startup. The same material first appeared outside the opening climb in A1281 and A1285. A1289 prepared that material at startup. Preparation took 17.24 seconds, up from 17.02 seconds. The first climb had no new material compilations and its longest frame was 65.18 ms. We have one repeat so far.

#### How did the original two builds handle this route?

**The first five courtyard fights averaged 30.10 fps. The fourth fell to 27.42 fps and missed 43 deadlines in a row.** With 17 more materials prepared at startup, the worst frame on the climb fell from 430.90 ms to 73.57 ms. The eight courtyard fights on that build averaged **29.49 fps**.

Climb from the landing, take the sharp left and walk straight until the first firefight comes into view in front of the ruins. We used the same gamepad script, Normal difficulty, 480 x 360 renderer and stereo audio on the RG CubeXX in both tests.

| Courtyard test | Time | Mean fps | Late frames | Longest late streak | 99th percentile | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1281 Five attempts | 60.57 s | 30.10 | 699 of 1,823 | 43 | 57.83 ms | 101.78 ms |
| A1283 Eight attempts | 98.21 s | 29.49 | 1,378 of 2,896 | 23 | 55.02 ms | 70.97 ms |

We start each measurement at the open crossing and stop at the last live sample before death or the end of the test. Each attempt has its own clock. We count every frame interval over 1/30 second as late. Death camera, reloads and the climb are outside the table. A1283 reloaded at a checkpoint closer to the fight. The last attempt ended when the timer expired. The two builds faced different waves and camera angles, so the overall averages alone cannot establish a change in combat speed.

Screen captures confirmed the open ruins, incoming plasma and shield damage. The table includes screenshot time. Excluding the capture intervals still leaves 619 of 1,719 frames late in A1281 and 1,214 of 2,696 late in A1283. We discarded earlier routes that stopped behind a rock or continued to the shoreline.

#### Did preparing more materials reduce the stutter on the climb?

**All nine frames over 80 ms on the first climb in A1281 coincided with new material use. A1283 had none.** Across the climb and hairpin, the slowest five seconds rose from 24.28 to 30.29 fps. A1283 still missed 141 of 1,206 frame deadlines there, compared with 184 of 1,209 in A1281.

We collected 17 material descriptions from three earlier routes. The list covered 16 of the 17 new materials encountered during A1281, which we kept separate when building the list. A1283 prepared the 17 extra materials alongside the original 110. Preparation took 15.63 seconds in A1281 and 17.08 seconds in A1283, adding 1.45 seconds at startup.

A1283 encountered no new material during the timed fights. In the fourth fight, 117 of 164 frames ran late during a six-second sample. The game thread used 33.58 ms of CPU time per frame, the graphics thread 27.93 ms and the sound mixer 19.83 ms. The threads overlap, so these times cannot be added together. The graphics thread spent 7.02 ms per frame waiting for commands. That makes the time spent producing those commands worth investigating. The installed build is unchanged.

### How does Halo 2 perform at the Cairo Station boarding door with hostile targets?

**A1315 averaged 30.04 fps, with 702 of 1,810 frames over 1/30 second.** Its slowest five seconds averaged **25.16 fps**. The earlier A1267 run averaged 29.31 fps and hit a five-second low of 24.29 fps. Both runs reached two later checkpoints.

We corrected the automated gamepad used in these tests. The old routine followed units on team 2. The campaign lists that team as friendly here. A1267 reads the current alliances before aiming and firing. In all 162 samples with the trigger down, it had selected a hostile unit on team 3. Cover could still block a shot. This correction affects the test controller only. The installed build is unchanged.

| RG CubeXX boarding run | Door in front after approach | Frames with 300+ draws | Mean fps | Lowest 1 s / 5 s fps | Late frames | Longest late streak | 99th percentile | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1255 Earlier targeting | 35 of 59 | 129 | 36.15 | 17.80 / 23.39 | 392 of 2,177 | 104 | 52.13 ms | 77.20 ms |
| A1267 Live alliances | 57 of 57 | 766 | 29.31 | 20.88 / 24.29 | 811 of 1,765 | 111 | 57.53 ms | 82.05 ms |
| A1315 Updated renderer | 56 of 56 | 807 | 30.04 | 18.68 / 25.16 | 702 of 1,810 | 53 | 56.49 ms | 87.54 ms |
| A1327 Palette checks | 59 of 59 | 765 | 29.40 | 18.66 / 20.60 | 738 of 1,771 | 114 | 58.47 ms | 72.08 ms |
| A1351 Rotating index buffers | 56 of 56 | 428 | 29.75 | 21.30 / 23.95 | 804 of 1,791 | 95 | 57.02 ms | 82.34 ms |
| A1379 Game thread timing | 58 of 58 | 969 | 29.15 | 19.23 / 22.12 | 822 of 1,755 | 98 | 57.87 ms | 66.94 ms |
| A1381 Game thread samples | 58 of 59 | 263 | 30.50 | 16.76 / 22.89 | 680 of 1,836 | 70 | 58.97 ms | 95.72 ms |
| A1383 Compact mixer | 57 of 57 | 749 | 29.68 | 22.28 / 24.24 | 786 of 1,787 | 97 | 56.06 ms | 75.46 ms |
| A1385 Skip redundant audio updates | 57 of 57 | 739 | 30.06 | 19.44 / 23.69 | 725 of 1,809 | 61 | 53.67 ms | 83.63 ms |
| A1387 Repeat the compact mixer | 62 of 62 | 223 | 30.37 | 23.23 / 24.73 | 706 of 1,828 | 57 | 54.64 ms | 77.65 ms |
| A1389 Count audio requests more often | 58 of 58 | 652 | 29.61 | 17.67 / 23.29 | 806 of 1,783 | 84 | 57.52 ms | 79.41 ms |
| A1391 Time the audio blocks | 56 of 57 | 949 | 30.69 | 22.11 / 24.05 | 661 of 1,846 | 64 | 53.65 ms | 66.87 ms |
| A1393 Shorten the minimum audio sleep | 60 of 61 | 474 | 31.41 | 21.49 / 23.13 | 560 of 1,892 | 87 | 53.23 ms | 74.15 ms |
| A1395 Double the vertex queue | 56 of 56 | 687 | 30.91 | 20.86 / 23.22 | 633 of 1,860 | 123 | 53.27 ms | 72.56 ms |
| A1399 Align the sound clock with recent updates | 57 of 57 | 263 | 31.50 | 21.33 / 25.09 | 581 of 1,897 | 38 | 54.25 ms | 74.15 ms |
| A1405 Shorten busy audio cycles | 54 of 57 | 258 | 29.91 | 20.39 / 23.88 | 757 of 1,799 | 101 | 55.37 ms | 74.99 ms |
| A1409 Allow audio calls to finish together | 57 of 58 | 847 | 30.36 | 23.26 / 25.08 | 693 of 1,829 | 69 | 53.20 ms | 73.51 ms |
| A1411 Track vertex jobs separately | 57 of 57 | 792 | 31.07 | 23.57 / 26.09 | 650 of 1,871 | 47 | 53.08 ms | 67.06 ms |
| A1417 Group completed draws and protect the newest draw | 57 of 57 | 992 | 29.31 | 22.68 / 24.63 | 849 of 1,766 | 76 | 54.69 ms | 73.12 ms |
| A1419 Measure CPU use across all game threads | 59 of 59 | 744 | 29.96 | 21.89 / 24.37 | 759 of 1,806 | 74 | 53.38 ms | 71.71 ms |
| A1421 Signal only a waiting renderer | 62 of 62 | 802 | 30.54 | 18.85 / 24.15 | 675 of 1,840 | 52 | 55.40 ms | 74.74 ms |
| A1423 Sample the cost of preparing draws | 58 of 58 | 979 | 29.84 | 22.86 / 24.58 | 782 of 1,796 | 57 | 53.39 ms | 74.71 ms |
| A1425 Check saved pixel settings against fresh ones | 61 of 61 | 752 | 29.84 | 22.12 / 24.32 | 718 of 1,798 | 64 | 54.25 ms | 70.45 ms |
| A1427 Reuse saved settings while protecting queued draws | 58 of 58 | 814 | 30.43 | 20.60 / 22.87 | 714 of 1,831 | 103 | 54.63 ms | 73.26 ms |
| A1429 Skip searches in regions with no registered resource | 59 of 59 | 855 | 30.69 | 21.64 / 23.99 | 637 of 1,847 | 88 | 52.92 ms | 64.26 ms |
| A1431 Combine the resource lookup with ordered vertex jobs | 55 of 55 | 986 | 29.42 | 20.70 / 22.25 | 782 of 1,772 | 103 | 57.08 ms | 80.78 ms |
| A1435 Share comparison storage across 256 jobs | 57 of 59 | 644 | 29.98 | 17.59 / 21.88 | 681 of 1,805 | 74 | 57.29 ms | 77.75 ms |
| A1437 Share comparison storage across 512 jobs | 59 of 59 | 1,115 | 29.60 | 20.51 / 23.42 | 768 of 1,781 | 56 | 55.93 ms | 67.50 ms |
| A1433 Share audio filter calculations | 60 of 60 | 931 | 30.43 | 20.54 / 22.68 | 687 of 1,833 | 123 | 55.64 ms | 66.88 ms |
| A1439 Reduce queue locking on ordinary draws | 58 of 58 | 1,010 | 30.57 | 21.49 / 23.95 | 641 of 1,841 | 88 | 53.27 ms | 71.29 ms |
| A1441 Use shorter ARM instructions in 559 routines | 59 of 59 | 897 | 29.82 | 22.18 / 24.91 | 754 of 1,796 | 35 | 54.47 ms | 68.39 ms |
| A1443 Remove unused copies of the 559 routines | 57 of 57 | 1,047 | 29.97 | 21.81 / 25.52 | 806 of 1,805 | 54 | 54.37 ms | 77.02 ms |
| A1445 Combine the eight room echo calculations | 62 of 62 | 944 | 30.58 | 22.67 / 24.10 | 687 of 1,840 | 102 | 53.56 ms | 72.92 ms |
| A1447 Separate vertex data from job headers | 58 of 58 | 911 | 31.03 | 20.58 / 25.55 | 689 of 2,021 | 46 | 52.35 ms | 73.72 ms |
| A1449 Repeat A1447 with the same executable | 59 of 59 | 490 | 30.54 | 22.30 / 25.64 | 667 of 1,840 | 54 | 51.38 ms | 103.78 ms |
| A1451 Keep 512 job slots with separate vertex data | 55 of 58 | 364 | 30.95 | 23.17 / 26.79 | 661 of 1,863 | 50 | 51.33 ms | 69.39 ms |
| A1453 Share room effect calculations for matching channels | 57 of 59 | 390 | 30.74 | 20.97 / 25.87 | 695 of 1,850 | 20 | 53.83 ms | 68.75 ms |
| A1455 Correct the sound stream restart calculation | 59 of 59 | 715 | 30.27 | 22.90 / 25.46 | 731 of 1,824 | 77 | 52.50 ms | 82.31 ms |
| A1503 Group vertex reads and renderer commands | 58 of 58 | 765 | 30.56 | 22.29 / 24.31 | 673 of 1,841 | 94 | 53.23 ms | 68.07 ms |
| A1631 Send grouped particle transforms to the worker | 59 of 59 | 791 | 30.76 | 19.77 / 25.91 | 653 of 1,850 | 50 | 54.60 ms | 81.46 ms |
| A1647 Combine triangle lists within one visible part | 59 of 59 | 1,117 | 29.88 | 23.31 / 24.79 | 755 of 1,800 | 73 | 53.06 ms | 73.77 ms |
| A1649 Write packed colors directly from the worker | 60 of 60 | 562 | 31.64 | 20.76 / 22.93 | 561 of 1,903 | 48 | 54.02 ms | 82.32 ms |
| A1651 Send medium transforms to a second worker | 57 of 57 | 967 | 30.16 | 21.94 / 23.52 | 700 of 1,815 | 112 | 53.78 ms | 64.72 ms |
| A1653 Give the second worker groups of up to 16 draws | 61 of 61 | 877 | 29.87 | 22.22 / 23.58 | 750 of 1,797 | 102 | 55.07 ms | 78.79 ms |
| A1655 Sample the game thread on both sides of the first draw | 60 of 60 | 722 | 30.60 | 22.40 / 24.17 | 692 of 1,844 | 81 | 52.34 ms | 73.24 ms |
| A1657 Measure source packets and waits for the sound mixer | 58 of 58 | 681 | 30.18 | 21.24 / 24.91 | 708 of 1,816 | 72 | 53.99 ms | 73.81 ms |
| A1659 Decode independent voices in parallel | 53 of 59 | 122 | 30.95 | 22.51 / 25.07 | 647 of 1,864 | 71 | 54.71 ms | 73.44 ms |
| A1661 Filter voices and apply volume on the audio worker | 60 of 60 | 1,049 | 29.31 | 20.29 / 22.75 | 815 of 1,764 | 101 | 57.99 ms | 88.07 ms |

All four runs started at the same Normal checkpoint at tick 1,669 and timed about 60 seconds of gameplay. The door count includes sampled directions within 30 degrees of the entrance after the approach. A1255 and A1267 used the same renderer. A1267 faced the entrance more often and had almost six times as many frames with 300 or more draws as A1255. Use A1267 as the baseline for tests with corrected targeting.

A1315 kept the same route, targeting rules and 116 preloaded materials. All 139 firing samples had an enemy selected. The game reached checkpoints at ticks 2,868 and 3,233 after the start at 1,669. The new large-quad path never ran in this encounter, so it cannot explain the difference. All 116,912 worker checks matched.

**How did the Delta Halo material change perform at the Cairo door?** A1327 averaged 29.40 fps and reached subsequent checkpoints at ticks 2,944 and 3,281. The controller had a hostile target in all 172 firing samples. All 126,414 sampled vertex results agreed through the last report. The game needed no new materials during the measured fight.

The slowest five seconds contained 103 frames and averaged 337 draws per frame. During that stretch the graphics thread averaged 31.77 ms of CPU time and spent 12.94 ms waiting for commands. A1315's slowest five seconds averaged 308 draws, 28.89 ms of graphics CPU time and 8.05 ms waiting.

For a closer comparison we grouped frames by estimated mission time in 60-tick intervals, draw count in groups of ten and batch count in pairs. We used only frames between nearby controller observations and weighted both runs by the smaller sample in each group. With a common weight of 517 frames, A1315 averaged 33.90 ms and A1327 averaged 34.40 ms. This run gives no evidence of a speedup at the door.

A1351 rotated index buffers 40 times without a wait or failure. All 119,672 sampled vertex calculations matched the reference. The controller aimed at enemies in all 232 firing samples.

The slowest five seconds improved from 20.60 to 23.95 fps, but A1351 saw fewer frames with at least 300 draws. To compare the heavier scenes, we grouped those frames by 60 ticks of mission time and ten draws, weighting each group by the smaller count. With a common weight of 172 frames, A1327 averaged 32.97 ms and A1351 averaged 39.37 ms. The renderer spent 0.78 and 6.86 ms per frame waiting for commands, respectively. Just one buffer rotation fell in or next to the slowest five seconds of A1351. This test leaves the cause of the slowdown open.

**Where does Cairo Station lose time?** A1379 repeated the Normal boarding fight with the same route and 116 prepared materials. The controller aimed at enemies on all 181 firing samples and reached checkpoints at ticks 2,879 and 3,228. The fight included 969 frames with at least 300 draws, compared with 428 in A1351.

In the slowest five seconds, the game thread used an average of **39.19 ms of CPU per frame**. That breaks down into 18.26 ms before the first geometry command and 20.93 ms from there to the display copy. In 98 of the 111 frames, that one thread exceeded the entire 33.33 ms budget. The graphics thread spent 11.63 ms per frame waiting for commands. The threads overlap, so their times cannot be added together.

Across the full fight, the game thread used **14.24 ms before the first draw on late frames** and **10.08 ms on frames that met the deadline**. After that draw, the difference was smaller at 18.48 and 17.80 ms. The timing check accounts for the initial copy made before the first display return. All 39 renderer summaries showed the same one-copy lead.

**How much time goes into audio during boarding?** A1381 sampled the game thread on Normal difficulty. We paired 1,759 of 1,836 frames with complete samples before and after the first draw. Six routines that mix and route voices, decode samples and add room effects accounted for an estimated 2.74 ms before the first draw on late frames, compared with 0.85 ms on frames that met the deadline. This counts only work on the game thread. Sound also has its own thread.

A1383 used the compact mixer from the tank tests with the same 116 prepared materials and the same controls as A1379. Through the last complete report it processed 458,752 groups of speaker gains. All 960 sampled comparisons matched. The slowest five seconds averaged 24.24 fps, up from 22.12 fps in A1379. The game thread used 36.51 ms per frame there, down from 39.19 ms. The two fights had different numbers of heavy frames, so a repeat is needed to measure the gain. A1383 reached all three checkpoints, recorded 198 firing observations against hostiles, and matched all 122,792 sampled vertex results.

**Does skipping repeated sound settings keep boarding at 30 fps?** The compact mixer repeat in A1387 averaged 30.37 fps. That was the very same executable used for A1383, which averaged 29.68 fps. Both had 960 matching comparisons of the direct speaker sums. The number of frames with at least 300 draws varied from 749 to 223. A small change in average fps alone does not establish a gain.

A1385 and A1389 tested part of the [main port's audio work](https://github.com/kirklandsig/halo2-decompiled/pull/2545) on the 32-bit H700 build. They skipped mixer requests for unchanged settings and deferred positions while keeping the same lock and honoring outstanding flushes. A1385 produced no complete request report, so we have only frame timings for that test. A1389 reported more frequently. Across the last complete count, 24,730 out of 33,792 settings calls skipped a mixer request. The existing sound clock already combines some requests, so that number cannot tell us how much mixing we saved.

A1391 timed the actual audio blocks. The 60.15-second boarding window contained about 19,456 blocks, or 10.54 per displayed frame. Only 365 were shorter than 32 audio frames. At 48 kHz the average block contained 148.42 audio frames. We assigned each group of 64 blocks to the time it finished. On the full window the edges differ by up to 68 ms, and on the slowest five seconds by up to 211 ms.

| Mixer work per displayed frame | Whole fight | Slowest five seconds |
| --- | ---: | ---: |
| Sound clock thread | 12.87 ms | 23.24 ms |
| Calls that deliver completions | 1.15 ms | 2.04 ms |
| Other calls | 0.07 ms | 0.16 ms |

These are CPU times. The clock thread runs alongside the game. The game thread alone took 36.98 ms per frame during those five seconds, missing the deadline on 96 of 121 frames. A1391 reached three checkpoints and matched all 119,171 sampled vertex results. These builds remain private tests.

**Does a larger vertex queue prevent stalls at the boarding door?** A1395 increased capacity from 256 to 512 jobs. In A1391 the game had to handle 37,877 full-queue cases in 1,507,328 recorded attempts. With the larger queue, 63,216 of 1,441,792 attempts found at least 256 jobs outstanding. Occupancy peaked at 455 and the queue never filled in the recorded batches. The larger arrays reserved another 61.88 MiB of address space. The amount of physical memory used depends on which pages the game touches.

A1395 still had **123 consecutive late frames over 5.27 seconds**. In the slowest five seconds, the game thread alone ran over budget on 96 of 117 frames. In both runs we grouped combat frames by draw count in steps of five and geometry command count in steps of 25. Weighting each group by the smaller count gave 1,001 frames per build. Mean frame time went from 32.80 to 32.74 ms. The two runs reached their slowest points at different times. These results give us little reason to spend more memory on this queue.

A1393 kept the original queue and shortened the minimum sleep for the 3 ms sound clock from 1 ms to 250 microseconds. Across the boarding window, 271 of 20,416 blocks were shorter than 32 audio frames. The game thread missed its budget on 101 of 116 frames in the slowest five seconds. All three checkpoints were reached in both new tests. All 124,381 sampled vertex comparisons in A1393 and 121,476 in A1395 matched. The player build is unchanged.

**Does aligning the sound clock help at the Cairo boarding door?** In A1399, the sound thread rescheduled 3,634 of 65,536 recorded ticks because the game had already advanced the mixer within the previous 2 ms. Callbacks and flushes still ran immediately. The test reached all three checkpoints. A separate exploratory run, A1397, reloaded a checkpoint during combat and is excluded from the comparison.

A1399 had only 263 frames with at least 300 draws, compared with 949 in A1391. **Matching by draw count removed the apparent improvement.** Weighting each exact draw count by its lower frequency across the two runs gave 934 frames per build. The mean interval was 32.40 ms in A1391 and 32.52 ms in A1399. During A1399’s slowest five seconds the game thread spent an average of 3.9 ms per frame waiting for the mixer lock. It also used more than 33.33 ms of CPU time on 78 of those 126 frames. The public build is unchanged.

**Can Halo 2 reuse geometry at the boarding door?** The same vertices often return with different shader inputs. In the slowest five seconds of the A1403 diagnostic, we compared 15,271 vertex jobs containing 1,131,110 vertices. Geometry matched for 91.37% of vertices. Including the program and input registers left 77.11%. **Zero jobs matched once we included the shader constants.** Reusing a previous transformed result on geometry alone could put it in the wrong place.

Each group of eight display swaps supplied one frame to fill the comparison buffer and two to measure. That gave us 26 measured swaps in this stretch. The diagnostic compared bytes and ran the original transforms. Its extra work excludes it from the frame rate table.

**What happened with shorter audio cycles?** A1405 shortened the worker cycle during heavy mixing while retaining the 48 kHz clock. The game still waited 4.48 ms per frame for the sound lock in the slowest five seconds, up from 3.89 ms in A1399. On 75 of those 120 frames, game CPU time alone exceeded 33.33 ms. At matched draw counts covering 1,261 frames per build, A1399 averaged 32.37 ms and A1405 averaged 33.66 ms. Enemy activity and camera direction can vary between runs. The player build remains unchanged.

**Can audio scheduling prevent the slowdown?** A1409 gave game calls up to 1 ms after each audio update before the background mixer could start its next block. The mixer still accounted for every elapsed sample. During the slowest five seconds, regular calls waited 1.10 ms per frame on average, down from 2.72 ms in A1399. Those stretches both averaged about 25 fps. A1409 reached three checkpoints and the game thread alone exceeded 33.33 ms on 96 of the 126 frames in its slowest stretch.

**Did the new vertex queue help in combat?** In A1411 the game and the vertex worker each tracked their own place in the queue. The worker could report several completions together. The camera faced the boarding area in 57 of 57 observations after the approach. Three checkpoints saved and all 122,904 vertex comparisons matched. The slowest five seconds improved from 24.05 fps in A1391 to 26.09 fps here, but enemy activity varied. Matching by draw count gave 1,083 frames per run and almost identical times of 32.90 and 32.85 ms. In the slowest five seconds, game CPU time alone exceeded the budget on 64 of 131 frames.

A separate experiment, A1413, tried returning groups of completed draws to the queue. It aborted during startup on the CubeXX. We excluded it from the results. The installed game is unchanged.

**Does returning several completed draws together help at the boarding door?** The game can still add vertices to the newest draw. A1417 left that draw out of each group. The revised build completed the test, saved two checkpoints and matched all 128,081 vertex comparisons. In the recorded batches, the renderer returned 2,464,297 commands in 720,896 groups. This saved 1,743,401 lock acquisitions across the run.

In 917 frames per build matched by draw count, A1391 averaged 33.59 ms and A1417 averaged 34.14 ms. In A1417's slowest five seconds, the game thread used 36.45 ms of CPU time per frame. It exceeded 33.33 ms in 101 of those 124 frames. Grouping the draws did not solve the slowdown.

**Why is A1415 missing from the frame rate table?** The automated player died and restarted at checkpoint 1669. We kept the worker counts separate from the performance comparison. Of 2,326,528 completed vertex jobs in the log, 52,507 needed a semaphore signal to the renderer.

**Can another core help during the Cairo boarding fight?** A1419 measured CPU time across the game process. In the slowest five seconds, the main thread used 36.47 ms per frame. All the threads together used 118.58 ms per frame. Four cores have 133.33 ms of combined CPU time at 30 fps. The game alone exceeded that on 16 of 122 frames.

After the first draw, a single helper could have used up to about 13.8 ms per frame on average. This estimate uses intervals of 64 commands, assumes that work can move freely and leaves out system load. It is an estimate of unused CPU capacity. It does not measure time saved.

**What happened on a clean repeat of A1415?** A1421 used the same executable and reached three checkpoints without a restart. The renderer needed a semaphore signal on 41,700 of 1,409,024 completed vertex jobs. All 126,319 vertex checks matched. In the slowest five seconds the main thread exceeded 33.33 ms on 80 of 121 frames. Matching A1391 and A1421 by draw count gave 1,155 frames per build and averages of 33.13 and 32.89 ms. Matching by similar draw counts, geometry counts and elapsed time gave 754 frames per build and averages of 32.04 and 32.77 ms. Neither comparison shows a consistent improvement.

**What happens when the boarding party fills the screen?** A1423 measured how the main thread prepares draws. In the slowest five seconds, each frame took 40.67 ms on average. The main thread used 15.32 ms of CPU time before sending the first geometry to the renderer and another 21.90 ms after that. Its own work exceeded 33.33 ms on 96 of 123 frames. The player stayed facing the door in all 58 recorded checks after the approach.

Timing each stage added a measurable cost. A pair of consecutive clock readings was about 3 microseconds apart, close to the duration of some individual steps. The test pinpoints the busy stretch but cannot tell us exactly how much time a new renderer would save.

**Can reusing graphics data prevent the slowdown at the door?** A1425 compared saved pixel settings with freshly prepared settings. All 208,199 potential matches agreed byte for byte. In the slowest five seconds, only 7,777 of 36,193 requests could reuse those settings. A1427 let the renderer use the saved copies and kept each copy intact while queued draws could still need it. All 20,064 spot checks agreed, but the slowest five seconds fell to 22.87 fps.

**Does a faster resource lookup keep Cairo at 30 fps?** A1429 marked each 64 KiB memory region where the game had registered a graphics resource. In the busiest thread's last complete report, this avoided 9,921,879 locked searches out of 9,961,472 requests. Every possible match still got the full search. The player reached three checkpoints and faced the door in all 59 checks after the approach.

The headline average hides a long dip. The main thread alone used more than 33.33 ms on 83 of the 121 frames in the slowest five seconds. In a comparison with A1391 that matched 611 frames by draw count, geometry and time in the fight, average frame time was 33.91 ms in A1429 and 33.79 ms in A1391. The difference is too small to call this a speedup.

**Does a larger queue fix the slowdown at the boarding door?** The 512-slot queue in A1437 peaked at 507 jobs. It never filled in 1,507,328 recorded attempts. The main thread still took more than 33.33 ms on 99 of the 118 frames in the slowest five seconds. The player faced the entrance in all 59 checks after the approach and reached three checkpoints.

A1435 and A1437 share storage for the extra copy used to check vertex results. Each job now reserves 69,152 bytes instead of 253,456. Including the space for comparisons, A1435 reserves 25.13 MiB less than the old 256-slot queue. A1437 fits twice as many jobs while reserving 8.25 MiB less than the old queue. These numbers describe reserved space. The device can keep fewer pages in physical memory.

The 256-slot queue in A1435 filled 45,595 times in 1,441,792 attempts. Its slowest five seconds averaged 21.88 fps, but it also had fewer frames with 300 or more draws than A1437. Matching 517 frames from each run by draw count, geometry and time in combat gave 35.12 ms per frame in A1435 and 33.05 ms in A1437. Against the earlier A1429, a separate 690-frame comparison gave 33.82 ms for A1429 and 33.54 ms for A1437. The memory savings are clear. A lasting speed gain needs another test.

**What still slows the boarding fight?** A1433 shared filter calculations across audio samples and checked 1,237 results against the original path. It still had 123 late frames in a row. A1439 let the game send ordinary draw commands without taking the queue lock on every draw. That avoided the lock on 65.3% of commands in the last cumulative report. In its slowest five seconds, the main thread alone exceeded the frame budget on 92 of 120 frames. For 570 frames matched by time, geometry and draw count, A1429 averaged 33.11 ms and A1439 averaged 33.60 ms.

**Did shorter ARM instructions help?** A1441 included 559 routines compiled in Thumb-2 mode. They used 198,876 bytes of instructions, down from 261,496. The linker also kept unused code, so the complete executable grew by 224,212 bytes. The slowest five seconds improved from 23.99 fps in A1429 to 24.91 fps in A1441. Across 818 frames matched by combat time, geometry and draw count, A1429 averaged 32.69 ms and A1441 averaged 33.19 ms. The shorter instructions alone did not give a consistent speedup.

**Does the smaller executable improve frame pacing?** A1443 removed the unused copies of the 559 routines tested in A1441. The executable was 55,340 bytes smaller than A1429. In 661 frames matched by combat time, geometry and number of draws, average frame time went from 33.74 to 33.56 ms. The share over 33.33 ms rose from 42.0% to 43.9%.

A1445 tested a separate change to how the game calculates room echoes. All four channels matched the reference across 5,120 test blocks on the host and again under ARM emulation. Periodic checks of the saved audio state also matched. In the boarding fight, the main thread alone took longer than 33.33 ms on 87 of the 121 frames in the slowest five seconds. Across 428 comparable frames, A1429 took 33.65 ms and A1445 took 34.44 ms. Neither test sustained 30 fps.

**Can the boarding fight average 30 fps and still stutter?** A1447 and A1449 ran the same executable twice. The slowest 60 frames averaged 24.06 fps in the first run and 23.86 fps in the second. Those stretches started 38.2 and 8.2 seconds into combat. The second run included a 103.78 ms frame with 95.01 ms of render thread CPU time and no new material recorded.

Both runs stored the vertex data separately from the 256 job headers. Each header shrank from 69,152 to 3,648 bytes. Every packet in the completed log groups fit in the 2 MiB circular buffer. Keeping full overflow storage increased the total reserved space by about 1 MiB compared with A1435.

The two runs had 911 and 490 heavy frames. Matching by time in combat, geometry and number of draws gave 263 comparable frames per run. Their mean times were 32.79 ms in A1435, 32.67 ms in A1447 and 32.94 ms in A1449. The two repeats landed on opposite sides of the earlier result.

**Did a larger queue help the boarding fight?** A1451 doubled the number of job slots from 256 to 512. The queue peaked at 508 with no failed submissions due to capacity. Every one of the 1,441,792 packets in complete reports fit in the 2 MiB circular buffer. All 130,733 sampled vertex comparisons passed.

The slowest 60 consecutive frames averaged 24.97 fps. Of those, 57 were late and the game thread alone exceeded its budget 35 times. A1451 had fewer heavy frames than either run with 256 slots. Matching by time in combat, geometry and draw count left 236 frames per run. A1447 and A1449 took 32.99 and 33.41 ms per frame. A1451 took 34.49 ms. The larger queue used more memory and gave no timing advantage in that comparison.

**How did the sound changes fare in Cairo?** A1453 shared the mono contribution to the room effect when left and right gains matched. With 247 frames per run matched by combat time, geometry and draw count, A1453 took 34.08 ms per frame. The unchanged A1447 and A1449 took 32.68 and 32.94 ms. The slowest 60 frames of A1453 averaged 24.37 fps, with 54 late.

A1455 returned to the original mixer and tested the [upstream sound stream correction](https://github.com/kirklandsig/halo2-decompiled/pull/2554). The ARM calculation passed 737,460 duration cases and three extra cases that distinguish the format and channel fields. Cairo recorded three checkpoints and no calls to the corrected restart calculation. We still need an in-game restart to verify it. All 60 frames in the slowest stretch missed 30 fps, averaging 24.13 fps.

**Did the Metropolis changes help at the Cairo boarding door?** A1503 completed the boarding test and recorded two checkpoints. The camera stayed within 30 degrees of the engagement in all 58 samples after the approach. The controller fired only at hostile targets. Of 765 frames with at least 300 draws, 326 ran late. The game thread alone exceeded 33.33 ms on 92 of the 122 frames in the slowest five seconds. That stretch averaged 24.31 fps, down from 25.46 in A1455.

The renderer grouped 2,099,788 of 2,752,512 commands through the last complete report. We compared A1455 and A1503 in five-second sections with similar draw and geometry counts. At a common weight of 584 frames per run, frame time fell from 33.94 to 33.43 ms. Grouping by draws and geometry alone gave a common weight of 743 and reversed the result, from 32.91 to 33.68 ms. We saw no consistent improvement.

**Do the Metropolis particle changes help at the Cairo boarding door?** A1631 recorded two more checkpoints after the starting save. All 59 view samples after the approach stayed within 30 degrees of the fight. The controller fired only at hostiles. Through the last complete particle report the worker took 57,034 groups with 2,634,784 vertices. The 591 checks agreed. The game thread handled another 309 groups.

The slowest five seconds rose from 24.31 fps in A1503 to 25.91 fps in A1631. Across those 130 frames in A1631 the game thread took 34.09 ms of CPU time per frame and exceeded 33.33 ms on 75 frames. The longest run of missed deadlines fell from 3.96 to 2.01 seconds. The worst single frame grew from 68.07 to 81.46 ms.

The result changed with the match. Grouping by draws and geometry gave a common weight of 684 frames per run. Frame time fell from 33.08 to 32.57 ms. Grouping by five-second sections of the fight as well, with wider draw and geometry ranges, gave a weight of 555 and frame time rose from 32.36 to 33.34 ms. The time the game thread spent on rendering fell in both comparisons, but the total frame time showed no consistent gain.

**Did combining triangle lists help at the boarding door?** A1647 used the same particle worker and sound code as A1631. It reached two more checkpoints after the starting save and all 59 view samples after the approach faced within 30 degrees of the fight. The last complete count showed 108,756 fewer list submissions out of 354,522. All 94,463,574 indices were delivered and 2,199 checks agreed.

The fight had 1,117 frames with at least 300 draws, up from 791 in A1631. The slowest five seconds fell from 25.91 to 24.79 fps. During those 124 frames in A1647, game-thread CPU time averaged 35.65 ms and exceeded 33.33 ms on 78 frames. Across 1,507,328 attempts per run, the worker queue reported full 27,688 times in A1631 and 82,107 times in A1647.

Matching by draw count gave a common weight of 1,182 frames and mean time went from 32.92 to 33.48 ms. Grouping by five-second sections, draw count and geometry gave a smaller weight of 401, with time going from 33.68 to 33.11 ms. Combining lists changes the amount of geometry work, so these comparisons have limits. The Cairo run showed no consistent speedup.

**Did writing packed colors directly help in Cairo?** In A1649 the transform worker wrote 1,282,680 of 1,441,792 completed jobs directly into the graphics buffer. The game reached two later checkpoints. All 60 view samples after the approach stayed within 30 degrees of the fight.

The 31.64 fps average covers a lighter fight than A1647. We saw 562 frames with at least 300 draws, down from 1,117. When we grouped frames by draw count, mean frame time improved from 33.97 to 32.72 ms across a common weight of 967 frames. Matching five-second sections and geometry as well gave a weight of 508 frames and a change from 34.34 to 34.59 ms.

The queue was full on 49,963 of 917,504 attempts counted entirely within the fight. In the slowest five seconds, game-thread CPU time alone exceeded 33.33 ms on 82 of 115 frames. The queue is one place where another worker could help.

**Does adding a second transform worker help in Cairo?** The game reached two later checkpoints in both tests. The extra worker in A1651 took 143,285 of 1,474,560 jobs. It finished before the first worker needed the result in all but 141 cases. The original calculation agreed on 1,069 checks. Counting only full reporting intervals within combat, the queue filled on 3.24% of attempts, down from 5.45% in A1649.

A1653 let the first worker assign groups of up to 16 draws. The second worker handled 331,822 jobs, including 6,939 particle jobs, and all 1,806 checks agreed. The first worker reached 4,495 of 28,514 groups before they were ready. The queue filled on 5.48% of attempts in combat.

The slowest five seconds rose from 22.93 fps in A1649 to 23.52 and 23.58 fps. The two new runs also saw more frames with at least 300 draws. Grouping A1649 and A1653 by draw count and geometry gave a common weight of 974 frames. Mean frame time went from 32.94 to 33.46 ms and the share over budget rose from 36.7% to 42.6%. In the slowest five seconds of A1653, game-thread CPU time alone exceeded 33.33 ms on 67 of 118 frames. We kept the installed build.

**Where did the game thread spend the extra time?** In the slowest five seconds of A1655 the game thread used 35.28 ms per frame. It spent 16.36 ms before the first draw and 18.92 ms after it. Frames that met 30 fps averaged 10.62 ms and 15.92 ms respectively. The game thread alone exceeded 33.33 ms on 84 of those 121 slow frames.

In A1657 the game waited about 3.42 ms per frame to enter the sound mixer over the slowest five seconds. The sound clock handled 22.52 ms of mixing per frame in parallel. The 64 sampled sound clock blocks in that stretch averaged 45 active streams. About 43 had enough samples left to cover the block within their current packet. Processing streams took 47.6% of the measured mixing time. The next stage, including routing, took 48.2%.

**Did decoding voices in parallel speed up Cairo?** A1659 gave a helper the sample decoding and interpolation for voices that could stay in one packet. The mixer applied the results in the original order. All 304,226 results through the last report were used, and 2,208 comparisons of the output and decoder state agreed. The mixer caught the helper before it finished on 4,466 of 18,279 batches.

The slowest five seconds rose from 24.91 to 25.07 fps. Only 122 frames in A1659 had at least 300 draws, compared with 681 in A1657. We grouped frames by draw count, geometry and number of sound lock requests. With a common weight of 613 frames, mean time went from 33.78 to 33.91 ms. The time waiting to enter the mixer fell by about 0.10 ms. The installed build is unchanged.

**How much did more audio work on a second thread save?** In A1661 the audio worker decoded samples, applied the filter and adjusted volume. The mixer still combined the voices in the original order. The last complete report showed 147,187 results used, 1,594 successful comparisons with the original mixer and no abandoned results. The mixer reached unfinished work in 810 of 15,470 batches.

A1661 had 1,049 frames with at least 300 draws, compared with 681 in A1657 and 122 in A1659. Grouping by draws, geometry and sound lock requests gave a common weight of 361 frames for A1657 and A1661. Waiting for sound locks fell from 2.63 to 2.48 ms per frame. Overall frame time went from 33.32 to 33.72 ms, with 41.4% and 45.9% late. The two builds still differed in scene detail, so this test does not establish a speedup.

During the slowest five seconds, the game thread used 17.15 ms before the first draw and 19.81 ms after it. That left the game thread over budget even if every wait had disappeared. In one two-second sample near the door the whole process used 2.87 cores, including 4.9% of one core on the extra audio worker. All 41 measured frames in that sample ran late.

During A1267's slowest five seconds, the graphics thread spent 13.44 ms per frame waiting for commands, compared with 4.33 ms across the fight. The final swap took 0.21 ms per frame across the fight. No new materials appeared during the timed section, and all 127,430 sampled vertices matched the reference.

### Does loading the combat shader early keep Halo 2 at 30 fps?

**The Metropolis tank fight still drops below 30 fps.** A1350 prepared the maximum blend mode before the mission. That step took 26.68 ms at startup. We turned off the individual draw timers for the drive and kept the original effects and stereo output.

| Original RG CubeXX | Moving fps | Late while moving | 99th percentile | Longest frame | Most late in a row | Slowest 60 while firing | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1336 First approach | 31.92 | 867 of 3,514 | 47.81 ms | 152.07 ms | 20 | 27.44 fps | 38 |
| A1350 Early blend setup | 30.08 | 1,738 of 4,212 | 51.38 ms | 70.76 ms | 88 | 24.17 fps | 60 |
| A1356 Fetch mesh records early | 31.33 | 1,275 of 4,385 | 48.89 ms | 65.74 ms | 34 | 25.00 fps | 46 |
| A1360 Index shader plans | 30.65 | 1,180 of 3,312 | 51.87 ms | 82.51 ms | 52 | 23.14 fps | 59 |
| A1362 Inline mip level copies | 31.56 | 1,223 of 4,228 | 47.93 ms | 76.30 ms | 37 | 26.50 fps | 42 |
| A1364 Screen unregistered regions | 31.48 | 684 of 2,391 | 48.42 ms | 69.22 ms | 22 | 28.11 fps | 40 |
| A1366 Separate mesh headers | 31.18 | 1,154 of 3,927 | 48.28 ms | 62.23 ms | 81 | 24.54 fps | 58 |
| A1368 Compare graphics state in pairs | 31.94 | 980 of 3,767 | 47.11 ms | 62.88 ms | 30 | 27.71 fps | 43 |
| A1376 Fixed vertex constant ranges | 30.21 | 1,047 of 2,724 | 51.98 ms | 83.45 ms | 83 | 21.53 fps | 58 |
| A1378 Prepare more vertex data on a worker | 32.25 | 1,068 of 4,130 | 47.25 ms | 92.85 ms | 23 | 26.16 fps | 47 |
| A1380 Measure queue limits | 32.13 | 231 of 963 | 47.51 ms | 65.97 ms | 27 | 28.60 fps | 36 |
| A1382 Separate pixel settings from commands | 29.60 | 1,859 of 4,148 | 53.31 ms | 96.38 ms | 147 | 23.10 fps | 60 |
| A1384 Share unchanged vertex constants | 30.14 | 1,644 of 3,799 | 49.40 ms | 69.67 ms | 60 | 25.46 fps | 59 |
| A1396 Double the vertex queue | 29.76 | 1,539 of 3,335 | 53.22 ms | 74.38 ms | 68 | 24.30 fps | 59 |
| A1406 Measure audio waits during the tank fight | 29.96 | 1,707 of 3,835 | 51.74 ms | 78.13 ms | 166 | 23.62 fps | 58 |
| A1422 Measure CPU use during the tank fight | 29.54 | 1,651 of 3,547 | 52.39 ms | 67.37 ms | 111 | 22.87 fps | 59 |
| A1438 Share queue storage while keeping 256 slots | 29.37 | 2,222 of 4,468 | 50.69 ms | 75.29 ms | 67 | 25.03 fps | 56 |
| A1448 Store the vertex data separately | 30.28 | 1,222 of 3,090 | 51.18 ms | 73.33 ms | 59 | 22.75 fps | 58 |
| A1450 Profile the game thread before and after the first draw | 29.58 | 1,169 of 2,608 | 54.07 ms | 100.14 ms | 95 | 23.16 fps | 58 |
| A1452 Share equal audio contributions in the tank fight | 29.63 | 2,016 of 4,270 | 50.47 ms | 74.52 ms | 81 | 24.15 fps | 59 |
| A1454 Measure work before and after the first draw | 30.41 | 1,310 of 3,406 | 49.49 ms | 64.87 ms | 88 | 24.46 fps | 60 |
| A1456 Move less common drawing cases into a separate routine | 29.47 | 1,484 of 3,242 | 52.22 ms | 106.83 ms | 54 | 24.20 fps | 56 |
| A1458 Time material preparation and game updates | 28.29 | 2,100 of 3,513 | 53.53 ms | 84.57 ms | 168 | 23.37 fps | 60 |
| A1460 Sample drawing costs by stage | 28.66 | 1,865 of 3,275 | 52.25 ms | 86.28 ms | 55 | 25.20 fps | 54 |
| A1462 Reuse settings when only colors change | 28.90 | 1,900 of 3,586 | 53.22 ms | 67.55 ms | 82 | 24.24 fps | 53 |
| A1464 Group frequently used functions | 29.92 | 1,704 of 4,009 | 50.16 ms | 77.74 ms | 47 | 25.36 fps | 53 |
| A1466 Sample the time to send each part of a draw | 30.50 | 1,370 of 3,659 | 49.78 ms | 71.58 ms | 49 | 25.99 fps | 54 |
| A1468 Change distant model detail sooner | 29.08 | 2,142 of 4,078 | 53.14 ms | 102.89 ms | 126 | 23.29 fps | 60 |
| A1470 Share unchanged shader constants | 31.17 | 903 of 3,113 | 49.19 ms | 66.63 ms | 33 | 25.54 fps | 58 |
| A1472 Group renderer notifications | 29.40 | 1,204 of 2,648 | 54.33 ms | 74.92 ms | 107 | 23.48 fps | 60 |
| A1474 Separate transform counters and group notifications | 29.36 | 1,337 of 2,821 | 56.47 ms | 82.67 ms | 76 | 23.81 fps | 58 |
| A1476 Copy three vertex streams together | 30.64 | 1,324 of 3,676 | 51.55 ms | 73.65 ms | 64 | 25.09 fps | 60 |
| A1478 Measure CPU time near the end of drawing | 30.17 | 1,417 of 3,442 | 51.65 ms | 71.81 ms | 109 | 23.85 fps | 60 |
| A1480 Time simulation and view preparation | 30.10 | 1,617 of 3,913 | 50.55 ms | 74.38 ms | 79 | 22.67 fps | 60 |
| A1482 Store sampler flags with the material key | 30.38 | 1,516 of 4,253 | 49.89 ms | 72.14 ms | 52 | 24.26 fps | 53 |
| A1484 Send segmented and scattered vertex layouts to the worker | 29.96 | 1,648 of 3,716 | 53.53 ms | 81.54 ms | 54 | 25.34 fps | 49 |
| A1486 Simplify flat texture setup | 29.89 | 1,441 of 3,408 | 51.49 ms | 75.44 ms | 60 | 25.10 fps | 54 |
| A1488 Measure vertex copying with extra timing enabled | 28.21 | 1,851 of 3,047 | 56.63 ms | 71.14 ms | 121 | 21.58 fps | 60 |
| A1490 Combine texture setup with shared vertex shader constants | 29.21 | 1,477 of 2,865 | 50.70 ms | 64.21 ms | 71 | 24.52 fps | 59 |
| A1492 Read several vertex streams in one pass | 31.87 | 1,072 of 4,013 | 48.65 ms | 73.79 ms | 26 | 26.13 fps | 46 |
| A1494 Locate vertex data during tank combat | 29.74 | 1,705 of 3,690 | 50.80 ms | 71.03 ms | 43 | 25.77 fps | 44 |
| A1496 Compare live geometry with the copy made at load time | 28.20 | 2,300 of 3,785 | 54.08 ms | 75.19 ms | 161 | 22.60 fps | 60 |
| A1498 Prepare verified vertex data on the worker | 29.99 | 1,362 of 3,237 | 52.05 ms | 77.55 ms | 54 | 24.98 fps | 53 |
| A1500 Let the worker read verified vertex streams directly | 28.66 | 2,120 of 3,901 | 53.94 ms | 76.45 ms | 275 | 22.02 fps | 60 |
| A1502 Sample checks on unchanged vertex data | 29.32 | 1,978 of 4,280 | 53.47 ms | 75.88 ms | 136 | 22.65 fps | 60 |
| A1504 Process independent audio filters in parallel | 31.26 | 1,109 of 3,625 | 51.27 ms | 99.80 ms | 135 | 21.38 fps | 60 |
| A1506 Group vertex reads and reuse drawing state | 28.90 | 1,126 of 2,139 | 54.21 ms | 61.71 ms | 50 | 22.36 fps | 58 |
| A1508 Measure CPU stalls on the A1492 path | 29.93 | 1,060 of 2,576 | 52.97 ms | 74.23 ms | 94 | 24.66 fps | 58 |
| A1512 Avoid unnecessary texture locks | 30.84 | 1,276 of 3,645 | 51.75 ms | 78.06 ms | 103 | 25.03 fps | 53 |
| A1514 Read scattered vertices in memory order | 29.35 | 1,604 of 3,347 | 53.05 ms | 66.76 ms | 116 | 23.29 fps | 60 |
| A1516 Count retired instructions (diagnostic) | 28.90 | 2,046 of 3,757 | 53.84 ms | 80.45 ms | 63 | 24.24 fps | 59 |
| A1518 Search occupied object slots in groups | 29.26 | 1,818 of 3,688 | 51.72 ms | 74.56 ms | 72 | 24.94 fps | 55 |
| A1520 Reuse vertex program analysis | 30.05 | 1,477 of 3,545 | 49.29 ms | 70.24 ms | 28 | 25.82 fps | 54 |
| A1522 Measure draw preparation (diagnostic) | 29.57 | 1,060 of 2,309 | 51.85 ms | 76.76 ms | 49 | 24.32 fps | 58 |
| A1524 Sample individual draw stages (diagnostic) | 31.56 | 1,181 of 3,977 | 49.18 ms | 63.53 ms | 29 | 26.74 fps | 46 |
| A1526 Identify shader inputs directly | 31.14 | 1,238 of 3,736 | 50.24 ms | 65.97 ms | 50 | 24.35 fps | 58 |
| A1528 Pack vertex constants with each job | 29.01 | 1,621 of 3,192 | 53.51 ms | 63.96 ms | 134 | 21.77 fps | 59 |
| A1530 Cache decoded vertex instructions | 29.59 | 1,652 of 3,431 | 54.04 ms | 71.82 ms | 147 | 23.44 fps | 60 |
| A1532 Shorten vertex constant addressing | 29.98 | 1,449 of 3,360 | 53.31 ms | 81.61 ms | 74 | 23.70 fps | 60 |
| A1534 Walk physics queries with an explicit stack | 30.39 | 1,325 of 3,588 | 51.73 ms | 66.81 ms | 69 | 24.98 fps | 52 |
| A1536 Batch short audio loops | 30.06 | 1,773 of 4,092 | 51.34 ms | 87.95 ms | 112 | 22.82 fps | 60 |
| A1538 Skip unused texture stages in material checks | 30.27 | 1,408 of 3,694 | 50.21 ms | 81.35 ms | 30 | 25.53 fps | 54 |
| A1540 Check vertex index limits in groups | 30.73 | 1,152 of 3,319 | 50.22 ms | 72.48 ms | 40 | 25.78 fps | 56 |
| A1542 Separate vertex handoff and draw state in memory | 30.20 | 1,469 of 3,750 | 54.03 ms | 101.82 ms | 66 | 22.35 fps | 58 |
| A1544 Reuse texture layouts with fresh addresses and filters | 30.71 | 1,156 of 3,439 | 50.86 ms | 74.52 ms | 28 | 25.77 fps | 47 |
| A1546 Allocate vertex index tables on demand | 29.71 | 1,715 of 3,625 | 49.80 ms | 62.03 ms | 84 | 23.96 fps | 59 |
| A1548 Copy and replay full material inputs | 29.04 | 1,786 of 3,598 | 55.14 ms | 78.37 ms | 160 | 22.29 fps | 60 |
| A1550 Capture smaller material records | 29.12 | 1,799 of 3,616 | 54.91 ms | 86.12 ms | 194 | 22.31 fps | 60 |
| A1552 Repeat sampled material setup on the vertex worker | 29.13 | 2,374 of 4,493 | 52.48 ms | 93.36 ms | 111 | 23.56 fps | 60 |
| A1554 Group four vertex positions per call | 29.51 | 1,570 of 3,247 | 52.61 ms | 69.85 ms | 64 | 23.79 fps | 57 |
| A1556 Look up ADPCM audio decoding steps | 29.60 | 1,611 of 3,372 | 50.92 ms | 65.56 ms | 67 | 24.73 fps | 59 |
| A1558 Measure four-vertex draws | 29.33 | 1,752 of 3,696 | 52.34 ms | 77.44 ms | 78 | 24.85 fps | 59 |
| A1560 Process four positions together in two shaders | 30.33 | 1,631 of 4,005 | 50.16 ms | 70.98 ms | 54 | 24.97 fps | 54 |
| A1562 Sample CPU work on both threads | 29.13 | 1,751 of 3,494 | 52.86 ms | 82.65 ms | 173 | 21.91 fps | 59 |
| A1564 Combine four-vertex draws without locking the queue | 31.02 | 1,238 of 3,846 | 50.30 ms | 69.09 ms | 58 | 25.02 fps | 59 |
| A1566 Count short draws inside each batch | 29.26 | 2,234 of 4,450 | 51.71 ms | 77.97 ms | 82 | 22.41 fps | 60 |
| A1568 Repeat A1492 with the same executable and controls | 28.56 | 1,973 of 3,431 | 55.00 ms | 78.15 ms | 98 | 22.52 fps | 60 |
| A1570 Reserve the final draw only once when space is available | 28.88 | 2,119 of 3,871 | 55.04 ms | 83.48 ms | 249 | 22.18 fps | 60 |
| A1572 Compare material setup on the game and vertex threads | 30.04 | 1,836 of 4,087 | 52.22 ms | 70.70 ms | 131 | 24.21 fps | 60 |
| A1574 Prefetch the first and eleventh vertices in validated streams | 30.79 | 953 of 2,770 | 52.67 ms | 68.65 ms | 22 | 26.56 fps | 43 |
| A1576 Time 26 parts of the simulation | 28.49 | 1,853 of 3,195 | 52.92 ms | 65.65 ms | 131 | 22.19 fps | 60 |
| A1578 Move material setup to the vertex worker | 29.82 | 1,469 of 3,581 | 52.05 ms | 76.04 ms | 210 | 23.46 fps | 59 |
| A1580 Sample game CPU time by draw command and vertex layout | 29.39 | 1,993 of 4,179 | 51.23 ms | 89.55 ms | 106 | 26.31 fps | 39 |
| A1582 Measure mission copies and changes during rendering | 28.46 | 2,775 of 4,503 | 51.79 ms | 67.12 ms | 83 | 25.12 fps | 57 |
| A1584 Read the common four-vertex command in one pass | 29.06 | 2,347 of 4,362 | 51.74 ms | 71.10 ms | 109 | 25.13 fps | 60 |
| A1586 Check vertex bounds during remapping | 30.78 | 1,397 of 3,756 | 51.45 ms | 75.17 ms | 75 | 23.57 fps | 57 |
| A1588 Interleave vertex streams in groups of eight | 28.93 | 1,961 of 3,588 | 52.53 ms | 68.36 ms | 51 | 24.32 fps | 57 |
| A1590 Share matching audio filters and overlap input calculations | 29.02 | 1,853 of 3,487 | 54.60 ms | 72.56 ms | 90 | 24.80 fps | 59 |
| A1592 Measure the cost of copying draw inputs | 28.91 | 1,840 of 3,531 | 52.85 ms | 82.19 ms | 184 | 23.49 fps | 57 |
| A1594 Reorder nearby vertex ranges on the graphics worker | 29.41 | 1,890 of 3,824 | 51.36 ms | 69.59 ms | 107 | 22.61 fps | 60 |
| A1596 Time possible splits in the tank draw sequence | 29.19 | 1,504 of 3,210 | 55.68 ms | 70.44 ms | 169 | 21.57 fps | 60 |
| A1598 Time the individual rendering passes | 29.76 | 1,571 of 3,514 | 51.80 ms | 104.03 ms | 147 | 25.84 fps | 55 |
| A1600 Check values carried between passes | 29.51 | 1,464 of 3,188 | 52.42 ms | 74.68 ms | 59 | 23.77 fps | 58 |
| A1602 Time drawing routines and particle effects | 29.19 | 1,622 of 3,213 | 53.15 ms | 65.01 ms | 106 | 23.01 fps | 60 |
| A1604 Trace later reads of vertex constants | 30.46 | 933 of 2,682 | 49.91 ms | 99.53 ms | 20 | 26.84 fps | 48 |
| A1606 Combine particle setup and submission | 30.07 | 1,396 of 3,247 | 51.77 ms | 71.51 ms | 98 | 22.91 fps | 60 |
| A1608 Track direct shader uploads | 29.05 | 1,314 of 2,501 | 53.92 ms | 69.89 ms | 60 | 24.64 fps | 52 |
| A1610 Replay queued vertex work on private copies | 29.40 | 1,889 of 4,003 | 52.92 ms | 74.12 ms | 80 | 23.06 fps | 57 |
| A1612 Pack only the vertex attributes used by each batch | 26.78 | 2,967 of 3,749 | 58.47 ms | 81.10 ms | 203 | 20.56 fps | 59 |
| A1614 Replay full and partial vertex programs | 28.80 | 1,982 of 3,745 | 54.07 ms | 75.95 ms | 66 | 24.92 fps | 57 |
| A1616 Check single vertices against two sets of inherited values | 27.22 | 1,731 of 3,265 | 85.29 ms | 110.13 ms | 111 | 20.86 fps | 60 |
| A1618 Track shared rendering state across passes | 29.43 | 1,740 of 3,535 | 53.36 ms | 81.37 ms | 77 | 23.39 fps | 58 |
| A1622 Run the A1492 executable at 320 x 240 | 30.53 | 1,096 of 3,053 | 52.75 ms | 77.14 ms | 50 | 24.52 fps | 55 |
| A1626 Repeat the 480 x 360 control | 28.86 | 1,732 of 3,350 | 54.44 ms | 80.96 ms | 363 | 22.33 fps | 60 |
| A1624 Look for adjacent sprite packets | 28.49 | 1,349 of 2,452 | 56.38 ms | 70.07 ms | 103 | 23.04 fps | 59 |
| A1620 Calculate four corners together | 29.99 | 1,416 of 3,418 | 52.24 ms | 70.89 ms | 35 | 24.82 fps | 55 |
| A1628 Group consecutive particles by material | 30.41 | 1,373 of 3,709 | 50.17 ms | 79.21 ms | 39 | 25.75 fps | 55 |
| A1630 Move grouped particle transforms to the worker | 30.64 | 1,385 of 3,737 | 51.92 ms | 66.37 ms | 52 | 24.98 fps | 59 |
| A1632 Write compact vertex colors directly | 30.67 | 1,228 of 3,501 | 50.67 ms | 79.18 ms | 41 | 24.63 fps | 52 |
| A1634 Time the opaque pass | 29.55 | 1,675 of 3,841 | 53.28 ms | 68.30 ms | 84 | 24.59 fps | 59 |
| A1636 Measure consecutive draw inputs | 30.31 | 1,086 of 2,731 | 52.13 ms | 66.55 ms | 57 | 26.21 fps | 58 |
| A1638 Publish four transform jobs together | 30.76 | 1,324 of 3,999 | 51.34 ms | 76.10 ms | 28 | 26.24 fps | 45 |
| A1640 Share unchanged shader constants | 31.04 | 1,149 of 3,848 | 51.39 ms | 67.36 ms | 34 | 26.21 fps | 38 |
| A1642 Count compatible triangle lists | 29.54 | 1,545 of 3,368 | 53.93 ms | 88.07 ms | 134 | 21.80 fps | 60 |
| A1644 Check whether scenery draws can run independently | 29.73 | 1,697 of 3,864 | 52.07 ms | 69.11 ms | 74 | 23.80 fps | 60 |
| A1646 Combine triangle lists within one visible part | 31.89 | 885 of 3,828 | 51.67 ms | 75.42 ms | 19 | 25.84 fps | 49 |
| A1648 Measure stencil use and repeated mesh indices | 30.60 | 1,137 of 3,428 | 51.63 ms | 73.27 ms | 37 | 24.29 fps | 50 |
| A1650 Time mesh preparation on the game thread | 31.23 | 1,087 of 3,685 | 51.86 ms | 72.13 ms | 54 | 25.35 fps | 59 |
| A1652 Compare decoded mesh inputs in drawing order | 29.86 | 1,786 of 4,306 | 53.15 ms | 82.79 ms | 73 | 24.99 fps | 49 |
| A1654 Send medium transforms to a second worker | 31.33 | 849 of 2,695 | 51.87 ms | 71.92 ms | 42 | 25.27 fps | 51 |
| A1656 Send groups of transforms to the second worker | 30.86 | 1,271 of 3,828 | 52.00 ms | 70.76 ms | 56 | 24.49 fps | 57 |
| A1658 Profile game CPU before and after the first draw | 31.00 | 1,227 of 3,844 | 52.89 ms | 90.18 ms | 71 | 23.60 fps | 54 |

A1350 averaged **29.87 fps while firing on the move**, with 1,246 of 2,930 frames late. During the slowest 60, the renderer waited an average of 14.98 ms per frame for commands. All 238,033 sampled vertex calculations matched. The renderer replaced the index buffer 89 times without an added wait or failure.

The two fights differed. A1350 averaged 320 draws while firing, up from 287 in A1336. To compare similar scenes, we grouped firing frames by 10 units of bridge position and exact draw count. Each of 365 groups received the smaller frame count of the two runs, for a total weight of 709. Average frame time fell from 32.80 to 31.74 ms and the late share fell from 37.4% to 25.7% in that subset. The full runs above include every moving frame on each first approach. The slower sections still need work.

A1356 fetched mesh records earlier. Moving fire averaged **31.23 fps**, with 939 of 3,065 frames late. The slowest 60 firing frames included 11 frames during screenshot capture. After excluding capture windows, the slowest 60 consecutive firing frames averaged **26.36 fps** with 56 late. All 232,785 sampled vertex calculations matched. The index buffer rotated 89 times without an added wait or failure.

Draws per frame while firing fell from 320 in A1350 to 303 in A1356. Matching position and exact draw count as above gave 344 shared groups with a total weight of 634 frames. Frame time changed from 33.29 to 33.25 ms and the late share fell from 40.8% to 39.2%. Renderer CPU time fell from 26.68 to 26.10 ms, while the wait for commands grew from 4.78 to 5.41 ms. The higher average over the full drive does not establish a speedup at comparable load.

A1360 indexed the list of shader plans. The slowest 60 firing frames averaged **23.14 fps**. Ten coincided with screen capture. Outside capture windows, the slowest 60 averaged 25.24 fps and 58 ran late. A1362 inlined the copies of smaller texture levels. Its slowest 60 firing frames averaged **26.50 fps**, with 42 late and no overlap with capture. All 4,608 sampled texture checks matched.

Firing involved fewer draws in A1362, about 297 per frame against 320 in A1350. Matching by bridge position and exact draw count gave 404 groups with a combined weight of 845 frames. The renderer used 0.81 ms less CPU time per frame, but waited 1.35 ms longer for commands. Total frame time rose from 32.48 to 32.89 ms and the late share rose from 34.0% to 38.2%. A1360 also took longer at comparable load, 33.32 ms against 32.72 ms in 353 shared groups. These measurements give us no reason to change the player build.

A1364 checked which memory regions could contain registered graphics resources before looking them up. The last report counted 22,806,528 requests on the reporting thread. Of those, 22,773,960 pointed into unmarked regions. The test still ran the full lookup on 45,502 of these, leaving 22,728,458 requests that skipped the search. The first approach ended sooner than the second. Its slowest 60 firing frames averaged 28.11 fps with 40 late.

The second approach reached farther across the bridge. Movement averaged **29.89 fps**. Of 2,568 frames, 1,136 missed the deadline. While moving and firing, 766 of 1,798 ran late. The slowest 60 firing frames averaged **25.97 fps** with 55 late, all outside screenshot capture. One of 36 temperature samples showed CPU cooling active. Comparing this farther drive to A1350 at the same positions and draw counts gave 296 shared groups with a combined weight of 489 frames. Frame time rose from 32.34 to 33.43 ms. The table above uses the first approach throughout.

We saw slow frames well after shader preparation. In A1350, A1356, A1358, A1360 and A1362, all 14,412 moving and firing frames on the first approach came after the last change in material count or nonzero compile time. The slowest 60 consecutive firing frames in each run averaged between 23.14 and 26.50 fps. A1358 recorded CPU samples, so we use it only to locate the slowdown.

A1366 separated mesh lookup records from index data. Even after excluding screenshot intervals, all 60 frames in its slowest firing stretch missed the deadline. That stretch averaged **25.515 fps**.

A1368 compared two groups of graphics settings at a time. Its slowest 60 firing frames averaged **27.71 fps** without a screenshot overlap. During moving fire, A1368 averaged 296 draws per frame against 320 in A1350. At matching bridge positions and draw counts, the weighted frame time was **33.145 ms in A1368** and **32.686 ms in A1350** across 386 groups. The higher overall average does not establish a speedup. All 4,160 sampled settings comparisons and 245,147 checked vertices agreed with the original calculation.

A1378 moved more vertex preparation to a worker. During moving fire it averaged 284 draws per frame, compared with 320 in A1350. At the same positions and draw counts, the weighted mean rose from **31.965 to 32.262 ms** across 417 groups. In the smaller sample of 63 groups with at least 350 draws, it fell from **35.470 to 34.829 ms**. Both times exceed the 33.33 ms budget. All 239,194 sampled vertex checks agreed with the original calculation.

The table includes every recorded frame in each moving segment. We also checked the slowest consecutive firing stretches outside screenshot capture. In A1376, all 60 frames in the slowest stretch ran late, averaging **21.71 fps**. In A1378, 47 of 60 were late at **27.60 fps**. The drives reached different points on the bridge, so the averages alone cannot tell us whether the change helped.

**Does the game run out of room to send graphics work?** A1380 recorded command and vertex storage separately. Its first drive ended early, so the table covers only 963 moving frames. The second drive reached farther. It averaged **30.23 fps** over 3,868 moving frames, with 1,510 late. While firing it averaged **29.99 fps**, with 1,087 of 2,582 late.

Outside screenshot capture, the slowest 60 consecutive firing frames on that second drive averaged **27.29 fps** and 54 ran late. The game thread used **35.32 ms** per frame, split between 12.54 ms before the first draw and 22.78 ms from that draw through the frame copy. The 30 fps budget is 33.33 ms. The game thread alone exceeded the budget in 55 of those 60 frames. None waited for command or vertex space. Across all 2,474 firing frames outside capture, only 21 waited for that space. Rendering overlaps game work, so a late display can reflect earlier work.

A1382 moved the 2,956 bytes of pixel settings out of each queue entry, leaving a 384-byte command. All 237,283 sampled vertex results matched. We grouped frames by tank position and exact draw count while moving and firing. Weighting each group by the smaller sample gave 687 matched frames per build. Renderer CPU time fell from 27.10 ms in A1350 to 26.69 ms. The renderer waited longer for commands, and frame time went from 34.23 to 34.36 ms. The slowest 60 firing frames clear of screenshot capture still averaged **24.01 fps**. Both builds remain experiments.

**Does reusing vertex constants prevent tank fight drops?** A1384 reused the constants on 1,319,021 of 3,211,264 draws in complete reporting groups. That avoided copying 19.5% of the requested bytes. All 25,039 checks on those groups and 237,403 sampled vertex comparisons passed.

While the tank moved and fired, 1,159 of 2,714 frames ran late. Outside screenshot capture the slowest 60 firing frames averaged 26.82 fps, with 57 late. In a comparison with A1350 at the same positions and draw counts, 984 matched frames per build took 33.14 ms before the change and 33.27 ms after. Renderer CPU time fell from 27.11 to 26.15 ms, but time waiting for commands rose from 4.29 to 5.53 ms. The change did not improve frame pacing.

**Does a deeper queue help the Metropolis tank fight?** In A1380, the 256 available vertex jobs were all busy on 2,232 of 3,342,336 recorded attempts. A1396 allowed 512 outstanding jobs and peaked at 463. The larger queue handled all 3,145,728 attempts in the completed batches, and 233,289 checks of vertex results matched.

For a closer comparison we used the drive that went farthest in each run. We matched frames while firing by tank position and exact draw count. The 721 frames per build took **33.45 ms in A1380 and 34.64 ms in A1396** on average. Renderer CPU time fell from 26.56 to 25.94 ms, while time waiting for commands rose from 5.17 to 6.95 ms.

While moving and firing, 1,070 of 2,335 frames were late. The slowest 60 consecutive firing frames fell outside screenshot capture. The game thread spent an average of 38.15 ms of CPU time preparing those frames and exceeded its own budget on all 60. At the display, 59 of the 60 frames missed their deadlines. The installed build is unchanged.

**How much time does sound take during the tank fight?** In A1406 the slowest 60 consecutive firing frames averaged 42.35 ms. The game thread used 39.25 ms of CPU time per frame, including 1.33 ms inside the audio mixer. Waiting for the audio worker during mixing added another 1.56 ms of elapsed time. Even removing those two costs would leave frames above the 33.33 ms target. This diagnostic adds timing work and saves screenshots. With intervals around the captures excluded, the slowest uninterrupted 60 firing frames still averaged just 24.18 fps.

**Does the tank fight use all four CPU cores?** In A1422, the slowest 60 consecutive firing frames outside screenshot captures averaged 24.00 fps. Of those 60 frames, 59 missed the deadline. The main thread alone used more than 33.33 ms on 56 frames. Across the same stretch the game used 101.71 ms of CPU time per frame on average, and none of those frames exceeded the combined 133.33 ms budget. Other processes and dependencies limit how much of that spare time a worker could use.

The table includes captures. Ten frames in the slowest firing stretch overlapped a capture. Excluding captures still left a run of 60 consecutive moving frames below 30 fps, averaging 23.74 fps.

**Did the smaller queue improve the tank fight?** A1438 kept 256 job slots and shared storage for comparison data. On the bridge approach, 1,627 of 3,224 firing frames ran late. The main thread alone took over 33.33 ms on 42 of the slowest 60 consecutive firing frames outside screenshot captures.

Those 60 frames came from a different part of the bridge than the slowest stretch in A1422. Matching the two runs by position, draw count and geometry gave 232 comparable firing frames per run. They averaged 33.37 ms in A1422 and 32.91 ms in A1438. Matching by distance along the bridge alone gave 1,987 frames per run and nearly identical times of 33.68 and 33.69 ms. Both comparisons exclude captures and cover only the measured approach.

**Did A1448 keep the tank fight above 30 fps?** The farthest ride averaged 30.28 fps while moving and 30.24 fps while firing. It covered a shorter stretch of the bridge than A1438. Of 2,175 firing frames, 877 took more than 33.33 ms.

Outside screenshots, the slowest 60 consecutive firing frames averaged 23.68 fps. The game thread used 38.28 ms of CPU per frame on average in that stretch and exceeded the entire frame budget 52 times. The 256 job slots filled on 1,508 of 3,211,264 attempts across the run.

Matching only by distance along the bridge gave 1,835 firing frames per run and favored A1448 by 0.90 ms. Those frames averaged 301 draws in A1448 and 325 in A1438. Matching by position, draw count and geometry left 268 comparable firing frames per run. A1438 took 32.79 ms per frame and A1448 took 33.26 ms. The higher average fps did not carry over to comparable firing frames.

**What slows the tank fight when no screenshots are being taken?** A1450 recorded CPU samples on one ride with the same settings as A1448. The slowest 60 consecutive firing frames outside captures averaged **23.58 fps**. All 60 were late. The game thread alone used more than 33.33 ms on 57 of them. It averaged 16.15 ms before the first draw and 22.39 ms from there to the end of the frame.

The profiler had complete samples on both sides of the first draw for 48 of those 60 frames. Extra work before the first draw included sound mixing and physics. Later samples included vertex processing and command submission. No single routine accounted for the slowdown. A1450 covered less of the bridge than A1448 and included extra instrumentation. Its row includes screen captures, like the other rows.

**Does sharing work between the two audio channels help in the tank fight?** A1452 reused a mono contribution to the room effect when both channels had identical gains. The channel sums stayed separate. The tank went farther on this ride than in A1448. Of 3,023 firing frames, 1,447 missed the 30 fps deadline.

On 130 firing frames per run matched by location, geometry and draw count, A1452 took 32.17 ms per frame against 33.99 ms for A1448. Matching by draw count alone covered 1,499 frames per run and reversed the result, at 33.43 and 33.16 ms. This is too sensitive to the route to call a win. In the slowest 60 firing frames outside captures, the game thread averaged 13.94 ms before the first draw and 25.05 ms after it. It exceeded 33.33 ms on all 60 frames. The table includes captures.

**What makes the tank fight dip below 30 fps?** A1454 recorded CPU instructions before and after the first draw of each frame. We compared 369 firing frames on each side of the 33.33 ms game thread budget, matching by draw count and geometry. Frames over budget averaged 17.80 million instructions, up from 15.39 million. The extra work split almost evenly between the two parts of the frame. In the slowest 60 firing frames, the game thread alone averaged 36.95 ms and went over budget 57 times.

A1456 moved less common cases out of the routine that sends geometry to the renderer. The routine shrank from 4,848 to 1,488 bytes. Matching by draw count and geometry gave 33.32 ms per frame against 33.60 ms in A1454. Adding position to the match left 264 frames per run and reversed the result, at 33.58 and 33.31 ms. The smaller routine showed no consistent advantage. The two tests also differed in combat load. Their slowest 60 firing frames averaged 397 draws in A1456 and 307 in A1454.

**Can Halo 2 reuse more drawing settings on the bridge?** A1462 reused the previous settings when only the colors changed. This shortcut applied to 155,779 of 7,208,960 requests (2.16%). All 25,096 spot checks agreed with a full rebuild. We matched 248 firing frames per run by tank position, draw count and geometry. Frame time averaged 34.17 ms with the change and 33.76 ms in A1454. We left it out of the player build.

Two earlier tests added timers to find where the game thread spends its time. In the slowest 60 firing frames of A1458, preparing materials took 4.43 ms per frame including the cost of timing it. In A1460, we sampled one draw per 32 calls. Across 734 firing frames where game CPU time exceeded 33.33 ms outside captures, preparing and submitting deferred draws took an estimated 8.29 ms per frame. That includes several steps and time spent waiting. The two measurements overlap and come from different runs.

In A1462 the slowest 60 firing frames included 11 during screen captures. Outside capture windows, the slowest 60 averaged 25.06 fps. The game thread alone averaged 37.35 ms and took over 33.33 ms on 53 of those frames.

**Does switching distant models to a lower detail level sooner help the tank fight?** A1468 tried this while keeping nearby models, fixed levels and effects on their existing paths. The adjustment crossed one distance threshold in 27,118 of 499,712 checks (5.43%) through the last complete report. The game can still keep the previous level to avoid flickering, so those counts describe decisions before that final check.

We matched 1,071 firing frames per ride by position. A1468 took 33.95 ms per frame against 33.44 ms in A1454. Matching by position, draw count and geometry gave 221 frames per ride and nearly identical results at 32.93 and 32.95 ms. The slowest 60 firing frames averaged 23.29 fps in A1468. The game thread alone took 39.17 ms per frame over that stretch. We left the player's detail settings unchanged.

In A1466 the tank averaged 30.50 fps while moving, but 1,370 of 3,659 frames took longer than 33.33 ms. Sampling one draw in 32 during the slowest 60 firing frames put the time spent preparing and sending deferred draws at about 12.40 ms per frame. That estimate includes waiting and the cost of the timers. A1464 placed frequently used functions closer together in memory. On 226 firing frames per run matched by position, draw count and geometry, A1464 took 32.94 ms against 32.40 ms in A1454.

**Does grouping renderer notifications keep Metropolis above 30 fps?** A1472 let the renderer pick up several commands at once. It avoided taking the queue lock for 5,083,111 of 6,684,672 commands through the last complete report. On 408 firing frames per run matched by position, draw count and geometry, A1472 took 33.37 ms per frame against 33.48 ms in A1454. The share of late frames fell from 41.8% to 40.1%. Matching only by position gave 1,217 frames per run and reversed the result, at 33.85 ms against 33.40 ms. We need more evidence before changing the player build.

The slowest 60 consecutive firing frames in A1472 averaged 23.48 fps. Nine overlapped a screen capture. The slowest uninterrupted stretch of 60 firing frames outside captures averaged 25.62 fps. The game thread alone exceeded the 33.33 ms budget on 53 of those frames and averaged 36.14 ms.

A1470 reused unchanged shader constants on the current queue. It averaged 31.17 fps while moving, but 903 of 3,113 frames were late. On 355 firing frames per run matched by position, draw count and geometry, A1470 took 33.42 ms per frame against 32.47 ms in A1454. The test avoided copying about 369 MiB through the last complete report while increasing the reserved memory by about 167 KiB.

**Does the Metropolis tank fight hold 30 fps?** A1476 averaged 30.64 fps while moving and 30.48 fps while firing. The slowest 60 consecutive firing frames averaged 25.09 fps, including 12 frames during a screen capture. Away from captures the slowest 60 averaged 26.49 fps. The game thread used 34.83 ms per frame in that stretch and exceeded 33.33 ms on 33 of the 60 frames.

A1476 copied three streams of vertex data together on 461,077 of the first 1,638,400 eligible packing calls. All 1,156 spot checks matched the original bytes. Matching the rides only by position favored A1476, which had about 16 fewer draws per frame. On 312 firing frames per run matched by position, draw count and geometry, A1476 took 32.88 ms against 32.02 ms for A1454. The share of late frames rose from 30.3% to 41.2%. The player build stays unchanged.

A1474 combined grouped render notifications with separate counters for the threads that submit and finish vertex transforms. We matched 223 firing frames per run by position, draw count and geometry. A1474 averaged 33.59 ms per frame against 34.09 ms for A1454. Matching only by position gave 999 frames per run and reversed the result, at 34.19 ms against 33.59 ms. The slowest 60 consecutive firing frames included nine frames during a capture. Outside captures the slowest 60 averaged 24.97 fps, with 58 late. The game thread exceeded its 33.33 ms budget on 50 of those frames.

**How much of a Metropolis frame goes to simulation?** In A1480 the game thread spent an average of 5.25 ms on simulation ticks and 22.42 ms preparing the view across 2,572 firing frames outside screen captures. In the slowest 60 of those frames the averages rose to 6.51 ms and 23.87 ms. Nine of the 60 frames ran two ticks. Even the other 51 frames averaged 34.78 ms of game-thread work each, already above the 33.33 ms frame budget.

A1480 averaged 30.14 fps while firing. The slowest 60 consecutive firing frames averaged 22.67 fps and included 11 frames during a screen capture. Excluding captures, the slowest 60 averaged 26.14 fps and 51 were late. In A1478 all 60 frames in the slowest firing stretch were late, with no capture in progress. Both runs measured the A1474 code with additional timers. The player build is unchanged.

**Do faster material checks help in Metropolis?** A1482 kept shader and sampler flags next to the saved material settings. All 39,872 checks against the original descriptors agreed. While firing, the tank run averaged 30.14 fps. Its slowest 60 consecutive firing frames averaged 24.26 fps with 12 frames during a screen capture. Outside captures the slowest 60 averaged 24.58 fps, with 58 late. The game thread averaged 38.01 ms in that stretch.

Compared with the same setup without this change (A1474), 382 firing frames per run matched by position, draw count and geometry took 33.43 ms each in A1482 and 33.93 ms in A1474. Matching 1,089 frames per run by position alone reversed the result at 34.15 ms versus 33.71 ms. The faster figure needs a repeat. The player build is unchanged.

**Does moving vertex work off the game thread improve the tank fight?** A1484 sent another 1,102,293 jobs to the vertex worker, covering 57,738,722 vertices across segmented or scattered inputs. All 5,276 extra spot checks agreed with the original output. The tank averaged 29.74 fps while firing. The slowest 60 firing frames averaged 25.34 fps with 12 frames during a screen capture. Away from captures the slowest 60 averaged 25.37 fps. Of those, 59 were late and 36 exceeded the budget on game-thread CPU time alone.

On 374 firing frames per run matched by position, draw count and geometry, A1484 averaged 34.17 ms versus 34.60 ms on A1474. On 1,126 frames per run matched by position alone, A1484 averaged 34.95 ms versus 34.08 ms on A1474. The run does not establish a consistent speedup.

**How much work can a simpler texture path handle?** A1486 used the normal mip chain directly for eligible flat textures. It handled 2,666,798 of 6,881,280 sampler calls through the last report. All 57,796 checks matched the ordinary path byte for byte. With 329 firing frames per run matched by position, draw count and geometry, A1486 averaged 33.83 ms versus 34.17 ms on A1474. Matching by draw count and geometry alone reversed the result at 33.76 versus 33.39 ms across 1,163 frames each.

A1486 averaged 29.83 fps while firing. The slowest 60 firing frames averaged 25.10 fps, including 12 frames during a screen capture. Away from captures the slowest 60 averaged 25.56 fps. Game-thread CPU time alone exceeded 33.33 ms in 58 of the 60, averaging 36.83 ms. Neither trial replaces the player build.

After [the upstream Android menu report](https://github.com/kirklandsig/halo2-decompiled/pull/2564), we checked the CubeXX's Mali-G31 separately. On OpenGL ES 3.2 we drew the same triangles with shared and expanded corners in 512 offscreen comparisons. These included 256 cases that stopped halfway through a quad and draws ending exactly at a buffer page boundary. All 524,288 pixels matched. This checks the index path in isolation. It does not cover every menu.

**Where does the tank spend time copying vertices?** A1488 timed one randomly selected draw in each group of 32. The 2,031 firing frames away from screen captures included 30,386 samples. They put the amount of geometry copied at about 856 kB per frame. One group of vertex layouts accounted for about 487 kB. The measured step used an estimated 4.29 ms of game-thread CPU time per frame. Adjacent timer calls alone cost about 0.96 ms at that scale. The extra timing and logging affect the test, so the 28.21 fps result is a diagnostic.

**Does sharing constants speed up the combined build?** A1490 reused vertex shader constants on 1,126,653 of 3,014,656 jobs. This avoided copying 362,354,784 bytes. All 23,506 checks matched. The simplified texture path also matched in 59,977 checks.

A1490 averaged 29.11 fps firing and 24.52 fps during its slowest 60 consecutive firing frames. None overlapped a screenshot. The game thread used 38.82 ms per frame in that stretch and exceeded the budget in 57 of the 60. With 251 firing frames per run matched by position, draw count and geometry, A1490 took 34.35 ms per frame versus 33.42 ms on A1474. The combined build saved copies but took longer in this comparison.

**Did reading several vertex streams together speed up the tank fight?** A1492 scanned each group of vertex indices once for 11 layouts. This covered 2,264,075 of the first 3,407,872 vertex jobs. It averaged 31.76 fps while firing, with 747 of 2,671 frames late. The slowest 60 firing frames averaged 26.13 fps and included 13 frames that overlapped screen captures. Away from captures, the slowest 60 averaged 26.74 fps. In that stretch, the game thread used 34.86 ms per frame and the renderer used 29.14 ms. Those times overlap.

The tank traveled a different distance in each run. Matching position, draw count and geometry gave a common weight of 264 firing frames per run. On that comparison, frame time went from 33.50 ms on A1484 to 33.16 ms on A1492. The share of late frames fell from 42.4% to 39.2%. The game thread spent 20.51 ms after drawing began, compared with 20.28 ms on A1484. The higher average for the whole ride overstates the evidence for this change.

**How often can the tank renderer reuse vertex data?** A1494 sampled one vertex job in each group of 32. In 2,478 firing frames away from screenshots, about 762 of the estimated 770 kB copied per frame came from a single geometry cache. That suggested testing whether the game could keep one copy of the data until the resource changed.

A1496 copied each eligible vertex range when the game loaded it and compared the live bytes in one randomly selected job per 64. During 2,307 firing frames away from screenshots, all 12,530 sampled jobs that used the specialized vertex path matched. The estimated volume was 697 kB per frame. All 370 such samples matched during the slowest 60 firing frames. Those frames averaged 22.60 fps, and every one ran late. The game thread used 40.92 ms per frame. Both A1494 and A1496 added diagnostic work. Matching those samples alone cannot guarantee that future jobs will always match.

**Did moving the copies to the worker help?** A1498 checked each range against the current bytes before allowing the worker to read the saved copy. The game retained the old copy until its last reader finished. Of the first 2,883,584 jobs, 928,324 qualified. The guard prevented two attempts to reuse storage with a possible reader. None of the byte comparisons found a change.

A1498 averaged 29.74 fps while firing. Of 2,258 firing frames, 1,007 missed the deadline. Its slowest 60 firing frames averaged 24.98 fps, with 15 frames overlapping screen captures. Away from captures the slowest 60 averaged 25.39 fps, with 54 late. The game thread alone exceeded 33.33 ms in 35 of those frames.

We grouped firing frames by position, draw count and geometry. Against A1484, the earlier version of the same path, the common sample weight was 205 frames per run. Frame time rose from 33.34 to 34.10 ms. Against A1492, which reads several vertex streams together, the common weight was 288 per run. Frame time rose from 31.65 to 32.95 ms and the share of late frames rose from 28.5% to 41.4%. The two comparisons cover different parts of the battle. Neither supports moving this change into the installed build.

**Did reading the saved vertex streams directly help?** The Metropolis tank fight still fell below 30 fps. A1500 let the worker read 900,860 contiguous inputs directly through the last full report. That included 427,745 inputs that needed padding on the last block. The game thread still compared the source bytes before handing them over. No differences turned up.

While firing on the move, A1500 averaged 28.35 fps and missed the deadline on 1,528 of 2,670 frames. The slowest 60 consecutive firing frames averaged 22.02 fps, including 11 frames during screen capture. Away from captures the slowest 60 averaged 23.52 fps. All 60 ran late. The game thread alone used 39.23 ms per frame, split between 15.88 ms before the first draw and 23.35 ms from that draw onward.

We grouped firing frames away from screen captures by tank position, draw count and geometry. Against A1484 the common weight was 247 frames per run. Frame time rose from 34.69 to 35.44 ms in A1500. Against A1492, which copies several streams together, the common weight was 320 per run. Frame time rose from 32.69 to 33.28 ms and late frames rose from 34.0% to 46.9%. The two comparisons cover different samples.

**What if the same vertex data could be reused with fewer checks?** A1502 tested that upper limit. It checked the first few reads, sampled later reads and compared data again when retiring buffers. The checks found no mismatches, but a change between samples could go undetected. This build stays in the lab.

While firing on the move A1502 averaged 29.25 fps. It missed 1,373 of 2,985 deadlines. The slowest 60 consecutive firing frames averaged 22.65 fps with 11 frames during screen captures. Away from captures the slowest 60 averaged 23.61 fps. The game thread alone took 38.71 ms per frame, split between 15.67 ms before the first draw and 23.03 ms from then on. All 60 frames ran late.

The comparison depends on which fights we can match. With position, draws and geometry held in narrow ranges, the common weight across three runs was 117 firing frames per run. Frame times averaged 32.62 ms in A1492, 33.25 ms in A1500 and 31.80 ms in A1502. Matching draws and geometry alone raised the common weight to 782. In that wider sample the same builds averaged 32.50, 34.20 and 33.01 ms. There is no consistent advantage over A1492.

**Did splitting the audio work improve the tank fight?** A1504 used a second CPU core for independent filters while preserving the order in which sounds mix. A separate ARM test matched output and filter state on 33,299 audio buses. On the CubeXX, 3,083 checks of 658,941 accepted results matched through the last complete report. The mixer had to wait for the extra worker in 14,229 of 63,483 groups.

With screen captures excluded, the slowest 60 firing frames averaged 25.21 fps. The game thread took 36.31 ms per frame there and exceeded the 33.33 ms budget 42 times. In A1492, the slowest firing stretch at almost the same spot averaged 26.74 fps. Matching position, draws and geometry across the ride gave 390 firing frames of common weight per build. A1492 took 32.00 ms per frame and A1504 took 32.12 ms. The extra worker did not improve frame pacing.

**What still slows the tank fight?** A1506 grouped vertex reads, reused unchanged shader constants and took a shorter path for simple textures. It avoided copying 381 MB of constants over the run. The slowest 60 firing frames outside screen captures averaged 25.71 fps, with 54 late. Comparing firing frames in the same position, draw count and geometry ranges gave only 114 frames of common weight per build. A1492 took 32.37 ms per frame and A1506 took 31.78 ms. Matching only draws and geometry covered 877 frames of common weight and reversed the result, 32.33 versus 33.10 ms. The evidence for a speedup is inconclusive.

A1508 recorded CPU stalls on the A1492 rendering path. Outside screen captures, firing averaged 30.12 fps, but 684 of 1,693 frames still missed 33.33 ms. In the slowest stretch of 60 moving frames, the tank fired in 47 frames and the game thread exceeded 33.33 ms in 59. It averaged 16.50 ms before the first draw and 22.19 ms after it. The render thread ran in parallel and used 25.06 ms per frame. During the drawing phase of those 60 frames, the game thread averaged 10.01 million cycles waiting on data loads and 4.50 million on instruction fetches. These counters can overlap and do not predict the savings from any one change.

**Does avoiding texture locks keep the tank fight above 30 fps?** A1512 checked whether a texture could still be in use before locking the list. One thread avoided 21,413,943 locks through its last report. With position, draw count and geometry matched, A1492 and A1512 averaged 32.28 and 31.78 ms per firing frame across a common weight of 284 frames. Matching only draw count and geometry gave 31.30 and 32.14 ms across 1,319 frames. The two comparisons disagree on whether this change helps.

Away from screen captures, A1512 averaged 31.08 fps while firing. In its slowest 60 consecutive firing frames the game thread alone exceeded 33.33 ms in 59 frames, averaging 14.805 ms before the first draw and 22.682 ms from there to the end of the frame. All 60 frames missed the display deadline.

A1514 tested a separate change on the A1492 rendering path. It sorted scattered vertex reads and remapped the indices to preserve triangle order. With position and rendering load matched, A1492 and A1514 averaged 32.70 and 32.82 ms over a common weight of 213 firing frames. All 60 frames in A1514's slowest firing stretch ran late, with no screen captures during that interval. Neither experiment demonstrated a consistent speedup.

**Does reusing a vertex shader keep Metropolis at 30 fps?** A1520 averaged 30.05 fps in motion and 29.98 fps while moving and firing. Its tank stopped earlier on the bridge than in A1518. The slowest 60 firing frames averaged 25.82 fps overall and 26.47 fps after excluding screen captures. In the latter window, the game thread alone exceeded 33.33 ms on 46 frames.

The game reused analysis only when the program matched through its final instruction and wrote no constants. The last report recorded 404,104 hits and 906 checks against the original routines. Matching position, draw count and geometry across a common weight of 399 firing frames gave 32.22 ms per frame for A1492 and 32.60 ms for A1520. A separate object search change in A1518 gave 34.34 ms against 33.64 ms on its matched control over 163 frames. Neither test established a speedup.

**Does the CubeXX work on the next frame while drawing?** Yes. In 2,437 A1518 firing intervals away from screen captures, the previous frame's presentation call returned an average of 8.23 ms after the game queued the display copy. On average, 7.78 ms of that interval came before the next frame's first draw. The game thread spent 1.24 ms off CPU across the whole period before that draw, leaving at least 6.53 ms of CPU work overlapping presentation. The timestamps measure the return from the call. They do not measure when the panel shows the frame.

**Did faster shader analysis prevent drops in the tank fight?** A1526 took the shorter path on 622,591 of 622,592 requests and passed 3,259 comparisons with the original analysis. It averaged 30.85 fps while moving and firing, with 915 of 2,590 frames late. The slowest 60 consecutive firing frames averaged 24.35 fps. Excluding screen captures raised that figure to 26.58 fps. The main thread alone used 35.19 ms per frame in that second stretch, already over the 33.33 ms budget.

A comparison by tank position, draw count and geometry gave a common weight of 296 frames. Average frame time was 32.16 ms for A1492 and 32.97 ms for A1526. The shortcut covered nearly every request, yet this comparison showed no improvement in frame time.

A1522 and A1524 sampled different parts of draw preparation. In the slowest stretch clear of captures in A1524, the game prepared about 595 materials per frame and reused about 353 descriptors. Sampling adds work, and the tank routes varied in length. Treat those two runs as diagnostics.

**How close is a 29.98 fps tank ride to a steady 30?** In A1532, 43% of the moving frames missed the 33.33 ms budget. During the slowest 60 firing frames clear of screen captures, the main thread alone used 37.21 ms per frame and exceeded budget on 52 frames. All 60 finished late. This test changed how 13 vertex programs read constants. The original and revised paths agreed on 87,426 checks.

Three independent experiments used the same A1492 starting point. Each comparison groups firing frames by tank position, draw count and geometry. The available matches differ between rides.

| Change | Matched frame weight | A1492 mean | Trial mean | Slowest 60 firing frames clear of captures |
| --- | ---: | ---: | ---: | ---: |
| A1528 Smaller copies | 241 | 32.33 ms | 33.38 ms | 24.04 fps |
| A1530 Reuse decoded instructions | 232 | 32.21 ms | 32.13 ms | 24.77 fps |
| A1532 Shorter addressing | 477 | 31.89 ms | 33.03 ms | 23.70 fps |

The A1530 cache served 83.47% of requests. Its small difference in mean time came with a larger share of late frames, rising from 28.2% to 31.0% in the matched sample. These results give us no reason to change the installed build.

**Does batching short audio loops help in the Metropolis tank fight?** The mixer combined work on just 796 of 1,966,080 recorded calls in A1536, about 0.04%. The tank ride averaged 30.06 fps, yet 43% of its moving frames ran late. During the slowest 60 consecutive firing frames clear of captures, the main thread used 40.14 ms per frame on average. It exceeded 33.33 ms on every frame in that stretch.

We tested two changes independently against A1492. Each comparison groups firing frames by tank position, draw count and geometry. The two rides yielded different matches.

| Change | Matched frame weight | A1492 mean | Trial mean | A1492 late | Trial late |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1534 Physics query traversal | 287 | 31.89 ms | 31.90 ms | 31.4% | 28.2% |
| A1536 Audio loop batching | 272 | 31.59 ms | 32.34 ms | 24.5% | 31.3% |

The physics comparison preserved the order of 341,141 results in 131,118 ARM queries. The mixer produced identical samples and playback state across 65,536 test calls. Neither change showed a clear reduction in frame time. Both remain private experiments.

**How much did the new vertex check help in Metropolis?** The tank ride averaged 30.73 fps, but the game never reached the new scan. Draws without indices take a separate path. For indexed draws, the game can skip the scan when every possible 16-bit index fits. The test build logs the first scan. We verified the full recording and found no such report. The ride shows how much results can vary between runs.

The slowest 60 firing frames in A1540 averaged 25.78 fps, clear of screen captures. The game thread alone used 35.03 ms per frame on average and exceeded the 33.33 ms budget on 41 of those frames.

A1538 avoided more than six million comparisons of unused texture stages across the run. All 29,478 sampled checks agreed. For each build we matched firing frames with A1492 by tank position, draw count and geometry, excluding screen captures. The matched samples differ between rides.

| Change | Matched frame weight | A1492 mean | Trial mean | A1492 late | Trial late |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1538 Texture stage checks | 302 | 31.70 ms | 32.50 ms | 27.7% | 31.9% |
| A1540 Vertex scan, inactive | 203 | 32.57 ms | 32.56 ms | 37.2% | 31.6% |

Neither result supports changing the installed build.

**Did smaller index tables speed up the tank fight?** A1546 cut the space reserved for index data from 14.88 MiB to 2.36 MiB at the last full report. These figures cover the table contents only. We recorded 3,098 successful checks and no allocation failures. Frame times stayed above the 30 fps budget during heavy fire. In the slowest 60 firing frames clear of screenshots, the game thread averaged 38.90 ms and exceeded 33.33 ms on 57 frames.

In A1544 the texture test reused 3,014,575 layouts and matched the original sampler in all 63,230 checks. During the slowest 60 frames of moving fire, the game thread took 35.85 ms per frame and missed the 33.33 ms budget on its own 39 times. None of those frames overlapped a screenshot.

We compared each trial with A1492 during moving fire, grouping frames by tank position, draw count and geometry and excluding screenshots. Each comparison has its own set of matches.

| Change | Matched frame weight | A1492 mean | Trial mean | A1492 late | Trial late |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1542 Draw command layout | 308 | 32.17 ms | 32.33 ms | 28.9% | 29.0% |
| A1544 Texture layout reuse | 436 | 32.27 ms | 32.95 ms | 31.7% | 37.2% |
| A1546 Index tables on demand | 179 | 32.28 ms | 32.57 ms | 30.4% | 33.3% |

All three trials took longer on average in the matched samples. The public build is unchanged.

**Can a second core prepare Halo 2 materials?** In A1552 the vertex worker reproduced 40,960 sampled material records with no reported mismatch. The main thread still prepared the real draw. This was a partial check of the handoff. The worker logged five complete batches of 8,192 checks, short of the eight required for this test. No player build uses this experiment.

In A1550 a smaller record cut capture time to 6.51 microseconds on eligible calls, compared with 7.65 microseconds for the original setup. Only 18.1% of the samples qualified. After counting the time spent on rejected requests, the estimate was **1.40 ms of extra work per 1,000 requests** before queuing. All 20,056 replay comparisons matched.

We measured moving fire away from screenshots, matching each trial separately with A1492 by tank position, draw count and geometry. Each trial includes extra checks.

| Experiment | Matched frame weight | A1492 mean | Trial mean | A1492 late | Trial late |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1548 Full inputs | 199 | 33.39 ms | 34.27 ms | 42.2% | 50.2% |
| A1550 Smaller records | 333 | 31.46 ms | 32.82 ms | 24.2% | 35.9% |
| A1552 Worker comparison | 130 | 31.97 ms | 32.81 ms | 24.0% | 36.6% |

During the slowest 60 consecutive firing frames clear of screenshots in A1552, the game thread used 14.66 ms of CPU time before drawing and 24.13 ms from drawing onward. It exceeded the 33.33 ms budget on all 60 frames. Frame intervals and game thread CPU time cover different boundaries.

**How much time does the game thread need in heavy fire?** In A1556 the slowest 60 consecutive firing frames away from screenshots averaged 24.73 fps. The game thread spent 14.51 ms before drawing and 23.48 ms from drawing onward. That adds up to 38.00 ms on average. The thread alone went over the 33.33 ms budget on 58 of those frames.

A1556 used a lookup table for the ADPCM audio decoder. The last complete reports covered at least 3,342,336 blocks, with 1,328 comparisons to the original and no reported differences. We matched the tank position, draw count and geometry against A1492 during moving fire, excluding screenshots. At a common weight of 214 frames, the average went from 32.23 to 32.06 ms. When we matched by rendering load alone, it went from 32.00 to 32.90 ms over a weight of 1,089. The two comparisons disagree about the gain.

A1554 grouped four vertex positions at a time. Two shaders accounted for 1,736,166 of 1,736,704 groups. All 29,671 checks matched. With position and rendering load matched, the average went from 33.04 to 33.18 ms over a weight of 270. The slowest 60 firing frames outside screenshots averaged 23.79 fps. Both experiments remain in testing.

**Did A1560 hold 30 fps during the tank fight?** It cleared 30 on average, but 41% of moving frames missed the deadline. In the slowest 60 consecutive firing frames away from screenshots, the game thread spent 13.34 ms before drawing and 23.07 ms from drawing onward. It exceeded the 33.33 ms budget on 58 of those frames.

A1558 counted about 237 small groups per frame while moving and firing away from screen captures. The slowest 60 frames averaged 417 groups. Each group contained four vertices. A1560 processed the positions together in the two shaders responsible for those groups. The last complete report covered 1,867,776 groups. All 74,234 checks matched.

Matching tank position, draw count and geometry during moving fire away from captures gave a common weight of 424 frames. Frame time went from 31.81 ms in A1492 to 32.10 ms in A1560. Matching draw count and geometry alone gave 31.62 and 32.16 ms over a weight of 1,538. Neither comparison showed a speedup.

**Where does the game thread spend extra time during heavy fire?** A1562 recorded CPU samples on the game and graphics threads for all 3,494 moving frames. This recording adds work. We used it to compare lighter and heavier frames within one ride. Both groups cover moving fire away from screenshot captures.

| Game thread CPU time | Frames | Before first draw | From first draw onward |
| --- | ---: | ---: | ---: |
| At most 30 ms | 771 | 9.86 ms | 17.47 ms |
| At least 36 ms | 370 | 16.35 ms | 23.66 ms |

The heavier group spent an extra 6.49 ms before the first draw and 6.19 ms afterward. Simulation work and the view both change during the fight. In the slowest 60 consecutive firing frames the game thread alone took 41.38 ms on average. It exceeded 33.33 ms in all 60.

**Did removing the lock help?** A1564 let the game thread extend a draw until the graphics thread claimed it. Through the last full report, 1,410,735 of 1,412,629 attempts succeeded. The other 1,894 went through the normal queue. Away from screenshots, 52 of the slowest 60 consecutive firing frames ran late and the game thread averaged 35.83 ms.

Matching moving fire by tank position, draw count and geometry gave a common weight of 474 frames. Mean frame times were 31.80 ms in A1492 and 32.18 ms in A1564. Game thread CPU time from the first draw onward was almost identical at 19.38 and 19.37 ms. The higher overall frame rate relative to the diagnostic run does not establish a gain from removing the lock.

**Can Halo 2 combine small draws earlier?** In A1566 the slowest 60 consecutive firing frames away from screenshot captures averaged **24.32 fps**. The game issued about 378 short four-vertex draws per frame. Each came in a separate batch of commands. Across 3,042 firing frames away from captures, no batch contained two such draws.

The graphics queue already combined about 344 draws per frame in that slow stretch. The game thread still had to prepare them individually. It used 13.41 ms before the first draw and 24.85 ms from that point onward, averaging 38.26 ms in total. It exceeded 33.33 ms on 56 of the 60 frames.

**How much can the same build vary?** A1492 averaged 31.87 fps while moving. A1568 ran the byte-identical executable with the same control script and averaged 28.56 fps. The worst 60 consecutive firing frames in the repeat took 2.66 seconds, with no screenshot captures. Every frame in that stretch missed the deadline.

Matching moving fire by tank position, draw count and geometry gave a common weight of 202 frames. Mean frame times were **32.58 ms in A1492 and 32.06 ms in A1568**. The repeat missed 29.8% of deadlines in this smaller comparison versus 32.2% in the original. The order reversed when we matched by draw count and geometry alone. A single ride can give a misleading impression of a speed improvement.

**How much did the shorter queue setup save?** A1570 avoided initializing a draw slot twice on 3,858,130 of 3,866,624 requests. We compared it with both runs of the same reference executable. Grouping firing frames away from captures by draw count and geometry gave a common weight of 663 frames.

| RG CubeXX run | Mean frame time | Late frames | Game CPU from first draw onward |
| --- | ---: | ---: | ---: |
| A1492 reference | 32.33 ms | 35.0% | 20.03 ms |
| A1568 repeat | 33.20 ms | 40.6% | 20.06 ms |
| A1570 shorter setup | 32.65 ms | 37.8% | 20.01 ms |

The overall frame time fell between the two reference runs. The slowest 60 consecutive moving frames averaged **21.70 fps** with no screen captures. Only 15 of them included firing. In that stretch the game thread averaged 18.07 ms before drawing began and 24.32 ms afterward. All 60 exceeded the frame budget.

**Can a second CPU thread prepare materials for the tank fight?** A1572 had the vertex worker reconstruct material settings for eligible draws. Through the last complete report it matched **352,256 of 352,256** results byte for byte, covering 831,486 texture stages. The game thread still prepared the originals and the renderer continued to use them.

During the slowest 60 firing frames away from captures, the game thread used 14.61 ms before the first draw and 22.30 ms afterward. It exceeded 33.33 ms on 53 of those frames. Matching firing frames by tank position, draw count and geometry gave a common weight of 277 frames. A1492 took 31.96 ms and A1572 took 32.28 ms. The check establishes agreement on this route. The next test needs to measure how much work can safely leave the game thread.

**Did reading vertex data earlier help?** The tank in A1574 covered a shorter distance and we recorded 2,770 moving frames, compared with 4,087 in A1572. Its slowest 60 consecutive moving frames averaged **25.53 fps**. None overlapped with screenshots, and 55 missed the deadline.

We compared firing frames outside screenshot captures at similar tank positions, draw counts and amounts of geometry. With 291 frames of common weight, A1492 took 31.33 ms per frame and A1574 took 31.82 ms. The share of late frames rose from 26.3% to 28.2%. This comparison gives no reason to ship the prefetch change.

**Where does the tank fight spend its time?** In A1576 we timed 26 parts of the simulation across 11,771 calls to the update loop. The slowest 60 consecutive firing frames away from screenshots averaged **24.71 fps**, with 57 late. The game ran two simulation ticks on 13 of those frames and one on each of the other 47.

| Game thread CPU time per frame, excluding captures | All 2,161 firing frames | Slowest 60 in a row |
| --- | ---: | ---: |
| Before simulation ticks | 2.63 ms | 3.47 ms |
| Simulation ticks | 5.91 ms | 7.19 ms |
| View preparation and drawing | 23.37 ms | 25.04 ms |

The view alone used three quarters of the 33.33 ms budget in that slow stretch. Adding the simulation left about 1.1 ms for everything else on the game thread. These timings cover selected parts of the frame and include the cost of instrumentation.

**What happened when the worker took over material setup?** In A1578 the worker completed **892,928 jobs** through its last full report. We checked 22,015 against the original code with no differences. The other 870,913 ran only on the worker.

The slowest 60 consecutive moving frames included firing and no screenshots. They averaged **23.46 fps**. The game thread used 39.11 ms per frame, including 25.20 ms from the first draw onward. It exceeded 33.33 ms by itself on 59 of those frames.

We matched firing frames outside captures by tank position, draw count and geometry. With 284 frames of common weight, A1492 used 19.76 ms of game CPU time from the first draw onward and A1578 used 20.46 ms. Total frame time rose from 32.21 to 33.23 ms. A second comparison grouped frames by pre-draw instruction count, draws and geometry, using two runs of the same reference build. With 361 frames of common weight, the two references took 32.46 and 32.60 ms per frame. A1578 took 33.90 ms. Moving those jobs did not improve frame time.

**Which draws cost the most during heavy fighting?** A1580 sampled the game thread while it processed graphics commands and vertex streams. Away from screenshots, the slowest 60 consecutive moving frames averaged **24.68 fps** and all 60 were late. Requiring the tank to be firing moved the slowest stretch elsewhere. It averaged **26.40 fps**, with 53 late.

Of 7,320 game thread samples in that firing stretch, 2,877 fell inside the two drawing paths. Two versions of the same four-vertex command accounted for 1,077 samples. That works out to roughly **5.15 ms per frame** on the game thread. This is the cost of the whole draw path for those commands. Only part of that time goes to reading the commands themselves.

We discarded two incomplete profiling records. A short sample count also left a diagnostic counter one step behind. We checked the actual frame sequence independently against the display records, command counts and draw counts. All 4,000 moving frames outside screen captures passed those checks. Frame pacing uses the separate display timestamps.

**Could we draw a separate copy of the mission while gameplay moves ahead?** A1582 measured the cost in the Metropolis tank fight. Copying 3,317,208 bytes took a median of **4.02 ms of game thread time** across nine moving frames, before copying anything outside the mission allocation. At 30 fps the entire frame has 33.33 ms.

We also compared a rotating 64 KiB section before and after the view update and the next simulation step. We excluded screen captures and the full copy tests. In 299 of 4,328 moving samples, the view changed data that remained changed at the start of the next step. In 19 samples the simulation then changed some of those same bytes. This measures writes. It cannot tell us what the simulation read, so running the two updates independently could change game behavior.

The diagnostic itself adds work. Its slowest 60 consecutive firing frames averaged **25.12 fps**, with no screen captures in that stretch. Game thread CPU time averaged 36.54 ms and exceeded the frame budget 52 times.

**Did the common four-vertex command get faster?** A1584 reads a complete sequence of 46 words directly when every command header matches. Other commands use the usual reader. By the last report the direct reader had handled 1,933,312 groups. All 15,712 register checks and 76,271 checks of the transformed vertices matched.

That reduced the number of instructions without showing a gain in frame time. Matching tank position, draw count and geometry across the equivalent of 358 firing frames, A1492 and A1584 executed 10.04 and 9.74 million instructions on the game thread after drawing began. Frame time averaged 32.10 and 32.40 ms respectively. A second comparison including the repeat A1568 run and matching work before drawing, draw count and geometry gave 32.19, 32.38 and 32.77 ms for A1492, A1568 and A1584.

The slowest 60 frames in motion averaged **23.82 fps**. The slowest 60 while firing averaged **25.13 fps**. Neither stretch included a screen capture. In the latter, game thread CPU time exceeded 33.33 ms on every frame.

**Did the new index check make the tank faster?** A1586 averaged 30.78 fps while driving, but 37% of frames were late. In 2,097,152 reported bounds tests the shortcut ran zero times. The existing code already knew the range in all but one case. With similar tank position, draw count and geometry, A1492 took 31.98 ms and A1586 took 32.16 ms per firing frame at a common weight of 326. The higher average for the whole ride does not show a speedup.

The worst 60 consecutive firing frames averaged **23.57 fps**. Eleven frames in that stretch overlapped a capture. Excluding all captures, the worst 60 still averaged **24.22 fps**, with 59 late. The game thread used 38.13 ms per frame there, including 15.87 ms before drawing started.

**Did copying the vertex streams together help?** A1588 interleaved reads from different vertex streams in groups of eight. It used the usual copy for short or scattered runs. By the last full report the new loop had copied 144,461,064 vertices, about 68% of those on the measured path.

The answer depended on which firing frames we compared. Matching position, draws and geometry left a common weight of only 80 frames. A1492 took 34.62 ms per frame and A1588 took 33.65 ms. Matching on work before the first draw, draw count and geometry gave 229 frames per run. The two runs of the control averaged 33.60 and 32.99 ms, while A1588 averaged 34.37 ms.

In the slowest 60 firing frames outside captures, A1588 averaged **24.53 fps** with 56 late. The game thread used 37.01 ms per frame, with 14.22 ms before the first draw and 22.79 ms from that point onward.

**Did sharing audio filters free enough game thread time?** A1590 processed a single filter when the room and direct sound used the same samples, coefficients and history. It did this in 88,787 of 1,176,421 compact blocks. In the other 1,087,634 blocks it started work on the next pair of inputs while keeping separate histories. All 342 checks of the shared filter matched the original. Both implementations also matched on the PC and emulated ARM across 24,576 test blocks.

With similar tank position, draws and geometry, 253 firing frames per run took 32.96 ms on A1492 and 33.13 ms on A1590. Matching by work before the first draw, draws and geometry gave 372 frames per run. The controls took 32.62 and 32.62 ms. A1590 took 33.36 ms.

The slowest 60 consecutive moving frames averaged **23.13 fps**. The slowest 60 while moving and firing averaged **24.80 fps**. Neither window overlapped a screen capture. In the firing window, the game thread used 37.70 ms per frame and exceeded 33.33 ms on 59 frames.

**Can we move more of the renderer off the game thread?** A1592 measured the cost of copying draw inputs earlier. It copied a sample of the device state, vertex layouts, index arrays and vertex ranges while the game still drew every frame normally. This adds overhead, so the run measures feasibility.

Across the slowest 60 moving and firing frames outside screen captures, the game thread used 38.43 ms per frame. It exceeded 33.33 ms in all 60. There were 34,755 stream draws in the corresponding groups. Of 2,108 sampled draws, 2,019 fit the 64 KiB packet limit. Scaling the measured copies to that workload gives about 5.48 MB per frame, including 2.81 MB of state and layout. The copy would take an estimated **5.03 ms per frame** after subtracting timer overhead.

One interval had two groups start and another had none, so the estimate applies to the full window. It excludes oversized packets, texture lifetimes and the cost of sending work to another thread. The window averaged **24.78 fps**, with 59 frames late. The 23.49 fps window in the table includes screen captures.

**Can the graphics worker put vertices back into draw order?** A1594 copied nearby vertex ranges into a private buffer so the game could reuse its memory immediately. The worker restored the original order before decoding. The test matched the reference in 73,728 cases on each of the PC and emulated ARM, including checks that overwrote the source before decode.

This worked for 30,624 of 464,272 candidate jobs through the last full report, just under 1% of all 3,211,264 vertex jobs. All 1,625 checks on the CubeXX agreed with the original path. Matching by work before the first draw, draw count and geometry gave 417 firing frames of common weight. Two runs of the control took 32.17 and 32.10 ms per frame. A1594 took 32.67 ms.

The slowest 60 firing frames averaged **22.61 fps** without screen captures. The game thread used 40.52 ms per frame, including 16.88 ms before the first draw. It exceeded 33.33 ms in every frame. The worker change did too little to improve the tank fight.

**Can Halo 2 prepare two parts of a frame at once?** A1596 timed the first draw identified by a combination of call site, texture mode, depth writes and blending. We kept frames that had a complete trace, fell outside screen captures and showed the tank moving and firing. Of 548 sampled frames, 406 met those conditions. The other traces could miss a change of drawing state, so they do not count toward the result.

A draw selected from those traces left at least 8 ms of game-thread time on each side in 122 of 122 complete samples where that thread exceeded 33.33 ms. In the slowest stretch of 60 firing frames, all 16 samples qualified. They averaged 13.02 ms from the first draw to that point and another 13.45 ms through the display copy. The timing includes measurement overhead. We still need to know which values the later draws require from the earlier ones.

**What did timing the rendering passes show?** A1598 measured the game thread at 39 points in the routine that draws a view. The control version of the routine matched the private build byte for byte, including all 215 references. The test added timing calls and compared graphics settings across pairs of frames. It kept all drawing on the original path.

The tank ride averaged **29.76 fps**, but the slowest 60 frames while moving averaged **23.69 fps**. All 60 ran late. The slowest 60 while firing averaged **25.84 fps**, with 55 late. Neither stretch overlapped a screen capture. In the firing stretch the game thread took 35.35 ms per frame. The view took 21.73 ms, including 10.05 ms in render mode 3 and 4.67 ms in a later pass that sorts and draws records.

Immediately after mode 3, the two parts of the view averaged 12.56 and 9.17 ms. Both took at least 8 ms in 53 of those 60 frames. That gives us a place to test sharing the load. Across 294 sampled pairs of moving and firing frames outside screen captures, vertex shader constants differed at that point in all 294. Texture bindings changed in 40. We cannot assume the second part can start with the previous frame's settings.

**Can the next render pass start with the previous frame's settings?** A1600 compared pairs of frames while the tank moved and fired, outside screen captures. For each value that changed in the previous frame before the end of render mode 3, the test predicted the same value this time. For the rest it used the current starting value. Rendering continued with the real settings.

Only 3 of 259 predictions matched all the tracked values. On average, 161 words differed, including 128 in vertex shader constants and 31 in render reset data. A mismatch matters only if later work reads that value before replacing it. We need to check which values the later draws use.

The slowest 60 firing frames averaged **23.77 fps**. Eleven frames overlapped screen captures. Outside those captures, the slowest 60 firing frames averaged **25.39 fps** with 52 late.

**How much time do particles take in the tank fight?** A1602 timed groups of drawing calls on the game thread every fourth frame. Across 517 samples while moving and firing outside screen captures, the main draw routine in render mode 3 averaged 8.59 ms. Particle rendering in a later pass averaged another 3.28 ms. Those times include the work each routine calls and some measurement overhead.

The slowest 60 firing frames included 11 frames during screen captures. Even outside captures, we found 60 consecutive firing frames that averaged **23.20 fps**. On the 15 sampled frames in that stretch, the game thread averaged 40.59 ms. The main mode 3 draw routine took 10.12 ms and the particle routine took 4.93 ms. Together they account for about 37% of the game thread's time. Rendering order, effects and game speed stayed on the original path.

**Which values could affect a later draw?** A1604 followed changes to vertex shader constants up to the end of render mode 3. In all 1,761 firing frames away from screen captures, the first potential reader was in mode 7. Two rows, 19 and 20, still had the same values when a shader named them directly. Some draws select rows indirectly and some use a separate draw path. We need to check for new uploads before reusing these values. This run also covered a shorter tank ride than A1606.

**Did combining two particle routines help?** A1606 combined the code that prepares a particle with the code that submits it. The original and combined routines produced the same results in 131,072 synthetic comparisons. During the ride the game submitted 1,722,634 sprites. Away from screen captures the slowest 60 consecutive firing frames averaged **25.23 fps** and 58 ran late.

For a closer comparison we grouped firing frames by tank position in two-unit bins, draw count in tens and geometry count in groups of 50. At a common weight of 319 frames per run, mean frame time rose from 32.73 ms in A1492 to 33.40 ms in A1606. The share of late frames rose from 33.9% to 39.9%. Matching only draws and geometry gave the same direction across a larger sample. We kept the original particle path.

**What does the first draw after mode 3 need?** A1608 tracked the values the game uploaded directly to the vertex shader. In 1,595 firing frames outside screen captures the game uploaded row 19 again before that draw. Row 20 remained a possible dependency in all 1,595 frames and matched its value after mode 3 in the previous frame. Some draws choose additional rows by index, so watching the fixed row numbers alone cannot tell us what the shader uses.

**Could the game start those later draws earlier?** In A1610 the vertex worker replayed a sample of queued jobs. First it had to reproduce each original vertex byte for byte. It then tried two alternatives for values changed during mode 3 that still appeared unchanged when the game queued the job. We excluded later direct uploads. Only the original output reached the screen.

Across 205 sampled firing frames outside screen captures, we tested 33,655 jobs and 466,207 vertices. Values from the start of mode 3 changed 159,879 vertices, all in material or other attributes. Positions matched. Substituting values from the end of mode 3 in the preceding frame changed **zero** tested vertices, even though the inputs differed in 25,989 jobs.

The replay excluded 2,408 jobs that use a separate path for part of the shader. It also excludes individual vertices the game handles outside this queue. This result alone cannot establish that two passes can run independently.

The replay adds overhead. Outside captures the slowest 60 consecutive firing frames averaged **24.64 fps**, with 56 late. We have yet to demonstrate a speedup.

**Did smaller vertices improve the tank fight?** A1612 asked the linked OpenGL ES programs which parts of each vertex they used. It kept those values at full precision, packed them after the transform workers finished and sent the smaller records to the GPU. Of 134,144 batches, 132,873 used a smaller record. Across 319,260,545 vertices, the average fell from 120 to 104.33 bytes. The game sent 13.06% fewer vertex bytes, with 1,808 batches checked against the original attributes.

Packing the vertices this way cost more time than it saved. We compared firing frames outside screen captures, matching position on the bridge, draw count and geometry. Across 59 groups with a common weight of 266, A1492 averaged 32.06 ms per frame and A1612 averaged 36.03 ms. The late share rose from 27.8% to 76.2%. Renderer CPU time rose from 27.29 to 33.10 ms. Matching only draw count and geometry gave 31.90 and 35.79 ms.

A1612 averaged 26.64 fps while firing. The slowest 60 moving frames outside screen captures averaged 21.58 fps. The slowest 60 firing frames outside captures averaged 21.97 fps, with all 60 late. The trial stayed off the player build.

**Can later draws reuse the previous frame's shader values?** A1614 found a case where that would change what the game draws. We replayed 82,157 vertex jobs on private copies, including 5,268 jobs that normally run only part of a vertex program. The game continued to display its original output. We tested whether a later draw could start before the opaque pass finished by substituting the previous frame's values for constants inherited from that pass.

In 190 sampled firing frames outside screen captures, 18 of 32,050 jobs produced different attributes across 10,452 vertices. Positions still matched. All 18 came from one rendering stage in 13 frames. Five jobs were culled. The remaining 13 accounted for 8,962 changed vertices and could have affected the picture. The ordinary jobs in the wider sample all matched, so testing only those would have missed the problem.

The extra checks cost time. Outside screen captures, firing frames matched by tank position, draw count and geometry averaged 32.49 ms in A1492 and 33.29 ms in A1614, with a common weight of 262 frames. The slowest 60 consecutive firing frames in A1614 averaged 24.92 fps with 57 late. We kept current values for the displayed frames.

**What happened when the game processed one vertex at a time?** A1616 replayed 701,319 individual vertices across 852 sampled frames. All matched the original position, attributes and fog when the replay used the previous frame's values for constants inherited from the opaque pass. The sample included 244,900 vertices in 172 firing frames outside screen captures. Using values from before the current opaque pass instead changed 237 vertices in that firing sample. The separate partial shader path still needs current values.

The replay repeated each calculation on private copies, which made the sampled frames unusually slow. The slowest 60 firing frames averaged 20.86 fps with no screen captures in the interval. In a comparison matched by tank position, draw count and geometry, A1492 took 31.94 ms per frame and A1616 took 34.43 ms, with a common weight of 266. We kept the diagnostic code off the installed game.

**Could two rendering stages run in parallel?** A1618 tracked 39 pieces of rendering state at pass boundaries across 902 sampled frames. Six changed during the opaque pass. The shader, texture and reset data changed again before the end of the frame. In all 179 firing samples outside captures, some of the reset and shader data had changed again by the start of the tenth stage. We need to isolate those writes before moving the work to a different core. This check cannot detect every read or temporary write.

The slowest 60 firing frames averaged 23.39 fps, including 11 frames during screen captures. The slowest 60 outside captures averaged 24.37 fps, with 58 late. The game thread used 37.82 ms of CPU time per frame in that interval, including 15.04 ms before the render phase and 22.78 ms from that point through the rest of the frame. It exceeded 33.33 ms on 54 frames. Across 75 groups of similar firing frames with a common weight of 275, A1492 averaged 31.86 ms and A1618 averaged 32.76 ms. Both A1616 and A1618 measured dependencies for future changes. Neither ran the passes in parallel.

**Does a lower resolution fix the tank fight on the newer renderer?** A1622 used the same executable as A1492. The internal viewport changed from 480 x 360 to 320 x 240, reducing the pixel count by 56%. The picture was softer. The smaller viewport helped in one closely matched sample, but neither run held 30 fps throughout combat.

| Metropolis on RG CubeXX | 480 x 360 | 320 x 240 |
| --- | ---: | ---: |
| Moving average | 31.87 fps | 30.53 fps |
| Firing frames outside captures | 2,525 | 2,080 |
| Slowest 60 consecutive firing frames outside captures | 26.74 fps | 24.52 fps |
| Late frames in that interval | 47 | 55 |
| Mean time per matched firing frame | 32.52 ms | 31.25 ms |
| Late share in matched firing frames | 33.2% | 21.9% |

The slowest intervals occurred in different places. The one at 320 x 240 averaged 342 draws per frame against 303 at 480 x 360. For the last two rows we excluded screen captures and grouped by tank position, draw count and geometry. The 62 shared groups carried a common weight of 250 frames per run. Matching just draw count and geometry raised the weight to 1,096 and changed the result to 31.56 ms at 480 x 360 and 31.94 ms at 320 x 240. We kept the usual resolution.

**Can the game use more of the four cores?** During the slowest 60 firing frames at 320 x 240, the process used 105.99 ms of CPU time per frame across all threads, equivalent to about 2.60 cores at the observed frame rate. The main thread alone used 36.93 ms per frame. It exceeded the 33.33 ms budget 39 times. In six frames the process also exceeded the 133.33 ms total available on four cores at 30 fps. These totals show why it is worth looking for independent tasks. They do not show how much work can safely overlap.

**Did the resolution result repeat?** We ran the same program at 480 x 360 again in A1626. The two regular runs and one at 320 x 240 covered different parts of the bridge under fire. The worst 60 firing frames outside captures averaged 303, 342 and 428 draws respectively. In A1626 the game thread used 40.72 ms of CPU time per frame in those 60 frames. It exceeded 33.33 ms on all 60.

Matching all three runs by position, draw count and geometry gave 35 common groups with a weight of 155 frames per run. At 480 x 360, A1492 took 32.42 ms per frame and A1626 took 32.37 ms. At 320 x 240, A1622 took 31.14 ms. The late shares were 28.6%, 29.7% and 21.0%, respectively. The smaller viewport saved about 1.3 ms in that sample. When we dropped position from the match, the weight rose to 860 and the 320 x 240 run fell between the two controls. Reducing resolution helped in some scenes and left the slowest fighting well below 30 fps.

**Can neighboring particles share a draw?** In A1624 the renderer looked for consecutive packets that shared the same material and shader. All 1,638,400 decisions in the last complete sample found one packet at a time. The game ended each submission before the next packet arrived. This explains why grouping inside that part of the renderer saved no work.

**Can the fourth core do more of the particle work?** We first tried calculating all four corners of each sprite together. A1620 took that path 1,769,348 times, with 28,791 comparisons and no mismatches. Its slowest 60 firing frames outside captures averaged 25.62 fps. In A1628 we collected packets while the game was still using the same material. Of 1,678,550 packets in the last full count, 1,627,192 went through 178,018 groups, saving 1,449,174 separate setups. Packets stayed in order and any different command ended the group.

A1630 also handed the vertex calculations to the existing transform worker. It copied the inputs and the current shader constants for each group. At the last submission report, the worker accepted 196,439 groups comprising 7,089,352 vertices. The game thread handled 122 groups while shaders were warming up and 46 when the worker could not take the job. All 1,673 sampled comparisons through that report agreed.

We grouped firing frames outside screen captures by tank position, draw count and geometry. The 74 shared groups had a common weight of 333 frames per run. A1628 took 32.67 ms per frame and A1630 took 32.31 ms. The percentage of late frames fell from 35.6% to 33.6%. In the smaller three-way comparison with the A1492 control, only 90 frames of common weight remained. A1492 took 32.12 ms, A1628 took 31.77 ms and A1630 took 31.83 ms. The difference is small.

**Where was the CPU time going?** During a 6.13-second sample in A1630, the game thread used 94% of one core, graphics submission 88%, transforms 40% and the audio clock 40%. Together with the driver and other threads, the process used the equivalent of 2.81 cores. Inside that sample, 198 complete moving frames averaged 33.06 fps. The tank fired on 132 frames and 26 frames ran late. No screenshot overlapped the sample.

The hardest sustained firing came later. Across those 60 frames the main thread alone took 36.58 ms of CPU time per frame, including 15.86 ms before rendering and 20.72 ms after rendering began. The main thread exceeded the 33.33 ms budget 48 times. The entire process exceeded 133.33 ms across all four cores twice. Both the time on the main thread and the amount of total work matter for sustained 30 fps.

**Does writing vertex colors straight into graphics memory help?** In A1632 the transform worker wrote 243,654,341 vertices directly into the existing 104-byte graphics format in 3,224,919 of the first 3,538,944 jobs. A separate ARM test covered 131,328 vertices. The largest error over 1,050,624 color components in the unit range was 0.00024414. Position and texture coordinates stayed at full precision. The game kept the original path for checks and for draws that needed a complete CPU copy.

Matching firing frames by tank position, draw count and geometry outside captures gave 74 shared groups with a common weight of 240 frames per run. Frame time fell from 32.93 ms in A1630 to 32.27 ms in A1632. Late frames accounted for 35.3% and 35.6%, respectively. Matching only draws and geometry increased the weight to 1,508 and gave 33.11 and 32.45 ms, with 39.7% and 35.4% late. The slowest 60 firing frames outside captures averaged 26.71 fps in A1632, but these frames averaged 281 draws against 351 in A1630.

**How busy are the four cores in a slow part of the fight?** We sampled each thread on the CubeXX and lined up the samples with complete moving frames. The slowest of 13 intervals clear of screenshots averaged 26.87 fps. The tank fired on all 51 frames and 45 ran late. The process used the equivalent of 2.65 cores over the surrounding 2.04 seconds. The game thread used 89% of one core, graphics submission 67%, the sound clock 62% and transforms 32%. The game thread needed 33.43 ms of CPU time per frame inside the sample. The busiest interval used 2.93 cores and averaged 31.10 fps. Overall CPU use alone does not tell us how long a frame will take.

**Which part of drawing opaque objects takes the most time?** In A1634 we timed a random sample of calls in the opaque pass. The timers add work, so this run helps locate a cost. In the slowest 60 firing frames clear of screenshots we sampled 960 of 15,074 calls. After allowing for the cost of the timer reads, we estimate 7.11 ms of game-thread CPU time per frame inside geometry submission and 1.45 ms setting up individual parts. The unadjusted estimates were 7.87 and 2.21 ms. The game thread took 37.66 ms of CPU time per frame across those 60 frames and went over budget on 58. Across all four cores the process exceeded its combined 133.33 ms budget on three frames.

**Can we send four jobs to the transform thread at once?** We measured 1,801 firing frames outside screen captures in A1636. On average, 268 of 380 submitted indexed draws per frame used a continuous range of source vertices. All 11,936 completed display records agreed on the number and order of drawing commands. A1636 sampled CPU times inside those commands, so its timings include that overhead.

In A1638 the game thread announced every fourth completed job description. If the renderer needed a draw earlier, it could release that group immediately. Each draw still had to finish before the renderer used the result. The host and ARM stress tests each passed 100,003 jobs. On the CubeXX the last complete report covered 3,473,408 transforms. The game thread published 868,352 groups and the renderer requested early release 29,029 times. That cut the number of updates to the shared counter by **74.2%**. The renderer found 92,647 jobs unfinished on first inspection.

**Did the tank fight get faster?** Matching firing frames outside captures by position, draw count and geometry gave 76 groups with a common weight of 245 frames. A1632 averaged 32.36 ms with 31.8% late and A1638 took 32.76 ms with 35.4% late. Matching only draw count and geometry increased the weight to 1,350 and gave 32.72 and 32.73 ms, respectively. The smaller number of handoffs gave no consistent speedup.

A1638's slowest 60 firing frames away from captures averaged **28.05 fps**. The game thread used 33.89 ms of CPU time per frame and exceeded 33.33 ms on 22 of the 60. The process used 102.31 ms per frame across four cores and exceeded 133.33 ms once. The slowest 60 moving frames away from captures averaged 26.34 fps, with 53 late. These were development tests on the original RG CubeXX.

**Can we use more of the four CPU cores?** In a 2.04-second stretch of the Metropolis tank fight in A1640, Halo 2 used the equivalent of 2.72 cores. The game thread used 93% of one core and took 33.15 ms of CPU time per frame. The renderer used 75% of a core and the transform worker used 34%. Of the 53 frames fully inside that interval, 37 ran late. Other cores had room, but the next frame still depended on the game thread.

A1640 let queued work share copies of matching shader constants. That avoided copying 884.95 MiB across the last complete count of 3,473,408 jobs, a reduction of 38.05%. On the host and ARM we checked 262,144 jobs each, including reuse with older jobs still in the queue.

Matching firing frames by position, draw count and geometry outside captures gave a common weight of 144 frames. A1632 averaged 32.24 ms and A1640 took 33.47 ms. With draw count and geometry alone the common weight rose to 1,385, and the two times were 32.17 ms and 32.43 ms. The savings in copied bytes did not translate into faster frames.

**Which draws could share a submission?** A1642 measured adjacent draws inside one visible part. The meter required consecutive commands, the same material state and no more than 1,536 indices in the combined list. Of 183 triangle-list calls per firing frame outside captures, an average of 75 met those conditions for merging with a previous call. In the slowest continuous 60 firing frames the estimate rose to 95 of 195. Triangle strips offered no such savings. These counts cover 2,162 firing frames. This test still submitted every original draw, and its timing includes the cost of recording them.

**Did combining triangle lists help the tank fight?** In A1646 the game thread combined compatible lists within a single visible part, keeping the material, draw order and index sequence. At the last full count it had sent 851,974 of the original 1,481,671 list calls, a reduction of 42.50%. The renderer received all 250,554,198 indices. The build checked 2,560 combined lists on the handheld.

A1632 ran late on 35.1% of moving frames and A1646 on 23.1%. We also compared firing frames away from screen captures. Matching the tank's position in two-unit squares gave a common weight of 1,267 frames. Mean frame time fell from 32.74 to 31.64 ms and game-thread CPU time from 30.40 to 29.03 ms. Matching the number of other graphics commands as well reduced the weight to 426 and the gain to 0.30 ms. In A1646 the game thread alone exceeded 33.33 ms on 25 of the slowest 60 consecutive firing frames. There is still work to do in heavy combat.

**Could a worker submit scenery independently?** In A1644 we counted an average of 226 calls to the third drawing stage per firing frame outside captures. About 223 produced a complete group of commands. None also passed all four checks for opaque draws with depth testing and depth writes enabled and stencil disabled. That rules out moving these draws on the assumption that they can run in any order. A1644 includes the cost of taking those measurements.

**Can another core help in the tank fight?** A1650 averaged 31.23 fps while moving. In its slowest 60 consecutive firing frames outside screen captures, 59 ran late. The game thread used 36.18 ms of CPU time per frame. In a two-second sample overlapping that stretch the process used the equivalent of 2.63 cores. The game thread used 92% of a core. To sustain 30 fps we need to move some of its work off that thread or avoid repeating it.

A1648 measured the third drawing stage while firing outside captures. All 484,363 complete groups used stencil testing, so we kept draw order intact. The estimated game-thread cost of those groups was 8.07 ms per frame. Of 30,212 sampled draws, 22,075 matched a recent mesh identifier and 22,074 also matched its index fingerprint. We then checked whether the vertex inputs repeated too.

A1652 checked the input layout after decoding the first vertex block. In 2,875 firing frames outside captures, 18,618 of 37,630 sampled draws matched a recent mesh, index sequence, layout and vertex bytes within the test limits. They accounted for an estimated 3.57 ms per frame of game-thread work up to the point of submission. In the hardest 60 firing frames, that estimate was 3.23 ms, or 1.85 ms when we also required the same pixel settings and recorded pose. These estimates include preparation that may still be necessary. Lighting, current transforms and draw order must be preserved. The measurements themselves add work, and none of these trials changed the installed games.

**What did the extra transform worker do on the bridge?** A1654 used the same approach as A1651 in Cairo. The second worker processed 158,716 of 2,949,120 jobs and all 1,129 checks matched. This ride covered a shorter section of the bridge than A1646. Matching firing frames outside screen captures by tank position in two-unit squares gave a common weight of 412 frames. Mean frame time went from 32.32 to 32.76 ms and the share of late frames rose from 30.3% to 37.7%.

In A1656 the second worker handled groups of up to 16 jobs, as in A1653. It processed 439,363 of 2,981,888 transforms. All 2,226 checks agreed. The first worker had to wait for 2,654 of 35,165 groups. On the same two-unit grid, 678 firing frames by common weight took 30.80 ms in A1646 and 31.00 ms in A1656. The late share rose from 19.6% to 24.3%. Both full rides had 3,828 moving frames. A1656 missed the deadline 386 more times.

**Could better CPU sharing help the tank fight?** A1658 averaged 23.86 fps in the slowest 60 consecutive firing frames outside screen captures. Mean CPU time on the game thread reached 36.82 ms per frame. Of that, 17.50 ms came before the first draw. Only one frame used more than 133.33 ms of combined process CPU time, the nominal capacity of four cores at 30 fps. Several parts of the frame depend on earlier results, so spare CPU capacity does not guarantee a 30 fps frame.

The sampling run competed for hardware counters. We excluded instruction counts and used the independent game and process clocks. The table below includes capture overhead.

### What changed the first draw time in the Metropolis tank fight?

In a private diagnostic build, A1348 used the same blend mode at startup that the game uses in combat. This mode takes the larger value for each color component. The renderer exercised the shader on its own small surface, then restored the previous graphics settings. The startup step took 26.14 ms in this test. The scene still used its original effects.

| Diagnostic build | First in-game call | Minor page faults | Major page faults |
| --- | ---: | ---: | ---: |
| A1344 Other blend combinations | 117.327 ms | 1,084 | 5 |
| A1348 Matching maximum blend | 0.077 ms | 0 | 0 |

These are individual draw calls measured on separate runs. Neither fell in its run's slowest 60 consecutive firing frames. A1348 still missed 57 of those 60 deadlines at 26.21 fps. Loading the blend mode early addresses one hitch. Sustained combat needs more work.

### Does reusing more materials keep Halo 2 at 30 fps in Metropolis?

**In A1342, 1,374 of 3,530 moving frames missed the 30 fps deadline.** On the Anbernic RG CubeXX, Halo 2 uses a small table of recently used materials to avoid rebuilding the same graphics settings. A1342 kept two choices at each position in that table. It still checked textures, shader inputs and how long each entry could be reused. Both runs used a 480 x 360 internal viewport and stereo sound. These are private tests. The installed build is unchanged.

| First approach | Moving fps | Late frames | 99th percentile | Longest frame | Longest late streak | Slowest 60 firing frames, fps | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1336 One choice | 31.92 | 867 of 3,514 | 47.81 ms | 152.07 ms | 20 | 27.44 | 38 |
| A1342 Two choices | 30.39 | 1,374 of 3,530 | 49.91 ms | 145.57 ms | 77 | 24.32 | 58 |

The extra lookup found a match 54,834 times in 1,144,174 attempts (4.8%) through the last report. All 8,831 sampled matches and 221,081 sampled vertex checks passed. The A1342 run averaged 313 draws per moving frame under fire, compared with 287 on A1336.

We grouped firing frames by 10-unit sections of the bridge and exact draw count. Each group counted only as much as its smaller sample. Across 356 shared groups with a combined weight of 697, mean frame time was 31.689 ms for A1336 and 31.635 ms for A1342. The share of late frames fell from 29.8% to 26.4% in that subset. A difference of 0.05 ms in a single comparison is too small to justify changing the installed build.

### Does loading a shader early prevent the first combat hitch?

Halo 2 had already compiled the shader in both tests. A1338 still took 116.79 ms on the first indexed draw with that shader. A1340 also drew it to a private 4 x 4 surface at startup. The first in-game call took 82.90 ms and the same draw path took 0.042 ms on the next frame. The two runs recorded five and four major page faults during the slow calls. The first calls drew different numbers of indices, so this comparison cannot establish a speedup.

### Does refreshing the index buffer prevent stalls in the Metropolis tank fight?

**It removed one recurring stall pattern in the instrumented run. The tank fight still drops below 30 fps.** In Halo 2 on the Anbernic RG CubeXX, the renderer uses a buffer of indices to tell the GPU which vertices form each triangle. A1334 replaced that buffer after every 32 page changes. It waited on the same four page fences before releasing the previous buffer. The internal image remained 480 by 360 with stereo sound and the same 110 prepared materials.

| Metropolis diagnostic | Draws in full recording | Longest recorded indexed step | Largest minor fault count in a recorded batch | Available memory at 360 seconds |
| --- | ---: | ---: | ---: | ---: |
| A1328 Original index buffer | 2,225,115 | 115.21 ms | 16,385 | 303,560 KiB |
| A1334 Periodic replacement | 2,313,314 | 119.09 ms | 1,103 | 390,000 KiB |

The control recorded batches with 513, 1,025, 2,049, 4,097, 8,197 and 16,385 minor page faults. In each case an indexed draw was the slowest step. The last three of those steps took 22.28, 44.52 and 84.69 ms. The sequence disappeared with periodic replacement. Through the last report all 89 replacements succeeded and none required an extra wait for a page. All 255,215 sampled vertices matched.

A separate hitch remained. The same program number appeared in both recordings on a draw with six indices. Each surrounding batch had five major page faults. The counters cover the whole batch and cannot identify which call caused those faults. A1334 had 84.41 MiB more available system memory at the final sample. The combat and route lengths differed, so these figures include differences in the rest of the system.

On the first approach, A1334 missed all 60 deadlines in its slowest continuous firing stretch. Only one of those frames had a measured rendering step of at least 2 ms. The long hitches and the sustained slowdown need separate fixes.

#### How did the tank handle without the extra timing probes?

A1336 used the same buffer replacement in the A1324 build without the batch probes. A1330 tried a different approach, reading index lookup data ahead of time. We kept the same Scorpion controls, audio and resolution. Each row covers movement on the bridge. A late frame took more than 1/30 of a second.

| Private test | Moving fps | Late frames | 99th percentile | Longest frame | Longest late streak | Slowest 60 firing frames, fps | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1324 Original, first approach | 31.04 | 689 of 2,112 | 49.02 ms | 73.01 ms | 28 | 27.38 | 41 |
| A1324 Original, second approach | 31.08 | 923 of 2,981 | 48.94 ms | 155.89 ms | 37 | 26.67 | 48 |
| A1330 Prefetch index slot metadata | 30.23 | 1,429 of 3,628 | 50.35 ms | 110.10 ms | 36 | 26.53 | 49 |
| A1336 Refresh index buffer, first approach | 31.92 | 867 of 3,514 | 47.81 ms | 152.07 ms | 20 | 27.44 | 38 |
| A1336 Refresh index buffer, second approach | 29.75 | 608 of 1,369 | 51.26 ms | 57.78 ms | 97 | 25.66 | 55 |

The first A1336 approach reached the far end of the measured section. The second covered about 80 of 183 distance units. The available memory readings at 360 seconds were 387,176 KiB for A1336 and 295,324 KiB for A1324, a difference of 89.70 MiB. All 88 buffer replacements succeeded through the last report and all 241,672 sampled vertices matched. The 152.07 ms frame happened while moving with the trigger released. Graphics calls accounted for 134.35 ms.

The longer A1336 drive averaged 287 draws per firing frame compared with 307 on the farthest A1324 drive. To compare similar workloads, we grouped moving firing frames by 10-unit bridge section and exact draw count, then weighted each group by the smaller count. Across 827 matched samples, mean frame time was 31.82 ms for A1324 and 32.15 ms for A1336. The late share rose from 25.1% to 30.1%. A1330 also lost ground in its separate 603-sample comparison, from 32.09 to 33.03 ms. Neither change earned a player release.

### Do audio optimizations keep Halo 2 at 30 fps on the Metropolis bridge?

**Two drives with the same executable averaged 31.42 and 29.85 fps while moving.** In the slowest 60 consecutive firing frames, A1274 averaged 25.19 fps with 58 late. Its repeat, A1276, averaged 24.12 fps with 57 late. The tank reached the far end of the measured approach on both drives. We are keeping the current player build.

| RG CubeXX test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Fps in slowest 60 firing frames | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1264 Reference | 29.05 | 1,655 of 3,200 | 53.52 ms | 157.17 ms | 97 | 23.80 | 53 |
| A1268 Measure sound CPU and active voices | 29.08 | 1,951 of 3,792 | 54.03 ms | 145.58 ms | 105 | 24.08 | 58 |
| A1270 First speaker grouping test, short approach | 30.30 | 871 of 2,364 | 53.45 ms | 71.27 ms | 71 | 24.20 | 59 |
| A1272 Interpolate samples in complete spans | 29.43 | 1,729 of 3,597 | 53.60 ms | 171.30 ms | 84 | 22.16 | 60 |
| A1274 Group speaker contributions by ear | 31.42 | 1,410 of 3,958 | 52.61 ms | 106.57 ms | 73 | 25.19 | 58 |
| A1276 Repeat A1274 | 29.85 | 1,728 of 4,066 | 51.94 ms | 149.00 ms | 108 | 24.12 | 57 |
| A1314 Indexed geometry and expanded vertex programs | 30.37 | 1,438 of 3,704 | 50.78 ms | 72.21 ms | 172 | 23.06 | 60 |
| A1318 Index hints, first approach | 31.92 | 369 of 1,405 | 47.01 ms | 96.25 ms | 21 | 26.36 | 44 |
| A1318 Index hints, second approach | 30.79 | 1,162 of 3,386 | 49.75 ms | 113.56 ms | 54 | 26.83 | 48 |
| A1320 Recheck earlier materials, first approach | 30.20 | 881 of 2,238 | 50.37 ms | 71.46 ms | 51 | 25.91 | 51 |
| A1320 Recheck earlier materials, second approach | 30.75 | 550 of 1,664 | 49.56 ms | 114.38 ms | 31 | 25.89 | 48 |
| A1322 Sampled draw preparation, first approach | 30.39 | 981 of 2,491 | 49.87 ms | 72.90 ms | 43 | 26.51 | 56 |
| A1322 Sampled draw preparation, second approach | 29.92 | 1,080 of 2,446 | 49.81 ms | 111.46 ms | 41 | 25.24 | 57 |
| A1324 Reuse checked palette bindings, first approach | 31.04 | 689 of 2,112 | 49.02 ms | 73.01 ms | 28 | 27.38 | 41 |
| A1324 Reuse checked palette bindings, second approach | 31.08 | 923 of 2,981 | 48.94 ms | 155.89 ms | 37 | 26.67 | 48 |

We measured display intervals while moving on the first Scorpion approach at 480 by 360 with the same reduced detail and effects. A frame is late if it exceeds 1/30 second. The p99 column gives the time within which 99% of moving frames finished. The firing test uses 60 consecutive frames with the tank moving and firing. These development builds keep the 48 kHz output, voices and room effects.

**Do the Delta Halo renderer changes help in the tank fight?** A1314 averaged 30.37 fps while moving and 30.16 while firing. Of the 2,474 moving frames with the trigger down, 1,013 missed the deadline. Every one of the 1,295 rolling 60-frame firing windows contained a late frame. The slowest averaged **23.06 fps** at 391 draws per frame. The graphics thread used 29.73 ms of CPU time and waited 12.50 ms for commands per frame in that stretch.

A1314 kept the A1274 route, sound, 110 preloaded materials and display settings. It added the verified vertex programs, texture handling and large indexed draws used on Delta Halo. The last reported group of large indexed draws ended around frame 7,316. The slowest stretch ran from frame 8,338 to 8,397. All 234,901 vertex checks and 1,664 sound comparisons passed.

To compare similar firing scenes, we grouped samples by bridge position and draw count. In 61 groups shared by A1264, A1274, A1276 and A1314, the weighted mean frame times were 35.38, 33.95, 34.25 and 33.25 ms respectively. A1314 improved that comparison but had a worse 60-frame low than either drive with the earlier executable. It remains experimental.

**How much of the tank fight runs on the main thread?** We measured CPU time on each side of the first draw request in A1316. We matched both measurements to all 4,392 moving frames over two approaches. In the slower 60-frame firing stretch, the game thread averaged **39.74 ms** of CPU work per frame. On average, the first draw request came after 16.84 ms of CPU work, with 22.90 ms still to do. The graphics thread used 28.50 ms in parallel. The game thread alone exceeded 33.33 ms on all 60 frames. This build included extra timing code.

**Did reusing geometry help?** A1318 used the input address to suggest a previous index list. Before using it, the game still compared the starting offset, length and every index. The last cumulative report showed that the shortcut worked for **95.47%** of eligible small lists. All 249,432 sampled vertex checks agreed with the reference.

The first attempt ended early. The second covered more of the bridge and averaged 30.87 fps while moving and firing. Of those 2,408 frames, 789 were late. Only 93 firing frames had at least 350 draws, compared with 355 in A1314. Of those 93, 78 were late. The difference in workload makes the overall frame rate a poor measure of the shortcut's effect.

**Can a draw reuse a material from before a break in the command sequence?** A1320 tested this independently of the index hints. Each lookup required the same frame, a valid owner in the queue, a matching material and at most 255 commands since the original draw. Only 259 of 187,626 extra checks found a match. All 259 matched a fresh build of the material. The first approach averaged 29.66 fps while moving and firing, with 661 of 1,487 frames late. The second averaged 30.69 fps while moving and firing, with 389 of 1,169 late. Neither approach reached as far along the bridge as the second A1318 run.

The table keeps both attempts for each build separate. Neither experiment held 30 fps, and neither changes the installed build.

**How long does it take to prepare a tank battle frame?** A1322 timed about one in 32 draw requests on the deferred path. In complete blocks of 16 firing frames, preparing materials took an estimated **3.57 and 3.74 ms** per frame across the two approaches. Gathering vertex data and handing it to the worker took **3.55 and 3.86 ms**. These are estimates of work already included in the game thread's time. The timing code itself adds overhead.

**Did the new material checks help on Metropolis?** A1324 let the renderer reuse earlier material settings when the current palette binding and all other required inputs still matched. Through the last report this avoided **976,312 rebuilds**. All 28,535 extra comparisons against newly built materials agreed. The two moving approaches averaged **31.04 and 31.08 fps**. The second had a **155.89 ms** frame while firing. Graphics submission alone took 136.59 ms of elapsed time in that frame. The renderer used 40.25 ms of CPU time across the whole frame.

We compared firing frames on the approach that went farthest in A1314 and A1324. We grouped frames by the same ten-unit stretch of bridge and exact draw count. Each group was weighted by the smaller of the two frame counts. With a combined weight of 687, the mean interval fell from 33.82 to 32.76 ms. At 350 draws or more, the combined weight fell to just 43, and the mean went from 37.20 to 37.94 ms. The heaviest scenes need more testing. These builds are private experiments. The installed build is unchanged.

**Speaker routing.** In A1270 the new loop expected alternating left and right sends. All 1,114,112 groups in its last report used the fallback. The approach stopped early, followed by another run from the checkpoint. The second attempt is excluded.

A1274 collected each ear's contributions separately, preserving the order of additions and changes in gain. All 1,212,416 eligible groups in the last report used the new loop. All 1,696 spot checks matched the original output byte for byte. Over about 96 seconds of mostly moving play in each run, the sound thread used 42.6% of one CPU core in A1274 and 51.6% in A1264. The mix of voices can vary between drives.

A1274 kept 109 consecutive firing frames on time for 2.78 seconds. That stretch averaged 195 draws per frame, compared with 311 in the slowest 60. To compare similar loads we grouped firing frames by ten units of bridge position and ten draws. In each group we weighted the two runs equally using the smaller frame count. Across 96 shared groups with a total weight of 980, the mean interval fell from 35.37 to 33.85 ms. At 350 or more draws, 18 groups with weight 106 went from 37.02 to 35.36 ms. Both still exceed the 33.33 ms budget.

A1276 used the same executable and passed all 1,664 sound checks. The mixer used 41.8% of one core over 96.2 seconds of moving play. The longest stretch of on-time firing lasted 36 frames, or 1.01 seconds. The busiest part of the drive varied. The slowest 60 firing frames averaged 375 draws per frame in A1276 and 311 in A1274.

Across the 69 position and draw groups shared by A1264, A1274 and A1276, the weighted mean intervals were 35.59, 34.01 and 33.85 ms respectively. With 350 or more draws, the 10 shared groups averaged 37.68, 34.85 and 37.38 ms. We used the smallest count in each group for all three drives. The weights totaled 646 across all groups and 53 at the higher load. The two tests showed similar mixer CPU use, but the gains in the busiest scenes varied.

**Sample conversion.** A1272 kept the original speaker routing. For samples that fit inside a packet, it calculated the source range once and replaced division in the inner loop with a multiply and a fused multiply-add using a split reciprocal. The full weight check matched direct division at all 196,608,000 phase values on the PC. The device used this path for 99.03% of source output samples through the last report, with 1,269 sample and state comparisons passing.

A1264 and A1272 shared 96 firing groups with a total weight of 1,034. The mean interval fell from 35.11 to 34.45 ms. At 350 or more draws, 15 shared groups with weight 143 went from 36.52 to 36.81 ms.

### How many voices does Halo 2 mix during the Metropolis tank fight?

The A1268 test on the RG CubeXX counted **31.6 active voices per mixer block on average and up to 63** while moving. In the slowest 60 consecutive firing frames it averaged **47.9 voices**. We counted each buffer or stream that produced samples once per block, including those that crossed packet boundaries.

The busiest fully moving interval by sound CPU time per displayed frame covered 329 frames over 12.03 seconds. The sound clock used 7.45 seconds of CPU time, or **22.65 ms per frame**. The game and graphics threads run concurrently. We counted 3,264 audio blocks in the interval and sampled CPU time in 408 of them.

| Work on the sound clock | Sampled mixer CPU |
| --- | ---: |
| Bus routing, spatial shaping and other bus work | 39.44% |
| Source handling outside sample spans | 20.34% |
| Setup, phase stepping and interpolation within spans | 15.00% |
| Reading and decoding samples | 11.42% |
| Room mix | 8.91% |
| Bus filter calls | 3.47% |
| Output and remainder | 1.42% |

We saw 28 to 57 active voices in this interval, averaging two buffers and 39.4 streams. Only 0.13% of the output samples per voice advanced exactly one source frame. The 15% row includes timing overhead and setup, so it gives an upper bound on the time available to save by changing interpolation. Counters cover groups of 32 blocks aligned to video by the last block's timestamp. Window edges are approximate. [Full discussion with the main port team](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/1#issuecomment-8159098245).

### Can Halo 2 repeat 30 fps in the Metropolis tank fight on the RG CubeXX?

**The same build averaged 30.35 fps and 29.83 fps while the tank was moving.** The slowest 60 consecutive firing frames averaged **23.73 and 25.08 fps**, with 60 and 57 frames late. These are measurements of experimental builds. The player build is unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1248 Quad lists and shared indices | 29.85 | 1,774 of 4,243 | 50.83 ms | 152.66 ms | 43 | 34.15 ms | 56 |
| A1252 Same shared indices build repeated | 29.03 | 1,765 of 3,368 | 53.53 ms | 78.05 ms | 72 | 34.38 ms | 59 |
| A1256 Shared indices with paired vertex reads | 30.35 | 1,717 of 4,617 | 50.45 ms | 154.16 ms | 115 | 34.70 ms | 60 |
| A1258 Paired reads and grouped writes | 29.06 | 1,866 of 3,556 | 53.39 ms | 151.99 ms | 59 | 35.08 ms | 59 |
| A1260 Shared indices with direct stream output | 28.16 | 2,410 of 4,004 | 54.79 ms | 113.73 ms | 193 | 35.81 ms | 60 |
| A1262 Repeat of the A1256 build | 29.83 | 1,499 of 3,403 | 52.74 ms | 93.44 ms | 87 | 34.65 ms | 57 |
| A1264 One input layout check per four positions | 29.05 | 1,655 of 3,200 | 53.52 ms | 157.17 ms | 97 | 34.95 ms | 53 |
| A1266 Four positions directly into the renderer | 25.30 | 428 of 458 | 58.22 ms | 89.42 ms | 142 | 37.37 ms | 60 |

We timed returns from the display call on the first approach to the bridge at 480 by 360, keeping the same reduced detail and effects. A frame is late if it takes more than 1/30 second. The p99 column gives the time within which 99% of frames finished. For the matched column we compared firing frames in 10 position and draw count groups shared by all eight runs. We grouped draws in tens and weighted each group by its smallest sample for a total weight of 102. Camera angle and enemies can still vary.

**Did paired reads save time?** A1248 and its repeat A1252 shared mesh indices. A1256 and its repeat A1262 read pairs of vertex attributes together. Through the last report they handled 34.2 million and 32.4 million pairs. A separate comparison of just these four drives had 59 shared groups and a total weight of 473. The controls took 34.28 and 33.68 ms per firing frame. The paired reads took 33.59 and 34.73 ms. The improvement in the first drive did not repeat.

A1258 also grouped the writes. Its slowest 60 firing frames averaged 23.36 fps. A1260 sent vertices from the synchronous path directly into renderer storage. It redirected 73,728 batches through the last report and averaged 22.40 fps in its slowest 60 firing frames. The log shows a return to the initial checkpoint after the measured drive. We excluded the second approach. The cause is unknown.

A1264 checked the input format once for four positions. A1266 also wrote the four positions directly to the renderer. In A1266 the first drive lasted only 458 moving frames before a return to the checkpoint. The reason is unknown. We excluded the second drive. Only the early part of the bridge is common to all eight runs. Across the A1266 run, all 1,600 direct output comparisons and 222,028 vertex worker checks matched.

**Where did the deadline misses come from?** In these eight drives, 13,114 of 26,849 moving frames were late. Frames that took over 33.33 ms and at most 50 ms accounted for **82.24% of all time over budget**. Fixing the occasional long pause alone would still leave most of the slowdown.

During one roughly 12-second sample in A1264 the tank was moving for 300 frames and firing for 205. Frame intervals averaged 40.13 ms. Per frame, the game thread used 36.30 ms of CPU time, the renderer 23.31 ms, the vertex workers 8.55 ms and audio 26.15 ms. These threads can run at the same time. The renderer also spent 15.31 ms per frame waiting for commands and 0.69 ms waiting for vertices. We have no separate measurement of GPU execution time.

### How did the shared index build handle Cairo Station boarding?

These earlier tests used a fixed team number for targeting. See the [corrected boarding test](BENCHMARKS.md#how-does-halo-2-perform-at-the-cairo-station-boarding-door-with-hostile-targets) for the new baseline.

**A1255 averaged 36.15 fps across the fight and missed 104 frame deadlines in a row.** Its slowest five seconds averaged **23.39 fps** and its slowest second averaged **17.80 fps**. A1231 and its repeat A1233 still have the best five-second lows in this group.

| Cairo boarding | Fight fps | Lowest 5 s fps | Late frames | p99 | Longest frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1225 | 33.25 | 26.34 | 527 of 2,002 | 53.15 ms | 76.37 ms | 47 | 53 |
| A1231 | 33.07 | 27.77 | 510 of 2,156 | 51.54 ms | 112.44 ms | 19 | 39 |
| A1233 | 34.93 | 28.71 | 420 of 2,101 | 48.20 ms | 61.60 ms | 19 | 43 |
| A1255 | 36.15 | 23.39 | 392 of 2,177 | 52.13 ms | 77.20 ms | 104 | 60 |

A1225 is the reference in this room. A1231 and A1233 woke the renderer on the first clear and draw. A1255 tested the shared mesh indices used on the bridge, with the original wake timing. It reached two more saves after the boarding checkpoint. All 105,388 sampled vertices agreed with the reference.

The fights varied in intensity. A1255 had 129 frames with at least 300 draws, compared with 581 and 568 in A1231 and A1233. Of those 129 frames, 115 were late. The longest uninterrupted stretch on time was 129 frames. All 60 frames in the slowest stretch missed their deadlines.

### Does sharing mesh indices help the Metropolis tank fight on the RG CubeXX?

**The two tests with shared indices each avoided over 670 MB of copying.** Moving frames averaged 29.85 and 29.03 fps. Across the slowest 60 consecutive firing frames the averages dropped to **25.03 and 24.14 fps**, with 56 and 59 frames late. These are experiments on the original RG CubeXX. The player build is unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1224 Retain buffers and submit completed work | 29.55 | 1,797 of 3,605 | 51.84 ms | 80.09 ms | 82 | 34.87 ms | 60 |
| A1230 Also wake at first clear and draw | 28.96 | 1,814 of 3,361 | 52.33 ms | 194.48 ms | 94 | 35.65 ms | 60 |
| A1242 Quad lists from 4100 to 6144 | 31.19 | 1,312 of 3,748 | 52.36 ms | 151.16 ms | 92 | 34.60 ms | 56 |
| A1244 Same quad build repeated | 29.71 | 1,862 of 4,163 | 51.67 ms | 154.31 ms | 60 | 34.61 ms | 59 |
| A1246 Quad lists and early notifications | 28.95 | 1,901 of 3,364 | 53.79 ms | 152.86 ms | 155 | 35.09 ms | 59 |
| A1248 Quad lists and shared indices | 29.85 | 1,774 of 4,243 | 50.83 ms | 152.66 ms | 43 | 34.41 ms | 56 |
| A1250 Quad lists and resource filter | 28.77 | 1,995 of 3,513 | 51.82 ms | 151.07 ms | 107 | 34.17 ms | 49 |
| A1252 Same shared indices build repeated | 29.03 | 1,765 of 3,368 | 53.53 ms | 78.05 ms | 72 | 34.17 ms | 59 |
| A1254 Quad lists and mesh lookup hint | 29.41 | 1,768 of 3,707 | 52.64 ms | 99.06 ms | 137 | 34.90 ms | 60 |

We timed consecutive returns from the game's display call while the tank was moving on its first approach. Each test used 480 by 360 with the same reduced detail and effects. A late frame took more than 1/30 second. The p99 column shows the time within which 99% of frames finished. The matched firing column uses 31 bridge position and draw count groups present in all nine runs. Draw counts are grouped in tens. Each group has the weight of its smallest sample, for a total weight of 150. The camera, enemy positions and duration of each fight can still vary.

A1242 and A1244 used the same build, which reuses vertices in large quad lists. A1246 also woke the renderer at the first clear and draw. It missed 155 deadlines in a row. A1248 and A1252 let the renderer read an existing index list until it finished the draw. The game kept that list intact while it was in use. Through the last reports this saved 697 and 673 MB of copying. The repeat passed 210,666 vertex comparisons and the last renderer report confirmed 2,048 checks of the shared lists.

**Did it help under heavy fire?** Across all firing frames with 350 or more draws, A1248 averaged 27.21 fps and A1252 averaged 26.01 fps. The repeat faced 514 such frames, up from 292. Comparing only the nine shared groups by position and ten-draw bands across A1242, A1244, A1248 and A1252 gave 35.94 and 38.01 ms per frame for the regular copies and 34.90 and 35.69 ms for shared indices. That comparison has a total weight of just 49. Across all firing stretches, each run with shared indices managed at most 36 frames in a row under the 33.33 ms limit. None of the 1,609 overlapping sequences of 60 firing frames in the first run met every deadline. The same was true of the 1,186 sequences in the repeat.

A1250 avoided locking the resource list when a quick check ruled out a match. It skipped 21.4 million locked searches through the last report. One moving frame took 151.07 ms, including 130.28 ms submitting draws. Frames shorter than 50 ms accounted for 85% of the total time past the deadline. The tank restarted from the initial checkpoint after the measured approach. We excluded the second drive.

A1254 tried the most likely location for an existing mesh before searching both entries. It compared every index before reuse. Through the last report, it found 1,597,077 matches in 1,966,079 completed lookups. All 3,630 spot checks agreed with the original search. The slowest 60 firing frames averaged **22.61 fps** and all 60 were late. The run had no checkpoint restart.

### Did resource lookups improve the Halo 2 boarding fight on Cairo Station?

**The new run averaged 33.85 fps but dropped to 24.00 fps over its slowest five seconds.** In the two previous tests with earlier renderer notifications alone, the five-second lows were 27.77 and 28.71 fps. Both newer tests reached two more saves after the boarding checkpoint.

| Cairo boarding | Fight fps | Lowest 5 s fps | Late frames | p99 | Longest frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1225 | 33.25 | 26.34 | 527 of 2,002 | 53.15 ms | 76.37 ms | 47 | 53 |
| A1231 | 33.07 | 27.77 | 510 of 2,156 | 51.54 ms | 112.44 ms | 19 | 39 |
| A1233 | 34.93 | 28.71 | 420 of 2,101 | 48.20 ms | 61.60 ms | 19 | 43 |
| A1247 | 31.11 | 25.06 | 708 of 2,030 | 52.90 ms | 101.03 ms | 36 | 56 |
| A1251 | 33.85 | 24.00 | 489 of 2,037 | 53.94 ms | 88.80 ms | 62 | 58 |

A1225 is the reference for this room. A1231 and A1233 used the same build, which wakes the renderer at the first clear and draw. A1247 added the bridge change for large groups of quads. No qualifying draw was recorded in this room. A1251 added only the resource filter to the earlier notifications. It avoided 8,611,919 locked lookups through the last report. We checked 119,613 sampled vertices in A1251 and 191,388 in A1247 with no differences.

The fights varied. A1251 had only 100 frames with at least 300 draws, compared with 581 and 568 in A1231 and A1233. Of those 100 frames, 73 missed the deadline. The 62 consecutive late frames in A1251 are a reason to keep testing the earlier build. None of these runs sustained 30 fps at the door.

### Does reusing vertices hold 30 fps in the Halo 2 Metropolis tank fight?

**The same build averaged 31.19 fps and 29.71 fps on two Scorpion drives.** The improvement was repeatable near the start of the bridge. Both runs still dropped below 30 fps in combat. The slowest 60 consecutive firing frames averaged **24.83 and 25.29 fps**, with 56 and 59 frames late.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 36.09 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.13 ms | 60 |
| A1214 Combined renderer and worker | 29.33 | 1,811 of 3,638 | 52.80 ms | 79.10 ms | 63 | 35.27 ms | 60 |
| A1216 Combined repeat | 29.23 | 1,761 of 3,630 | 54.64 ms | 179.84 ms | 62 | 35.93 ms | 59 |
| A1224 Retain buffers and submit completed work | 29.55 | 1,797 of 3,605 | 51.84 ms | 80.09 ms | 82 | 35.45 ms | 60 |
| A1230 Also wake at first clear and draw | 28.96 | 1,814 of 3,361 | 52.33 ms | 194.48 ms | 94 | 35.16 ms | 60 |
| A1236 Triangle draws up to 8192 | 28.87 | 1,976 of 3,526 | 51.68 ms | 161.91 ms | 107 | 35.83 ms | 58 |
| A1238 Triangle draws above 8192 | 28.85 | 1,667 of 3,063 | 53.09 ms | 174.42 ms | 86 | 36.20 ms | 55 |
| A1240 Triangle draws from 128 to 8192 | 28.71 | 1,832 of 3,162 | 52.93 ms | 149.61 ms | 79 | 35.46 ms | 60 |
| A1242 Quad lists from 4100 to 6144 | 31.19 | 1,312 of 3,748 | 52.36 ms | 151.16 ms | 92 | 35.68 ms | 56 |
| A1244 Same quad build repeated | 29.71 | 1,862 of 4,163 | 51.67 ms | 154.31 ms | 60 | 34.63 ms | 59 |

The original RG CubeXX ran the same controls at 480 by 360. We kept sound on and used the same reduced detail and effects. Moving frames cover the first approach and exclude stops and retries. A late frame took more than 1/30 second between display returns. The p99 column shows the time within which 99% of moving frames finished. For the matched column, we grouped firing frames by bridge position and draw counts in steps of ten. The 26 groups shared by all 11 runs have a combined weight of 110. Each group takes its smallest sample count across the runs.

In a separate diagnostic, A1234 captured complete measurements for 2,132 of 2,240 firing frames. After the first draw, 8,265 of 101,519 CPU samples landed in memory copies. Of the 906 samples tied to copying repeated vertices, 897 came from the first five of 18 bridge sections. That concentration led us to test this part of the drive separately.

**What actually changed?** For each qualifying draw, A1242 kept each distinct vertex index once and drew the same triangles by index. Across the first 832 qualifying draws it stored 1,254,656 vertex records for 4,752,384 corners, avoiding 3,497,728 repeated records. We checked the triangle order and the data queued for rendering. The other three new tests targeted triangle lists and averaged 28.71 to 28.87 fps.

**How much did it help in the same part of the battle?** We matched only A1224, A1242 and A1244 by bridge section and exact draw count. Near the start, the share of late frames fell from 62% to 39% in both runs. Farther along, both runs took slightly longer per frame than A1224.

| Firing frames | Shared groups | Combined weight | A1224 | A1242 | A1244 repeat |
| --- | ---: | ---: | ---: | ---: | ---: |
| First five sections | 81 | 154 | 34.925 ms | 33.427 ms | 33.200 ms |
| Remaining sections | 131 | 181 | 34.007 ms | 34.425 ms | 34.255 ms |

The first run had a lighter workload later in the fight. It averaged 262 draws per firing frame in that part of the drive, compared with 309 in the repeat and 310 in A1224. That helps explain the difference between the two averages. At 350 draws or more, both runs struggled. Of the firing frames with that much work later on the bridge, 248 of 299 were late in A1242 and 240 of 294 in A1244.

In the repeat, the longest moving frame took 154.31 ms. Draw submission took 135.15 ms of that interval and the final buffer swap took 0.10 ms. Across the drive, frames shorter than 50 ms accounted for 83% of the total time beyond the deadline. Both runs reached checkpoint 38. These tests ran from RAM and left the installed player build unchanged.

### Does waking the renderer earlier speed up the Metropolis tank fight?

**No clear gain.** A1230 averaged **28.96 fps** on the first Scorpion drive, compared with **29.55 fps** in A1224. Both missed every deadline in their slowest 60 consecutive frames under fire. Those stretches averaged 44.25 ms per frame in A1230 and 41.51 ms in A1224. A1230 spent 12.01 ms per frame waiting for commands and 1.07 ms waiting for vertices in that stretch.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.06 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.39 ms | 60 |
| A1214 Combined renderer and worker | 29.33 | 1,811 of 3,638 | 52.80 ms | 79.10 ms | 63 | 36.17 ms | 60 |
| A1216 Combined repeat | 29.23 | 1,761 of 3,630 | 54.64 ms | 179.84 ms | 62 | 37.12 ms | 59 |
| A1224 Retain buffers and submit completed work | 29.55 | 1,797 of 3,605 | 51.84 ms | 80.09 ms | 82 | 36.13 ms | 60 |
| A1230 Also wake at first clear and draw | 28.96 | 1,814 of 3,361 | 52.33 ms | 194.48 ms | 94 | 34.95 ms | 60 |

The original RG CubeXX ran all six tests at 480 by 360 with reduced detail and effects. We excluded stops and retries from the moving figures. A late frame took longer than 1/30 second between display returns. The p99 column gives the time within which 99% of moving frames finished. The longest A1230 frame came outside sustained fire. Of its 194.48 ms, the draw submission code took 151.36 ms and the final buffer swap took 0.11 ms. These are elapsed times. They do not identify the cause of the stall.

For the matched column we compared firing frames by position and groups of ten draws. Each of the 39 shared groups carries the smallest sample count observed across these six runs, giving a total weight of 248. A1230 came out ahead there. Matching just by position across A1214, A1216, A1224 and A1230 gave a different result. With 18 shared groups and a weight of 1,846, A1224 took 34.23 ms per firing frame and A1230 took 34.66 ms. Combat varies between drives.

**Why try earlier wake-ups?** In a separate diagnostic run, A1228, the renderer spent 7.40 ms per moving frame waiting for commands. Of that, 6.65 ms came before it took the first draw. During the slowest 60 consecutive firing frames the wait rose to 11.57 ms. The queue was empty for 7.53 ms, commands waited for a signal for 3.91 ms and the thread took 0.13 ms to resume. The next command after the longest wait was a clear in 50 of those frames.

A1230 let the first clear before any draw and the first draw each wake a sleeping renderer. The existing threshold of 12 commands and urgent notifications stayed in place. Across the first 11,776 display copies we counted 7,702 extra clear notifications and 8,364 extra draw notifications. All 202,979 sampled vertices and 67,725 material checks matched their references.

**Where is the remaining work?** In A1228 the game thread used 38.41 ms of CPU time per frame in the slowest firing stretch. It spent 13.36 ms up to the first draw and another 25.05 ms through the next display copy. The renderer used 28.48 ms of CPU time in parallel. The game thread alone exceeded 33.33 ms in all 60 frames and the renderer did so in three. These measurements include diagnostic overhead and cover the whole game thread, including command preparation.

**What ran on the game thread?** A separate diagnostic, A1232, recorded CPU cycle samples before and after the first draw. All 2,880 moving frames had both measurements. Across 1,958 firing frames, four audio mixing and room effect routines accounted for 6.57% of the 82,178 samples before the first draw. That share rose to 9.53% during the slowest 60 firing frames.

Of the 145,926 samples after the first draw, vertex distribution and paired attribute copies accounted for 7.48%. Three routines for texture sampling setup, pixel state and draw preparation accounted for 7.54%. A further 17.67% landed outside the game executable. This trace cannot distinguish the library calls in that group. None of these percentages measures time we can automatically save. Both diagnostic runs are excluded from the speed table. All tests ran from RAM and left the installed build unchanged.

### How smooth is the Metropolis bridge fight at 29.55 fps?

**A1224 averaged 29.55 fps while driving the Scorpion, but nearly half the frames were late.** During the slowest 60 consecutive frames of driving and firing, every frame took longer than 1/30 second. A1226 also changed how the game thread shared commands with the renderer. The average fell to 27.12 fps and the longest streak of late frames grew from 82 to 201. Both runs used the original RG CubeXX at 480 by 360 with reduced detail and effects.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.61 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 35.55 ms | 60 |
| A1214 Combined renderer and worker | 29.33 | 1,811 of 3,638 | 52.80 ms | 79.10 ms | 63 | 35.45 ms | 60 |
| A1216 Combined repeat | 29.23 | 1,761 of 3,630 | 54.64 ms | 179.84 ms | 62 | 36.23 ms | 59 |
| A1220 Retain unused attachment | 28.86 | 1,898 of 3,525 | 53.87 ms | 111.30 ms | 82 | 36.19 ms | 60 |
| A1222 Submit completed draws while waiting | 28.73 | 1,818 of 3,279 | 55.10 ms | 83.59 ms | 59 | 35.70 ms | 56 |
| A1224 Retain buffers and submit completed work | 29.55 | 1,797 of 3,605 | 51.84 ms | 80.09 ms | 82 | 35.77 ms | 60 |
| A1226 Signal after up to four commands | 27.12 | 2,325 of 3,261 | 58.49 ms | 147.79 ms | 201 | 35.34 ms | 60 |

We measured the first approach, excluding stops and retries. A frame is late when the interval between display returns exceeds 1/30 second. Moving p99 is the time within which 99% of moving frames finished. For the matched firing column we grouped frames by position and bands of ten draws. We weighted each of 29 shared groups by its smallest sample count across all eight drives, for a total weight of 169. This recalculates the comparison for earlier runs because fewer groups overlap. Enemy activity varies between attempts.

A1224 combined two changes. It kept an unused color or depth buffer attached when safe in 6,812 of 57,344 batches sampled during motion. The renderer also submitted 10,833 completed batches early during 32,768 waits for vertices. In 10,622 cases the vertices were ready when the submission returned. These counts cover complete reporting blocks within the drive.

**Where did A1224 still lose time?** Its slowest 60 firing frames averaged 41.51 ms. The graphics thread spent 9.90 ms waiting for commands and 0.94 ms waiting for vertices per frame. In A1226 those waits averaged 14.84 and 0.91 ms in its slowest firing stretch, which took 47.12 ms per frame. A1226 made every command visible immediately and signaled after up to four ordinary commands or on a control command. The last report counted 2,293,760 notifications for 6,273,438 commands. The worker matched the reference for all 216,791 sampled vertices in A1224 and all 208,406 in A1226.

**What should we measure next?** In A1224, 1,309 of 2,447 moving frames under fire missed the deadline. Subtracting the recorded vertex waits alone would leave 1,151 late frames. Subtracting only the time waiting for game commands would leave 133. This arithmetic holds everything else fixed. The next step is to measure when the game thread produces each command. The savings depend on how that work overlaps with rendering. Both tests ran from RAM and left the installed build unchanged.

### Can Halo 2 hold 30 fps by doing more work while the vertex thread is busy?

**The two new builds averaged 28.86 and 28.73 fps while driving.** Both dropped below 30 under sustained fire. We used the first moving Scorpion approach in Metropolis on one Anbernic RG CubeXX at 480 by 360 with reduced detail and effects. Both experiments start from A1214 and change one part of the renderer. Neither changes the installed player build.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 34.72 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.04 ms | 60 |
| A1214 Combined renderer and worker | 29.33 | 1,811 of 3,638 | 52.80 ms | 79.10 ms | 63 | 36.02 ms | 60 |
| A1216 Combined repeat | 29.23 | 1,761 of 3,630 | 54.64 ms | 179.84 ms | 62 | 36.66 ms | 59 |
| A1220 Retain unused attachment | 28.86 | 1,898 of 3,525 | 53.87 ms | 111.30 ms | 82 | 35.59 ms | 60 |
| A1222 Submit completed draws while waiting | 28.73 | 1,818 of 3,279 | 55.10 ms | 83.59 ms | 59 | 35.79 ms | 56 |

A1220 kept the current color and depth buffers attached when a batch could safely ignore one of them. We excluded pending clears, mismatched targets and textures that would read from either attachment. During the drive, 10 complete blocks of 4,096 batches fell entirely within moving intervals. The renderer kept the unused buffer for 6,271 of those 40,960 batches (15.31%). The last two complete blocks of 32,768 framebuffer selections covered part of the approach and nearby gameplay. Together they needed 50,977 framebuffer binds in A1220, down from 64,511 and 64,568 in A1214 and A1216. The paths varied between runs. A framebuffer bind does not always start another GPU pass.

A1222 let the renderer submit a completed batch while it waited for vertices. It required at least 12 queued draws, excluded open visibility queries and avoided splitting likely matches that pointed to the same saved draw state. One full block of 16,384 waits fell inside the moving section. The renderer submitted 5,145 batches early. In 5,030 of those cases the vertices were ready when the call returned.

A late frame takes longer than 1/30 second between display calls. Moving p99 is the time within which 99% of moving frames finished. For the matched firing column, we grouped frames from all six drives by 10-unit sections of the bridge and by draw count in bands of 10. Each of 37 shared groups contributes the smallest sample count in that group, for a total weight of 241. Matching only these six drives changes the sample from the earlier seven-drive comparison.

Across those matched firing frames, A1222 cut average vertex waits to **0.87 ms**, down from 5.28 and 5.24 ms in the two runs of the same A1214 build. Waiting for the next command rose to **6.19 ms** from 2.83 and 3.21 ms. In a separate check matching just position across the four most recent drives, A1222 took 34.79 ms per firing frame against 34.45 and 34.72 ms for A1214 and its repeat. The quicker handoff did not produce a consistent gain.

In a separate diagnostic run (A1218), the renderer spent 11.33 ms per moving frame inside indexed draw calls and 2.64 ms setting up attachments, including clears. The slowest 60 consecutive firing frames averaged 45.01 ms, including 13.06 ms waiting for commands and vertices. Extra clock reads affect these results. They measure time on the rendering thread and include any driver waits. We excluded this run from the speed comparison.

### How close is Halo 2 to 30 fps in the Metropolis tank fight?

**Two runs of the same build averaged 29.33 and 29.23 fps while the Scorpion was moving.** In the slowest stretch of sustained fire, 60 of 60 frames missed the deadline on the first drive and 59 of 60 on the repeat. Both tests used 480 by 360 with reduced detail and effects on one Anbernic RG CubeXX. The player build stays unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.60 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.14 ms | 60 |
| A1198 Smaller renderer code | 29.13 | 2,065 of 4,080 | 51.51 ms | 149.70 ms | 66 | 35.87 ms | 55 |
| A1206 Shader selection on worker | 28.51 | 1,977 of 3,427 | 53.07 ms | 148.89 ms | 146 | 36.43 ms | 60 |
| A1212 Combined comparisons | 27.41 | 2,365 of 3,405 | 55.42 ms | 160.23 ms | 155 | 35.42 ms | 60 |
| A1214 Combined worker and renderer changes | 29.33 | 1,811 of 3,638 | 52.80 ms | 79.10 ms | 63 | 36.02 ms | 60 |
| A1216 Combined repeat | 29.23 | 1,761 of 3,630 | 54.64 ms | 179.84 ms | 62 | 36.58 ms | 59 |

A1212 compared the complete drawing state and shader settings in one pass. A1214 and A1216 added the smaller Thumb-2 renderer, reorganized the commands sent to the worker and moved quad processing and shader selection to that worker. The last periodic reports showed 225,136 sampled vertices in A1214 and 208,093 in A1216 with zero differences.

We measured the first approach on the bridge, excluding stops and later attempts. A1214 restarted after the scored drive. We count a frame as late when the time between display calls exceeds 1/30 second. Moving p99 is the time within which 99% of moving frames finished. For the firing comparison we matched position and draw count across all seven drives. Each of 28 shared groups contributed the smallest of the seven sample counts, for a total weight of 145. The two combined runs took 36.02 and 36.58 ms per matched frame. Neither beat both reference drives.

**Where did the time go?** In A1216, the slowest 60 consecutive frames of driving and firing averaged 44.24 ms. The graphics thread used 29.89 ms of CPU time per frame. It spent an average of 5.76 ms waiting for commands and 7.06 ms waiting for vertices. The longest individual frame took 179.84 ms, including 150.83 ms inside graphics submission and 0.22 ms in the display swap. The submission timer measures elapsed time, which can include waits. It cannot isolate GPU execution time.

We checked 72,651 moving frames across 21 first approaches (A1042, A1080 and the even-numbered tests from A1180 through A1216). Of the 22 frames longer than 100 ms, 20 spent at least half the interval in graphics submission. All 13 frames longer than 125 ms met that condition. This groups several experimental builds to locate recurring stalls. It does not measure the speed of any one build.

We also sampled thread CPU use in 12-second windows where the tank moved for at least 90% of frames. The main game thread averaged over 33.33 ms per frame in three of nine windows in A1214 and four of eight in A1216. The graphics thread stayed under that average in all 17 windows. These threads run in parallel. Their CPU times overlap.

### What changed when the renderer woke earlier at the Cairo Station boarding door?

**The slowest five seconds improved from 26.34 fps to 27.77 and 28.71 fps in two runs of the same new build.** The longest streak of late frames fell from 47 to 19 in both. The two fights averaged **33.07 and 34.93 fps**. Both still dropped below 30 fps under fire.

| Cairo boarding | Fight fps | Lowest 5 s fps | Late frames | p99 | Longest frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1101 Reference | 32.72 | 23.85 | 631 of 1,970 | 55.51 ms | 65.01 ms | 59 | 59 |
| A1187 Thumb-2 | 31.50 | 21.82 | 619 of 1,896 | 55.07 ms | 83.13 ms | 44 | 58 |
| A1215 Combined worker and renderer | 30.71 | 26.48 | 761 of 2,002 | 53.00 ms | 72.11 ms | 22 | 46 |
| A1225 Retain buffers and submit completed work | 33.25 | 26.34 | 527 of 2,002 | 53.15 ms | 76.37 ms | 47 | 53 |
| A1231 Wake at first clear and draw | 33.07 | 27.77 | 510 of 2,156 | 51.54 ms | 112.44 ms | 19 | 39 |
| A1233 Same binary as A1231 | 34.93 | 28.71 | 420 of 2,101 | 48.20 ms | 61.60 ms | 19 | 43 |

On the original RG CubeXX we loaded the same Normal checkpoint, approached the door and fired during the boarding sequence. A1231 added the [earlier notifications tested in Metropolis](#does-waking-the-renderer-earlier-speed-up-the-metropolis-tank-fight) to A1225. We verified that A1233 used the same executable and controls as A1231. Every run reached two subsequent autosaves. No new materials compiled during combat. The last worker reports for A1231 and A1233 showed 195,892 and 121,244 sampled vertices respectively, with zero differences.

**Did the length of the fight affect the result?** Counting only frames completed within the first minute gave 522 late frames out of 1,995 in A1225 (26.17%), 471 out of 1,991 in A1231 (23.66%) and 418 out of 2,096 in A1233 (19.94%). All three five-second lows and longest streaks stayed the same. A late frame took longer than 1/30 second.

The new runs encountered 581 and 568 frames with at least 300 draws over the full fight, compared with 460 in A1225. We matched 28 heavy draw counts across all six runs and weighted each by its smallest sample, for a total weight of 117. The mean interval fell from 33.84 ms in A1225 to 33.01 and 32.53 ms. The wait for commands fell from 2.47 ms to 0.88 and 0.83 ms. Even in this comparison 36.42% and 31.80% of the new runs' frames missed the deadline.

**Did the longest hitch repeat?** A1231 had a 112.44 ms frame with only 160 draws. The graphics thread used 87.45 ms of CPU time. The queue wait took 23.22 ms and the final swap took 0.10 ms. The trace cannot yet identify the cause. In A1233 the longest frame took 61.60 ms. The number of frames over 50 ms fell from 34 in A1225 to 26 and 17 in the two new runs. The installed build remains unchanged.

### Does submitting completed draws early help the Cairo Station boarding fight?

**The fight averaged 33.25 fps in A1225.** That run missed 527 of 2,002 frame deadlines, down from 761 in A1215. Its slowest five seconds still averaged only 26.34 fps. The longest run of late frames increased from 22 to 47.

| Cairo boarding | Fight fps | Lowest 5 s fps | Late frames | p99 | Longest frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1101 Reference | 32.72 | 23.85 | 631 of 1,970 | 55.51 ms | 65.01 ms | 59 | 59 |
| A1187 Thumb-2 | 31.50 | 21.82 | 619 of 1,896 | 55.07 ms | 83.13 ms | 44 | 58 |
| A1215 Combined worker and renderer | 30.71 | 26.48 | 761 of 2,002 | 53.00 ms | 72.11 ms | 22 | 46 |
| A1225 Retain buffers and submit completed work | 33.25 | 26.34 | 527 of 2,002 | 53.15 ms | 76.37 ms | 47 | 53 |

We used the same Normal checkpoint on the RG CubeXX. The player moved up to the door and fired during the boarding sequence. A1225 applies both A1224 rendering changes from the [Metropolis test](#how-smooth-is-the-metropolis-bridge-fight-at-2955-fps). All four runs reached two later autosaves. No new materials compiled during the fight. The last A1225 worker report showed 118,474 sampled vertices with zero differences.

A1225 encountered 460 frames with at least 300 draws, compared with 752 in A1215. At the 41 heavy draw counts shared by all four runs, A1225 averaged 33.99 ms per frame and A1215 averaged 35.40 ms. We weighted each draw count by its smallest sample across the four runs, for a total weight of 209. Even in this comparison, 45.11% of A1225 frames took longer than 1/30 second. The lower count of heavy frames makes the full-fight average hard to compare.

### Did the combined changes help the Cairo Station boarding fight?

**The slowest five seconds improved to 26.48 fps in A1215.** Its longest streak of late frames fell from 44 to 22 compared with A1187. The full fight averaged 30.71 fps, with more missed deadlines overall. All three runs reached two later autosaves.

| Cairo boarding | Fight fps | Lowest 5 s fps | Late frames | p99 | Longest frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1101 Reference | 32.72 | 23.85 | 631 of 1,970 | 55.51 ms | 65.01 ms | 59 | 59 |
| A1187 Thumb-2 | 31.50 | 21.82 | 619 of 1,896 | 55.07 ms | 83.13 ms | 44 | 58 |
| A1215 Combined changes | 30.71 | 26.48 | 761 of 2,002 | 53.00 ms | 72.11 ms | 22 | 46 |

We started at the same Normal checkpoint, faced the boarding door and fired in bursts. Each run played out differently. A1215 encountered 752 frames with at least 300 draws, compared with 644 in A1187 and 462 in A1101. The last worker report in A1215 showed 201,446 sampled vertices with zero differences. No new material compiled during the measured fight.

Across the 41 heavy draw counts shared by all three runs, the weighted mean frame times were 36.26 ms in A1101, 34.39 ms in A1187 and 35.43 ms in A1215. We gave each draw count the smallest of its three sample sizes, for a total weight of 260. The shorter streak is encouraging, but one run cannot establish a consistent gain.

### Does reusing vertex layouts keep Halo 2 at 30 fps on the Metropolis bridge?

**The latest Scorpion drive averaged 27.30 fps while moving.** In A1210, 2,301 of 3,280 moving frames took longer than 1/30 second. The slowest 60 consecutive frames of driving and firing averaged 46.10 ms per frame. Only one met the deadline. We kept the usual player build.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.12 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.78 ms | 60 |
| A1206 Earlier shader test | 28.51 | 1,977 of 3,427 | 53.07 ms | 148.89 ms | 146 | 36.80 ms | 60 |
| A1208 Index bounds (path inactive) | 28.25 | 2,088 of 3,395 | 54.12 ms | 151.08 ms | 91 | 37.28 ms | 60 |
| A1210 Repeated stream layout | 27.30 | 2,301 of 3,280 | 55.27 ms | 120.02 ms | 83 | 36.31 ms | 59 |

We measured the first bridge approach on the RG CubeXX at 480 by 360 with reduced model detail and effects. We excluded stops and restarts. Moving p99 is the time within which 99% of moving frames finished. For the matched firing intervals, we grouped frames by position and draw count. The table uses the smallest sample at each of 34 groups shared by all five drives, for a total weight of 246. A1042 and A1080 used the same executable. Their spread shows how much a single run can vary.

* **A1208** tested a quicker way to check vertex index bounds. The new code recorded no calls on this route. Its timing tells us about the rest of the build only.
* **A1210** reused the way vertex data was laid out when all 16 entries matched. It checked the current addresses and bounds on every draw. The last reports recorded 2,684,206 layout matches, 2,877 layout comparisons against the original code and 211,079 sampled vertices. All samples matched.

In nine 12-second windows covering 2,943 moving frames in A1210, the game thread used **34.73 ms of CPU time per frame** on average. The graphics thread used **25.94 ms**. The game thread averaged over 33.33 ms in seven windows. The threads run concurrently, so their times overlap. The graphics thread averaged less than 33.33 ms in each window.

### Does moving graphics work to another core help Halo 2 in Metropolis?

**The three new tests averaged 27.92 to 28.51 fps while the tank was moving.** A1206 had the highest average of the three, but 1,977 of 3,427 frames took more than 33.33 ms. All three dipped below 30 fps during combat. The differences in their averages were smaller than the gap between two runs of the same reference build. The player build stays unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 34.29 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 35.51 ms | 60 |
| A1198 Thumb-2 draw and renderer | 29.13 | 2,065 of 4,080 | 51.51 ms | 149.70 ms | 66 | 35.24 ms | 55 |
| A1202 Worker layout and padding | 27.92 | 2,335 of 3,688 | 54.79 ms | 178.85 ms | 156 | 36.25 ms | 60 |
| A1204 Quads on the worker | 28.42 | 1,982 of 3,471 | 54.56 ms | 77.92 ms | 193 | 35.90 ms | 60 |
| A1206 Shader choice on the worker | 28.51 | 1,977 of 3,427 | 53.07 ms | 148.89 ms | 146 | 35.35 ms | 60 |

We drove the Scorpion on the first Metropolis bridge approach on the RG CubeXX at 480 by 360 with reduced model detail and effects. We excluded stopped time and restarts. A1042 and A1080 used the same executable. The matched column shows the mean frame time while driving and firing at similar locations and draw counts across all six runs (38 groups, total weight 319). The last column counts late frames in the slowest 60 consecutive frames of driving and firing. Moving p99 is the time within which 99% of the moving frames finished.

* A1202 kept a private copy of the vertex data and moved layout and padding to the vertex worker. The last check reported 1,280 matching layouts. All 210,590 sampled vertices matched.
* A1204 offered four-corner shapes to the same worker in the game's original triangle order. The last counter recorded 294,351 of 294,912 accepted groups. The other groups kept their ordinary path.
* A1206 moved shader selection and constant packing to the vertex worker. The game thread still checked the pixel pattern. By the last report the worker had selected the split shader path in 666,074 of 720,896 eligible jobs.

**Where does the game thread spend time?** A separate diagnostic sampled roughly one in 32 stream draws. Across 3,344 moving frames it estimated 13.38 ms per frame inside those calls, including 2.61 ms for setup and index mapping, 2.32 ms to gather vertex data and 2.20 ms to prepare materials. The estimate subtracts the measured cost of reading the clock. Moving work also costs time to copy inputs and coordinate the threads. These estimates do not measure the time an optimization would save.

### What limits Halo 2 during the Metropolis tank fight on the RG CubeXX?

**The fastest of three new tests averaged 29.13 fps in motion, with 2,065 of 4,080 frames over budget.** During its slowest 60 consecutive frames of moving fire, 55 took longer than 1/30 second. None of the changes held 30 fps, so the player build stays unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.20 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 35.64 ms | 60 |
| A1186 Thumb-2 for draw setup | 29.26 | 1,995 of 3,868 | 52.73 ms | 163.06 ms | 63 | 35.36 ms | 59 |
| A1194 Order sparse vertex reads | 28.14 | 1,239 of 2,026 | 54.82 ms | 88.56 ms | 69 | 35.53 ms | 58 |
| A1196 Larger material cache | 28.39 | 2,277 of 3,813 | 51.46 ms | 156.37 ms | 83 | 35.78 ms | 57 |
| A1198 Thumb-2 for draw setup and renderer | 29.13 | 2,065 of 4,080 | 51.51 ms | 149.70 ms | 66 | 35.97 ms | 55 |

* **A1194** read scattered vertices in memory order and preserved the order of the triangles. The first approach ended early, after 72 seconds in motion.
* **A1196** increased the material cache from 16 slots to 128. The last report counted 2,972,914 hits in 7,012,352 attempts, with no errors in 68,324 checks.
* **A1198** extended the Thumb-2 instructions in A1186 to the graphics module. That module's code shrank from 254,798 to 232,744 bytes. At comparable positions and draw counts, the average firing interval was 35.97 ms, slower than either reference run.

#### Where did the CPU time go?

In A1198 the game thread used **32.29 ms of CPU per frame**. The graphics thread used 25.24 ms, vertex processing used 9.77 ms and the audio clock thread used 17.33 ms. These threads run concurrently. The game thread alone leaves little room for waiting within a 33.33 ms deadline.

We sampled Linux thread counters about every 12 seconds and matched them to positions in the game log. In the ten intervals with at least 90% of frames in motion, the tank moved during 3,507 of 3,516 frames. These counters cover the game process. The operating system and other processes share the four cores.

#### How did we compare the drives?

All six used the same RG CubeXX, automated controls, sound and 480 by 360 rendering with reduced detail and effects. A1042 and A1080 ran the same executable. We counted movement on the first approach only. A1080, A1194 and A1198 each recorded a second approach. The latest worker reports for the three new runs covered at least 218,861 vertex comparisons each with zero differences.

A late frame takes longer than 1/30 second. The p99 column gives the time in which 99% of moving frames finished. For the matched column, we grouped moving fire by position and draw count. We used the smallest frame count in each of 31 groups shared by all six runs, for a total weight of 203. Adding a run can change which frames qualify. The last column uses each drive's own slowest 60 consecutive firing frames in motion.

### How did four changes to Halo 2 drawing affect the Metropolis fight?

**A1186 had the highest moving average of the four experiments at 29.26 fps.** It missed 1,995 of 3,868 deadlines. Its slowest 60 consecutive frames of moving fire averaged 44.83 ms per frame, with 59 over budget. None of the four held 30 fps. The regular player build is unchanged.

| Test | Moving fps | Late moving frames | Moving p99 | Worst moving frame | Longest late streak | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.19 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 36.27 ms | 60 |
| A1186 Thumb-2 draw code | 29.26 | 1,995 of 3,868 | 52.73 ms | 163.06 ms | 63 | 36.61 ms | 59 |
| A1188 Three vertex streams together | 27.44 | 2,468 of 3,686 | 55.30 ms | 169.22 ms | 191 | 36.40 ms | 59 |
| A1190 Draw queue publication | 28.46 | 1,904 of 3,248 | 53.91 ms | 153.02 ms | 78 | 36.27 ms | 58 |
| A1192 Vertex buffer reuse | 26.67 | 1,845 of 2,403 | 58.22 ms | 76.22 ms | 166 | 36.51 ms | 60 |

* **A1186** used Thumb-2 instructions for the code that prepares draws. This cut its code size from 73,873 to 58,397 bytes. The longest moving frame still took 163.06 ms.
* **A1188** copied three streams of vertex data together. The last counter covered 86,389,053 vertices on this path. A streak of 191 late frames exceeded both reference runs.
* **A1190** let the game publish completed draws while the renderer was awake. Through the last counter, 4,247,511 of 6,094,848 commands avoided taking the queue lock.
* **A1192** reused the most recently completed vertex buffers while preserving the order of the draws. The renderer could still queue up to 256 jobs.

Each run used automated controls on the same RG CubeXX at 480 by 360 with reduced detail and effects. We measured the moving portion of the first Scorpion approach and excluded stationary firing and later attempts. The mission restarted during A1080 and A1192, so those first approaches covered less of the bridge. The matched firing column compares similar stretches of combat. A1042 and A1080 ran the same executable. The difference between those two drives shows why a small average gain needs a repeat. Each final worker report covered at least 214,838 vertex checks with zero recorded differences.

**How much did the longest pauses matter?** In A1190, seven moving frames took longer than 66.67 ms. They accounted for just 3.26% of the total time over budget. Another 1,897 moving frames also missed 30 fps. We calculated time over budget by adding only the excess above 1/30 second on each late frame.

An interval longer than 1/30 second between display returns was late. A streak ends when the tank stops or a frame meets the deadline. Moving p99 gives the time in which 99% of moving frames finished. To compare firing at similar loads, we grouped moving fire by position and draw count. We weighted each of 34 shared groups by the smallest sample from the six drives, for a total weight of 228. The slowest 60 come from each individual drive.

#### How did the smaller draw code affect Cairo Station?

Both builds played through the boarding fight and reached two later autosaves. The Thumb-2 version recorded fewer late frames in a row, but its slowest five seconds averaged **21.82 fps**. It encountered 644 frames with 300 or more draws, compared with 462 in the reference run.

| Cairo Station checkpoint | Mean fps | Slowest 5 s, fps | Late frames | p99 | Worst frame | Longest late streak | Late in slowest 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1101 Reference | 32.72 | 23.85 | 631 of 1,970 | 55.51 ms | 65.01 ms | 59 | 59 |
| A1187 Thumb-2 | 31.50 | 21.82 | 619 of 1,896 | 55.07 ms | 83.13 ms | 44 | 58 |

At the 54 heavy draw counts shared by both fights, the weighted average interval went from 36.15 to 35.58 ms. The share of late frames went from 55.95% to 49.73%. We used the smaller sample at each draw count for a total weight of 372. Neither run compiled a new material during the measured fight.

### How long do frame drops last in the Metropolis tank fight?

On the RG CubeXX, the same Halo 2 build went **33 frames in a row over budget in one drive and 140 in another**. A1184 averaged **29.15 fps** on the first Scorpion approach. Its longest run of late frames was **91**. During its slowest 60 frames of sustained fire, 60 missed the deadline and the average interval was 41.95 ms.

| Test | Moving fps | Late moving frames | Moving p99 | Longest moving frame | Most late frames in a row | Matched firing interval | Late in slowest 60 firing frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 50.67 ms | 113.83 ms | 33 | 35.21 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 54.88 ms | 112.95 ms | 140 | 35.48 ms | 60 |
| A1180 Earlier distant detail changes | 28.59 | 1,942 of 3,492 | 54.99 ms | 73.19 ms | 125 | 35.69 ms | 59 |
| A1182 Shared vertex plans | 26.81 | 2,272 of 3,225 | 58.62 ms | 156.30 ms | 205 | 35.95 ms | 60 |
| A1184 Joint draw and vertex compilation | 29.15 | 2,030 of 3,972 | 52.43 ms | 155.91 ms | 91 | 35.92 ms | 60 |

**What changed?** A1184 lets the compiler optimize draw preparation and vertex transforms together. The source, precision settings, worker and controls were the same as the A1042 and A1080 reference runs. The linked modules kept all 44 exported symbols. The final worker report covered 220,113 checks with no mismatches. The player build is unchanged.

**How to read the table.** All five runs used the same 480 by 360 settings and route. A late frame took more than 1/30 second between display returns. Streaks end at a timely frame or a break in movement. For each drive, 99% of moving frames finished within the p99 time.

We use only movement on the first approach. Vehicles can stop or reach different points on the bridge. A1080 restarted the tank section, so we excluded the second attempt. The last two columns cover moving fire. We matched by position and draw count in 49 groups shared by all five drives, with each weighted by its smallest sample for a total weight of 320. This comparison uses a different set of frames from the smaller comparisons below. The slowest 60 are consecutive frames from each drive, measured separately.

### Can reusing more vertex shader plans speed up the Metropolis tank fight?

**The new lookup found more plans, but the Scorpion run averaged 26.81 fps.** It missed all 60 deadlines during its slowest stretch of moving fire. We kept the existing player build.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.07 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.11 ms | 45.75 ms | 60 |
| A1182 Shared vertex plans | 26.81 | 2,272 of 3,225 | 156.30 ms | 36.22 ms | 46.80 ms | 60 |

**What changed?** The CPU can reuse work it did to prepare a vertex shader. A1182 let each shader use any of the same 64 slots. The lookup still checked the full program and its inputs before reuse. Across the first 425,983 eligible lookups in each run, the miss rate fell from 21.85% and 22.04% to 4.72%. The last worker report showed 221,576 checks with zero differences. Those counters cover the run, including time outside the fight.

**How did it play?** Even when we matched moving fire by bridge position and draw count, the new build took 36.22 ms per frame against 35.07 and 35.11 ms in the two reference drives. We saw no speedup in this test. Repeating the same reference build produced different combat loads, so one drive cannot establish the cost of the change.

We used the same RG CubeXX, 480 by 360 resolution, controller routine, sound and detail settings. Matched intervals weight each of 72 groups by its smallest sample across the three runs, for a total weight of 604. The first three columns of results cover movement on the first approach. The last two cover each run's slowest 60 consecutive frames while moving and firing. A frame is late if the interval between display returns exceeds 1/30 second.

### Can earlier model detail changes keep the Scorpion fight at 30 fps?

The new test averaged **28.59 fps** on the first moving approach and missed **59 of 60 deadlines** during its slowest sustained fire. It used the game's own lower detail models sooner in the two farthest distance bands. The existing game code still selected each model. We left nearby models and fixed detail requests alone.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.25 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.66 ms | 45.75 ms | 60 |
| A1180 Earlier changes to distant model detail | 28.59 | 1,942 of 3,492 | 73.19 ms | 35.58 ms | 43.26 ms | 59 |

The longest moving frame fell to 73.19 ms, but the average and the matched firing interval both landed between the two reference runs. The last detail report showed 37,071 adjusted distance inputs in 434,176 requests. An adjusted distance does not always change the selected model.

Both reference drives used the same executable. All three drives used the same controls and 480×360 settings on the RG CubeXX. We matched 68 groups of moving fire by bridge position and draw count in steps of 10, weighting each group by its smallest frame count across the three runs. The weights totaled 587. This comparison excludes stops. The slowest 60 are consecutive frames of moving fire from each run. An interval between display returns longer than 1/30 second counts as late.

In a separate test of the renderer (A1178), we sampled 23,582 jobs across 63 frames of moving fire. Jobs with unchanged sampled inputs accounted for 86.31% of the vertex data by volume. Across the full run we saw 18 instances of a page changing without a corresponding notification. We kept copying the data so the renderer can finish using it safely.

### What happened when we tested paired stereo mixing in Cairo Station?

Both scored runs passed the boarding fight and reached two later checkpoints. In A1177 the game returned to the original checkpoint during the fight. We excluded that timing and repeated the test with the same executable in A1179. These figures cover about 60 seconds of active combat each.

| Cairo Station test | Mean fps | Lowest 5 s, fps | Late frames | Longest streak of late frames |
| --- | ---: | ---: | ---: | ---: |
| A1101 Reference | 32.72 | 23.85 | 631 of 1,970 | 59 |
| A1179 Paired stereo | 31.83 | 23.55 | 650 of 1,916 | 35 |

The repeat had a shorter streak of late frames, but more missed deadlines overall. The two runs drew different amounts of scenery and action. We kept the existing player build for both missions.

### Can faster vertex reads keep the Metropolis tank battle at 30 fps?

The best of the three new tests averaged **28.78 fps** on the first Scorpion approach. A1170 stored short index lists closer together. It missed fewer deadlines during sustained fire, but its longest moving frame took 130.33 ms. We kept the existing player build.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 36.12 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.79 ms | 45.75 ms | 60 |
| A1170 Smaller index lists | 28.78 | 2,186 of 3,863 | 130.33 ms | 35.55 ms | 40.55 ms | 50 |
| A1174 Vertex job layout | 27.09 | 2,329 of 3,256 | 153.76 ms | 36.26 ms | 44.92 ms | 58 |
| A1176 Vertex prefetch | 26.73 | 1,533 of 2,091 | 175.84 ms | 36.21 ms | 45.26 ms | 60 |

All five runs used the same RG CubeXX, controls and 480×360 settings with reduced detail and effects. A1042 and A1080 used identical executables. A1174 put the first vertex data closer to each job's instructions. A1176 asked the CPU to fetch two vertices from each stream earlier. Neither change improved the matched firing interval over both reference runs.

We counted a frame as late when the interval between display returns exceeded 1/30 second. Only the first moving approach counts. Driving and firing varied between runs. To compare similar stretches of firing, we grouped frames by bridge position in steps of 10 game units and by draw count in steps of 10. We weighted each of the 36 shared groups by its smallest frame count across the five drives. The weights totaled 268. Each row's last two columns use its own slowest 60 consecutive frames of moving fire.

**How much vertex data stayed the same?** A separate diagnostic (A1172) sampled every 32nd frame. Across 85 samples taken while moving and firing, 79.65% of 32,361 jobs used only bytes that matched previous samples. Those jobs accounted for 84.61% of the bytes read. A page stayed ineligible after any observed change. The diagnostic could miss writes between samples, so the renderer still copies the data before letting the game reuse that memory.

### Can paired stereo mixing and inlined draw helpers hold 30 fps in Metropolis?

Combining the two changes in A1168 averaged **28.82 fps** on the first Scorpion approach. In the slowest stretch of sustained fire, 58 of 60 frames missed the 30 fps target. We kept the player build unchanged.

We compared the first approach in each run on the same RG CubeXX at 480×360 with reduced model detail and lighting effects. A1042 and A1080 used the same executable. Their different results show why one fast drive gives limited evidence of a speedup.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.79 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.05 ms | 45.75 ms | 60 |
| A1124 Paired stereo mixing | 29.44 | 1,619 of 3,417 | 74.19 ms | 35.26 ms | 39.11 ms | 53 |
| A1158 Inlined draw helpers | 28.86 | 1,959 of 3,520 | 76.10 ms | 35.72 ms | 42.21 ms | 58 |
| A1166 Specialized sampler setup | 28.80 | 1,648 of 2,940 | 81.85 ms | 34.88 ms | 42.58 ms | 59 |
| A1168 Paired mixing and draw helpers | 28.82 | 2,076 of 3,750 | 132.88 ms | 35.34 ms | 42.38 ms | 58 |

We measured intervals between display returns. An interval over 1/30 second counts as late. The matched column groups firing frames by tank position and draw count. We used the 35 groups shared by all six drives, weighting each group by the smallest number of samples in any drive for a total weight of 261. The last two columns cover each drive's slowest 60 consecutive firing frames. Later retries are excluded.

### Does simpler object rendering keep the Metropolis tank battle at 30 fps?

Neither change held 30 fps while firing on the RG CubeXX. We tried calling two common object functions directly in A1156. In A1158 the compiler also folded six helpers into their callers. Both runs missed 58 deadlines during their worst 60 firing frames. The player build is unchanged.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.77 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.60 ms | 45.75 ms | 60 |
| A1156 Direct object callbacks | 28.07 | 1,772 of 2,810 | 77.05 ms | 35.29 ms | 41.55 ms | 58 |
| A1158 Callbacks and six render helpers | 28.86 | 1,959 of 3,520 | 76.10 ms | 35.30 ms | 42.21 ms | 58 |

Each row covers the first approach. A1156 restarted the tank section later in the run. We counted a frame as late if it took longer than 1/30 second. The matched column uses the 49 firing groups shared across runs, based on position and draw count. Each group carries its smallest sample size for a total weight of 350. The last two columns use the slowest 60 consecutive firing frames in each run.

A separate diagnostic run (A1160) tracked one object pass across all 4,430 moving frames in two tank attempts. In the slowest 60 firing frames of each attempt, that pass issued an average of 235 and 241 draws per frame. Issuing draws took the most sampled time in both stretches. The clock probes sometimes cost more than the smaller steps they measured, so we use this trace only to identify where to look next.

### Where does Halo 2 lose time during the Metropolis firefight?

The CubeXX still misses the 33.33 ms frame budget during sustained fire. Neither change to room audio held 30 fps. Both use the same game route and audio settings as the two reference runs. The player build is unchanged.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.74 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.75 ms | 45.75 ms | 60 |
| A1130 Revised room mixing | 28.59 | 2,143 of 3,775 | 120.51 ms | 35.33 ms | 47.37 ms | 60 |
| A1134 Grouped reverb reads | 28.28 | 1,977 of 3,340 | 70.85 ms | 35.25 ms | 42.82 ms | 60 |

The moving samples cover the first approach. We matched firing frames by position and draw count across all four runs. Each of the 54 groups contributes the size of its smallest sample, for a total weight of 447. The last two columns cover each run’s slowest 60 consecutive firing frames. A late frame took longer than 1/30 second.

Two separate diagnostic runs help explain the dips. Their timing probes add overhead.

- **A1152** averaged 46.06 ms per frame over its slowest 60 firing frames. All 60 were late. In the 57 frames with complete CPU samples, the game thread used 43.15 ms per frame. We estimate that it spent 13.27 ms of that time preparing and issuing streamed draws.
- **A1154** restarted the tank section. During the first attempt’s slowest 60 firing frames, 49 were late and the mean interval was 38.81 ms. One object pass used 12.85 ms of CPU time. On the second attempt, 59 were late and the mean interval rose to 41.71 ms even though the same pass fell to 9.92 ms. Speeding up that pass alone may leave other slow frames.

### How smooth is the Metropolis tank fight on the RG CubeXX?

Every tested build dropped below 30 fps during sustained fire. A1042 and A1080 used the same executable. They averaged 29.46 and 27.48 fps while moving. That spread makes a single faster run hard to interpret. The player build is unchanged.

| Test | Moving fps | Late moving frames | Longest moving frame | Matched firing interval | Slowest 60 firing frames, mean interval | Late in those 60 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.00 ms | 39.33 ms | 56 |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.19 ms | 45.75 ms | 60 |
| A1140 Reordered game functions | 27.58 | 2,183 of 3,313 | 84.18 ms | 35.53 ms | 45.02 ms | 59 |
| A1142 Indexed speaker sends | 28.53 | 1,869 of 3,253 | 74.93 ms | 35.37 ms | 44.09 ms | 60 |
| A1144 Shared processing for identical stereo inputs | 27.98 | 2,163 of 3,356 | 75.39 ms | 34.90 ms | 41.07 ms | 59 |

The moving samples cover the first approach. The matched firing column compares 49 groups with similar positions and draw counts, weighted by the smallest sample for each group across all five runs. The total weight was 336. The last two columns use the slowest 60 consecutive firing frames in each run. A frame is late when its interval exceeds 1/30 second.

### Does a second audio thread keep Halo 2 at 30 fps on the RG CubeXX?

In the Metropolis tank fight, the helper took 49,938 of 57,344 logged room filter jobs. Sharing that work still left all 60 frames late in the slowest continuous firing stretch. Processing matching filters and speaker sends together in another run also missed all 60 deadlines in its slowest firing stretch. The player build is unchanged.

| Test | Moving fps | Late moving frames | Longest moving interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.11 ms | 2.85 ms | 4.80 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.38 ms | 3.31 ms | 4.77 ms |
| A1126 Paired speaker sends and matching filters | 27.64 | 2,609 of 3,934 | 113.35 ms | 35.87 ms | 3.49 ms | 4.83 ms |
| A1136 Room filters on a second core | 27.34 | 1,679 of 2,352 | 83.32 ms | 35.36 ms | 3.96 ms | 4.78 ms |

Movement covers the first approach. The last three columns compare firing in 55 groups matched by position and draw count, weighted by the smallest sample in each group across the four runs. The total weight was 540. The two waits are part of the firing interval. A1042 and A1080 used the same executable. A late frame took longer than 1/30 second.

A separate diagnostic sampled four of every 68 audio blocks, grouped by when the last one ended. The 703 groups ending during movement contained 59,452 active routes before room effects. All had identical left and right input samples. Applying the environment settings took about 31% of the measured processing time in this stage. Speaker sends and other remaining routing work took about 36%. The trace adds overhead and is excluded from the frame rate table.

### How much time does Halo 2 spend on sound during the Metropolis fight?

On the RG CubeXX, combining the sound channels and applying room effects took 57% of the measured mixing thread CPU time during movement. A second trace put 69% of that stage’s CPU time before the room effects started. That share rose to 74% in the slowest 60 consecutive moving frames. The initial channel mixing is the next target for optimization.

Two separate gameplay tests tried combining clipping checks and processing matching speaker channels together. Neither held 30 fps. In the slowest 60 consecutive firing frames, A1118 missed 58 deadlines and A1124 missed 53. The player build is unchanged.

| Test | Moving fps | Late moving frames | Longest moving interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.45 ms | 2.76 ms | 5.13 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 34.62 ms | 2.01 ms | 4.86 ms |
| A1118 Near-plane and finite checks | 28.49 | 1,265 of 2,166 | 77.06 ms | 34.80 ms | 2.38 ms | 5.08 ms |
| A1124 Paired speaker sends | 29.44 | 1,619 of 3,417 | 74.19 ms | 35.61 ms | 2.80 ms | 4.77 ms |

Movement covers the first approach. A1118 had a shorter approach at 76 seconds. The last three columns compare firing in 27 groups matched by position and draw count, weighted by the smallest sample in each group across the four runs. The total weight was 234. The two waits are part of the firing interval. A1042 and A1080 used the same executable. A late frame took longer than 1/30 second.

The two audio traces, A1122 and A1132, are excluded from the gameplay table. A1122 included 647 groups on the mixer clock thread. A1132 included 1,181 groups across threads, with 25 ending in the slowest stretch. Each group contains 32 audio blocks and is assigned to the frame where it ended. Tracing adds overhead. The percentages describe audio processing time and do not predict a frame rate increase.

### Did the RG CubeXX hold 30 fps through the Metropolis tank battle?

The RG CubeXX still missed the 30 fps target in tank combat. A1116 averaged 30.15 fps over 122 seconds of movement, with 1,597 of 3,681 frames late. The same executable averaged 27.37 fps on its second run, A1128. During the slowest 60 consecutive firing frames, A1116 averaged 38.86 ms with 59 late frames. A1128 averaged 44.11 ms with 60 late frames.

The clipping test checks whether a whole group of vertices fits inside the clipping limits. A separate audio test, A1120, shortened the sleeps between mixer updates while keeping 48 kHz audio and all callbacks. Its slowest 60 firing frames averaged 42.70 ms with 54 late frames.

| Test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.38 ms | 3.15 ms | 4.97 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.70 ms | 3.16 ms | 4.95 ms |
| A1116 Combined clipping check | 30.15 | 1,597 of 3,681 | 75.00 ms | 35.16 ms | 3.01 ms | 4.99 ms |
| A1128 Clipping check repeat | 27.37 | 2,181 of 3,179 | 83.24 ms | 36.44 ms | 4.01 ms | 5.33 ms |
| A1120 Shorter mixer sleeps | 27.48 | 2,782 of 3,906 | 133.18 ms | 36.72 ms | 3.63 ms | 5.07 ms |

The first three measurements cover movement on the first approach. A late frame took longer than 1/30 second. The last three measurements cover firing in 37 groups matched by position and draw count. Each group uses its smallest sample count across the five runs as its weight, for a total weight of 295. Both waits are included in the firing interval. Each pair of repeat runs used the same executable.

In a separate timing run, A1114, the game thread spent 2.05 ms per frame acquiring the sound lock across 3,047 moving frames. That rose to 9.73 ms per frame during the slowest 60 consecutive moving frames, which averaged 54.74 ms on the game thread. Time spent acquiring the lock includes processor time and waiting. The measurements include tracing overhead and do not establish how much time a change could save. The player build is unchanged.

### Can the CubeXX prepare Halo 2 geometry on another core?

A helper thread rebuilt index lists and vertex data from private copies in two Metropolis tests. The game also did the usual work to render each frame. Every sampled result matched.

| Test during movement | Frames | Jobs checked | Helper CPU per frame | Average wait per frame | Longest wait |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1106 Rebuild index lists | 3,584 | 61,874 | 1.70 ms | 0.11 ms | 3.98 ms |
| A1108 Rebuild vertex data | 3,200 | 28,982 | 1.41 ms | 0.10 ms | 5.01 ms |

The two tests covered different draws. The helper duplicated work for verification, so these timings cannot predict a frame rate gain.

### Did writing less graphics state keep the tank battle at 30 fps?

A1110 reduced the amount of information written for common vertex layouts. A1112 cleared only previously used parts of texture samplers when reusing their storage. Both changes missed the 33.33 ms frame budget during tank combat. In the slowest stretch of 60 consecutive firing frames on the first approach, A1110 averaged 42.44 ms with all 60 late. A1112 averaged 45.29 ms with 59 late.

| Test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.63 ms | 2.78 ms | 4.65 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 36.30 ms | 4.01 ms | 4.81 ms |
| A1110 Smaller vertex descriptors | 28.44 | 1,486 of 2,619 | 74.01 ms | 34.91 ms | 3.16 ms | 4.79 ms |
| A1112 Clear previously used sampler fields | 28.51 | 2,240 of 3,883 | 116.52 ms | 37.12 ms | 4.95 ms | 4.94 ms |

The first three measurements cover movement on the first approach. The last three cover firing in 52 groups matched by position and draw count. The smallest sample count across the four runs sets each group's weight, for a total weight of 325. Both waits are part of the firing interval. The reference runs used the same executable. The player build is unchanged.

### Did fetching graphics state earlier prevent tank battle stutters?

The original RG CubeXX averaged 28.17 fps across the full Metropolis advance with descriptor prefetching. The slowest five seconds averaged 22.78 fps. The longest streak of late frames lasted 65 frames. Keeping descriptors available for longer recovered just 140 uses in 6,815,744 attempts. All 140 matched the original state.

| Test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.69 ms | 3.09 ms | 5.38 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 34.48 ms | 2.46 ms | 4.92 ms |
| A1098 Prefetch descriptors | 28.18 | 2,223 of 3,723 | 117.44 ms | 35.14 ms | 3.04 ms | 5.36 ms |
| A1104 Keep descriptors | 27.80 | 1,012 of 1,504 | 77.08 ms | 36.21 ms | 2.29 ms | 5.27 ms |

The first three columns of measurements cover movement on the first approach. The last three cover firing in 26 groups matched by position and draw count. Each group uses the smallest of its four sample counts as its weight, for a total of 317. Both waits are part of the firing interval. The prefetch result fell between repeats of the original build.

### What happened when Cairo Station used the reordered functions?

The boarding run passed both additional checkpoints. C1101 averaged 32.72 fps, but 631 of 1,970 frames took over 33.33 ms. Of the 462 frames with at least 300 draws, 269 were late. The slowest five seconds averaged 23.85 fps. The two reference runs averaged 34.35 and 33.43 fps, with slowest five-second averages of 25.96 and 27.63 fps.

Matching the three runs at 46 shared draw counts gave mean intervals of 36.55 and 33.78 ms for the references and 37.29 ms for C1101. Those counts describe rendering load and cannot guarantee identical combat. The player build is unchanged.

### Did placing related functions together keep the tank fight at 30 fps?

A1096 averaged 29.99 fps while the tank moved on its first approach to the barrier. It still missed 1,455 of 3,302 frame deadlines. A1100 ran the same executable again and averaged 27.98 fps on that approach. The two reference runs also varied by about 2 fps.

| RG CubeXX test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.58 ms | 2.83 ms | 4.97 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.98 ms | 3.52 ms | 4.98 ms |
| A1096 Reordered functions | 29.99 | 1,455 of 3,302 | 70.76 ms | 34.96 ms | 2.90 ms | 4.89 ms |
| A1100 Reordered repeat | 27.98 | 1,692 of 2,743 | 82.00 ms | 35.75 ms | 3.41 ms | 4.88 ms |

The first three measurements cover movement on the first approach. The last three cover firing in 42 groups matched by position and number of draws. Each group carries the smallest of its four sample counts, for a combined weight of 300. The two waits are already included in the firing interval.

The test placed 2,328 functions in an order chosen from a separate Metropolis recording. The slowest five seconds across the full advance averaged 22.83 fps on A1096 and 22.46 fps on A1100. The longest runs of consecutive late frames were 80 and 174 respectively. Neither run met the 33.33 ms budget consistently. The player build is unchanged.

### Does processing four vertices together smooth out the Metropolis tank fight?

Both tests missed the 33.33 ms frame budget in more than half the moving frames. In comparable firing sections, both took longer than either run of the same reference executable. The player build is unchanged.

| RG CubeXX test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.83 ms | 3.12 ms | 4.78 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 36.34 ms | 4.34 ms | 4.69 ms |
| A1092 Four vertices at once | 26.90 | 2,791 of 3,826 | 118.94 ms | 37.06 ms | 4.46 ms | 4.71 ms |
| A1094 Reuse the program check | 27.92 | 1,992 of 3,132 | 83.27 ms | 37.18 ms | 5.10 ms | 4.99 ms |

The motion columns cover the first approach to the barrier. The firing columns cover 63 groups matched by position and draw count. Weighting each group by the smallest of its four sample counts gave a total weight of 345. The two waits are part of the firing interval. These groups change when a different set of runs is compared.

A1092 processes four vertices at a time for eligible inline draws. A1094 checks the program again when the binding or plan changes and also repeats the check periodically. Through 1,966,080 groups, it needed 88,955 checks on changes and 30 periodic checks. The last complete output report covered 1,966,079 groups. The original calculation handled 101 of those groups. All 16,841 sampled comparisons agreed. Over the full advance, the slowest five seconds averaged 22.56 fps on A1092 and 23.78 fps on A1094.

### Did smaller copies or faster worker signals keep the tank fight at 30 fps?

No. The shortest average interval in comparable firing sections was 34.60 ms. The target is 33.33 ms. The two runs of the reference build bracketed both the shader constant and signal tests. The short geometry copy test took longer than either reference on that comparison.

| RG CubeXX test | Moving fps | Late moving frames | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 34.60 ms | 2.67 ms | 4.75 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 35.00 ms | 3.00 ms | 4.76 ms |
| A1078 Shader constant copies | 28.87 | 1,530 of 2,831 | 76.90 ms | 34.68 ms | 2.71 ms | 4.66 ms |
| A1084 Short geometry copies | 28.78 | 2,093 of 3,801 | 111.37 ms | 35.47 ms | 3.52 ms | 5.33 ms |
| A1088 Worker completion signal | 28.53 | 2,073 of 3,487 | 79.23 ms | 34.62 ms | 3.30 ms | 4.77 ms |

The first three columns after the build name cover motion on the first approach to the Metropolis barrier. The last three compare firing in 41 shared position and draw-count groups, with a total weight of 309. Each group received the weight of its smallest sample count. The reference rows use the same executable. The waits are included in the interval.

In A1088, 2,208,298 of the first 2,555,904 transform jobs were ready when the renderer needed them. Avoiding a semaphore operation for those jobs did not produce a clear speedup. A1084 still had 49 consecutive late frames during the full advance. These changes are confined to development tests.

### Did profile-guided compilation improve the Metropolis tank fight?

The experimental build averaged **26.71 fps** while the Scorpion was moving on its first approach to the barrier. It missed 2,021 of 2,890 frame deadlines. The two runs of the identical reference executable also missed the 30 fps target. The public build is unchanged.

| RG CubeXX test | Moving fps | Over 33.33 ms | Longest interval | Firing interval | Renderer waiting for work | Renderer waiting for vertices |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 113.83 ms | 35.08 ms | 3.07 ms | 4.74 ms |
| A1080 Reference repeat | 27.48 | 2,336 of 3,520 | 112.95 ms | 36.22 ms | 4.12 ms | 4.74 ms |
| A1086 Game code with branch profiles | 26.71 | 2,021 of 2,890 | 96.48 ms | 36.74 ms | 5.09 ms | 4.80 ms |

The first three measurements cover moving frames on the first approach. Driving time varied, and the repeat included another attempt later in the run. The last three columns compare shots at similar positions and draw counts on the first approach only. Each of 64 shared groups received the weight of its smallest frame count across all three runs, for a total weight of 622.

The renderer spent more time waiting for the game to send it work in A1086. Its separate wait for vertex transformations stayed close to 4.8 ms across all three runs. Those waits occur inside the frame interval. The measurements cannot establish why the queue emptied more often or stayed empty longer.

We collected the branch profile during 315 frames of driving and firing, including four main-gun bursts. The compiler used those counts for 486 functions. We removed the counters before the A1086 test. By the last report, 200,996 vertex checks had matched the original calculations.

### Did the audio or vertex changes keep Metropolis at 30 fps?

All four RG CubeXX tests missed the 33.33 ms deadline during the moving tank fight. The first four timing columns cover movement on the first approach to the barrier, within the same stretch of road. The last column compares frames while firing at similar positions and draw counts.

| Development test | Mean fps | Late frames | At least 50 ms | Longest frame | Matched firing interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1042 Reference | 29.46 | 1,958 of 4,008 | 47 | 113.83 ms | 34.54 ms |
| A1068 Audio filter | 28.91 | 1,745 of 3,353 | 64 | 75.19 ms | 34.62 ms |
| A1070 Four vertices at a time | 28.55 | 1,910 of 3,429 | 70 | 101.06 ms | 35.08 ms |
| A1076 Packed vertex data | 28.03 | 1,837 of 2,974 | 77 | 77.39 ms | 35.29 ms |

We compared 49 groups shared by all four runs, using the smallest frame count per group as its weight (total weight 428). The enemy mix and the camera can still differ. Each row represents one run of an experimental build. Across the full A1076 route, moving frames averaged 27.98 fps. Of those 3,922 frames, 2,467 were late and the longest took 122.54 ms.

In A1070, 83% of the first 1,966,080 groups used a single packed input. The shortcut for two floating-point values never ran. We changed A1076 to handle packed inputs directly. By its last report it had processed 6,422,528 vertices that way and checked 29,168 against the original decoder. A1068 passed 1,373 live audio comparisons. These checks include time outside the fight. The tester build is unchanged.

### How consistent is Halo 2 during the Cairo boarding fight?

We repeated the fight on the same RG CubeXX with the same executable. Both runs advanced to a new checkpoint, at different times. Neither held 30 fps through the fight.

| Run | Mean fps | Lowest 5 s | Frames over 33.33 ms | Late frames with at least 300 draws |
| --- | ---: | ---: | ---: | ---: |
| A1048 | 34.35 | 25.96 | 523 of 2,067 | 201 of 342 |
| A1050 repeat | 33.43 | 27.63 | 501 of 2,011 | 242 of 581 |

Even at the same draw counts, the runs differ. Across 44 heavy draw counts shared by four tests, the two runs above took 37.12 and 33.84 ms per frame. Each draw count received the weight of its smallest sample across the four runs, for a total weight of 136. Camera position and enemy activity can vary. A single run above 30 fps gives little assurance about the next fight.

**Metropolis tank test.** A1062 reused vertex layouts. Its 18,174 sampled comparisons passed, but it averaged 28.48 fps while moving, with 2,168 of 3,593 frames late. The earlier A1042 averaged 29.46 fps, with 1,958 of 4,008 late. In 84 firing groups matched by position and draw count across A1036, A1042 and A1062 (weight 837), A1042 took 34.39 ms per frame and A1062 took 35.59 ms. We kept the player build unchanged.

### What changed in the Metropolis tank fight on the RG CubeXX?

On December 27 the tank averaged **29.46 fps while moving** with A1042. Nearly half of the moving frames still missed the 30 fps deadline. This is a development measurement.

| First moving approach | Mean fps | Frames over 1/30 s | Frames at least 50 ms | Longest interval |
| --- | ---: | ---: | ---: | ---: |
| A1040, wait on the renderer for read-only checks | 28.24 | 2,145 of 3,619 | 90 | 109.65 ms |
| A1042, allow concurrent reads | 29.46 | 1,958 of 4,008 | 47 | 113.83 ms |

A1042 lets the game scan for available texture space while the renderer reads the same data. It keeps the CPU check and the waits before writing or freeing a resource. To compare times while firing, we grouped moving frames by position and draw count in steps of ten. The 82 groups shared with A1036 and A1040 had a combined weight of 739 using the smallest sample in each group. A1040 took 34.87 ms per frame and A1042 took 34.39 ms. That difference applies to the matched firing sections. The two full runs encountered different workloads.

Including slower and stationary sections, A1042 averaged 29.34 fps. Its slowest five seconds averaged 25.70 fps. The longest frame included 97.78 ms in graphics submission. Only two moving frames spent at least 50 ms there.

**Cairo Station boarding still needs work.** With this change, A1048 averaged 34.35 fps, with 523 of 2,067 frames over budget and a five-second low of 25.96 fps. It encountered only 342 frames with at least 300 draws. Of those, 201 ran late. The game recorded one new checkpoint during the test window. Both earlier runs recorded two. Gameplay continued through the end of the test, so this run alone cannot establish whether the change affects progression.

We compared 44 draw counts shared by A1044, A1046 and A1048 at 300 or more draws, using the same minimum-count weighting (140 total). The three builds took 33.89, 35.28 and 37.03 ms per frame respectively. The camera followed different paths. We kept the player build unchanged.

### Can Halo 2 hold 30 fps during Cairo Station boarding and the Metropolis tank fight?

**Both boarding runs averaged over 30 fps and reached two more checkpoints. Both still had drops.** The December 27 experiment stopped telling the renderer that texture data might have changed when the game only asked whether a texture was busy. It kept the waits for the renderer and the checks for writes and deletion.

| Cairo Station boarding | Mean fps | Lowest 5 s | Frames over 1/30 s | Longest interval | Frames with 300+ draws |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1044, keep notifications | 30.68 | 26.50 | 680 of 1,848 | 68.73 ms | 810 |
| A1046, omit read-only notifications | 30.97 | 26.94 | 702 of 1,863 | 76.07 ms | 595 |

A1046 encountered fewer heavy frames. Comparing the same 49 draw counts at 300 or more draws across A1020, A1044 and A1046 gave a different result. With each count weighted by the smallest sample across those runs (total weight 282), mean frame time rose from 33.60 ms on A1044 to 35.76 ms on A1046.

The same change helped on parts of the Metropolis bridge. We matched the first moving approach across A1036, A1038 and A1040 in groups of 10 position units and 10 draws. With the smallest sample per group as the weight, the 83 shared groups (weight 1,057) averaged 36.92 ms on A1038 and 34.94 ms on A1040. The share over budget fell from 76.6% to 59.8%. For observations with tank fire, it fell from 77.1% to 64.6% across 67 shared groups (weight 658). These comparisons cover only part of each fight. Across the full approach A1040 averaged 28.26 fps, fell to 21.11 fps over its slowest five seconds and missed 2,206 of 3,735 deadlines.

A separate run with timing counters (A1052) measured the game and rendering threads during motion. Across its slowest 60 consecutive moving frames, delivery averaged 44.32 ms. The game thread alone used 39.20 ms of CPU time per frame. The graphics and vertex workers used 30.48 and 12.82 ms. Their work overlaps, so adding the three times would overstate the delay.

### Does reusing textures help the Metropolis tank fight on RG CubeXX?

**The longest stalls became less frequent. The fight still missed 30 fps on most frames.** When the game looks for free texture memory, it asks whether existing textures are busy. A1036 measured the cost of checking their contents. On 85 moving frames, those checks alone took at least 12 ms. All 85 missed the frame deadline.

A1038 reused textures after read-only queries. It kept the waits and checks for writes and deletion, and periodically checked the original bytes. The first approach gave these results while the tank was moving.

| Test build | Moving time | Mean fps | Over 33.33 ms | At least 50 ms | Worst interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| A1036 with comparison timers | 126.19 s | 27.11 | 2,372 / 3,421 | 159 | 88.64 ms |
| A1038 with reuse | 110.28 s | 28.06 | 1,929 / 3,094 | 67 | 79.14 ms |

The routes differed, so we also grouped first-approach frames by position, draw count and number of memory queries. We weighted each of 178 common groups by its smaller frame count, giving a total weight of 1,295 per run. Frames taking at least 50 ms fell from 4.16% to 2.12%. The share over 33.33 ms rose from 69.59% to 72.91%. The mean interval fell from 36.91 to 36.52 ms. Restricting the comparison to firing segments gave the same pattern.

Across both A1038 driving segments, the moving tank reused cached textures 41,949 times. Periodic checks found no mismatches. The complete advance, including slow movement and the second segment, still had a 116.24 ms interval and a five-second low of 24.78 fps. These are experimental measurements. Routes, enemy activity and timing overhead can all affect the result.

### Did the surface copy change smooth out Cairo Station boarding?

**The boarding fight still drops below 30 fps.** The A1020 test build delayed copying a small scratch surface until the CPU needed it. It passed through the door fight and reached the next two checkpoints using the same controller sequence as A980. No new materials compiled during either combat window.

| RG CubeXX boarding run | Mean fps | Lowest 5 s | Worst interval | Over 33.33 ms | Late at 300+ draws |
| --- | ---: | ---: | ---: | ---: | ---: |
| A980 reference | 30.33 | 24.95 | 69.70 ms | 824 / 1,978 | 451 / 802 |
| A1020 delayed copy | 32.11 | 27.73 | 85.97 ms | 586 / 1,933 | 295 / 562 |

A1020 had fewer heavy frames. To check the apparent gain, we grouped frames by exact draw count from 300 upward. We weighted the 56 shared groups by the smaller count in each run, for a total weight of 448 per run. Graphics thread CPU time fell from 31.14 to 29.59 ms, while the mean frame interval stayed near 35 ms (35.00 and 35.04 ms). The camera and enemies can still differ at the same draw count. These two runs leave the performance benefit in the fight unresolved.

### Can fewer surface copies keep the Metropolis tank fight at 30 fps?

**The tank still averaged about 27.6 fps in motion.** The experimental renderer waits until the CPU needs a 64 by 64 pixel surface before copying its pixels. Across the first 155,648 uses, the CPU never needed to read or write those pixels.

| RG CubeXX test | Time moving | Moving fps | Frames over 33.33 ms | Longest frame |
| --- | ---: | ---: | ---: | ---: |
| Copy on open | 148.34 s | 27.66 | 2,572 of 4,103 | 116.15 ms |
| Copy on demand | 120.11 s | 27.61 | 2,141 of 3,316 | 88.19 ms |

Both runs used the same steering and recovery rules. They covered different distances. To compare the first pass while moving and firing, we grouped frames by position and draw count. We weighted each of the 69 shared groups by its smaller frame count, for a total weight of 758.

In that comparison, CPU time on the graphics thread fell from 30.21 to 27.65 ms per frame. The graphics thread spent longer waiting for commands and transformed vertices. The combined wait, measured separately in elapsed time, grew from 6.15 to 8.33 ms. Frame time fell from 36.68 to 36.10 ms and the share over the deadline fell from 68.72% to 62.62%. One pair of runs leaves the effect on sustained play uncertain. Both builds were temporary.

### Does a larger texture cache fix Halo 2 tank stutters on the RG CubeXX?

**The 128 MiB setting performed better in this pair of Metropolis runs.** While the tank was moving and firing in comparable sections, frames took 36.58 ms with 128 MiB and 37.79 ms with 176 MiB. Both missed the 33.33 ms target for 30 fps.

| Texture budget | Moving time | Moving fps | Frames over 33.33 ms | Frames over 70 ms | Worst frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| 128 MiB | 116.30 s | 28.49 | 1,849 of 3,313 | 7 | 91.44 ms |
| 176 MiB | 138.54 s | 26.27 | 2,769 of 3,639 | 14 | 122.09 ms |

The table includes all movement. The firing comparison groups frames by position and draw count, then weights each of the 68 shared groups by its smaller sample count. The routes covered different distances, so these two runs do not establish how much the cache size alone changed performance.

Both builds could hold 896 texture records. The larger cache ran out of records 358 times during movement despite staying under its byte budget. Ten of its 14 frames over 70 ms included texture loads. The worst frame had no load, and frames without a load still averaged 37.43 ms. Texture replacement can also force queued draws to run, so the timing of a load includes some drawing work.

These are temporary on-device tests. The installed settings are unchanged.

### How does Halo 2 handle moving tank combat on the RG CubeXX?

**The combined build took 36.97 and 37.24 ms per frame while moving and firing in comparable sections.** The control took 40.25 and 41.86 ms. The improvement held in the opening fight, where the combined build took 37.01 and 37.33 ms. Both runs still missed the 30 fps target.

| Metropolis test | While moving | All combat | Lowest 5 s | Late frames in the fight | Longest frame | Matched combat frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Control (A894) | 27.46 fps | 27.54 fps | 23.37 fps | 2,040 / 3,315 | 87.53 ms | 40.25 ms |
| Same control (A958) | 25.49 fps | 25.48 fps | 20.14 fps | 2,813 / 3,680 | 84.60 ms | 41.86 ms |
| CPU buffer (A966) | 25.94 fps | 25.95 fps | 21.10 fps | 2,598 / 3,380 | 92.95 ms | 39.23 ms |
| Combined (A974) | 27.17 fps | 27.36 fps | 22.36 fps | 2,811 / 4,278 | 116.40 ms | 36.97 ms |
| Same combined build (A986) | 27.86 fps | 27.40 fps | 23.65 fps | 3,265 / 4,721 | 113.63 ms | 37.24 ms |

A974 and A986 combine the CPU buffer from A966 with reuse of unchanged rendering state and batching of compatible rectangles. Both tests used the same executable, inputs, effects and sound settings. The tank followed the same commands, though the battle and time spent near obstacles varied.

The first column of rates counts only movement faster than half a game unit per second. The full combat window includes slow and blocked stretches. The last column compares time per frame while moving and firing, matching position along the bridge and draw count in groups of ten. We weighted each of 27 groups by its smallest sample across the five runs (total weight 171). The budget for 30 fps is 33.33 ms.

A974 cleared the wreckage and moved for 126.32 seconds. A986 spent 104.11 seconds moving slowly or blocked and only 68.20 seconds moving above the cutoff. The matched sample covers the shared part of the route, mostly the opening fight. Neither run establishes a steady frame rate across the bridge. The player build is unchanged.

### Does keeping CPU work in local memory help on the Metropolis bridge?

**It helps in the opening fight, but the bridge still drops below 30 fps.** The two tests with CPU buffers took 39.94 and 39.15 ms per frame in matching parts of the opening. The same control build took 40.56 and 42.36 ms on two runs. The variation between runs makes it hard to rank the smaller differences.

The game draws part of the scene on the CPU. In two diagnostic runs, eight recurring triangle strips took 4.52 ms of CPU time per frame when read back from shared graphics memory and 0.58 ms in the existing CPU buffer. Those figures cover 608 and 672 frames with the same draw sizes. Both used the same geometry and effects settings. The timing probes were removed for the four runs below.

| RG CubeXX run | Fight fps | Lowest 5 s | Late frames | Worst frame | Matched opening | Matched combat |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A894 control | 27.54 | 23.37 | 2,040 / 3,315 | 87.53 ms | 40.56 ms | 38.79 ms |
| A958 repeat | 25.48 | 20.14 | 2,813 / 3,680 | 84.60 ms | 42.36 ms | 41.09 ms |
| A966 CPU buffer for nonlinear targets | 25.95 | 21.10 | 2,598 / 3,380 | 92.95 ms | 39.94 ms | 39.75 ms |
| A968 all synchronous stream draws, partial route | 26.77 | 21.71 | 3,572 / 4,615 | 113.95 ms | 39.15 ms | 38.32 ms |

The first four metrics cover the entire recorded fight, including stops. A968 covered only part of the bridge. The tank spent 104.25 seconds near a blockage and averaged 25.92 fps during its 68.14 seconds of movement. The last two columns compare moving and firing within the same 10-unit stretch and 10-draw band. Each group is weighted by its smallest count across all four runs. The opening had 21 shared groups (weight 128). The overlap across all four runs had 30 (weight 191). A steady 30 fps requires every frame to finish within 33.33 ms.

### How much does the Metropolis tank fight vary between runs?

**The same build averaged 27.54 fps and 25.48 fps on two trips across the bridge.** Its slowest five seconds fell from 23.37 to 20.14 fps. Even in sections with similar draw counts, the repeat took 2.11 ms longer per frame. Both runs fell short of a steady 30 fps. A956 used compact Thumb-2 instructions in 410 game functions. Its result fell between the two runs, so these tests cannot establish a speedup.

| Tank run | Mean fps | Lowest 1 s | Lowest 5 s | Longest frame | Late / total | Most late in a row | Matched frame time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A894 original | 27.54 | 19.58 | 23.37 | 87.53 ms | 2,040 / 3,315 | 110 | 39.02 ms |
| A958 repeat of A894 | 25.48 | 18.75 | 20.14 | 84.60 ms | 2,813 / 3,680 | 260 | 41.13 ms |
| A956 compact code | 26.49 | 16.77 | 20.45 | 84.37 ms | 2,028 / 2,973 | 164 | 39.20 ms |

The repeat used the identical executable. All three runs used the same campaign data, saved profile, controls and display settings. We counted a frame as late when it took more than 1/30 of a second. The low rates cover rolling time windows. The last column compares only moving and firing sections in 67 shared groups by bridge position and draw count, weighted by the smallest sample in each group (total weight 498).

### Can the renderer spend less time preparing vertices?

A950 timed the work of collecting vertex data across 3,072 combat frames. The game processed about 357 of these calls per frame. After subtracting measured timing overhead, they took an estimated 2.56 ms of game CPU time and 2.57 ms of elapsed time per frame.

In two separate tests, every sampled vertex matched the original calculation. A952 kept a larger cache and checked whole spans of vertex data (219,725 sampled vertices). A954 specialized reads for scattered indices (199,227). In a separate comparison across 49 shared groups of moving and firing sections, the original took 38.52 ms per frame, A952 took 40.53 ms and A954 took 40.43 ms. Neither change goes into the player build.

### Does sharing draw data get the Metropolis tank fight to 30 fps?

**The RG CubeXX still drops below 30 fps.** A918 reused the same triangle indices for rectangular effects. It avoided 47.1 MB of copying through the last counter report, with 6,911 index checks and 212,225 sampled vertices matching the original path.

| Tank test | Mean fps | Lowest 1 s | Lowest 5 s | Longest frame | Late / total | Matched frame time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A894 baseline | 27.54 | 19.58 | 23.37 | 87.53 ms | 2,040 / 3,315 | 37.34 ms |
| A918 shared indices | 26.69 | 17.69 | 21.73 | 120.80 ms | 2,953 / 4,284 | 37.21 ms |

Each test ran once. The last column compares moving and firing sections in 85 shared groups by bridge position and draw count, weighted by the smaller sample in each group (total weight 930). A difference of 0.13 ms is too small to establish a speedup from these runs.

### How much does handing off draw work cost on the CubeXX?

A944 kept the original renderer in charge. A separate thread inspected copies while the game ran. The test rotated the three modes in blocks of 16 frames and compared 88 complete sets in combat, giving 1,408 frames per mode.

| Recording mode | Extra game CPU per frame | Mean wait at frame boundary | Longest wait |
| --- | ---: | ---: | ---: |
| Copy draw data only | 0.88 ms | 0.10 ms | 12.83 ms |
| Also copy graphics settings | 1.60 ms | 0.11 ms | 5.25 ms |

The reference mode recorded counts without sending copies. Both transfers exclude vertex data. A946 separately sampled 142 combat frames. Indexed draws read about 848 KiB of vertex attributes per frame across 271 memory pages on average. Of those pages, 99.14% also appeared 32 frames earlier. Matching addresses alone cannot prove the bytes stayed the same. The renderer still takes fresh vertex data for each draw. These were diagnostic builds. The player build is unchanged.

### Does Halo 2 hold 30 fps during Cairo Station boarding?

**All four RG CubeXX runs averaged over 30 fps, and all four dipped below it in combat.** A936 reached two checkpoints with the HUD visible and ammunition counting down. It combined 843,039 quad submissions with earlier draws in the same queue by the last counter report. All 104,022 sampled vertex checks agreed.

| Test | Mean fps | Lowest 1 s | Lowest 5 s | Longest frame | Late / total | Longest late streak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A844 | 33.21 | 16.85 | 21.93 | 98.47 ms | 572 / 2,000 | 59 |
| A848 | 34.47 | 18.40 | 20.43 | 117.88 ms | 398 / 1,903 | 65 |
| A890 | 31.47 | 20.96 | 23.76 | 93.05 ms | 785 / 2,053 | 43 |
| A936 | 31.66 | 19.76 | 25.12 | 70.38 ms | 703 / 1,908 | 32 |

A936 had the shortest streak of missed deadlines and the highest five-second floor here. Its worst second was slower than A890's. Each run used the same control script, but combat and checkpoint timing varied. These are single runs with different workloads.

### Where did the Metropolis tank fight spend its frame budget?

In a separate diagnostic run (A932), only 966 of 3,477 combat intervals met the 33.33 ms deadline. Presentation intervals averaged 38.01 ms. The game thread used 35.75 ms of CPU time per interval and the graphics thread used 29.60 ms. The threads overlap, so adding those numbers would double-count time. In the slowest 174 intervals the game thread averaged 50.08 ms and the graphics thread waited 10.41 ms for commands.

We also timed the drawing passes on 57 combat frames, matching the batch and draw counts to the same frame. The GPU timers summed to 21.57 ms on average and peaked at 30.20 ms. Yet 49 of those frames arrived late. The timers cover the measured passes only. The next tests focus on how the game thread prepares and submits draws. These measurements do not change the player build.

### Did caching Halo 2 geometry help the Metropolis tank fight?

**The geometry cache reused 91.95% of eligible input bytes. The tank still dipped below 30 fps.** A930 compared the source bytes before using a retained copy. By the last counter report it had reused 2,412,328 blocks and passed 5,222 additional copy checks. It still transformed each vertex for the current view.

| CubeXX test | Combat | Mean fps | Lowest 5 s | Longest frame | Late / total | Matched frame time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Draw setup (A894) | 120.37 s | 27.54 | 23.37 | 87.53 ms | 2,040 / 3,315 | 38.67 ms |
| Quad batching (A920) | 170.34 s | 27.17 | 22.00 | 120.29 ms | 3,313 / 4,628 | 39.14 ms |
| Both changes (A928) | 172.48 s | 27.31 | 21.96 | 109.04 ms | 3,266 / 4,710 | 37.89 ms |
| Draw setup and geometry cache (A930) | 132.52 s | 25.01 | 19.16 | 81.10 ms | 2,611 / 3,314 | 39.30 ms |

The automated tank spent 34.14 seconds without advancing one map unit in A928. Its longest such stretch in A930 was 6.02 seconds. To account for the different routes, the last column compares only frames while moving and firing on the first ride. It uses 31 common groups of 10 map units and 10 draws, each weighted by the smallest group count across these runs. Total weight was 229.

Comparing just A894 and A930 gave a larger sample with weight 608. Adding the geometry cache changed the matched frame time from 38.50 to 38.58 ms. A928 was quickest in the smaller four-way comparison. It still missed the 33.33 ms deadline on most combat frames. No player build changed.

### Can batching and sharing work keep the Metropolis tank fight at 30 fps?

**The fastest continuous ride averaged 27.54 fps. Every ride had frames over 33.33 ms.** We tested on an RG CubeXX on December 26. Each row covers one stretch of combat, split at checkpoint reloads.

| Test | Combat | Mean fps | Lowest 5 s | Longest frame | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference (A840) | 122.26 s | 26.27 | 21.23 | 94.48 ms | 2,357 / 3,212 |
| Faster draw setup (A894) | 120.37 s | 27.54 | 23.37 | 87.53 ms | 2,040 / 3,315 |
| Batch adjacent quads (A920) | 170.34 s | 27.17 | 22.00 | 120.29 ms | 3,313 / 4,628 |
| Share work during waits (A922) | 94.20 s | 24.76 | 20.14 | 84.89 ms | 1,922 / 2,332 |
| Share work during waits (A922), reload 1 | 23.97 s | 22.94 | 20.46 | 118.07 ms | 537 / 550 |
| Batch and share work (A924) | 128.43 s | 26.82 | 21.56 | 104.07 ms | 2,454 / 3,445 |
| Same renderer with recovery steering (A926) | 118.21 s | 27.36 | 21.50 | 88.15 ms | 2,072 / 3,234 |

A920 combined adjacent quads when their graphics settings, resource versions and vertex order allowed it. In the measured portion of combat it combined 1,439,244 of 1,638,400 submissions. A922 let the game thread help transform vertices while it waited for space. A924 combined these approaches. A926 used the same renderer and changed how the test controller backed up after repeated obstructions. The five experimental runs passed 1,060,585 sampled vertex comparisons.

The rides covered different ground. A920 spent 26 seconds without advancing one map unit. We compared the first five tests only while the tank was moving and firing on its first ride. We grouped frames by bridge position and workload in bands of 10 map units and 10 draws. Each of 27 common groups received the smallest frame count from that group across the five runs, giving a total weight of 258.

| Build | Frame time | Graphics thread CPU | Waiting for commands | Waiting for vertices |
| --- | ---: | ---: | ---: | ---: |
| A840 | 40.03 ms | 31.32 ms | 3.81 ms | 4.55 ms |
| A894 | 39.34 ms | 31.05 ms | 2.85 ms | 5.10 ms |
| A920 | 39.94 ms | 29.87 ms | 4.61 ms | 5.24 ms |
| A922 | 39.56 ms | 31.81 ms | 2.58 ms | 4.71 ms |
| A924 | 39.15 ms | 29.36 ms | 4.51 ms | 4.89 ms |

In this comparison A924 used 1.96 ms less graphics thread CPU time than A840 and finished frames 0.88 ms sooner. The small common sample and different routes limit what one run can tell us. The player build is unchanged.

### How much did reusing draw settings help in Metropolis?

**All three changes still left drops below 30 fps in the tank battle.** We measured the RG CubeXX during combat on December 26. Each row covers one continuous ride.

| Build | Combat | Mean fps | Lowest 5 s | Longest frame | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference (A840) | 122.26 s | 26.27 | 21.23 | 94.48 ms | 2,357 / 3,212 |
| Reuse GPU parameters (A914) | 122.36 s | 25.26 | 20.52 | 92.89 ms | 2,429 / 3,091 |
| Reuse draw settings (A912) | 144.39 s | 26.64 | 21.33 | 124.97 ms | 2,658 / 3,847 |
| Reuse settings and write new ones in place (A916) | 36.10 s | 24.80 | 23.13 | 92.73 ms | 806 / 895 |
| Reuse settings and write new ones in place (A916), reload 1 | 96.22 s | 25.99 | 21.85 | 88.81 ms | 1,906 / 2,501 |
| Reuse settings and write new ones in place (A916), reload 2 | 16.13 s | 23.12 | 22.19 | 123.55 ms | 359 / 373 |

An earlier trace (A910) recorded 350,913 draws across 1,171 frames of driving and firing. We looked for matching draw settings, including the color and depth targets. Only 9.13% had a match anywhere in the previous frame. Looking back two frames raised that to 97.36%. These matches exclude vertex ranges and shader parameters, which can change even when the settings match.

A914 reused 75.19% of 786,432 sampled requests for shader parameters during combat. A912 kept up to 16 sets of draw settings and reused 52.47% of 2,818,048 sampled requests. A916 also wrote new settings directly into the waiting draw command. The three runs passed 635,345 sampled vertex comparisons.

For a closer comparison, we matched driving and firing on the first ride by bridge position and draw count, in groups of 10 units and 10 draws. We used the smallest frame count from each of 23 shared groups as its weight, for a total weight of 234. Each frame has about 33.33 ms to finish at 30 fps.

| Build | Mean frame time in matched combat |
| --- | ---: |
| A840 | 39.80 ms |
| A914 | 40.65 ms |
| A912 | 41.32 ms |
| A916 | 41.58 ms |

The player build is unchanged.

### Did reducing memory traffic help the Metropolis tank fight?

**All three experiments missed the 30 fps target on the RG CubeXX.** In the December 26 tests, A902 avoided 13.72% of the shader parameter uploads counted across the run. During the sampled portions of the two tank rides, the savings were 10.16% and 12.69%. Checking for duplicates also takes time. Frame times rose in both the full fight and comparable firing sections.

| Build and route | Combat | Mean fps | Lowest 5 s | Longest frame | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference (A840) | 122.26 s | 26.27 | 21.23 | 94.48 ms | 2,357 / 3,212 |
| Texture prefetch (A898) | 172.36 s | 26.31 | 21.36 | 110.63 ms | 3,759 / 4,535 |
| Vertex copies in blocks (A900) | 124.3 s | 26.61 | 22.46 | 80.65 ms | 2,295 / 3,308 |
| Shader data reuse, first ride (A902) | 44.17 s | 24.79 | 21.69 | 82.49 ms | 906 / 1,095 |
| Shader data reuse, after reload (A902) | 116.63 s | 23.9 | 18.26 | 139.94 ms | 2,419 / 2,788 |

The table excludes the checkpoint reload. A898 spent only 68.16 seconds moving and averaged 25.79 fps in motion. A900 spent 122.31 seconds moving and averaged 26.67 fps in motion. All three passed the sampled vertex checks. A900 also passed 5,247 byte comparisons.

For each experiment we compared its first ride with A840 while moving and firing. We grouped frames by 10 units of bridge position and 10 draws, weighting each shared group by the smaller frame count. The reference time varies because each pair covered a different part of the bridge.

| Change | Combined weight | Reference | Experiment |
| --- | ---: | ---: | ---: |
| Texture prefetch | 555 | 38.50 ms | 40.27 ms |
| Vertex copies in blocks | 851 | 37.81 ms | 39.38 ms |
| Shader data reuse | 297 | 38.58 ms | 41.69 ms |

The player build is unchanged.

### Did the faster command checks help in the Metropolis tank fight?

**The fastest of these drives averaged 27.54 fps and still missed the frame budget on 2,040 of 3,315 frames.** On December 26 we compared four development builds on the same RG CubeXX. The tank got stuck at wreckage in A892. In A896 the first ride ended in a checkpoint reload. The table separates those two rides and excludes the reload. A late frame takes longer than 1/30 second.

| Build and route | Combat | Mean fps | Lowest 5 s | Longest frame | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference (A840) | 122.26 s | 26.27 | 21.23 | 94.48 ms | 2,357 / 3,212 |
| Combined changes, blocked at wreckage (A892) | 172.51 s | 26.82 | 22.08 | 119.69 ms | 3,575 / 4,627 |
| Shorter path for an empty command list (A894) | 120.37 s | 27.54 | 23.37 | 87.53 ms | 2,040 / 3,315 |
| Early state comparison, first ride (A896) | 126.25 s | 27.18 | 21.22 | 109.11 ms | 2,184 / 3,431 |
| Early state comparison, after reload (A896) | 34.16 s | 23.86 | 19.73 | 118.27 ms | 683 / 815 |

The routes differed, so we also compared moving sections of the first ride where the controller fired. We grouped frames by 10 units of bridge position and 10 draws, then gave each shared group the smaller of its two sample counts as weight.

* A894 kept the input checks and shortened the common case where no commands were waiting. With a combined weight of 1,030 frames, A840 averaged 37.96 ms and A894 averaged 38.55 ms.
* A896 checked recently changed fields first. The last counters showed 655,569 mismatches found early and 24,048 matching reference checks. With a combined weight of 841 frames, A840 averaged 37.90 ms and A896 averaged 38.63 ms.

Neither comparison showed a consistent improvement. The player build is unchanged.

### Did reusing index data speed up the Halo 2 tank fight?

**The tank fight still dropped below 30 fps.** On December 26 we ran three builds of Metropolis on the same RG CubeXX. The third shared an existing index list with the renderer while that list remained unchanged. Across that run it avoided 604 MB of copies through the last report. All 3,711 sampled index checks and 199,282 sampled vertex checks matched. The tester build is unchanged.

| Run | Mean fps | Lowest 1 s | Lowest 5 s | Longest frame | Late / total | Longest late streak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Metropolis reference (A840) | 26.27 | 19.09 | 21.23 | 94.48 ms | 2,357 / 3,212 | 188 |
| Extra shader prepared at startup (A884) | 25.31 | 13.75 | 21.94 | 110.10 ms | 3,151 / 3,755 | 225 |
| Same preparation and shared indices (A888) | 25.17 | 17.49 | 19.29 | 89.75 ms | 2,409 / 3,126 | 559 |
| Cairo boarding with shared indices (A890) | 31.47 | 20.96 | 23.76 | 93.05 ms | 785 / 2,053 | 43 |

The reference is the same **bridge_tail_math** drive used below. In a separate comparison we kept moving sections of the first ride with at least one fire input between observations. We matched 85 groups by bridge position and draw count in steps of ten, weighting each group by its smallest sample. The resulting 741-frame comparison gave **39.23, 39.42 and 41.13 ms** per frame in table order. Each build ran once. The route and enemy activity varied.

We found a recurring shader setup delay in five earlier runs. The first use of the same shader coincided with a 204 to 234 ms frame. One occurred during the measured drive and four outside it. Preparing the shader at startup took about 155 ms in A884 and A888. Neither drive requested it later, so we still need a replay that does.

Cairo is a separate checkpoint test. It advanced through three save events and recorded 171,987 matching vertex checks. Its longest streak of 43 frames above 33.33 ms illustrates why an average above 30 fps is insufficient.

### Does reusing draw settings keep Halo 2 at 30 fps in the Metropolis tank fight?

**No. The four experiments averaged 24.34 to 25.96 fps while the tank was moving.** All missed the 33.33 ms frame deadline in combat on the RG CubeXX. The player build is unchanged.

The first row is the reference. **bridge_cpu_vertices** keeps vertex data for synchronous draws in CPU memory until submission. **bridge_shared_state** lets both drawing paths share identical pixel settings. **bridge_sampler_ranges** tracks the memory ranges of active textures to avoid revisiting individual pages. **bridge_index_upload** gives the graphics driver a new index buffer store for each batch. All five runs used the same controller, 480 × 360 scene, stereo sound and 109 prepared materials.

| Trial | Tank rides | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_tail_math | 1 | 120.24 | 26.17 | 26.27 | 21.23 | 94.48 | 2,357 / 3,212 |
| bridge_cpu_vertices | 1 | 128.37 | 25.63 | 25.50 | 18.73 | 90.99 | 2,902 / 3,683 |
| bridge_shared_state | 2 | 136.41 | 25.77 | 25.73 | 20.50 | 97.81 | 2,902 / 3,716 |
| bridge_sampler_ranges | 1 | 76.44 | 25.96 | 26.55 | 20.66 | 113.94 | 3,637 / 4,582 |
| bridge_index_upload | 1 | 120.40 | 24.34 | 23.99 | 18.31 | 88.38 | 3,729 / 4,095 |

The shared settings run includes both rides, with 229 intervals after a reload. It reused 2,489,365 settings through the last report. All 46,960 sampled comparisons matched. The texture range trial spent 96.12 seconds at low speed. That trial had the highest overall average, and its moving average was below the reference.

We matched moving frames within 10-unit sections of the bridge and groups of ten draws. The 35 groups common to all five builds had an effective weight of 361 frames. Mean intervals were 40.21, 37.84, 39.90, 41.56 and 39.89 ms in table order. Late shares were 88.74%, 76.60%, 84.73%, 92.96% and 86.01%. The sample is small, and the enemies and effects can differ even at similar locations.

Matching only draw counts across the full rides gives a different ranking. This comparison has an effective weight of 1,668 frames at 328.57 draws per frame. Times are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_tail_math | 39.06 | 30.92 | 4.15 | 3.68 | 18.11 | 79.61% |
| bridge_cpu_vertices | 40.77 | 31.51 | 5.12 | 3.83 | 18.27 | 85.20% |
| bridge_shared_state | 39.59 | 29.62 | 5.84 | 4.01 | 17.78 | 81.43% |
| bridge_sampler_ranges | 37.60 | 32.13 | 2.13 | 2.82 | 19.16 | 76.91% |
| bridge_index_upload | 39.34 | 31.64 | 3.58 | 3.78 | 18.83 | 83.85% |

Use `python tools/drive_motion.py` to check moving time and `python tools/cairo_load.py --section advance bridge_tail_math bridge_cpu_vertices bridge_shared_state bridge_sampler_ranges bridge_index_upload` for the comparison by draw count.

### Do faster clip checks and fewer copies help Halo 2 on the Metropolis bridge?

**The two trials averaged 25.09 and 26.02 fps on the RG CubeXX.** Both missed more deadlines than the reference when we compared similar parts of the drive. The player build is unchanged.

The **bridge_clip_groups** build tests four vertices at once against the clip plane. **bridge_pixel_slot** adds a second change. It writes the 2,956 bytes of pixel state directly into a reserved queue slot before handing it to the renderer. The original shader math, 480 × 360 scene, stereo sound and 109 prepared materials stayed the same. Through the last report, 350,845 and 516,958 clip decisions agreed with the original checks. The second build avoided 3,801,088 state copies across startup and play.

| Trial | Tank rides | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_tail_math | 1 | 120.24 | 26.17 | 26.27 | 21.23 | 94.48 | 2,357 / 3,212 |
| bridge_clip_groups | 1 | 72.34 | 25.10 | 25.09 | 18.79 | 115.04 | 3,900 / 4,332 |
| bridge_pixel_slot | 1 | 76.33 | 25.58 | 26.02 | 20.53 | 88.21 | 1,478 / 2,038 |

The tank spent 100.30 seconds at low speed in **bridge_clip_groups**, compared with about two seconds in each of the other drives. To account for that, we compared moving frames in the same 10-unit sections of the bridge, grouping similar workloads in bands of ten draws. The 45 common groups had an effective weight of 645 frames. Mean intervals were 38.94, 40.33 and 40.15 ms in table order. The shares of frames over 33.33 ms were 82.67%, 88.69% and 90.28%. Enemy movement and effects still varied between runs.

Matching draw counts alone across the full tank rides gives an effective weight of 1,238 frames at 314.83 draws per frame. Times are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_tail_math | 38.28 | 30.08 | 4.22 | 3.71 | 17.68 | 75.87% |
| bridge_clip_groups | 38.96 | 31.69 | 2.89 | 4.01 | 18.74 | 83.59% |
| bridge_pixel_slot | 39.98 | 31.66 | 4.09 | 3.92 | 18.45 | 79.09% |

Run `python tools/drive_motion.py` for movement and `python tools/cairo_load.py --section advance bridge_tail_math bridge_clip_groups bridge_pixel_slot` to reproduce the comparison by draw count.

### Does combining more Halo 2 draws keep Metropolis at 30 fps?

**No. The two new builds averaged 26.27 and 25.04 fps on the RG CubeXX.** Their slowest five seconds averaged 21.23 and 19.54 fps. The player build is unchanged.

Each material has space for 32 vertex shader constants. The two **tail** builds clear the slots the shader never reads. This lets the renderer combine more adjacent draws after comparing the full set of constants and checking the other render state. **math** computes the initial estimates in the shader. **table** reads them from a lookup table.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_seed_math | 1 | 120.34 | 24.01 | 24.05 | 18.34 | 80.13 | 2,475 / 2,991 |
| bridge_seed_table | 1 | 70.10 | 26.36 | 26.77 | 19.58 | 112.72 | 3,304 / 4,612 |
| bridge_tail_math | 1 | 120.24 | 26.17 | 26.27 | 21.23 | 94.48 | 2,357 / 3,212 |
| bridge_tail_table | 1 | 114.32 | 25.04 | 25.04 | 19.54 | 97.98 | 2,429 / 2,863 |

Both new runs kept the 480 × 360 scene, stereo audio and CPU clipping. All 109 materials were ready before combat. Independent CPU checks agreed on 235,193 and 216,705 sampled vertices. Through the last counter report, including loading, the share of eligible operations combined rose from 9,878 of 548,864 to 72,595 of 589,824 with shader math. With the table it rose from 12,983 of 737,280 to 63,637 of 573,440.

Matching draw counts across all four combat stretches gives an effective sample of 1,455 frames at 335.20 draws per frame. Times are in milliseconds and may overlap. With the table, the GL time saved was smaller than the extra time waiting for commands and vertices.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_seed_math | 40.91 | 31.61 | 5.54 | 3.53 | 18.42 | 82.59% |
| bridge_seed_table | 38.47 | 32.51 | 2.59 | 3.01 | 19.31 | 74.09% |
| bridge_tail_math | 39.56 | 31.27 | 4.30 | 3.70 | 18.27 | 81.62% |
| bridge_tail_table | 40.91 | 31.77 | 4.69 | 4.23 | 18.40 | 90.72% |

The table reference spent 102.20 seconds at low speed. For a closer comparison, we paired moving frames above 0.5 game units per second in 10-unit bridge segments and groups of ten draws. With shader math, the interval fell from 40.88 to 40.01 ms, but the late share rose from 78.42% to 81.45% at an effective weight of 1,031 frames. With the table, the interval rose from 37.93 to 40.88 ms at a weight of 547. Neither pair shows a consistent pacing gain.

Run `python tools/drive_motion.py` for movement and `python tools/cairo_load.py --section advance bridge_seed_math bridge_seed_table bridge_tail_math bridge_tail_table` to reproduce the four-way draw comparison.

### Do GPU reciprocal estimates improve Metropolis frame pacing?

**The lookup table reduced the wait for vertex work. The RG CubeXX still missed the 30 fps deadline in 3,304 of 4,612 combat frames with this build.** The player build is unchanged.

Both experiments moved more color and texture calculations onto the GPU. One used a lookup table to reproduce the CPU math for reciprocal and inverse square root estimates. The other computed the starting values in the shader. Both kept CPU position and clipping, a 480 × 360 scene, stereo audio and the same 109 prepared materials. Inputs outside the tested range still used the CPU path. In independent comparisons against CPU calculations, the two builds passed 277,327 and 197,669 sampled vertex checks.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_material_109 | 1 | 74.29 | 25.48 | 25.79 | 20.59 | 119.42 | 3,897 / 4,396 |
| bridge_seed_table | 1 | 70.10 | 26.36 | 26.77 | 19.58 | 112.72 | 3,304 / 4,612 |
| bridge_seed_math | 1 | 120.34 | 24.01 | 24.05 | 18.34 | 80.13 | 2,475 / 2,991 |

The table run spent 102.20 seconds at low speed. The shader calculation run spent only 4.02 seconds there. The moving columns count speeds above 0.5 game units per second. All other columns cover the full combat stretch.

Matching draw counts across all combat produced an effective sample of 1,664 frames at 339.50 draws per frame. The lookup table saved 0.89 ms of vertex wait, while the overall frame interval stayed about the same. Durations are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_material_109 | 38.67 | 32.42 | 2.05 | 3.87 | 19.13 | 83.72% |
| bridge_seed_table | 38.72 | 32.77 | 2.62 | 2.98 | 19.44 | 76.36% |
| bridge_seed_math | 41.13 | 31.76 | 5.67 | 3.49 | 18.46 | 83.20% |

For a smaller comparison we selected moving frames with similar positions and draw counts, using 10-unit bins on the bridge and groups of ten draws. At an effective weight of 510 frames across 40 shared groups, intervals were 39.60 ms for the reference, 37.93 ms with the table and 38.92 ms with the shader calculation. Differences in traffic and combat limit how well these trials predict another run.

Run `python tools/drive_motion.py` to check movement and `python tools/cairo_load.py --section advance bridge_material_109 bridge_seed_table bridge_seed_math` for the full combat comparison.

### How does preparing more materials affect Halo 2 in Metropolis?

The two RG CubeXX trials averaged **25.40 and 25.79 fps**. The slowest five seconds averaged **20.36 and 20.59 fps**. Both missed the 33.33 ms frame budget frequently. The player build is unchanged.

Both runs kept the 480 × 360 scene, stereo audio, CPU position calculations and clipping. The renderer moved eligible color and texture coordinate calculations to the GPU. It used the original CPU path for inputs outside the tested range. Compared with the 96-material reference, **bridge_material_108** prepared 12 additional materials and used 32 combinations of vertex programs and materials. **bridge_material_109** prepared 13 more than the reference and used 40 combinations. All three runs completed their measured combat windows without compiling a new material.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_material_108 | 2 | 146.47 | 25.07 | 25.40 | 20.36 | 119.84 | 3,199 / 4,025 |
| bridge_material_109 | 1 | 74.29 | 25.48 | 25.79 | 20.59 | 119.42 | 3,897 / 4,396 |

The first experiment recorded two stretches. The second spent 96.15 seconds at low speed, more than half its combat time. The moving columns include only speeds above 0.5 game units per second. The other columns cover all measured combat.

Grouping by draw count gives an effective sample of 685 frames at 295.18 draws per frame. Times are in milliseconds. CPU work and waits can overlap. The two experiments reduced vertex wait, while GL time increased.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 41.13 | 30.33 | 5.08 | 5.74 | 16.73 | 86.87% |
| bridge_material_108 | 38.07 | 29.76 | 3.64 | 4.44 | 17.47 | 73.23% |
| bridge_material_109 | 38.12 | 30.42 | 2.90 | 4.61 | 17.85 | 80.30% |

Only 25 frames of effective overlap remained after also matching the first moving stretch by position within 10-unit bins and draw count within groups of ten. The different routes limit conclusions about speed. Independent CPU comparisons of the split calculations covered 220,997 and 268,317 sampled vertices across the runs without a reported mismatch.

Run `python tools/drive_motion.py` to check movement and `python tools/cairo_load.py --section advance bridge_texture_table bridge_material_108 bridge_material_109` to reproduce the draw comparison.

### How does GPU vertex color processing affect the Metropolis tank fight?

**The two experiments averaged 26.25 and 26.00 fps during the tank fight on RG CubeXX.** The slower seconds still fall well below 30 fps. Both reduced average frame time at similar draw counts. The player build remains unchanged.

The CPU keeps position, fog, point size and clipping. **bridge_uv_color** moves color and texture coordinate calculations to the GPU for 16 combinations of vertex operations and materials. The original CPU routine handles inputs outside the verified range. **bridge_uv_join** also reuses the material lookup and can combine consecutive draws when shader, constants and graphics state agree.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_uv_color | 1 | 128.20 | 26.25 | 26.25 | 21.06 | 79.11 | 2,502 / 3,418 |
| bridge_uv_join | 1 | 116.21 | 25.92 | 26.00 | 21.65 | 88.42 | 2,429 / 3,177 |

Each test used a 480 × 360 scene, stereo sound, the same steering routine and 96 prepared materials. Moving frames cover speeds above 0.5 game units per second. Overall figures include slower combat. Grouping by draw count gives an effective sample of 1,873 at 271.47 draws per frame. Times are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 39.43 | 28.79 | 5.06 | 5.59 | 16.02 | 81.53% |
| bridge_uv_color | 37.69 | 28.63 | 3.86 | 5.05 | 16.40 | 73.66% |
| bridge_uv_join | 37.46 | 28.43 | 4.13 | 4.75 | 16.29 | 72.87% |

For moving frames in the same 10-unit stretches and groups of ten draws, average frame times were 41.62, 38.43 and 38.20 ms in table order. The three routes shared 72 groups with an effective sample of 698 frames. Neither comparison establishes a reliable advantage from combining draws. The two experimental runs also differ in traffic.

The CPU cross-checks covered 111,720 and 117,739 sampled vertices without a reported mismatch. The last material report in the second experiment recorded 311,296 lookups reused, 1,726 checked and 14,023 draws combined. These counters include loading.

Run `python tools/drive_motion.py` for movement or `python tools/cairo_load.py --section advance bridge_texture_table bridge_uv_color bridge_uv_join` for the full draw comparison.

### Does moving texture coordinates to the GPU help Halo 2 on the RG CubeXX?

**The two experimental runs averaged 24.20 and 24.52 fps in the Metropolis tank fight.** Both spent less time waiting for vertex calculations at similar draw counts. Neither sustained 30 fps. The player build is unchanged.

The two **bridge_uv** runs use the same executable. The GPU computes texture coordinates for 13 prepared combinations of vertex operations and materials. The CPU still handles position, color and clipping. The experiment retains the 480 × 360 scene, stereo sound, steering routine and 96 prepared materials. The two runs checked 119,246 and 108,950 sampled vertices on the CPU without a reported mismatch.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_uv | 1 | 90.51 | 23.93 | 24.20 | 18.62 | 110.57 | 1,892 / 2,237 |
| bridge_uv_repeat | 1 | 110.32 | 24.52 | 24.52 | 20.30 | 88.18 | 2,363 / 2,705 |

The first experimental drive ended earlier than the repeat. Moving figures cover speeds above 0.5 game units per second. Overall figures include slower combat. Grouping frames by draw count gives an effective sample of 1,264 at 279.00 draws per frame. Durations are in milliseconds and may overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 40.00 | 29.21 | 5.25 | 5.56 | 16.20 | 83.84% |
| bridge_uv | 39.81 | 30.31 | 4.18 | 5.18 | 16.97 | 82.72% |
| bridge_uv_repeat | 39.12 | 29.18 | 4.87 | 5.04 | 16.47 | 84.62% |

For a narrower check, we compared moving frames within the same 10-unit stretches and groups of ten draws on the first drive. Across 50 shared groups weighted by their smallest counts, the effective sample was 317 frames. Mean frame time fell from 42.07 ms to 38.96 and 39.45 ms. Vertex wait fell from 6.76 ms to 5.15 and 5.26 ms. This subset shows a larger gain than the full draw comparison. Different encounters and short samples limit how much we can infer about other fights.

Use `python tools/drive_motion.py` to check movement and `python tools/cairo_load.py --section advance bridge_texture_table bridge_uv bridge_uv_repeat` to reproduce the full draw comparison.

### Can Halo 2 use waiting time to speed up the Metropolis tank fight?

The fastest run averaged **27.36 fps** over 130.33 seconds of driving. Its slowest five seconds averaged **23.60 fps**. Even this run missed 2,975 of 4,290 frame deadlines during the fight. The player build is unchanged.

Each run used the same steering routine, 480 × 360 scene, stereo output and 96 prepared materials. **bridge_output** combines the final conversion and vertex writes. **bridge_sleep** wakes the display wait on a signal from the game. **bridge_assist** lets the game thread take a waiting vertex job when it would otherwise sleep. Workers still finish every job before its output is used.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_output | 1 | 66.26 | 26.20 | 27.32 | 22.08 | 90.97 | 3,202 / 4,703 |
| bridge_sleep | 1 | 130.33 | 27.36 | 27.44 | 23.60 | 82.51 | 2,975 / 4,290 |
| bridge_assist | 1 | 70.25 | 26.06 | 26.33 | 21.57 | 113.73 | 3,583 / 4,489 |

The moving columns include sections faster than 0.5 game units per second. Overall rates and missed deadlines include slower combat. The tank covered different distances in each run. The table below groups similar draw counts, with an effective sample size of 1,676 at 270.08 draws per frame. Times are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 39.32 | 28.70 | 5.04 | 5.53 | 16.03 | 81.18% |
| bridge_output | 37.37 | 29.93 | 2.44 | 4.81 | 16.87 | 72.59% |
| bridge_sleep | 36.83 | 28.63 | 2.59 | 5.53 | 16.09 | 70.62% |
| bridge_assist | 37.87 | 29.65 | 2.59 | 5.52 | 16.75 | 74.97% |

The display wait in **bridge_sleep** recorded zero sleep time across 4,096 combat frames with complete counters. All 56 sleeps occurred before the fight. This run cannot establish that the wake signal improved performance. Comparing moving frames in the same 10-unit stretches and groups of ten draws gives 38.78 ms for the control and 37.32 ms for **bridge_sleep**, with an effective sample of 1,569 frames.

In **bridge_assist** the game thread completed 1,241 extra jobs covering 125,939 vertices across 4,136 combat frames with complete counters. The tank encountered an overturned vehicle. At similar positions and draw counts the control took 40.17 ms and **bridge_assist** took 39.24 ms over an effective sample of 648 frames. The share of late frames rose from 81.33% to 81.83%. A single run leaves uncertainty about the size of any gain.

Run `python tools/drive_motion.py` for the movement totals and `python tools/cairo_load.py --section advance bridge_texture_table bridge_output bridge_sleep bridge_assist` for the draw comparison.

### Does changing code layout improve Halo 2 on the RG CubeXX?

The fastest layout averaged **26.50 fps** over 122.30 seconds of driving the Scorpion through Metropolis. Its slowest five seconds averaged **21.55 fps**, and 2,388 of 3,241 frame intervals exceeded 33.33 ms. This test falls short of a steady 30 fps. The player build is unchanged.

The two experimental builds use the same game functions as **bridge_texture_table**. Only their placement in the executable changes. **bridge_density** puts frequently used code first, giving priority to smaller functions. **bridge_neighbors** also keeps functions that often run together close in memory. Both use a separate sample of the same mission to choose the order.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_density | 2 | 160.60 | 26.11 | 26.11 | 20.47 | 96.07 | 3,084 / 4,194 |
| bridge_neighbors | 1 | 122.30 | 26.50 | 26.50 | 21.55 | 89.65 | 2,388 / 3,241 |

Each build ran once with the same controller input routine, 480×360 scene, stereo sound and 96 prepared materials. None compiled new materials during the measured drive. The two **bridge_density** stretches are separate attempts. The time between attempts is excluded. Its last movement marker extended one frame past the final complete timing block. All columns use only recorded intervals. The moving columns use sections faster than 0.5 game units per second.

The table below compares similar draw counts across the three runs. The shared groups have an effective sample size of 2,575 at 257.41 draws per frame. **bridge_neighbors** saved 0.70 ms per frame relative to the control. The graphics worker spent less time waiting for commands, while its own CPU time increased slightly. Different enemy behavior and effects can change these results. Times are in milliseconds and can overlap.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 38.54 | 27.96 | 4.98 | 5.58 | 15.65 | 78.34% |
| bridge_density | 38.93 | 29.31 | 3.57 | 5.91 | 16.27 | 77.42% |
| bridge_neighbors | 37.84 | 28.20 | 3.84 | 5.74 | 15.75 | 74.80% |

Run `python tools/drive_motion.py` to check the movement totals and `python tools/cairo_load.py --section advance bridge_texture_table bridge_density bridge_neighbors` to reproduce the comparison.

### Can graphics scheduling keep the Metropolis tank fight at 30 fps?

**None of the four graphics scheduling changes held 30 fps.** The tank averaged 24.75 to 26.16 fps while moving. The fastest run covered only 60.16 seconds of movement, about half the control’s 122.36 seconds.

The RG CubeXX ran each variant once with the same controls, 96 prepared materials, a 480×360 scene and stereo sound. The tank takes the same early left turn to pass traffic. The moving columns count only intervals in which the tank moves faster than 0.5 game units per second. The other columns include slower sections. A checkpoint restart begins a separate stretch, with the gap between attempts excluded.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_overlap | 2 | 124.59 | 24.75 | 25.04 | 18.69 | 93.36 | 2,731 / 3,272 |
| bridge_wake_four | 1 | 118.31 | 25.76 | 25.76 | 21.08 | 89.73 | 2,421 / 3,048 |
| bridge_disjoint | 1 | 60.16 | 26.16 | 27.09 | 20.37 | 87.49 | 3,349 / 4,669 |
| bridge_grouped | 1 | 128.35 | 25.88 | 25.98 | 21.85 | 94.24 | 2,996 / 3,858 |

- **bridge_texture_table** is the earlier control with 896 texture slots and a 128 MiB texture budget.
- **bridge_overlap** submits completed draws while waiting for vertices or more commands.
- **bridge_wake_four** adds an earlier wake-up to **bridge_overlap**, after four queued commands instead of twelve.
- **bridge_disjoint** starts from the control and reorders adjacent draws only when their screen regions are separate and the ordering checks pass.
- **bridge_grouped** starts from the control and lets the graphics worker acknowledge several completed commands together.

The **bridge_disjoint** run spent another 112.16 seconds at low speed. Its lead narrowed when we compared only moving frames from the first attempt, grouped by ten units of bridge position and ten draw calls. Across 52 shared groups weighted to 794 frames, the control took 38.92 ms per frame and **bridge_disjoint** took 38.57 ms. The full-route draw comparison below includes the low-speed intervals.

**bridge_overlap** reduced vertex wait from 5.54 to 1.11 ms at comparable draw counts. Command wait increased by 3.01 ms and time in graphics calls rose by 2.35 ms. The full frame took longer. No new graphics programs compiled during the five measured runs.

**Frames with comparable draw counts** have an effective sample size of 1935 at 268.62 draws per frame. Times are in milliseconds. Time in graphics calls can overlap the graphics thread's CPU time. Comparing draw counts still leaves differences in enemy positions and effects.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_texture_table | 39.24 | 28.60 | 5.06 | 5.54 | 15.96 | 80.91% |
| bridge_overlap | 40.00 | 30.10 | 8.07 | 1.11 | 18.31 | 85.59% |
| bridge_wake_four | 39.37 | 30.15 | 7.27 | 1.21 | 17.85 | 82.95% |
| bridge_disjoint | 37.36 | 30.38 | 1.62 | 5.16 | 17.35 | 71.23% |
| bridge_grouped | 38.22 | 28.99 | 3.19 | 6.00 | 16.08 | 78.03% |

Run `python tools/drive_motion.py` for the movement breakdown. Run `python tools/cairo_load.py --section advance bridge_texture_table bridge_overlap bridge_wake_four bridge_disjoint bridge_grouped` to reproduce the comparison.

### What changed in the Metropolis bridge fight on the RG CubeXX?

**The Metropolis tank fight still falls below 30 fps.** The four new runs averaged 25.03 to 26.10 fps while moving. At comparable draw counts, the fastest average frame took 38.29 ms with the vertex register change. That leaves 4.96 ms to save on average, with longer delays on individual frames.

The Scorpion steers left early to pass traffic. Each trial uses the same controller routine, 96 prepared materials, a 480×360 scene and stereo audio. The route ends when the controller stops advancing or the run ends. Enemies and checkpoint reloads can change the length of the fight. Separate attempts have separate clocks. Each row counts all measured stretches, including slow movement, except for the two columns labeled moving.

| Trial | Stretches | Moving s | Moving fps | Overall fps | Low 5 s | Worst ms | Late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_early_left | 2 | 144.86 | 24.88 | 25.04 | 19.91 | 169.83 | 3,214 / 3,981 |
| bridge_texture_table | 1 | 122.36 | 25.91 | 25.90 | 21.76 | 88.28 | 2,512 / 3,221 |
| bridge_registers | 1 | 120.33 | 26.04 | 26.29 | 22.12 | 97.56 | 2,475 / 3,216 |
| bridge_indices | 1 | 88.26 | 26.10 | 26.30 | 20.91 | 86.81 | 1,620 / 2,373 |
| bridge_color | 2 | 160.77 | 25.03 | 25.03 | 19.19 | 95.94 | 3,129 / 4,024 |

- **bridge_early_left** is the earlier run with the same turn. It includes two attempts.
- **bridge_texture_table** combines the three direct texture decoders, 896 texture slots and a shortcut for packing consecutive vertices. It kept the 128 MiB texture budget.
- **bridge_registers** adds a loop from [upstream change 2444](https://github.com/kirklandsig/halo2-decompiled/pull/2444) adapted to ARM32. It visits only missing vertex registers when filling defaults.
- **bridge_indices** starts from **bridge_texture_table** and changes how the CPU checks whether two index lists are identical.
- **bridge_color** starts from **bridge_texture_table** and stores eligible single-level linear ARGB4444 images in RGBA4. At startup the device checks all 65,536 possible colors. Each eligible texture also has to pass a check of its decoded channels.

The index test had the lowest share of late frames at similar draw counts (70.20%). Its tank ride also ended earlier, after 88.26 seconds of motion. The color test matched all 65,536 colors at startup and packed 9,240,576 pixels across 141 uploads through the last report. The game restored checkpoint 38 between its two stretches. The game recorded zero new materials during all five measured drives. Each variant has just one run, and matching draw counts cannot account for different enemies or effects. The player build is unchanged.

**At comparable draw counts** the effective sample is 1884 frames at 262.38 draws per frame. The graphics thread can wait for another command or for transformed vertices. The GL column includes time in graphics calls that can also count toward graphics CPU time. All time columns are in milliseconds per frame.

| Trial | Interval | Graphics CPU | Command wait | Vertex wait | GL | Late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_early_left | 39.71 | 29.89 | 3.49 | 6.32 | 16.46 | 80.48% |
| bridge_texture_table | 38.89 | 28.27 | 5.07 | 5.52 | 15.78 | 79.26% |
| bridge_registers | 38.29 | 28.19 | 4.11 | 5.90 | 15.94 | 78.76% |
| bridge_indices | 38.39 | 29.14 | 3.51 | 5.67 | 16.11 | 70.20% |
| bridge_color | 39.83 | 29.42 | 4.31 | 6.02 | 16.34 | 77.89% |

Run `python tools/drive_motion.py` to separate moving and slow sections. Run `python tools/cairo_load.py --section advance bridge_early_left bridge_texture_table bridge_registers bridge_indices bridge_color` to reproduce the matched comparison.

### How fast is the Metropolis tank while it is moving?

**The two new detours averaged 26.12 and 24.88 fps while moving.** On the earlier left turn, the Scorpion reached the far side of the trailer before a checkpoint reload. The first attempt lasted 98.73 seconds at 24.35 fps. The second covered 60.27 seconds at 26.17 fps. The five-second low was 19.91 fps. The tank spent less time in slow traffic on this route, but the game still missed 3,214 of 3,981 deadlines.

Both new tests use a 480×360 picture on the RG CubeXX, stereo audio, 96 prepared materials, the same Normal save and the same renderer. **bridge_near** keeps frequently used transform jobs close together in memory. It uses the steering of **bridge_96** and **bridge_repeat**. **bridge_early_left** changes only the automated gamepad routine. It moves left earlier to get past a trailer. Traffic and enemy actions can still differ between attempts.

| Trial | Moving seconds | Moving fps | Moving late / total | Slow seconds | Slow fps | Full fps | Lowest 5 s | Worst frame ms | Full late / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_84 | 111.43 | 24.83 | 2,310 / 2,767 | 2.01 | 26.35 | 24.86 | 18.69 | 347.89 | 2,361 / 2,820 |
| bridge_96 | 106.21 | 25.55 | 2,159 / 2,714 | 66.19 | 27.16 | 26.17 | 20.82 | 93.28 | 3,451 / 4,512 |
| bridge_repeat | 108.24 | 26.36 | 2,035 / 2,853 | 1.98 | 19.15 | 26.23 | 21.38 | 94.66 | 2,073 / 2,891 |
| bridge_long_copy | 120.60 | 25.87 | 2,348 / 3,120 | 38.30 | 23.95 | 25.41 | 21.37 | 137.09 | 3,219 / 4,037 |
| bridge_near | 138.33 | 26.12 | 2,884 / 3,613 | 32.11 | 25.51 | 26.00 | 21.25 | 115.49 | 3,578 / 4,432 |
| bridge_early_left | 144.86 | 24.88 | 2,939 / 3,604 | 14.14 | 26.67 | 25.04 | 19.91 | 169.83 | 3,214 / 3,981 |

A moving stretch covers more than 0.5 game units per second horizontally between position observations. Reversing and turning can count as movement. The remaining intervals count as slow. Both groups contribute to the full run. Intervals across a reload are excluded. The [movement ranges](docs/advance-motion.csv) use inclusive interval numbers within each segment.

**bridge_near** recorded one continuous stretch with 226,444 matching vertex checks. **bridge_early_left** recorded two separate stretches with 209,503 matching vertex checks. Neither timed drive needed a new material.

Matching the three drives with the same steering and 96 materials gives 38.84 ms for **bridge_96**, 38.22 ms for **bridge_repeat** and 38.51 ms for **bridge_near**, with an effective weight of 2,462 frames. Draw count alone does not capture the cost of effects or enemy actions. The earlier turn changes the route, so it is excluded from that comparison.

Run `python tools/drive_motion.py` for all six drives, `python tools/cairo_load.py --section advance bridge_96 bridge_repeat bridge_near` for matched draw counts and `python docs/check_renderer.py` for the timing tables.

### How does Halo 2 run when the Scorpion passes the barricade?

The Scorpion drives around the first obstruction and fires through traffic on the Metropolis bridge. The **advance** begins on the opening approach and ends before the planned stop or when the test ends, whichever comes first. We keep reversals and time spent blocked. All three trials use the same automated gamepad script on Normal difficulty with stereo sound. Traffic, camera angles and effects vary between drives.

All three use the same 480×360 renderer with reduced model detail and lighting effects. The transform worker uses a private buffer, then copies full precision vertices to readable graphics memory. **bridge_84** prepares 84 materials before play. **bridge_96** prepares 12 more, including the seven encountered during the first drive. **bridge_repeat** repeats the 96-material build with identical inputs. All three can compile unfamiliar materials during play.

| Trial | Preparation s | Driving s | Mean fps | Lowest 5s fps | P95 ms | P99 ms | Maximum ms | Late at 30 fps | New materials |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bridge_84 | 7.224 | 113.44 | 24.86 | 18.69 | 54.39 | 68.76 | 347.89 | 2,361 / 2,820 | 7 |
| bridge_96 | 9.064 | 172.41 | 26.17 | 20.82 | 50.74 | 61.94 | 93.28 | 3,451 / 4,512 | 0 |
| bridge_repeat | 9.023 | 110.22 | 26.23 | 21.38 | 52.02 | 64.49 | 94.66 | 2,073 / 2,891 | 0 |

The **barricade** section covers the shared approach until just past the first obstruction, before later traffic changes the route. These intervals also appear in the advance above. Count the sections separately.

| Trial | Seconds | Mean fps | Lowest 5s fps | Maximum ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| bridge_84 | 38.30 | 23.81 | 18.69 | 137.05 | 848 / 912 |
| bridge_96 | 40.10 | 24.88 | 22.04 | 85.53 | 860 / 998 |
| bridge_repeat | 36.06 | 24.87 | 21.38 | 89.58 | 707 / 897 |

Two materials compiled during the longest frame of **bridge_84**. Preparing 96 materials added about 1.8 seconds before play. Both 96-material drives avoided in-game compilation and kept their longest frames under 95 ms. Both still missed the 33.33 ms budget on most frames, even on the shared approach.

The first 96-material drive spent time reversing through traffic and ran out of test time before the planned stop. The other two drives reached the end of the measured route. The barricade section gives a closer comparison of the same stretch of road.

The three drives recorded 167, 268, 176 firing samples in table order. The last complete reports covered 205,453, 216,936, 209,112 vertex checks since startup, with no differences.

At matching draw counts the average interval was 40.51 ms for **bridge_84**, 38.66 ms for **bridge_96** and 38.03 ms for **bridge_repeat**. The comparison uses the smallest sample count at each shared draw count, a total weight of 2,198 frames. Matching draw counts cannot account for differences in combat or camera position.

Run `python docs/check_renderer.py` to recompute the table from the frame intervals. Use `python tools/cairo_load.py --section advance bridge_84 bridge_96 bridge_repeat` to compare the [frame costs](docs/advance-draws.csv) at matching draw counts.

#### Does copying longer blocks help while driving through traffic?

The **bridge_long_copy** trial used the same steering script as the three detours above, with 96 prepared materials, one transform worker and full precision. This version copied long vertex streams in blocks of 128 bytes. Preparation took 9.147 seconds. The worker matched 215,601 reference vertices through its last complete report, including loading.

**This run contained a checkpoint restart.** The first attempt passed the first barricade and spent time reversing in traffic. It averaged 25.32 fps over 3,007 intervals. The checkpoint reload separated that attempt from another 1,030 intervals at 25.65 fps. Neither attempt reached the planned stopping area. The averages below include both attempts and exclude the gap between them. We recorded 245 firing samples.

| Section | Seconds | Mean fps | Low 5 s | P95 ms | P99 ms | Maximum ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| barricade | 78.30 | 25.72 | 21.37 | 52.70 | 66.21 | 95.75 | 1,565 / 2,014 |
| advance | 158.90 | 25.41 | 21.37 | 52.90 | 67.85 | 137.09 | 3,219 / 4,037 |

Each attempt starts with the barricade section. It covers 984 intervals on the first attempt and the entire retry. The game compiled no new materials during these two attempts. The table below uses draw counts shared by all four drives, with a total weight of 2,001 frames. The restart, traffic and differences in distance limit comparisons between runs.

| Trial | Frame ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| bridge_84 | 40.37 | 29.59 | 4.56 | 6.06 | 84.92% |
| bridge_96 | 38.57 | 29.31 | 2.99 | 6.26 | 78.31% |
| bridge_repeat | 38.09 | 28.82 | 3.58 | 5.61 | 72.03% |
| bridge_long_copy | 39.23 | 29.68 | 3.09 | 6.43 | 79.28% |

Use `python tools/cairo_load.py --section advance bridge_84 bridge_96 bridge_repeat bridge_long_copy` to reproduce this comparison. These drives use a different steering sequence from the tank tests below.

### Moving approach

| Build | Seconds | Mean fps | Low 5 s | P95 ms | P99 ms | Max ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| reference | 23.44 | 17.87 | 15.18 | 79.22 | 172.46 | 468.75 | 418 / 419 |
| profile | 25.74 | 17.60 | 13.48 | 83.27 | 177.75 | 342.51 | 449 / 453 |
| weighted | 23.64 | 17.17 | 14.45 | 94.05 | 185.14 | 324.96 | 404 / 406 |
| light | 24.62 | 22.10 | 19.86 | 57.02 | 84.08 | 223.51 | 537 / 544 |
| prepared | 22.30 | 19.55 | 17.69 | 66.76 | 80.09 | 96.52 | 433 / 436 |
| combined | 24.10 | 22.37 | 20.57 | 57.72 | 68.39 | 74.47 | 530 / 539 |
| models | 22.49 | 20.23 | 18.25 | 63.57 | 91.64 | 240.38 | 448 / 455 |
| lookup | 22.16 | 22.20 | 20.81 | 58.93 | 71.22 | 88.13 | 483 / 492 |
| lower | 24.21 | 21.40 | 19.65 | 61.97 | 79.52 | 92.94 | 511 / 518 |
| cooperative | 22.03 | 22.42 | 20.84 | 56.96 | 72.35 | 91.37 | 489 / 494 |
| decode | 24.05 | 22.33 | 20.85 | 57.48 | 71.47 | 97.09 | 529 / 537 |
| quads | 48.76 | 20.00 | 16.17 | 66.39 | 88.25 | 239.81 | 966 / 975 |
| stores | 22.10 | 22.26 | 20.31 | 57.96 | 75.90 | 86.23 | 487 / 492 |
| indices | 24.09 | 22.66 | 21.35 | 56.39 | 64.95 | 86.86 | 535 / 546 |
| campaign | 22.07 | 21.97 | 20.33 | 59.54 | 82.73 | 93.18 | 480 / 485 |
| early | 24.09 | 22.17 | 20.43 | 59.49 | 68.60 | 75.50 | 525 / 534 |
| bounds | 24.11 | 20.94 | 19.84 | 62.76 | 77.04 | 97.42 | 501 / 505 |
| completed | 22.16 | 21.53 | 20.67 | 58.89 | 76.14 | 88.14 | 476 / 477 |
| larger | 22.01 | 23.85 | 22.39 | 58.49 | 67.80 | 87.86 | 463 / 525 |
| packed | 24.19 | 23.15 | 21.52 | 58.35 | 80.83 | 110.95 | 528 / 560 |
| pixel_blocks | 22.09 | 24.94 | 22.53 | 54.03 | 69.50 | 93.31 | 465 / 551 |
| prefetch | 22.18 | 24.98 | 22.43 | 54.25 | 69.62 | 93.31 | 474 / 554 |
| borrow | 22.16 | 23.92 | 22.45 | 56.06 | 72.08 | 115.21 | 491 / 530 |
| repeat_table | 24.12 | 24.87 | 21.64 | 54.96 | 69.03 | 118.04 | 506 / 600 |
| float_streams | 22.20 | 25.00 | 22.22 | 55.05 | 80.34 | 111.21 | 467 / 555 |
| combat_streams | 22.25 | 24.63 | 21.86 | 55.63 | 76.75 | 132.86 | 484 / 548 |
| full_groups | 46.40 | 23.34 | 19.50 | 58.65 | 77.86 | 154.86 | 994 / 1083 |
| direct_bytes | 48.44 | 22.93 | 20.30 | 62.99 | 79.81 | 104.13 | 1024 / 1111 |
| direct_inputs | 22.04 | 25.45 | 22.68 | 53.55 | 69.48 | 94.63 | 465 / 561 |
| both_inputs | 24.29 | 24.42 | 21.76 | 56.93 | 81.34 | 98.86 | 508 / 593 |
| warm_drive | 24.22 | 23.25 | 21.25 | 61.31 | 75.93 | 98.50 | 525 / 563 |
| release_queue | 24.16 | 23.01 | 21.08 | 60.61 | 79.94 | 100.19 | 513 / 556 |
| shader_colors | 48.33 | 23.18 | 19.56 | 59.59 | 75.14 | 94.47 | 1027 / 1120 |
| scratch | 24.18 | 23.41 | 21.62 | 58.21 | 80.23 | 106.60 | 549 / 566 |
| reuse_queue | 24.14 | 23.41 | 21.17 | 58.33 | 70.91 | 87.92 | 525 / 565 |
| sample_ranges | 22.14 | 25.25 | 23.11 | 53.93 | 67.16 | 87.45 | 477 / 559 |
| two_colors | 24.14 | 23.70 | 21.46 | 59.20 | 78.67 | 85.40 | 516 / 572 |
| burst_states | 46.41 | 23.64 | 20.17 | 59.53 | 75.91 | 135.64 | 998 / 1097 |
| burst_scratch | 22.01 | 25.12 | 23.45 | 49.90 | 66.53 | 84.00 | 519 / 553 |
| scratch_states | 24.07 | 24.55 | 22.80 | 51.92 | 71.24 | 87.22 | 557 / 591 |
| scratch_ranges | 22.11 | 24.33 | 23.52 | 53.43 | 64.08 | 87.04 | 516 / 538 |
| worker_load | 22.01 | 24.94 | 23.44 | 51.28 | 66.05 | 80.09 | 516 / 549 |
| warm_scratch | 22.13 | 24.90 | 22.89 | 52.95 | 70.83 | 79.98 | 507 / 551 |
| pad_tail | 22.03 | 25.19 | 23.16 | 49.99 | 68.58 | 81.06 | 508 / 555 |
| long_copy | 24.35 | 22.92 | 21.09 | 58.54 | 79.58 | 236.74 | 545 / 558 |
| omit_outside | 46.21 | 23.63 | 19.77 | 56.99 | 67.69 | 98.06 | 1045 / 1092 |
| ready_poll | 22.11 | 24.02 | 22.91 | 54.19 | 65.42 | 89.64 | 514 / 531 |
| index_blocks | 22.06 | 24.70 | 22.92 | 52.03 | 73.44 | 84.26 | 517 / 545 |
| shared_spans | 24.24 | 23.19 | 21.71 | 59.15 | 78.14 | 112.92 | 544 / 562 |
| near_slots | 24.12 | 23.68 | 22.05 | 56.43 | 67.04 | 75.86 | 555 / 571 |
| branch_copy | 22.05 | 24.13 | 22.95 | 55.06 | 64.15 | 80.26 | 513 / 532 |
| warm_copy | 22.10 | 24.88 | 22.69 | 50.61 | 69.05 | 86.60 | 512 / 550 |
| warm_color | 21.97 | 24.80 | 23.35 | 52.41 | 68.03 | 94.45 | 514 / 545 |
| queue_space | 24.12 | 24.25 | 21.84 | 54.03 | 73.86 | 86.22 | 547 / 585 |

### Full tank test

| Build | Seconds | Mean fps | Low 5 s | P95 ms | P99 ms | Max ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| reference | 175.84 | 20.42 | 12.73 | 62.67 | 85.11 | 468.75 | 3577 / 3590 |
| profile | 176.57 | 21.03 | 13.48 | 61.90 | 82.67 | 342.51 | 3687 / 3713 |
| weighted | 179.35 | 19.84 | 14.45 | 66.03 | 88.05 | 324.96 | 3546 / 3559 |
| light | 176.07 | 22.29 | 17.88 | 59.27 | 69.59 | 319.37 | 3761 / 3925 |
| prepared | 176.63 | 18.69 | 15.34 | 68.50 | 80.88 | 191.14 | 3298 / 3302 |
| combined | 175.41 | 23.28 | 18.24 | 56.04 | 69.63 | 191.56 | 3937 / 4083 |
| models | 178.68 | 21.87 | 16.09 | 60.23 | 75.68 | 468.05 | 3884 / 3907 |
| lookup | 175.04 | 22.54 | 17.78 | 58.63 | 70.69 | 133.15 | 3825 / 3946 |
| lower | 176.91 | 24.31 | 17.79 | 54.42 | 66.10 | 149.51 | 3901 / 4300 |
| cooperative | 174.77 | 22.65 | 18.25 | 56.56 | 68.46 | 138.58 | 3880 / 3959 |
| decode | 174.93 | 23.12 | 18.97 | 56.91 | 68.04 | 133.52 | 3846 / 4045 |
| quads | 163.07 | 24.03 | 16.17 | 58.22 | 73.75 | 239.81 | 3168 / 3918 |
| stores | 174.61 | 24.17 | 19.66 | 54.12 | 67.48 | 132.53 | 3972 / 4221 |
| indices | 176.77 | 24.87 | 20.10 | 52.39 | 64.42 | 95.05 | 4105 / 4396 |
| campaign | 185.02 | 22.91 | 19.84 | 57.72 | 68.75 | 124.25 | 4078 / 4238 |
| early | 186.91 | 23.97 | 19.46 | 55.10 | 67.53 | 120.39 | 4415 / 4481 |
| bounds | 174.87 | 24.18 | 19.36 | 54.88 | 67.57 | 126.49 | 3782 / 4229 |
| completed | 174.42 | 25.20 | 19.48 | 51.73 | 62.75 | 91.02 | 3805 / 4396 |
| larger | 176.51 | 25.36 | 21.86 | 52.26 | 62.44 | 91.52 | 4034 / 4476 |
| packed | 176.79 | 24.85 | 20.66 | 53.88 | 64.26 | 128.99 | 3810 / 4393 |
| pixel_blocks | 173.45 | 23.10 | 15.76 | 61.05 | 73.82 | 137.99 | 3854 / 4006 |
| prefetch | 175.22 | 22.92 | 15.12 | 59.53 | 70.85 | 130.81 | 3810 / 4016 |
| borrow | 174.60 | 26.32 | 22.03 | 49.94 | 62.16 | 115.21 | 3491 / 4596 |
| repeat_table | 174.64 | 24.38 | 19.05 | 54.57 | 64.16 | 118.04 | 3946 / 4257 |
| float_streams | 174.86 | 24.52 | 19.75 | 53.85 | 65.91 | 235.25 | 3973 / 4288 |
| combat_streams | 178.36 | 26.84 | 20.37 | 49.70 | 61.17 | 132.86 | 3378 / 4787 |
| full_groups | 165.26 | 24.83 | 18.93 | 54.77 | 67.76 | 165.39 | 3492 / 4104 |
| direct_bytes | 163.10 | 25.05 | 20.30 | 55.09 | 69.15 | 212.22 | 3286 / 4086 |
| direct_inputs | 176.65 | 26.15 | 20.98 | 50.24 | 60.51 | 122.81 | 3712 / 4619 |
| both_inputs | 162.94 | 25.14 | 19.67 | 53.14 | 63.84 | 125.52 | 3363 / 4097 |
| warm_drive | 176.77 | 25.55 | 21.25 | 51.35 | 63.22 | 99.68 | 3964 / 4516 |
| release_queue | 174.62 | 25.91 | 21.08 | 50.88 | 61.62 | 139.45 | 3581 / 4525 |
| shader_colors | 164.66 | 24.05 | 19.14 | 56.68 | 69.78 | 94.47 | 3636 / 3960 |
| scratch | 172.42 | 28.58 | 21.62 | 45.88 | 57.39 | 106.60 | 2648 / 4928 |
| reuse_queue | 174.65 | 26.02 | 21.17 | 50.60 | 62.02 | 104.24 | 3469 / 4545 |
| sample_ranges | 174.45 | 26.63 | 20.74 | 49.67 | 59.36 | 89.04 | 3432 / 4645 |
| two_colors | 175.01 | 23.28 | 17.95 | 56.49 | 67.83 | 244.86 | 3861 / 4075 |
| burst_states | 162.73 | 25.83 | 20.17 | 51.96 | 66.77 | 135.64 | 3345 / 4204 |
| burst_scratch | 174.37 | 27.06 | 22.23 | 47.32 | 57.43 | 123.68 | 3517 / 4719 |
| scratch_states | 172.72 | 27.96 | 22.49 | 47.08 | 57.01 | 211.79 | 2913 / 4829 |
| scratch_ranges | 172.52 | 28.07 | 22.52 | 46.17 | 56.43 | 184.99 | 2897 / 4842 |
| worker_load | 174.59 | 25.58 | 20.98 | 49.49 | 63.69 | 117.71 | 4026 / 4466 |
| warm_scratch | 172.26 | 26.12 | 21.70 | 49.87 | 61.62 | 124.55 | 3643 / 4499 |
| pad_tail | 174.30 | 26.84 | 21.28 | 48.12 | 59.67 | 117.03 | 3461 / 4678 |
| long_copy | 170.56 | 27.39 | 21.09 | 47.24 | 57.32 | 236.74 | 3138 / 4672 |
| omit_outside | 160.60 | 26.74 | 19.77 | 50.56 | 63.26 | 115.25 | 2903 / 4294 |
| ready_poll | 170.44 | 26.27 | 21.54 | 49.37 | 60.65 | 89.64 | 3507 / 4478 |
| index_blocks | 172.50 | 26.20 | 20.29 | 49.38 | 59.42 | 103.36 | 3665 / 4520 |
| shared_spans | 172.61 | 26.02 | 21.27 | 49.51 | 59.98 | 112.92 | 3696 / 4492 |
| near_slots | 172.37 | 28.70 | 22.05 | 46.42 | 56.12 | 112.70 | 2492 / 4947 |
| branch_copy | 172.34 | 27.13 | 22.95 | 47.44 | 56.41 | 81.49 | 3321 / 4676 |
| warm_copy | 170.57 | 26.13 | 17.50 | 51.85 | 62.51 | 91.66 | 3453 / 4457 |
| warm_color | 172.05 | 27.02 | 22.29 | 47.80 | 57.21 | 117.06 | 3355 / 4649 |
| queue_space | 170.94 | 25.75 | 17.54 | 52.70 | 65.79 | 211.91 | 3419 / 4401 |

The model limit alone retained the original lighting. That version averaged 20.23 fps while moving, between the original 17.87 and the lighter preset's 22.10 fps. Both preset tests started with the same 66 materials. More repeats would be needed to isolate lighting cost from changes in the action.

### Changes in each test

- **reference** schedules checks of unmodified textures and prepares 66 materials before play.
- **profile** uses the same executable with CPU sampling enabled. **weighted** divides vertex work by vertex count across two helpers.
- **light** selects a lower detail preset for the single campaign view. It reduces model detail and some lighting effects while keeping the full viewport. **models** applies only the model detail limit, leaving the original effects enabled.
- **prepared** starts with the 66 original materials plus 18 seen in previous combat runs. **combined** uses those 84 materials with the lighter preset. Preparation itself took 7.68 seconds in this test, compared with 5.94 seconds in the reference run. The reference encountered 17 new material descriptions during tank control. The combined build encountered zero.
- **lookup** adds a two-entry texture cache to the combined build. Full searches fell from 1.72% to 0.03% in complete tank reports. The driving average stayed near 22 fps.
- **lower** further limits model detail. It averaged 24.31 fps across the full tank test but only 21.40 fps on the drive. The tank stopped farther down the road in this run, so the later firefight differed.
- **cooperative** lets the graphics thread transform vertices when a draw is waiting for them. The approach averaged 22.42 fps. Time waiting on vertex processing fell from 10.09 to 6.87 ms per frame. Time waiting for commands rose from 1.99 to 5.34 ms.
- **decode** uses ARM NEON to unpack compatible groups of vertex attributes together. The comparison covers the same 84 prepared materials and the same detail preset as the combined build.
- **quads** lets a worker transform four corners once and submit two triangles in the original order. The tank stopped farther down the road than in **combined**, so compare the approach first.
- **stores** uses ARM instructions to write transformed vertices in the layout the renderer needs. It averaged 22.26 fps on the approach and 24.17 fps across the tank test.
- **indices** reuses one index table to turn four corners into two triangles for synchronous draws. The drive averaged 22.66 fps and the full tank test averaged 24.87 fps.

- **campaign** runs the A500 player renderer with the test driver and 84 prepared materials. **early** uses the Cairo experiment with 88 materials, NEON color conversion, earlier draw submission and a four-command wake threshold. Neither encountered new materials during tank control.

The [drive counters](docs/approach-draws.csv) show why the faster vertex handoff had little impact on the drive. At matching draw counts, average time waiting for vertices fell from 10.49 to 2.28 ms. Waiting for commands rose from 2.84 to 7.99 ms and graphics calls rose from 16.97 to 20.54 ms. The average interval fell from 45.81 to 44.89 ms. Both exceed the 33.33 ms budget. Run `python3 tools/cairo_load.py --section approach campaign early` to reproduce this comparison. It weights 323 observations per drive. Equal draw counts can still involve different work.

#### Did cheaper bounds and memory checks help on the bridge?

Both experiments kept the **campaign** renderer's 84 startup materials. They tested separate changes. Neither improved the driving average or reached a 30 fps floor.

- **bounds** first checks the full address of the attribute. The remaining distance fits in 32 bits, so the CPU can divide it by the stride with a single instruction. The [standalone check](support/check_vertex_limit.c) covers the edge of the buffer, zero stride and invalid offsets.
- **completed** counts memory checks inside the existing queue lock. The producer can skip locking again when it has already seen the graphics thread finish the relevant command. It still sends every memory change to the renderer. The tank stopped farther along the bridge, making the later firefight different. Use the moving approach to compare these builds.

Between frame reports 6,269 and 6,677 in the **completed** drive, the [counters](docs/completion-checks.csv) recorded 57,344 checks. Of those, 5,078 had no earlier reference, 52,143 had already completed and 123 went through the original lock. The [queue test](support/check_completed.c) verified 1.5 million ordered commands on each of the host, emulated ARM32 and emulated ARM64.

With draw counts weighted equally across the three drives, the mean interval was 46.28 ms for **campaign**, 47.06 ms for **bounds** and 46.45 ms for **completed**. Each distribution has a weight of 249 and averages 241.97 draws. Run `python3 tools/cairo_load.py --section approach campaign bounds completed` to check. These are individual runs. Small differences can come from the fight itself.

#### Why did so many quads use the CPU on the bridge?

In a separate diagnostic drive, **494 oversized quad batches** used CPU triangle processing in 510 approach frames. They contained 2,821,728 quad vertices, averaging 5,712 per batch. The existing table held 4,096 vertices. This group took 7.46 ms per frame out of 8.81 ms spent in the CPU fallback path. These are elapsed times, including any waiting. The [counters](docs/quad-fallback.csv) cover complete 30-swap groups from 6,120 to 6,629. Each row gives the first failing check for primitive type or size, a visibility query, or an unsupported target.

**larger** extends the shared table to 6,144 vertices for complete, non-indexed quad lists. It costs 6 KiB more and keeps both triangles in their original order. The old clipping, depth and visibility checks still apply. The [new counters](docs/quad-table.csv) include loading and stop at the last complete report. All 640 recorded larger batches went through the direct path.

At matching draw counts the mean approach interval was 45.79 ms for **campaign** and 41.28 ms for **larger**. The graphics thread used 32.24 and 34.03 ms of CPU per frame respectively. This still leaves very little room in a 33.33 ms budget. Both distributions have a weight of 319 at 239.15 draws per frame. Run `python3 tools/cairo_load.py --section approach campaign larger` to reproduce this comparison. The runs use the same inputs and camera controls. Combat can vary between runs.

In the full drive, the five-second low rose from 19.84 to 21.86 fps. The bridge approach still had 463 late intervals out of 525. The test build keeps the same internal resolution and visual settings. Screenshots showed smoke, vehicles and the HUD in both runs, with different positions and timing.

The [standalone index check](support/check_quads.c) tested 196,611 requests and 7,082,496 indices on each of the host and emulated 32-bit ARM. Run `cc -O2 -std=c11 support/check_quads.c -o /tmp/check_quads && /tmp/check_quads` on Linux. This checks the index sequence and capacity limits. It does not test final rendered pixels.

#### Where did the larger table save time?

[CPU time by thread](docs/quad-cpu.csv) comes from separate profiling runs with matching settings. Across three complete bridge windows, game thread CPU time fell from 43.21 to 37.68 ms per frame. Graphics thread CPU time rose from 32.36 to 33.38 ms. Across 30 windows of the full drive, the game thread fell from 38.21 to 36.91 ms and the graphics thread stayed at 34.65 ms. These threads overlap. Both still exceed the 33.33 ms budget in the full drive.

The **packed** trial checked four positions at once and copied eligible vertices in groups of 32. It reported at least 641 grouped copies. At matching draw counts the bridge took 42.30 ms per frame with the larger table alone and 43.34 ms with grouped copies. The five-second low fell on both the approach and the full drive. We kept the larger table alone for further testing.

#### How consistent is Halo 2 at the Cairo boarding door on RG CubeXX?

**The same build averaged 33.21 and 34.47 fps. Its slowest seconds fell to 16.85 and 18.40 fps.** Both runs used the same controller routine and 115 prepared materials. The experimental renderer clears unused material constants so that identical commands can be grouped. Both fights used live ammunition, reached two further checkpoints and compiled no new materials in the measured window. All 87,659 and 104,273 sampled vertices matched the reference.

| Boarding fight | Seconds | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| First | 60.22 | 33.21 | 16.85 | 21.93 | 98.47 | 572 / 2,000 | 59 |
| Repeat | 55.21 | 34.47 | 18.40 | 20.43 | 117.88 | 398 / 1,903 | 65 |

The repeat had about half as many busy frames. To compare those frames, take only draw counts of 300 or more that occur in both fights. Weight each count by its smaller frequency across the two runs. The total weight is 122 at an average of 352.25 draws. Frame time increased by 7.81 ms on the repeat. Draw counts alone cannot capture changes in camera position and combat.

| Same draw counts | All frames at 300+ draws | Frame ms | Vertex wait ms | Queue wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| First | 349 | 38.57 | 2.33 | 1.11 | 79.05% |
| Repeat | 170 | 46.38 | 6.46 | 3.49 | 97.27% |

Reproduce the timing comparison from the repository root.

~~~sh
python -B tools/cairo_load.py --section boarding --min-draws 300 boarding_tail boarding_tail_repeat
~~~

#### Does skipping empty command buffers help Halo 2 on the CubeXX?

**Both runs averaged over 30 fps on Cairo Station. Both fell below 16 fps for their slowest second.** The early return skipped 23,068,672 empty command buffers through the last full counter report, including loading. It gave a better five-second low. In the busiest parts of this test the original renderer was faster.

These runs use a revised route around the pillar near the boarding door, with the same controller routine, 480×360 scene, stereo audio and 97 prepared materials in both. Both runs fired the rifle, reached two more checkpoints and compiled no new materials during the measured fight. Enemy positions and ammunition use varied. Compare these two runs to each other since the earlier vertex tests used different movement.

| Boarding fight | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 33.44 | 15.82 | 18.77 | 89.65 | 573 / 2,015 | 102 |
| Skip empty buffers | 32.41 | 15.31 | 20.08 | 102.19 | 619 / 1,952 | 90 |

At 300 draws or more, the runs share 60 distinct draw counts. Weighting each count by the smaller frequency gives a total weight of 189 and a mean of 323.56 draws. A late frame takes longer than 1/30 second.

| Same draw counts | All frames at 300+ draws | Frame ms | Vertex wait ms | Queue wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original | 357 | 41.85 | 5.14 | 2.85 | 78.99% |
| Skip empty buffers | 280 | 45.52 | 7.06 | 4.42 | 86.70% |

All 87,167 and 94,053 sampled vertices agreed with the reference. The early return remains experimental. Reproduce the comparison from the repository root.

~~~sh
python -B tools/cairo_load.py --section boarding --min-draws 300 boarding_aim empty_commands
~~~

#### Can vertex reuse or fewer output copies improve Cairo Station?

**The original single worker had the lowest frame times in heavy combat.** Reusing decoded inputs saved work on 61.92% of observed vertices. Writing final outputs in the transform routine gave the best five-second low. Both experiments took longer per frame at the same busy draw counts.

All three tests on the RG CubeXX use the same boarding checkpoint, controller routine, 480×360 scene, audio and 97 prepared materials. The rifle fired and two more checkpoints followed. Cover sometimes obscured the camera, especially in the reuse trial. The time spent looking at cover affects the overall average.

| Boarding fight | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original worker | 26.36 | 15.32 | 16.79 | 81.56 | 962 / 1,588 | 129 |
| Reuse decoded inputs | 26.81 | 15.83 | 18.58 | 91.73 | 931 / 1,613 | 210 |
| Write final outputs directly | 25.76 | 16.99 | 20.39 | 82.54 | 1,101 / 1,550 | 104 |

At each shared count of 300 or more draws, the least frequent run sets the weight for all three. The total weight is 345 at a mean of 332.84 draws. Weights change with the runs included. Matching the number of draws still leaves differences in visibility and effects.

| At matched draws | Frames at 300+ draws | Frame ms | Vertex wait ms | Queue wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original worker | 942 | 40.91 | 5.88 | 2.26 | 82.41% |
| Reuse decoded inputs | 657 | 44.94 | 7.60 | 2.53 | 90.56% |
| Write final outputs directly | 774 | 42.98 | 6.14 | 2.64 | 86.49% |

The reuse counter recorded 51,259,072 hits over 82,786,341 vertices. The direct path wrote all 87,958,587 vertices in its last complete report. These counters include loading. Sampled output checks found zero differences across 89,254 and 95,764 vertices respectively. Both changes remain experimental.

~~~sh
python -B tools/cairo_load.py --section boarding --min-draws 300 single_worker decoded_inputs fused_stores
~~~

#### Does keeping unrelated draws together help Cairo Station?

**The full route improved by 2.12 fps, but busy frames at the same draw counts improved by just 0.24 ms.** In that comparison, the share of frames over the 33.33 ms budget increased by 2.86 percentage points. The player setting stays unchanged.

When a texture is deleted, the first build submits any pending draws immediately. The second can keep the batch open if none of those draws needs the texture. It still submits the batch for active queries, render targets and any uncertain cases. Through the last sample, it kept draws together on 21 of 128 texture deletions.

Both runs started at the boarding checkpoint on the RG CubeXX with the same controller routine, 480×360 scene, stereo audio, 896 texture slots and 97 prepared materials. Both spent all reserve ammunition and reached two more checkpoints. The second run had fewer heavy frames. No additional material compiled during either fight.

| Submission rule | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak | Frames at 300+ draws |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Always flush | 26.65 | 15.69 | 17.93 | 90.86 | 927 / 1,605 | 109 | 927 |
| Check texture use | 28.77 | 20.36 | 22.83 | 80.31 | 855 / 1,734 | 93 | 626 |

Each shared draw count of 300 or more gets the smaller of its two frequencies as its weight. The total weight is 493 frames, with 344.40 draws on average. Enemy positions and effects can still vary. The CPU and wait times overlap.

| Same draw counts | Frame ms | Vertex wait ms | Queue wait ms | Graphics CPU ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| Always flush | 40.90 | 5.16 | 2.01 | 33.32 | 79.56% |
| Check texture use | 40.66 | 4.80 | 1.87 | 33.64 | 82.42% |

The vertex checks found zero differences across 98,950 and 99,450 sampled vertices, including loading. Run this comparison from the repository root.

```sh
python -B tools/cairo_load.py --section boarding --min-draws 300 flush_before_delete flush_if_used
```

#### Can a second vertex worker smooth out Cairo Station?

**The extra worker shortened vertex waits by 2.07 ms, but more busy frames missed 30 fps.** At the same draw counts, the average frame interval fell by 1.07 ms. The slowest frame also got longer. These two runs give us a reason to investigate queue delays before changing the default.

Both tests start at the boarding checkpoint on the RG CubeXX. They use the same controller routine, 480×360 scene, stereo sound, 896 texture slots and 97 prepared materials. The second build sends some larger vertex jobs to a helper when the first worker has a backlog. Both runs fired the rifle, spent all reserve ammunition and reached two later checkpoints. The camera faced cover for part of the second run, reducing the number of busy frames.

| Boarding fight | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak | Frames at 300+ draws |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| One worker | 26.36 | 15.32 | 16.79 | 81.56 | 962 / 1,588 | 129 | 942 |
| Two workers | 28.66 | 16.13 | 18.76 | 87.93 | 871 / 1,727 | 119 | 570 |

The comparison below includes draw counts of 300 or more that occurred in both runs. Each count gets the smaller of its two frequencies as its weight. That gives a total weight of 486 and a mean of 338.61 draws. Enemy positions and effects can still differ. The wait and CPU columns measure portions of overlapping work, so adding them would overstate frame time.

| Same draw counts | Frame ms | Vertex wait ms | Queue wait ms | Graphics CPU ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| One worker | 42.96 | 6.77 | 2.81 | 33.30 | 84.95% |
| Two workers | 41.89 | 4.70 | 3.95 | 32.39 | 86.28% |

All 100,477 sampled vertices in the first trial agreed with the reference. The second trial checked 72,517 on the primary worker and 26,949 on the helper with zero differences. These counters include loading. Reproduce the timing comparison from the repository root with the following command.

```sh
python -B tools/cairo_load.py --section boarding --min-draws 300 single_worker second_worker
```

#### Does a larger texture table help the Cairo boarding fight?

**The larger table helped at the door.** With 896 slots the first 100 frames took 3.22 and 3.49 seconds, down from 4.51 and 4.23 seconds with 640 slots. Both larger-table runs also spent fewer frames above 33.33 ms. They encountered fewer busy frames, and the faster build at matched draw counts switched on the repeat. Neither size held 30 fps throughout the fight.

All four recordings start at the same Cairo Station checkpoint on the RG CubeXX with stereo audio and a 480×360 scene. Each build prepares the same 96 materials. It converts compressed blocks, indexed palettes and linear ARGB4444 textures directly into upload bytes. Both builds keep the 128 MiB texture replacement threshold, the same picture settings and the same checks for changes to source bytes. The larger table reserves 256 additional records, at most 32 KiB of bookkeeping. It can keep more textures resident before crossing the byte threshold.

| Test | Slots | First 100 frames (s) | Mean fps | Low 1 s | Low 5 s | Worst ms | Late / total | Longest late streak | Frames at 300+ draws | Matched ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| linear_640 | 640 | 4.51 | 32.40 | 10.50 | 22.48 | 122.19 | 588 / 1949 | 34 | 435 | 41.48 |
| linear_896 | 896 | 3.22 | 35.10 | 20.60 | 22.92 | 83.99 | 456 / 2112 | 66 | 249 | 37.26 |
| repeat_640 | 640 | 4.23 | 31.79 | 11.40 | 23.72 | 115.66 | 637 / 1914 | 64 | 816 | 38.41 |
| repeat_896 | 896 | 3.49 | 34.87 | 19.74 | 26.63 | 100.62 | 424 / 2098 | 26 | 135 | 42.69 |

The repeat tests use the same two executables. All four recordings reached at least two later autosaves with no new material compilations in the measured minute. Sampled texture and vertex checks reported no differences. The same gamepad routine can point at different units. Compare the heavy frame counts before interpreting the averages.

The last column compares frames with at least 300 draws. Each shared draw count is weighted by the smallest number of times it appears in any of the four recordings. The effective sample weight is 50 frames at 349.36 draws per frame. Use `python tools/cairo_load.py --section boarding --min-draws 300 linear_640 linear_896 repeat_640 repeat_896` to reproduce it.

A separate diagnostic run recorded 145 replacements in 324 uploads, including 16 updates to changed textures. The recorded texture footprint before each upload stayed below the byte threshold. Time spent discarding old entries included the cost of submitting queued graphics work. The table above excludes this instrumented run.

#### How much does direct texture decoding help at the Cairo breach?

**The worst measured frame took 80.62 ms with both texture changes.** The first 100 frames took 3.16 seconds, down from 5.07 in the control. The fight still fell below 30 fps. Each of these experimental RG CubeXX runs started from the same Normal checkpoint with the same 96 materials prepared, a 480×360 picture and the same movement and firing routine. Each reached two later checkpoints without a reset. No new materials appeared during the timed intervals.

| Trial | First 100 frames | Worst frame | Mean fps | Lowest 1 s | Lowest 5 s | Late / total | Longest late streak | Frames with 300+ draws |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| boarding_96 | 5.07 s | 370.61 ms | 31.66 | 5.79 | 18.76 | 595 / 1,906 | 77 | 442 |
| direct_blocks | 3.56 s | 155.36 ms | 35.72 | 13.66 | 28.90 | 390 / 2,149 | 16 | 246 |
| direct_palette | 3.16 s | 80.62 ms | 38.86 | 18.64 | 28.92 | 248 / 2,336 | 22 | 24 |

The **direct_blocks** build converts supported compressed textures directly to RGBA bytes. **direct_palette** adds direct lookup for indexed textures. Both retain the original path for unsupported inputs. On the device, all 517,416 sampled compressed pixels in the first trial and 505,352 compressed plus 257,773 indexed pixels in the second agreed with the reference through the last counter reports. All 97,872 and 82,607 sampled vertices also matched. These checks include loading.

**The palette run faced much lighter combat.** Camera direction and enemy positions varied. The reserve ammunition counter ended at 60 in the block trial and 120 in the palette trial. Matching all three runs at 300 or more draws leaves an effective weight of just 19 frames. The matched intervals in table order were 42.28, 34.52 and 49.60 ms. The shorter hitch deserves a repeat under heavier load. The higher average alone cannot establish a sustained speedup.

Run `python tools/cairo_load.py --section boarding --min-draws 300 boarding_96 direct_blocks direct_palette` for the busy comparison. The [per-frame load](docs/boarding-draws.csv) and [intervals](docs/renderer-gaps.csv) include the slowest frames. The [public tester](README.md) remains unchanged.

#### Does preparing more materials fix the Cairo Station hitch?

**The worst frame fell from 1,332.01 ms to 370.61 ms. Both runs still dropped below 30 fps.** The second run created no new materials during the timed fight and still paused near the breach. The player reached two later autosaves in each run without a reset.

These are two experimental RG CubeXX runs at 480×360. Both start at tick 1,669 of the same Normal save. The test controller steps out from cover, aims at nearby units by team number and pulls the trigger in bursts. The player sometimes faces the pillar. The HUD showed reserve ammunition falling from 180 to 120 in each run. The separate magazine probe in the second build returned no valid readings. The controller is confined to the experiment. The public tester is unchanged.

| Trial | Startup preparation | Fight duration | Mean fps | Lowest 1 s | Lowest 5 s | Late / total | Longest late streak | New materials in fight |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| boarding_84 | 7.54 s | 65.16 s | 31.43 | 0.75 | 16.40 | 656 / 2,048 | 117 | 10 |
| boarding_96 | 8.82 s | 60.20 s | 31.66 | 5.79 | 18.76 | 595 / 1,906 | 77 | 0 |

Seven materials first appeared on the longest frame of **boarding_84**. **boarding_96** prepares 12 additional material variants seen in earlier Cairo runs, including that first replay. It took 1.27 seconds longer to prepare them, measured before rounding. This repeats a known encounter. Other viewpoints can still introduce new materials.

At 300 draws per frame or more, weighting the runs by their shared draw counts gives **37.22 ms** and **42.54 ms** respectively. The effective sample weight is 346 at 354.79 draws per frame. Enemy positions, camera angles and effect costs vary even at the same draw count. These two runs cannot establish a general speedup. The transform worker matched all 124,597 and 77,564 sampled vertices respectively, including loading.

Use `python tools/cairo_load.py --section boarding --min-draws 300 boarding_84 boarding_96` for the busy frames and `python docs/check_renderer.py` for the full [frame intervals](docs/renderer-gaps.csv). The [boarding counters](docs/boarding-draws.csv) record how many new materials appeared on each frame.

#### Does Halo 2 keep 30 fps when the boarding party arrives?

**Both new Cairo Station tests averaged over 34 fps and both dropped below 30.** In all three runs below the player stayed behind a pillar while the fight continued. The camera shows only part of the encounter. These measurements cover the same Normal save with 17 matching settings. The moving runs above measure a different view of this battle.

| Trial | Seconds | Mean fps | Lowest 1 s | Lowest 5 s | Late / total | Longest streak of late frames | Worst frame ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| scratch_player | 60.23 | 32.08 | 19.49 | 26.22 | 567 / 1,932 | 23 | 83.93 |
| near_player | 65.18 | 34.60 | 19.77 | 23.32 | 406 / 2,255 | 29 | 108.60 |
| profile_player | 60.15 | 34.65 | 21.83 | 27.71 | 424 / 2,084 | 27 | 122.42 |

**near_player** reuses nearby transform queue slots. **profile_player** uses longer vertex data copies and compiler profiling from a separate run. The two workers matched the reference on 135,407 and 87,293 sampled vertices respectively, including loading.

Each run began from tick 1,669 and made two new autosaves. The later save ticks were 2,900 and 3,233 for **near_player**, then 2,851 and 3,222 for **profile_player**. No reset or repeat of the reported freeze appeared. The tester build remains unchanged.

Run `python docs/check_renderer.py` from the repository root to reproduce the frame timings. A late interval takes longer than 1/30 second. The low rates use the first completed frame at or beyond each one- or five-second window. Neither the windows nor the streaks cross a break in gameplay.

#### Does a private vertex buffer help at the Cairo Station door?

The **scratch_player** trial used the regular controller and the same Normal save and 17 settings as **stream_player**. One worker computes vertices in its own buffer, then copies the complete results into readable graphics memory. The vertex format, render resolution and mission logic stay the same.

The 60.23 seconds of boarding combat averaged **32.08 fps**. The slowest five seconds averaged **26.22 fps**. Of 1,932 intervals, 567 exceeded 1/30 second. The 95th percentile was 44.40 ms and the longest interval was 83.93 ms. The graphics thread waited 4.29 ms for vertices per frame on average and 7.51 ms on late frames.

The mission advanced from the initial checkpoint at tick 1,669 to checkpoints at ticks 2,993 and 3,462. The worker matched the original calculation on all 111,500 sampled vertices through its last complete report.

The freeze reported at the door did not recur on this run. The slowest five seconds improved from 25.30 fps with **stream_player** to 26.22 fps. The earlier **larger_player** trial still led these three tests at 27.86 fps over its slowest five seconds. None held 30 fps throughout. The regular player remains unchanged.

#### How does the combat vertex decoder run on Cairo Station?

The **stream_player** trial on December 25 uses the regular controller build with the 16 layouts from **combat_streams**. We replayed the same Normal checkpoint with the same 17 settings as **larger_player**. The boarding fight advanced through two later checkpoints. All 112,859 sampled vertex comparisons matched. The reported freeze did not recur during this test.

The 60.18-second fight averaged **31.94 fps**, with a **25.30 fps** five-second low. Of 1,922 intervals, 566 exceeded the 30 fps budget. The longest took 94.47 ms. The graphics thread waited an average of 2.90 ms for vertices, rising to 7.15 ms during the slowest five seconds. This trial had a lower average and a lower five-second minimum than the previous player replay.

#### Does the larger table still play through the Cairo boarding fight?

The regular controller build (**larger_player**) reached two later checkpoints and recorded 101,282 vertex comparisons with zero differences. The 60.18-second sample averaged 32.58 fps, with a 27.86 fps five-second low. Of 1,961 frame intervals, 519 exceeded the 30 fps budget. The longest took 112.01 ms. No large batch triggered here, so this checks progression only. This one test cannot rule out a later freeze.

#### Can the game avoid repeated work on the bridge?

Each trial starts with the **larger** table. The counters below include loading and end at the last complete report. The timing tables use the same sections of the drive as before.

* [pixel_blocks](docs/bridge-pixel_blocks.csv) compared 2,956 bytes of graphics settings in blocks, stopping at the first difference. Of 3,801,088 comparisons, 2,669,386 matched. The original routine agreed on all 33,760 sampled checks.
* [prefetch](docs/bridge-prefetch.csv) asked the CPU to cache the start of long, contiguous vertex streams before copying. There were 1,679,424 requests across 2,621,440 batches. One batch can have several streams.
* [borrow](docs/bridge-borrow.csv) kept the previous settings for up to 31 consecutive draws when the relevant inputs matched. It reused 622,197 of 2,752,512 requests. Rebuilding the settings independently agreed on 17,785 checks.

This table compares the bridge approach at draw counts shared by all five runs. This changes the weights compared with a two-run comparison. Graphics CPU time covers the graphics thread alone. It overlaps the game thread.

| Trial | Frame interval (ms) | Graphics CPU (ms) | Late at 30 fps |
| --- | ---: | ---: | ---: |
| larger | 41.32 | 34.11 | 86.8% |
| pixel_blocks | 40.32 | 34.03 | 85.9% |
| prefetch | 40.13 | 33.55 | 86.9% |
| borrow | 41.42 | 33.87 | 91.6% |
| repeat_table | 40.38 | 33.73 | 87.7% |

#### How much does the fight change the result?

The [tank draw counts](docs/tank-draws.csv) cover the full drive, including the approach. For the original **campaign** and **larger** trials, matching the distribution of draw counts changed the gap between them. At 312.08 draws per frame, the mean interval fell from 41.63 to 40.11 ms. Comparing only frames at the same draw count still leaves differences in what is visible, the amount of geometry and the game simulation.

The five trials below share a different distribution averaging 283.97 draws per frame. For each count present in all five, the comparison uses every observation at that count and weights the group by the smallest number of observations across runs.

| Full drive | Frame interval (ms) | Graphics CPU (ms) | Queue wait (ms) | Vertex wait (ms) | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| larger | 40.23 | 34.85 | 0.43 | 4.14 | 89.0% |
| pixel_blocks | 41.77 | 35.13 | 0.79 | 5.23 | 89.6% |
| prefetch | 41.05 | 34.38 | 0.63 | 5.36 | 87.6% |
| borrow | 40.97 | 33.90 | 0.64 | 5.84 | 88.2% |
| repeat_table | 40.51 | 34.51 | 0.61 | 4.70 | 89.4% |

Run `python tools/cairo_load.py --section tank larger pixel_blocks prefetch borrow repeat_table` to reproduce the comparison. The five-second lows in the main table include every interval from the actual route.

We used the same executable, checkpoint and input script twice (**larger** and **repeat_table**). The mix of frames changes even with identical inputs. To show the scale of the difference, this table counts frames with 360 or more draws. That cutoff describes the observed upper range. It is not a rendering limit.

| Trial | Full drive frames | At least 360 draws | Of those, late | Of those, graphics CPU over 33.33 ms |
| --- | ---: | ---: | ---: | ---: |
| larger | 4,476 | 10 | 9 | 9 |
| pixel_blocks | 4,006 | 1,614 | 1,608 | 1,601 |
| prefetch | 4,016 | 1,954 | 1,936 | 1,881 |
| borrow | 4,596 | 0 | 0 | 0 |
| repeat_table | 4,257 | 82 | 82 | 81 |

That build averaged 25.36 and 24.38 fps, with five-second lows of 21.86 and 19.05 fps. Comparing just those two drives at the same mix of draw counts gives 39.79 and 40.71 ms per frame. Battle timing and visibility can move a result even before a code change.

**borrow** had the highest full-drive average at 26.32 fps. Its slowest five seconds averaged 22.03 fps, and 3,491 of 4,596 intervals exceeded the 30 fps budget. There were no frames in this run with 360 or more draws. Across the five matched trials, graphics CPU time fell to 33.90 ms with reuse, but waiting for vertices took 5.84 ms and the frame interval remained 40.97 ms. There is no clear full-drive improvement over the larger table alone. The player build is unchanged.

#### Does the upstream ARM64 vertex code work on this test bench?

The [Linux ARM64 change](https://github.com/kirklandsig/halo2-decompiled/pull/2391) passed the [standalone vertex test at 9c2f2d3](https://github.com/kirklandsig/halo2-decompiled/blob/9c2f2d3f7b31adf31be4137967f0014a5b913ebb/port/graphics/host/program_test.c) under QEMU with a Cortex-A53 CPU model. Across 4,000 randomized programs, the generated ARM64 instructions handled 51,919 blocks with zero vertex differences from the loop implementation. The test used the upstream program and code memory modules with a local graphics state and logging adapter.

The 32-bit ARM build has a separate arithmetic issue in this isolated test. With NEON and the default floating-point mode, three checks failed. The row test alone reported 337 vertices that differed from running one vertex at a time. Two independent rebuilds passed the same 4,000 programs under QEMU's ARM32 max CPU model.

| ARM32 arithmetic in the test | Flush tiny inputs and results to zero | Failed checks |
| --- | --- | ---: |
| NEON | Off | 3 |
| NEON | On | 0 |
| Scalar VFPv4 | Off | 0 |

These are comparisons within each build. They do not establish that either workaround preserves the intended values between builds. The handheld player still uses its existing 32-bit engine and unchanged arithmetic settings. We have no campaign frame rate for this upstream ARM64 code.

#### Which thread needs the most time?

During the **combined** drive, the main thread used 42.64 ms of CPU time per frame. The graphics thread used 32.29 ms and the vertex worker used 18.76 ms. These threads overlap. In **stores**, the worker used 17.89 ms while the main thread still needed 42.93 ms. For 30 fps each stage needs to finish a frame every 33.33 ms.

These estimates use the handheld's scheduler counters, sampled at five-second script intervals. We divided the increase in CPU time by the number of display returns between samples. Only complete intervals inside the moving approach count. They covered 515 frames in **combined** and 385 in **stores**.

#### What ran on ARM64?

All campaign measurements here use the 32-bit ARM build. In a separate startup test, the [new upstream ARM64 code](https://github.com/kirklandsig/halo2-decompiled/commit/a1e5795e1eabc57ca33ea8a4fdd561f86cfdffe5) passed 48 calling convention checks and 395 graphics checks under emulation. With an empty game directory and software rendering, the CubeXX and emulator produced identical images of the missing-data screen. Campaign rendering and frame rates on ARM64 remain untested.

We measured the time between returns from the main display call. A late interval exceeds 1/30 second. The five-second low uses each possible start and the first return at least five seconds later within the same control segment. P95 and P99 use nearest ranks. The results describe delivery to the display system. A camera would be needed to measure the panel directly.

The [summary](docs/renderer-results.csv) and [individual frame intervals](docs/renderer-gaps.csv) come with a [Python verifier](docs/check_renderer.py). Run `python docs/check_renderer.py` from the repository root to reproduce the table without a game build. Each configuration has one run on one RG CubeXX. Enemy activity, loading and time under control vary between runs.

## How does the port handle outdoor battles?

On December 24, we entered later missions directly through a test version of the level list with a separate copy of a profile. These measurements are from one RG CubeXX running Knulli, with Normal difficulty, sound and a 480×360 internal viewport. Finishing these levels and reaching them through ordinary campaign progression still need testing.

| Scene | Game revision | Control time | Mean fps | Lowest rolling 5 s | Longest gap | Late frames at 30 fps | Over 50 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Delta Halo shoreline | 803d34d0 | 48.13 s | 15.37 | 13.76 | 181.5 ms | 740 / 740 | 649 |
| Metropolis bridge on foot | 6f2a777c | 86.06 s | 23.08 | 16.55 | 357.6 ms | 1,769 / 1,986 | 386 |
| Metropolis bridge in the Scorpion | 6f2a777c | 176.81 s | 17.25 | 10.44 | 519.3 ms | 3,033 / 3,050 | 2,132 |

The Delta Halo route went around the rocks above the landing and followed the path to the shoreline. We measured four short encounters with the camera facing the troops by the water. The individual samples lasted 12.90, 10.41, 10.26 and 14.57 seconds. The player died and reloaded a checkpoint between encounters. The approach and reloads are excluded. A previous attempt looking into the sky was discarded.

All 740 measured intervals on the shoreline exceeded the 33.33 ms frame budget. The render thread spent an average of 33.44 ms per frame waiting for work and 2.30 ms waiting for vertex processing. The trace does not tell us which part of the game held up the next command.

The first attempt at the landing exposed an ARM alignment fault when an animation transition wrote a field on a two-byte boundary. The corrected copy passed 65,536 isolated ARM test cases. Subsequent runs passed the crash point and returned to the handheld menu.

The Metropolis test used [6f2a777c](https://github.com/kirklandsig/halo2-decompiled/commit/6f2a777c18b306d80a09c280986099bd4c818baf) with the same handheld runtime. On foot, the player fired while advancing, ran out of ammunition and came under fire near the vehicles. We timed two approaches and the beginning of a third. The last segment lasted 1.94 seconds and contributes only to the overall frame statistics.

The graphics thread used 38.60 ms of CPU time per frame on foot and spent 0.69 ms waiting for work. At the Delta Halo shoreline it used 23.98 ms of CPU time and spent 33.44 ms waiting. These measurements point to different sources of delay in the two scenes.

The Scorpion sample starts after boarding. We checked the vehicle position and player attachment at each gameplay observation. The tank stopped at a barricade and kept firing. This run covers only the opening stretch of the bridge. The approach had the lowest rolling rate of the three outdoor tests.

| Part of the Scorpion run | Intervals in the tank segment | Duration | Mean fps | Lowest rolling 5 s |
| --- | ---: | ---: | ---: | ---: |
| Driving toward the barricade | 1–475 | 38.96 s | 12.19 | 10.44 |
| Firing from the barricade | 476–3,050 | 137.85 s | 18.68 | 15.75 |

These two rows split the same 3,050 intervals shown above. They add no extra time to the sample.

#### How do the transform queue and shader precision affect the Scorpion fight?

These three trials used the same controller inputs, one transform worker, 480×360 rendering and stereo audio. We measured the moving approach and the full fight separately. The approach is included in the full fight. The tank can stop against a barrier while firing.

- **warm_copy** uses the long vertex copies described below and prepares 96 materials before play.
- **warm_color** uses the same executable and 96 materials as **warm_copy**, with an option that allows reduced precision in selected color calculations. Programs with alpha tests keep their precision. A shader hint cannot establish how the GPU executed it or whether images match.
- **queue_space** allows up to 767 pending commands after the previous display copy completes. It keeps the 511 limit while a copy is outstanding and prepares 84 materials.

| Trial | Preparation s | New materials in tank fight | Vertex checks |
| --- | ---: | ---: | ---: |
| warm_copy | 9.078 | 0 | 250,522 |
| warm_color | 10.155 | 0 | 245,014 |
| queue_space | 7.578 | 1 | 242,901 |

Vertex checks count samples verified against the original calculation through each worker's last complete report, including loading. The comparison below uses the smallest sample count at each draw count shared by all 8 runs. The total weight is 424 frames. Draw counts cannot account for changes in the camera, enemy behavior or effects.

| Trial | Interval ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| combat_streams | 39.89 | 33.41 | 0.85 | 5.11 | 82.1% |
| scratch | 38.25 | 29.46 | 2.27 | 6.25 | 77.2% |
| long_copy | 37.95 | 29.35 | 2.35 | 6.05 | 70.4% |
| near_slots | 37.82 | 29.39 | 2.42 | 5.82 | 72.7% |
| branch_copy | 37.77 | 29.41 | 2.28 | 5.98 | 72.4% |
| warm_copy | 39.24 | 29.63 | 2.55 | 7.03 | 81.3% |
| warm_color | 39.07 | 29.64 | 2.59 | 6.74 | 80.7% |
| queue_space | 38.53 | 29.30 | 2.52 | 6.55 | 73.4% |

Through the last complete reports, including loading, **warm_color** marked color operations in 144 of 160 programs for reduced precision. **queue_space** published 142,647 of 7,857,079 commands with more than 511 pending.

The **warm_copy** approach averaged 24.88 fps. The full fight averaged 26.13 fps with 3,453 of 4,457 frames late. The slowest five seconds averaged 17.50 fps.

The **warm_color** approach averaged 24.80 fps. The full fight averaged 27.02 fps with 3,355 of 4,649 frames late. The slowest five seconds averaged 22.29 fps.

The **queue_space** approach averaged 24.25 fps. The full fight averaged 25.75 fps with 3,419 of 4,401 frames late. The slowest five seconds averaged 17.54 fps.

**The larger queue still missed the frame budget.** Its one new combat material appeared at tank interval 2,668, the longest interval of the run at 211.91 ms. The 120 frames before it averaged 37.05 ms and the next 120 averaged 36.70 ms. Both exceed the 33.33 ms budget.

**The color hint did not give a consistent speedup.** Compare just the two runs of the same executable with `python tools/cairo_load.py --section tank warm_copy warm_color`. At the draw counts these runs shared, the mean interval rose from 37.76 to 38.63 ms and the share of late frames rose from 71.09% to 82.90%. This comparison has a weight of 1,951 frames. For the moving approach, the same comparison uses 419 frames and the interval rose from 40.07 to 40.57 ms. Enemy behavior and effects varied between runs.

The tester build is unchanged.

The approach comparison has a total weight of 181 frames at an average of 243.78 draws. Run `python tools/cairo_load.py --section approach combat_streams scratch long_copy near_slots branch_copy warm_copy warm_color queue_space` to reproduce it. Use `--section tank` for the table above.

#### Do shorter copies and compiler profiles help the Scorpion fight?

Four experiments used the same controller inputs, 84 prepared materials, one transform worker, 480×360 rendering and stereo audio. **The tank can get stuck on a barrier while the player keeps firing.** We measure the moving approach separately. Both timing tables include all frame intervals during their respective sections. The approach is part of the full fight.

- **index_blocks** adjusts groups of vertex indices together, checking samples against the original calculation.
- **shared_spans** reuses packed vertex bytes only after comparing them with the source. If another job is using a slot, it takes the usual copy path.
- **near_slots** reuses 16 recently accessed slots in the transform queue when possible and keeps all 256 available for a backlog.
- **branch_copy** uses **long_copy** with compiler profiles for draw preparation, vertex transforms and graphics submission. A separate profiling run recorded 181 displayed frames and four bursts of main gun fire while the tank moved. We removed the profiling counters for timing.

| Trial | Preparation s | New materials in tank fight | Vertex checks |
| --- | ---: | ---: | ---: |
| index_blocks | 7.522 | 0 | 262,743 |
| shared_spans | 7.536 | 0 | 238,017 |
| near_slots | 7.574 | 0 | 260,080 |
| branch_copy | 7.568 | 0 | 250,196 |

Vertex checks count samples verified against the original calculation through each worker's last complete report, including loading. The comparison below uses the smallest sample count at each draw count shared by all 7 runs. The total weight is 496 frames. Draw counts cannot account for changes in the camera, enemy behavior or effects.

| Trial | Interval ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| combat_streams | 39.91 | 33.39 | 0.84 | 5.19 | 82.8% |
| scratch | 38.15 | 29.40 | 2.27 | 6.23 | 77.5% |
| long_copy | 37.97 | 29.48 | 2.33 | 5.99 | 71.5% |
| index_blocks | 39.49 | 29.80 | 2.47 | 7.23 | 82.0% |
| shared_spans | 39.21 | 29.76 | 2.95 | 6.44 | 79.5% |
| near_slots | 37.93 | 29.61 | 2.42 | 5.66 | 72.5% |
| branch_copy | 37.67 | 29.34 | 2.19 | 6.00 | 72.6% |

Through the last complete reports, including loading, **shared_spans** avoided copying 1,970,756,076 bytes across 3,615,452 matches. **near_slots** used the nearby slots for 1,284,048 of 2,818,048 jobs.

The **near_slots** approach averaged 23.68 fps over 24.12 seconds, with 555 of 571 intervals late. The full 172.37 seconds averaged 28.70 fps. The tank stopped at the first barrier and continued firing. The tank did not cross the whole bridge.

The **branch_copy** approach averaged 24.13 fps and the full fight averaged 27.13 fps. The tank passed the first barrier and stopped farther down the bridge. Its slowest five seconds averaged 22.95 fps.

**The comparison depends on which runs are included.** At draw counts shared across all seven rows, the average interval for **branch_copy** was 41.46 ms on approach and 37.67 ms in the fight. The corresponding **long_copy** times were 43.26 and 37.97 ms. The small difference in the full fight reverses if we compare only **combat_streams**, **scratch**, **long_copy** and **branch_copy**. With those four, the weight rises from 496 to 1,368 frames and the average interval for the full fight becomes 36.72 ms for **branch_copy** and 36.55 ms for **long_copy**. Neither build sustains 30 fps. The tester build is unchanged.

The approach comparison has a total weight of 192 frames at an average of 243.28 draws. Run `python tools/cairo_load.py --section approach combat_streams scratch long_copy index_blocks shared_spans near_slots branch_copy` to reproduce it. Use `--section tank` for the table above.

#### Can shorter vertex copies prevent late frames in the tank fight?

These trials use **scratch** with one worker, full precision, 84 startup materials and the same 480×360 settings and controller inputs. The approaches are the first part of the tank fights. The two frame tables above count all intervals, including first uses of a material.

- **pad_tail** completes the last group of four vertices in private memory. Only the requested vertices reach the draw buffer.
- **long_copy** copies long contiguous runs of input data with paired 64-byte ARM vector transfers. Reads and prefetches stay inside the source run.
- **omit_outside** skips a write after the existing visibility check rules out a draw. Sampled draws still copy all their data for verification.
- **ready_poll** checks briefly for the worker to finish before sleeping. It retains the completion signal.

| Trial | Preparation s | New materials in tank fight | Vertex checks |
| --- | ---: | ---: | ---: |
| pad_tail | 7.582 | 0 | 253,526 |
| long_copy | 7.509 | 1 | 235,936 |
| omit_outside | 7.583 | 0 | 236,623 |
| ready_poll | 7.601 | 0 | 251,054 |

Vertex checks count samples verified against the original calculation through each worker's last complete report, including loading. The comparison below uses the smallest sample count at each draw count shared by all 7 runs. The total weight is 383 frames. Draw counts cannot account for changes in the camera, enemy behavior or effects.

| Trial | Interval ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| combat_streams | 40.14 | 33.40 | 0.90 | 5.33 | 82.7% |
| scratch | 39.00 | 29.59 | 2.61 | 6.58 | 82.2% |
| warm_scratch | 39.58 | 29.65 | 2.72 | 7.12 | 84.8% |
| pad_tail | 39.63 | 29.71 | 3.50 | 6.49 | 84.3% |
| long_copy | 38.23 | 29.38 | 2.51 | 6.19 | 71.8% |
| omit_outside | 38.53 | 29.56 | 2.49 | 6.28 | 76.0% |
| ready_poll | 40.66 | 30.35 | 3.18 | 7.06 | 88.1% |

In **pad_tail**, 1,285,971 of 2,883,584 jobs used a partial group, with 2,638,907 extra lanes. In **omit_outside**, 63,623 of 2,555,904 jobs avoided the final copy for 5,124,163 vertices. In **ready_poll**, 26,512 of 327,680 waits found the worker ready during the extra checks. These are cumulative counters through the last complete report, including loading.

**The checkpoint restarted in omit_outside.** The two combat sections lasted 36.27 and 124.33 seconds and averaged 24.12 and 27.50 fps. We excluded the transition and included both passes through the opening section.

**One long frame and a sustained slowdown occurred separately.** The 236.74 ms frame in **long_copy** included the first use of a material. The slowest five seconds averaged 21.09 fps and finished before that frame.

**Long copies had the shortest interval in this comparison.** Matching draw counts gave **long_copy** 38.23 ms, compared with 39.00 ms for **scratch**. On the opening approach alone, **long_copy** took 42.89 ms against 41.82 ms for **scratch**. The tank also traveled farther on the bridge in **long_copy**. This single run cannot establish a consistent gain. The short polling loop in **ready_poll** increased the matched interval to 40.66 ms. Every trial still fell below 30 fps.

For the opening comparison, use the **approach** section in the command below. The total weight is 195 frames at 241.06 draws per frame on average.

Run `python tools/cairo_load.py --section tank combat_streams scratch warm_scratch pad_tail long_copy omit_outside ready_poll` to reproduce the matched comparison.

#### How much do vertex transfers and a second worker help in Metropolis?

All ten tests kept the same controller sequence, 480×360 picture, reduced model detail and lighting effects, and stereo sound settings. Nine builds prepared 84 materials. The last prepared 95. The approach is the opening part of the tank fight. The tables above include every controlled interval, including stalls.

A separate diagnostic counted compatible pairs of draws that differed in color. It found an average of 25.60 pairs among 315.06 draws per frame across 4,245 frames in complete measurement windows inside the tank fight. Combining every eligible pair would save about 8% of the submissions. The diagnostic is excluded from the timing results.

- **scratch** uses the **combat_streams** decoder. A worker transforms vertices into a private buffer and copies each finished group to readable graphics memory. The CPU can read the same full-precision data if a draw needs the software path. Host and ARM tests covered 3,072 guarded copies each, including the largest group of 1,536 vertices.
- **reuse_queue** combines the immutable state records in **both_inputs** with the earlier command publication in **release_queue**.
- **sample_ranges** builds on **both_inputs**. It checks the shader, first texture, color mask and primitive first. When two sampler states use only a subset of the mip levels, the comparison ignores unused levels.
- **two_colors** uses **combat_streams** and combines compatible adjacent draws when only their color constants differ. Indices stay in order, with a restart between draws. Both vertex ranges must be disjoint and ordered. Visibility queries, unavailable programs and full buffers keep the original draws. The draw counts used for comparison are recorded before pairing.
- **burst_states** adds a second transform worker to **both_inputs**. A job needs at least 96 vertices and at least 48 jobs already on the primary queue. Each worker has a separate queue. The graphics thread consumes the results in the original order.
- **burst_scratch** uses that same policy with **scratch**. Each worker has a private output buffer.
- **scratch_states** adds the immutable state records from **both_inputs** to **scratch** with a single worker.
- **scratch_ranges** adds the texture checks from **sample_ranges** to **scratch_states**.
- **worker_load** changes how **burst_scratch** assigns jobs. The helper can take at least 64 vertices if the primary worker has three or more jobs, at least 1,536 vertices outstanding and over 512 more vertices than the helper.
- **warm_scratch** adds the 11 materials from **warm_drive** to **scratch**. They include the material first seen on the 244.86 ms frame of **two_colors**. All builds can still prepare missing materials during play.

**Checks before play.** The paired programs matched all 524 off-device image comparisons. Of 131 program pairs tested, 125 produced a nonempty image. Host and emulated ARM tests each exercised 24,000 pairing decisions. We also checked 200,011 ordered jobs on both architectures with the second worker enabled and again with it disabled. A separate check used distinct buffers for 200,011 jobs per architecture.

| Trial | Preparation s | New materials in tank fight | Vertex checks |
| --- | ---: | ---: | ---: |
| scratch | 7.378 | 0 | 244,741 |
| reuse_queue | 7.371 | 0 | 234,469 |
| sample_ranges | 7.592 | 0 | 255,160 |
| two_colors | 13.658 | 1 | 235,304 |
| burst_states | 7.627 | 0 | 238,951 |
| burst_scratch | 7.610 | 0 | 226,881 |
| scratch_states | 7.595 | 1 | 243,683 |
| scratch_ranges | 7.536 | 1 | 251,166 |
| worker_load | 7.624 | 0 | 243,078 |
| warm_scratch | 8.935 | 0 | 248,154 |

Vertex checks count samples verified against the original calculation through each worker's last complete report, including loading. The comparison below uses the smallest sample count at each draw count shared by all 13 runs. The total weight is 323 frames. Draw counts cannot account for changes in the camera, enemy behavior or effects.

| Trial | Interval ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| combat_streams | 39.98 | 33.32 | 0.84 | 5.33 | 82.1% |
| both_inputs | 39.53 | 32.17 | 1.03 | 5.86 | 79.3% |
| release_queue | 38.85 | 32.55 | 0.75 | 5.03 | 76.2% |
| scratch | 38.89 | 29.55 | 2.57 | 6.50 | 80.9% |
| reuse_queue | 39.13 | 31.79 | 1.10 | 5.91 | 75.5% |
| sample_ranges | 38.97 | 32.22 | 0.64 | 5.54 | 80.0% |
| two_colors | 41.28 | 33.44 | 1.42 | 5.91 | 87.2% |
| burst_states | 39.59 | 32.24 | 1.14 | 5.53 | 82.0% |
| burst_scratch | 40.15 | 30.15 | 3.26 | 6.54 | 87.9% |
| scratch_states | 39.02 | 28.32 | 3.46 | 7.27 | 82.2% |
| scratch_ranges | 39.02 | 28.77 | 3.26 | 6.93 | 81.5% |
| worker_load | 40.64 | 29.68 | 4.06 | 6.63 | 87.3% |
| warm_scratch | 40.04 | 29.86 | 2.87 | 7.26 | 85.9% |

The second worker received 144,320 of 2,555,904 jobs and 35,765,865 of 225,628,273 vertices in **burst_states**. These cumulative counts include startup and end at the last complete report.

The second worker received 118,108 of 2,949,120 jobs and 28,038,410 of 244,253,571 vertices in **burst_scratch**. These cumulative counts include startup and end at the last complete report.

The second worker received 358,917 of 2,883,584 jobs and 71,488,310 of 236,433,642 vertices in **worker_load**. These cumulative counts include startup and end at the last complete report.

In **two_colors**, 135,466 pairs shared a submission across 1,565,054 draws in 36,864 batches inspected through the last report. Of the 135,466 eligible pairs, 0 had insufficient buffer space.

**A second worker slowed the longer fight.** With one worker, **scratch** averaged 28.58 fps. Adding a second worker raised the approach average from 23.41 to 25.12 fps in **burst_scratch**, but the full fight averaged 27.06 fps. The more aggressive **worker_load** policy averaged 25.58 fps. Enemy fire and the number of objects in view vary between runs. In **burst_states** the player died and the checkpoint reloaded. Its approach includes both attempts. We excluded the reload and measured the two sections separately.

**The same material appeared on three long frames.** The longest intervals in **two_colors**, **scratch_states** and **scratch_ranges** were 244.86, 211.79 and 184.99 ms. Each included the first compilation of the same material in that run. **warm_scratch** prepared it before play. No additional material compiled in the measured fight. The longest frame took 124.55 ms and 3,643 of 4,499 exceeded 1/30 second. **scratch** also encountered no new material during its own fight, so that pair alone cannot establish the gain from preparation.

Run `python tools/cairo_load.py --section tank combat_streams both_inputs release_queue scratch reuse_queue sample_ranges two_colors burst_states burst_scratch scratch_states scratch_ranges worker_load warm_scratch` to reproduce the weighted comparison.

#### How much do preparation and queue changes save in Metropolis?

Each December 25 test started with the **combat_streams** decoder at 480×360. These are independent changes. They retain the same route, controller inputs, effects and audio settings.

- **both_inputs** checks pixel state before constructing a new record. Both immediate draws and draws sent to the transform worker can use the same immutable record for up to 255 more draws. An ARM test alternated the two paths for 150,000 operations, including cancellations and queue wraparound. A deliberately injected difference disabled reuse.
- **warm_drive** prepares 11 additional materials from earlier play, including the one first seen during a 212.22 ms frame in **direct_bytes**.
- **release_queue** publishes each complete command immediately. The producer takes the queue lock every six commands to check progress. Copies, waits, queries and presents still trigger immediate notifications. Host and ARM tests covered full queues and counter wraparound.
- **shader_colors** converts only the constant colors a shader reads. An unfamiliar layout or dynamic index keeps the full set. We verified the selection against all 163 shader pairs from the test capture on emulated ARM. The device also compares samples to a full conversion with inactive slots cleared.

The [counters](docs/drive-counters.csv) include startup and end at the last complete report. A record can contain 18 constant colors. We count reused records and skipped colors separately.

| Trial | Attempts | Reused records | Skipped colors | Checks | Differences |
| --- | ---: | ---: | ---: | ---: | ---: |
| both_inputs | 6,619,136 | 2,427,119 | — | 45,987 | 0 |
| shader_colors | 3,932,160 | — | 55,925,806 | 16,380 | 0 |

| Trial | Materials prepared | Preparation s | New in tank fight | Vertex checks |
| --- | ---: | ---: | ---: | ---: |
| both_inputs | 84 | 7.427 | 0 | 232,714 |
| warm_drive | 95 | 8.820 | 0 | 236,348 |
| release_queue | 84 | 7.366 | 0 | 226,900 |
| shader_colors | 84 | 7.395 | 0 | 244,774 |

The table below weights identical draw counts equally across all six runs. The common weight is 536 frames. This accounts for differences in draw count. Enemy behavior, camera position and effects can still vary. The approach is part of the tank fight.

| Trial | Interval ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| combat_streams | 40.07 | 33.74 | 0.83 | 4.96 | 84.2% |
| direct_inputs | 38.74 | 32.94 | 0.52 | 4.50 | 76.9% |
| both_inputs | 38.57 | 31.71 | 0.87 | 5.51 | 75.9% |
| warm_drive | 39.89 | 33.77 | 0.69 | 4.62 | 82.9% |
| release_queue | 38.69 | 32.86 | 0.59 | 4.67 | 79.8% |
| shader_colors | 43.65 | 34.58 | 1.76 | 6.93 | 91.7% |

**warm_drive** prepared 95 materials in 8.820 seconds. Its longest combat frame was 99.68 ms. Other runs with the original 84 materials also avoided compilation during combat, so we cannot attribute the difference to advance preparation alone.

At matching draw counts **both_inputs** had the shortest interval at 38.57 ms, 1.50 ms below **combat_streams**. Its five-second low for the whole tank run was 19.67 fps. **release_queue** came within 0.12 ms of **both_inputs** in the matched comparison. The **reuse_queue** trial above tested both changes together.

**shader_colors** skipped 55,925,806 conversions. All 16,380 comparisons matched. The drive included two combat stretches separated by a checkpoint reload. We counted both stretches and excluded the reload. During the slowest five seconds, in the second stretch, the graphics thread waited 11.07 ms per frame for vertices. Across the two stretches, that wait averaged 4.87 ms.

All four experiments missed the 30 fps goal. The A500 tester build is unchanged. There is no public installer yet.

Run `python tools/cairo_load.py --section tank combat_streams direct_inputs both_inputs warm_drive release_queue shader_colors` to reproduce the comparison.

#### Does reusing pixel state help during the tank fight?

The December 25 trials below use the **combat_streams** decoder, 480×360 viewport and 84 prepared materials. They test draws that arrive with their vertices ready. The earlier **borrow** experiment tested draws sent to the transform worker.

- **direct_bytes** builds a pixel state record for each draw. A byte comparison lets it reuse a matching 2,956-byte record for up to 255 further draws. We checked sampled comparisons against a second byte comparison.
- **direct_inputs** checks the render and texture inputs before building the record. A matching draw can reuse the previous record for up to 31 successors. We rebuilt a sample in full to check the result. A mismatch disables reuse.

Both keep records in the queue until the graphics thread has finished reading them. ARM tests covered changes in the input bytes, queue wraparound and cancelled draws. We deliberately introduced a difference to verify that **direct_inputs** reverted to a full record.

The [counters](docs/immediate-state.csv) below run from launch to the last complete report, including menus. Vertex comparisons have a separate counter. The performance figures in the tables above cover driving and combat only.

| Trial | Attempts | Reused | Checks | Differences | Vertex checks |
| --- | ---: | ---: | ---: | ---: | ---: |
| direct_bytes | 3,801,088 | 3,258,193 | 66,000 | 0 | 218,421 |
| direct_inputs | 3,801,088 | 1,660,866 | 34,015 | 0 | 247,433 |

With equal weights at matching draw counts, the three tank runs have a common weight of 738 frames. The approach is part of the tank run. Counts alone do not match the camera, enemies or effects.

| Trial | Interval ms | Graphics CPU ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: |
| combat_streams | 39.92 | 33.62 | 4.92 | 83.2% |
| direct_bytes | 40.05 | 32.43 | 5.72 | 80.7% |
| direct_inputs | 38.74 | 32.79 | 4.63 | 77.1% |

At comparable draw counts, **direct_inputs** spent 1.18 ms less per frame than **combat_streams**. In the full run its slowest five seconds averaged 20.98 fps. During that window the graphics thread waited 9.07 ms per frame for vertices. Neither change held 30 fps.

**direct_bytes** includes two stretches separated by a checkpoint reload. The longest frame, 212.22 ms, coincided with a new material at interval 1,535 in the first stretch. The slowest five seconds came earlier. The **direct_inputs** trial ran continuously and introduced no new materials during the fight.

Run `python tools/cairo_load.py --section tank combat_streams direct_bytes direct_inputs` to compare the frame costs.

#### Which vertex formats matter in Metropolis?

On December 25 we tested three ways to prepare vertices on the RG CubeXX. In a separate diagnostic run, 26 complete samples inside the fight covered 132,205,225 vertices. Many used compressed positions. We kept the same 480×360 viewport, sound, detail settings and 84 prepared materials in all three timed drives. None held 30 fps.

- **float_streams** selects a decoder once per draw for three floating-point layouts. These were common early in the level.
- **combat_streams** recognizes 16 layouts including compressed positions, texture coordinates and packed normals. Unsupported layouts use the original path.
- **full_groups** adds a shortcut for writing a complete group of transformed vertices when the program writes all seven vectors and uses neither fog nor point size. Partial groups retain the earlier code.

The [selection counters](docs/stream-selection.csv) start at launch. The table below uses differences between the first and last counters inside each tank segment. This excludes partial samples at both ends. The last column counts the vertices compared with the reference during the entire run. All comparisons matched.

| Build | Frame range in test | Vertices in complete samples | Specialized vertices | Share | Checked vertices |
| --- | ---: | ---: | ---: | ---: | ---: |
| float_streams | 6,241–10,528 | 121,260,632 | 178,145 | 0.15% | 236,421 |
| combat_streams | 6,142–10,928 | 126,883,343 | 125,257,591 | 98.72% | 239,117 |
| full_groups | 6,293–7,360, 7,659–10,694 | 68,681,069 | 67,286,807 | 97.97% | 236,593 |

The two controls, **larger** and **repeat_table**, ran the same executable. Combat varies between drives. For this comparison we weighted each draw count by its smallest frequency across all five tank runs. The resulting distribution has a total weight of 324 and a mean of 249.33 draws per interval. All late frames remain in the full results above. The [frame counters](docs/tank-draws.csv) mark newly encountered materials, at interval 3,748 in **float_streams** and interval 202 in **full_groups**. CPU time, waits and frame duration can overlap.

The player in **full_groups** died on the bridge and reloaded the checkpoint. Both parts of the drive count toward the totals. The gap across the reload is excluded, and five-second windows start and end within the same segment. Draw counter rows number the retained intervals consecutively. The raw timings retain segment numbers.

**combat_streams** had the shortest weighted interval, 39.50 ms, compared with 41.11 and 40.91 ms for the controls. Only 324 intervals of common weight remained, and the wait for vertices was still 5.19 ms. This is a candidate for another drive. The 26.84 fps overall mean came from a lighter fight.

| Build | Frame ms | Graphics CPU ms | Queue wait ms | Vertex wait ms | Late at 30 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| larger | 41.11 | 34.46 | 0.73 | 5.13 | 83.6% |
| repeat_table | 40.91 | 34.08 | 0.75 | 5.48 | 86.3% |
| float_streams | 40.51 | 33.69 | 0.76 | 5.55 | 84.3% |
| combat_streams | 39.50 | 33.02 | 0.81 | 5.19 | 80.4% |
| full_groups | 40.88 | 33.90 | 1.05 | 5.35 | 83.8% |

To reproduce the comparison, run the following from the repository root.

~~~sh
python tools/cairo_load.py --section tank larger repeat_table float_streams combat_streams full_groups
~~~

On emulated ARM the 16-layout decoder matched 6,662,192 output words over 32,768 supported cases. A further 32,768 inputs used the fallback as expected. The output test compared 16,384 full and partial blocks, including clipping flags and untouched bytes. These checks cover the two code changes. The handheld measurements above determine how they affect play.

### Does lowering resolution help on the bridge?

On December 24 we repeated the drive on Normal with sound enabled. We used the tank position to compare the same lane on a shorter stretch of road. The [approach data](docs/bridge.csv) ends before the first barricade. Vehicle and enemy positions varied between runs.

| Test on the RG CubeXX | Intervals | Seconds | Mean fps | Lowest rolling 5 s |
| --- | ---: | ---: | ---: | ---: |
| 480×360 reference | 336 | 29.48 | 11.40 | 10.44 |
| 320×240, same executable | 375 | 31.86 | 11.77 | 10.62 |
| 480×360, compact vertex data | 337 | 30.16 | 11.17 | 10.11 |
| 480×360, 4×4 pixel transfers | 395 | 26.55 | 14.88 | 13.19 |
| 480×360, same pixel transfers repeated | 382 | 22.75 | 16.79 | 15.56 |
| 480×360, defer surface conversion until CPU use | 443 | 25.90 | 17.11 | 14.92 |
| 480×360, also spread texture checks across frames | 419 | 23.44 | 17.87 | 15.18 |

Reducing the pixel count by 56% softened the picture and gained only 0.37 fps in this comparison. The graphics thread spent 28.97 ms per frame waiting for commands at 480×360 and 30.76 ms at 320×240. A resolution change alone leaves too much of the frame time untouched to reach 30 fps here.

The compact layout reduced one GPU vertex buffer from 22.5 to 12 MiB. Road surfaces and bridge supports appeared black in the captures. We rejected this version despite passing the numeric conversion tests.

### Why switch to 4×4 pixel blocks?

A separate CPU profile found 1,971 of 1,977 samples on one worker in the pixel address calculation and row transfer routines during the approach. This fraction covers that worker alone. The new code uses ARM NEON to move 4×4 blocks between linear rows and the tiled memory layout. The original loop handles partial rectangles and unsupported sizes. The [standalone checker](TESTING.md#check-the-arm-pixel-conversion-without-game-files) verifies both directions using synthetic pixels.

The graphics thread waited for commands for 28.97 ms per frame on the original approach and 4.45 and 2.56 ms in the two runs with block transfers. The two runs used identical executables, settings, profiles and controls. The second run averaged fewer draw calls during the approach. Neither run held 30 fps.

Including the longer fight at the barricade, the first run averaged **20.19 fps** over 179.92 seconds and the repeat averaged **19.74 fps** over 175.34 seconds. The worst five-second rates for the full runs were 13.19 and 13.17 fps. The longest gaps were 517 and 323 ms. These are experimental builds.

### What caused the slowdown every 32 frames?

The renderer compared many cached textures on the same frame. Moving those checks to different frames removed a recurring spike in render-thread CPU time. The renderer still checks dirty pages and changes of address, palette or scope immediately. For a clean texture that misses its scheduled check while invisible, the next eligible use triggers the comparison.

Both runs below kept a 512×256 render surface on the GPU and deferred conversion until the CPU needed its contents. The first run recorded zero CPU reads or writes in the first 3,072 uses. The [full drive samples](docs/texture-checks.csv) include the render thread's own CPU time and the elapsed time between frame presentations. These measure different parts of the work.

| Check schedule | Render CPU on every 32nd frame | Render CPU on other frames | Full drive fps | Lowest rolling 5 s |
| --- | ---: | ---: | ---: | ---: |
| Together | 56.93 ms | 38.85 ms | 21.41 | 14.31 |
| Spread across 32 frames | 39.71 ms | 39.84 ms | 20.42 | 12.73 |

The second tank got past the first barricade and faced different traffic. Use the shorter approach above to compare the same road. The longer drives both missed the 33.33 ms frame budget. Neither experimental build is a stable 30 fps release.

### Newer source compatibility

The [December 24 e source](https://github.com/kirklandsig/halo2-decompiled/commit/8c36a7f29760b3cbfa7ae12dbe89bf9dc97e07eb) compiled and linked for ARM32 with 1,833 game and 83 platform units. The timing checks passed 1,638,400 cases and 100,000 continuous simulated frames. Gameplay on this revision still needs testing. The bridge numbers above use 6f2a777c.

The [December 24 f source](https://github.com/kirklandsig/halo2-decompiled/commit/aa9a0ca07d4117d1139dc63dccb48f477323b4fe) linked with 1,833 game and 86 platform units. The ARM build now calls the upstream timestamp routine for the console clock. It passed 131,072 synthetic timestamp checks and the same frame timing tests. This revision still needs a handheld gameplay test.

### How to read the outdoor measurements

The [outdoor frame times](docs/battles.csv) give the time between consecutive successful frame presentations in nanoseconds. Group rows by mission, game revision, section and segment. The interval numbers restart for each uninterrupted stretch with a live player in the test area. A return from the graphics API measures when the application finished presenting. Screen scanout can differ.

To calculate the mean, divide the number of intervals by their combined duration in seconds. For each starting frame we find the first frame at least five seconds later in the same segment and take the lowest resulting rate. We count an interval as late when its duration multiplied by 30 exceeds one second. Cairo uses a separate protocol with fixed five-second reports.

## Two ways to measure Cairo Station

The [longer route](https://github.com/kirklandsig/h700-ports/tree/main/halo2#full-route-comparison) measures scripted control across several scenes. It reaches the first Cairo Station encounter after the Armory. The average across that route includes quieter periods.

The [CSV](docs/cairo.csv) covers 76 checkpoint runs recorded December 23–24, 2026. Each starts a fresh process, reopens the same test profile and resumes the same checkpoint on Normal at tick 1,669. The player remains at the same position during the fight. Enemies, effects, animation and geometry can still differ.

The benchmark accepts a run only if the profile, campaign checkpoint, player, position, difficulty, internal resolution and control checks pass. We exclude the menu and loading. We include shader preparation and streaming that occur during the fight. We also check graphics errors and return to the handheld menu.

The r1635 ARM build uses the port's existing compression writer. The new upstream writer still calls two unfinished functions. The ARM build retains the newly matched cleanup routine and passed all 71 upstream compression checks under ARM emulation.

## Results from the checkpoint

| Upstream | Change tested | Resolution | Mean fps | Low–high | At least 30 fps | Simulation speed |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| b9154fb3 | Record material use | 480×360 | 23.30 | 13.88–30.95 | 1/12 | 96.64% |
| b9154fb3 | Prepare 66 materials at startup | 480×360 | 25.48 | 15.27–36.26 | 3/12 | 97.99% |
| 414993ee | Standard settings | 480×360 | 23.24 | 14.31–26.98 | 0/12 | 96.44% |
| 414993ee | NEON vertex decoding | 480×360 | 25.09 | 13.92–36.11 | 4/12 | 95.90% |
| 414993ee | Reduced resolution | 400×300 | 22.88 | 14.39–30.16 | 1/12 | 96.70% |
| 8a960420 | Standard settings | 480×360 | 22.93 | 14.25–31.77 | 1/12 | 96.49% |
| b9154fb3 | Prepare 66 materials, repeat | 480×360 | 27.33 | 16.78–38.09 | 4/12 | 98.65% |
| 8a960420 | Track CPU use by thread | 480×360 | 24.96 | 14.10–37.29 | 2/12 | 96.37% |
| 8a960420 | Group quad conversion | 480×360 | 21.59 | 13.91–24.97 | 0/12 | 96.06% |
| 2d71afe1 | Standard settings | 480×360 | 25.79 | 13.64–36.09 | 3/12 | 96.77% |
| 1be8096b | Standard settings | 480×360 | 24.07 | 14.42–33.88 | 2/12 | 96.71% |
| 1be8096b | Two transform workers | 480×360 | 26.43 | 13.98–35.73 | 3/12 | 96.95% |
| 1be8096b | Prepare 66 materials | 480×360 | 26.67 | 18.00–35.50 | 3/12 | 99.02% |
| 1be8096b | Two workers and 66 prepared materials | 480×360 | 26.58 | 17.55–36.10 | 3/12 | 98.85% |
| 1be8096b | Prepare materials and reuse GL bindings | 480×360 | 24.79 | 17.03–34.23 | 2/12 | 98.53% |
| 1be8096b | Two workers, prepared materials and reused GL bindings | 480×360 | 26.59 | 16.98–36.29 | 3/12 | 98.81% |
| bc3e09e8 | Prepare 66 materials | 480×360 | 25.12 | 16.25–28.40 | 0/12 | 98.87% |
| bc3e09e8 | Prepared materials and code in profile order | 480×360 | 27.10 | 17.57–36.98 | 3/12 | 98.85% |
| bc3e09e8 | Prepared materials and GL state reuse | 480×360 | 27.36 | 17.03–37.59 | 4/12 | 98.84% |
| bc3e09e8 | Prepared materials, GL state and bindings reused | 480×360 | 26.27 | 17.10–36.37 | 3/12 | 98.67% |
| bc3e09e8 | Prepared materials and Thumb-2 code | 480×360 | 27.38 | 17.97–37.05 | 4/12 | 98.73% |
| bc3e09e8 | Prepared materials and Thumb-2 in profile order | 480×360 | 25.29 | 17.13–33.83 | 2/12 | 98.92% |
| 6e8a4079 | Prepared materials and GL state reuse | 480×360 | 26.33 | 16.88–35.65 | 3/12 | 98.80% |
| bc3e09e8 | Prepared materials and aligned vertex copies | 480×360 | 27.43 | 17.14–36.49 | 4/12 | 98.95% |
| 41dab3bc | Prepared materials and GL state reuse | 480×360 | 27.13 | 17.29–37.49 | 4/12 | 99.03% |
| 41dab3bc | GL state reuse, Thumb-2 and aligned vertex copies | 480×360 | 26.63 | 18.34–36.08 | 3/12 | 98.88% |
| 6c4b0486 | Prepared materials and GL state reuse | 480×360 | 25.49 | 19.20–32.67 | 3/12 | 98.71% |
| 6c4b0486 | Player settings without visibility log | 480×360 | 27.13 | 19.28–36.15 | 3/12 | 98.84% |
| 41dab3bc | Check active texture levels | 480×360 | 26.13 | 17.29–34.60 | 3/12 | 98.42% |
| 41dab3bc | Separate position stream | 480×360 | 27.03 | 17.54–37.50 | 3/12 | 98.81% |
| 41dab3bc | 128-byte vertex layout | 480×360 | 24.84 | 17.08–33.58 | 3/12 | 98.41% |
| 6c4b0486 | Two-millisecond audio wakeups | 480×360 | 26.73 | 19.41–37.84 | 3/12 | 98.80% |
| 6c4b0486 | One-millisecond audio wakeups | 480×360 | 24.85 | 19.04–27.89 | 0/12 | 99.36% |
| 08ee375f | Prepared materials and GL state reuse | 480×360 | 26.35 | 18.58–36.97 | 2/12 | 98.96% |
| 1f1fa3f8 | Prepared materials and GL state reuse | 480×360 | 25.72 | 18.30–34.78 | 3/12 | 98.47% |
| 08ee375f | Reuse consecutive pixel state | 480×360 | 27.67 | 18.57–38.68 | 4/12 | 99.03% |
| 1f1fa3f8 | Write vertex attributes from ARM vector lanes | 480×360 | 27.09 | 17.57–36.89 | 4/12 | 98.93% |
| 1f1fa3f8 | Reuse consecutive pixel state | 480×360 | 25.32 | 18.59–35.36 | 3/12 | 98.40% |
| 1f1fa3f8 | Reuse pixel state and write vertex attributes from ARM vector lanes | 480×360 | 25.69 | 18.11–36.37 | 2/12 | 98.45% |
| 1f1fa3f8 | Measure audio waits and mixing costs | 480×360 | 26.80 | 17.96–36.74 | 3/12 | 98.90% |
| 1f1fa3f8 | Account for mixer work between wakes | 480×360 | 27.29 | 18.59–35.77 | 4/12 | 99.11% |
| 14f19f67 | Prepared materials and GL state reuse | 480×360 | 26.77 | 17.97–35.09 | 3/12 | 98.89% |
| 08ee375f | Poll busy textures once | 480×360 | 27.40 | 17.56–38.31 | 3/12 | 98.92% |
| 14f19f67 | Keep stereo filter coefficients in registers | 480×360 | 25.14 | 17.71–33.99 | 1/12 | 98.72% |
| 14f19f67 | Combine stereo filter and sound clock changes | 480×360 | 23.93 | 18.59–32.89 | 1/12 | 98.92% |
| 14f19f67 | Account for mixer work between wakes | 480×360 | 27.28 | 18.12–36.63 | 4/12 | 98.96% |
| 14f19f67 | Compute sample weights with a corrected reciprocal | 480×360 | 26.21 | 18.09–36.23 | 4/12 | 98.53% |
| 14f19f67 | Combine corrected weights, filter and clock changes | 480×360 | 25.34 | 16.90–33.78 | 3/12 | 98.91% |
| 14f19f67 | Check the render settings used by pixel programs | 480×360 | 25.84 | 16.37–35.37 | 2/12 | 98.71% |
| e127e3e7 | Updated upstream sound with mixer timing | 480×360 | 22.39 | 18.49–25.90 | 0/12 | 98.54% |
| e127e3e7 | Update sound and clear pixel descriptors with NEON | 480×360 | 25.48 | 19.15–34.18 | 2/12 | 99.08% |
| e127e3e7 | Assign four workers to separate cores without profiling | 480×360 | 25.52 | 20.78–35.00 | 2/12 | 98.90% |
| e127e3e7 | Time the updated sound engine and lock waits | 480×360 | 27.70 | 18.88–37.83 | 4/12 | 99.00% |
| e127e3e7 | Keep common transform data together and allocate separate space for large groups | 480×360 | 24.60 | 19.14–30.06 | 1/12 | 99.07% |
| 9891387f | Rebuild with the newly matched effect routine and the same mixer | 480×360 | 28.05 | 20.08–37.66 | 3/12 | 99.12% |
| 9891387f | Measure audio waits at a two-millisecond interval | 480×360 | 28.33 | 17.79–37.92 | 4/12 | 99.05% |
| 9891387f | Account for mixing time at a two-millisecond interval | 480×360 | 25.07 | 19.41–34.05 | 2/12 | 98.90% |
| 9891387f | Use exact integer arithmetic for audio sample positions | 480×360 | 27.83 | 19.19–38.15 | 3/12 | 99.13% |
| 9891387f | Inline calls across the most active game code | 480×360 | 26.13 | 20.07–34.32 | 2/12 | 98.94% |
| 14f19f67 | Share filter results on bit-identical channels | 480×360 | 26.91 | 19.98–35.58 | 3/12 | 99.07% |
| 14f19f67 | Keep two vertex programs per cache slot | 480×360 | 27.69 | 18.80–38.74 | 3/12 | 98.76% |
| 1f1fa3f8 | Inline game calls and combine both graphics changes | 480×360 | 26.72 | 16.88–37.20 | 3/12 | 98.58% |
| 08ee375f | Unroll the stereo mix loop | 480×360 | 23.60 | 17.27–32.97 | 2/12 | 98.59% |
| 14f19f67 | Compare pixel state and account for mixer work | 480×360 | 27.25 | 18.98–37.96 | 3/12 | 99.01% |
| 9891387f | Measure individual presents with integer audio indexing | 480×360 | 23.78 | 18.60–33.54 | 2/12 | 98.75% |
| 14f19f67 | Time individual presents with the earlier player settings | 480×360 | 25.60 | 18.88–32.48 | 1/12 | 99.07% |
| 9891387f | Reuse identical shader parameter ranges | 480×360 | 25.44 | 18.29–35.96 | 2/12 | 99.08% |
| 904cf741 | Rebuild the audio test on the r1644 game sources | 480×360 | 26.64 | 18.52–35.74 | 3/12 | 98.83% |
| 06131627 | Rebuild with the Linux object and cluster fixes | 480×360 | 28.16 | 20.08–38.10 | 3/12 | 99.29% |
| 06131627 | Keep the same render target for eligible visibility checks | 480×360 | 25.37 | 21.27–32.50 | 1/12 | 99.02% |
| 47ac2136 | Update the game code, save handling and math runtime | 480×360 | 25.99 | 20.12–32.19 | 3/12 | 99.09% |
| 47ac2136 | Time render work and waits separately | 480×360 | 27.83 | 20.73–36.93 | 3/12 | 99.26% |
| 47ac2136 | Time the same stages with one more material prepared | 480×360 | 27.57 | 19.70–35.90 | 4/12 | 99.16% |
| c6485f25 | Update the game code and handheld runtime | 480×360 | 24.12 | 20.03–32.16 | 1/12 | 99.16% |
| c6485f25 | Wake the render thread only when it is waiting | 480×360 | 28.81 | 21.68–37.84 | 4/12 | 98.86% |
| 803d34d0 | Update the game code with the same render queue | 480×360 | 26.69 | 17.42–34.90 | 4/12 | 98.98% |

Preparing materials took 5.82 seconds at launch. During the encounter, shader translation and compilation fell from about 0.82 seconds to 0.06 seconds. The prepared run drew about 9% fewer triangles per frame, so the change in mean fps cannot be attributed entirely to shader preparation.

A repeat on the same revision took 5.56 seconds to prepare 66 materials. One new material appeared in the fight. Its shader work took about 0.05 seconds across the measured minute. The run averaged 27.33 fps and 49,697 triangles per frame. The difference in scene complexity limits the comparison.

The two-worker experiment divides the existing 256 vertex tasks between two queues. A second thread helps during bursts. The renderer consumes every result in the original draw order. Each thread checks sampled vertices against the serial calculation.

At 400×300 the scene contains 31% fewer pixels. The test gained no speed with similar geometry. The standard test resolution remains 480×360. Each row is a single run. The lows and highs are interval averages. A short stutter can be worse.

### Does a second worker improve combat speed?

The first pair used on-demand shader compilation. Both workers together matched the reference calculation on all 174,651 sampled vertices. The second run drew fewer triangles. The table includes that difference because combat varies even from the same save.

| r1635 setup | Workers | Mean fps | Slowest interval | Triangles per frame | Game clock |
| --- | ---: | ---: | ---: | ---: | ---: |
| On demand | 1 | 24.07 | 14.42 | 59,944 | 96.71% |
| On demand | 2 | 26.43 | 13.98 | 52,064 | 96.95% |
| 66 materials prepared | 1 | 26.67 | 18.00 | 54,256 | 99.02% |
| 66 materials prepared | 2 | 26.58 | 17.55 | 51,940 | 98.85% |
| Prepared, GL bindings reused | 1 | 24.79 | 17.03 | 56,230 | 98.53% |
| Prepared, GL bindings reused | 2 | 26.59 | 16.98 | 51,980 | 98.81% |

A higher mean can coexist with a slower worst interval. A single pair cannot establish how much of the difference comes from the worker count.

With materials ready, one worker averaged 26.67 fps and two averaged 26.58 fps. Each reached 30 fps in three of the twelve intervals. Together the two workers matched the reference for all 172,458 sampled vertices. The repeat gives no clear performance advantage to the second worker.

The next pair reused shader programs, textures and sampler bindings across batches. With two workers, the two runs drew almost the same number of triangles per frame (51,940 and 51,980). The difference was 0.01 fps, and the slowest interval fell from 17.55 to 16.98 fps. Those results give no clear reason to enable binding reuse by default.

### Does grouping the most used functions help?

The r1636 builds used upstream revision `bc3e09e8b9c0d5a02f10a65ee542205dd97149c1` and prepared 66 materials. In the second build, 966 functions were ordered by the number of samples per 64 bytes of code in an earlier profile. They occupied 249 pages of 4 KiB each, down from 620. The first 100 functions in that order fit on 21 pages, down from 83.

The reordered build averaged 27.10 fps, compared with 25.12 fps in the first run. It also drew 50,302 triangles per frame, compared with 57,235. That drop in workload makes the speed difference inconclusive. Only three of its twelve intervals reached 30 fps.

### Can the renderer skip repeated graphics settings?

The renderer can carry the depth, stencil, blend and clipping settings into the next batch until a clear or a presentation resets them. The previous settings were available for comparison at the start of 51,333 of the first 65,536 batches. The fight averaged **27.36 fps**, with 52,075 triangles per frame. Its slowest interval averaged 17.03 fps. Four of twelve intervals reached 30.

Reusing shader and texture bindings as well averaged 26.27 fps and 53,515 triangles per frame. The extra reuse did not improve this run. Both tests used r1636 at 480×360 with 66 materials prepared before gameplay.

### Does smaller ARM code help on the H700?

The Thumb-2 build recompiles 24 frequently sampled game files. The code in those files shrank from 433,029 to 331,095 bytes. Both builds used r1636, the same graphics settings and the same 66 prepared materials.

The first run averaged **27.38 fps** with 49,823 triangles per frame. Its slowest interval averaged 17.97 fps. Grouping the most frequently used functions as well gave 25.29 fps with 54,715 triangles per frame. Combat varied too much between runs to attribute the difference to the code layout.

## How does the newer Halo 2 game code run on the CubeXX?

The r1637 test averaged **27.13 fps** during the Cairo firefight. Its five-second intervals ranged from 17.29 to 37.49 fps and the simulation ran at 99.03% speed. Four of twelve intervals reached 30 fps.

These tests paired game code from `6e8a4079ed18a08ff7db0a6ed1ed7821905637e1` and `41dab3bcdab4b791e37f77eb435f0c016f2ac72e` with the same handheld platform and OpenGL ES renderer. Both prepared materials and reused graphics state. The first averaged 26.33 fps with 52,646 triangles per frame. The second drew 51,285 triangles per frame. Changes in combat workload make the difference in frame rate hard to attribute to the revision alone.

A separate r1636 build used aligned vertex copies and averaged 27.43 fps, with a low of 17.14 fps. The difference from the Thumb-2 run is too small to conclude that one approach is faster.

On r1637, combining Thumb-2 and aligned copies averaged 26.63 fps. The slowest interval reached 18.34 fps. This run drew 52,524 triangles per frame. Three of twelve intervals reached 30 fps.

## How did r1639 change Cairo Station performance?

The first r1639 run averaged 25.49 fps, with a low of 19.20 fps. It drew 59,729 triangles per frame. The comparable r1637 run drew 51,285. Combat varied even with the same save and controller input, so these two runs cannot isolate the effect of a code change.

[Revision r1639](https://github.com/kirklandsig/halo2-decompiled/commit/6c4b04865010a6df3a71f4a29cfad860692865b1) matched one more game function. The new match handles a character stepping along a path. The CubeXX test retains the handheld renderer and stereo audio.

With the visibility log disabled, the same executable averaged 27.13 fps and the slowest interval averaged 19.28 fps. The renderer still ran the visibility checks. This run drew 54,217 triangles per frame, which makes it hard to isolate the effect of logging. 3 of 12 intervals reached 30 fps.

## Did changing the vertex layout improve the first firefight?

The split layout averaged 27.03 fps. Padding each vertex to 128 bytes averaged 24.84 fps. Both runs reached 30 fps in three of twelve intervals. The padded run drew about 12% more triangles per frame, so the runs leave the effect of padding unresolved.

The active texture level test compared 9,696 decisions against a check of the entire texture state. Every sampled result agreed. Its slowest interval still averaged 17.29 fps.

## What changed in Halo 2 revision r1640?

[The vehicle update](https://github.com/kirklandsig/halo2-decompiled/commit/08ee375f6e82be3449d2286def73cc5e18f360eb) brought the project to 11,322 matches out of 11,326 game functions. The handheld build kept the graphics and audio settings from the first r1639 run. The Cairo firefight averaged **26.35 fps**, with five-second intervals from 18.58 to 36.97 fps. 2 of 12 intervals reached 30 fps.

## Does the looping sound update change Halo 2 performance on RG CubeXX?

[Revision r1641](https://github.com/kirklandsig/halo2-decompiled/commit/1f1fa3f84914828a3c0675bc36ad4967f9b43994) matched the game function that starts, updates and stops looping sounds. This brought the upstream count to 11,323 of 11,326 game functions.

The experimental r1641 build averaged 25.72 fps over 60.3 seconds in the first Cairo Station firefight on RG CubeXX with visibility logging enabled. Five-second intervals ranged from 18.30 to 34.78 fps. The game reached 30 fps in 3 of 12 intervals. Revision r1640 averaged 26.35 fps with the same rendering and audio settings. Enemy behavior and draw counts vary between runs, so one comparison cannot establish a speedup.

## Does sharing pixel state help on the Mali-G31?

On r1640, the build that reused identical pixel state between consecutive draws averaged **27.67 fps**. The reference build averaged 26.35 fps. The two runs drew 50,767 and 53,658 triangles per frame respectively, so the 1.32 fps gap includes a change in workload.

The last counter report showed 301,213 matches in 917,504 requests. The renderer rebuilt 6,417 matches to compare them with the original path. All checks passed, leaving 294,796 avoided rebuilds across the session. The slowest five seconds of combat averaged 18.57 fps.

## Do the two rendering changes help together on r1641?

Each row covers a separate run of the first Cairo Station firefight from the same save on the RG CubeXX. All four use 480×360 rendering, stereo audio and the same scene visibility logging. The reference already reuses graphics settings between batches. The pixel state experiment also lets consecutive draws share an identical description of the textures and shader.

| Change from the reference | Mean fps | Slowest 5 s | Intervals at 30+ fps | Triangles per frame |
| --- | ---: | ---: | ---: | ---: |
| Reference | 25.72 | 18.30 | 3 of 12 | 55,368 |
| Share pixel state | 25.32 | 18.59 | 3 of 12 | 59,085 |
| Write vertex attributes with ARM NEON | 27.09 | 17.57 | 4 of 12 | 51,780 |
| Both changes | 25.69 | 18.11 | 2 of 12 | 55,133 |

The NEON run averaged 1.37 fps more than the reference, but its slowest interval was 0.73 fps lower. Sharing pixel state alone avoided 312,460 rebuilds after 6,556 checks. That run drew more triangles per frame and averaged 0.40 fps less than the reference. These are single runs with different workloads. The avoided work is measurable, and the effect on frame rate still needs repeat testing.

## When does audio slow down Halo 2 on the RG CubeXX?

One instrumented r1641 run measured the time the game thread spent waiting for audio and mixing sound. In the early part of the fight, the thread spent about 6.5% of elapsed time waiting and 11.1% mixing, including callbacks. Late in the fight, those shares fell to 1.8% and 3.2%. These are wall-clock measurements. A thread can be interrupted during a timed call.

A separate test counted the previous mix toward the next three-millisecond audio interval. That run averaged 27.29 fps with a low of 18.59 fps. The simulation ran at 99.11% speed, and four of twelve intervals reached 30 fps. Both builds kept stereo audio. An extended listening test is still needed.

## What changed in Halo 2 revision r1642?

[Revision r1642](https://github.com/kirklandsig/halo2-decompiled/commit/14f19f67a77b11dd5900c2b159d84252f0a4945c) matched the function that calculates force and torque for hovering vehicles. That brings the upstream count to 11,324 of 11,326 game functions. The handheld test paired the new game code with the same graphics and audio settings used for the r1641 reference.

The experimental r1642 build averaged 26.77 fps over 60.2 seconds in the first Cairo Station firefight on RG CubeXX with visibility logging enabled. Five-second intervals ranged from 17.97 to 35.09 fps. The game reached 30 fps in 3 of 12 intervals. The r1641 reference averaged 25.72 fps. This indoor firefight tests whether the opening still runs after the update. It does not test vehicle handling.

## Does changing the Halo 2 audio clock improve Cairo Station performance?

Each test loaded the same checkpoint in a fresh process on the RG CubeXX. All four used 480×360 rendering, 48 kHz stereo audio and the same controller sequence. The timing change counts mixing work toward the three-millisecond interval between audio updates. The filter change keeps its coefficients and history in local variables for each block.

| r1642 audio test | Mean fps | Slowest 5 s | Intervals at 30+ fps | Game clock | Triangles per frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference | 26.77 | 17.97 | 3 of 12 | 98.89% | 55,905 |
| Filter only | 25.14 | 17.71 | 1 of 12 | 98.72% | 55,938 |
| Filter and timing | 23.93 | 18.59 | 1 of 12 | 98.92% | 59,560 |
| Timing only | 27.28 | 18.12 | 4 of 12 | 98.96% | 54,057 |

The filter passed a separate comparison covering 12,875,551 stereo frames. During gameplay, the filter alone averaged 1.63 fps less than the reference with almost the same triangle count. The combined run drew about 6.5% more triangles per frame than the reference. One run per setting leaves the effect of the timing change uncertain.

## How does the updated Halo 2 sound engine run on the RG CubeXX?

The [upstream sound update](https://github.com/kirklandsig/halo2-decompiled/commit/e127e3e7ac1a9252a2407f861d2f0dd6b854ed71) measures pitch relative to the 48 kHz output clock. This test kept the r1642 game code, graphics and mixer timing. It rebuilt all 21 sound components together, including the newer room returns, bass processing and gain control. The result measures the full audio update.

The Cairo Station checkpoint averaged **22.39 fps** with a low of **18.49 fps** over five seconds. None of the 12 intervals reached 30 fps. The game clock ran at 98.54% of real time. The earlier timing-only comparison averaged 27.28 fps. The new run drew about 17% more triangles per frame (63,510 compared with 54,057). These single runs cannot isolate the cost of audio processing.

Separately, an ARM test made 387,009 pitch comparisons with the upstream mixer and verified the starting rates for nine source formats. Those checks cover the calculations. They cannot establish whether the audio is free of clicks during combat.

## Does assigning each Halo 2 thread its own CPU core help?

On the RG CubeXX, the two Cairo Station runs differed by **0.04 fps**. Each met 30 fps in only two of twelve intervals. One comparison gives little evidence that fixing the game, graphics, vertex transform and audio threads to four separate cores helps here.

The tests below used the same checkpoint, 480×360 image and 48 kHz stereo output. All four used the updated sound code and the same ARM routine for clearing pixel settings. Enemy activity and the number of triangles varied between runs.

| Change from the reference | Mean fps | Slowest 5 s | Intervals at 30+ fps | Triangles per frame |
| --- | ---: | ---: | ---: | ---: |
| Reference | 25.48 | 19.15 | 2 of 12 | 59,018 |
| Assign each thread its own core | 25.52 | 20.78 | 2 of 12 | 57,195 |
| Measure audio waits | 27.70 | 18.88 | 4 of 12 | 50,126 |
| Store common vertex data together | 24.60 | 19.14 | 1 of 12 | 58,799 |

The run with audio measurements also drew the fewest triangles. Its 27.70 fps average cannot establish a speedup from adding timers. The game thread spent 4.25% of the measured fight waiting for audio access, rising to 6.25% in the opening section. The compact vertex queue agreed with the reference on all 104,005 sampled vertices but reached 30 fps in just one interval.

## How does Halo 2 revision r1643 run on the Anbernic RG CubeXX?

The r1643 test on the RG CubeXX averaged 28.05 fps over 60.2 seconds of the first Cairo Station firefight. The slowest five seconds averaged 20.08 fps. The game reached 30 fps in 3 of 12 intervals.

[Revision r1643](https://github.com/kirklandsig/halo2-decompiled/commit/9891387f122882ce01d2264667c7ec98e9ef5d30) recorded **11,325 of 11,326** game functions matching the original build. The new match handles game effects. That count measures progress on the original code. Testing the ARM port still requires checking actual gameplay and frame timing on the handheld.

This test kept the same graphics and sound settings as the 25.48 fps reference above. It drew about 50,134 triangles per frame compared with 59,018 in that reference, so the higher average cannot be attributed to the new match alone. It measures a firefight from a fixed checkpoint with the player in one location. It cannot establish performance over a full mission.

## Does Halo 2 hold 30 fps through the first Cairo fight?

The RG CubeXX test at revision 47ac2136 (warm-extra) averaged 27.57 fps in the first Cairo Station fight at 480×360. Its slowest five-second interval averaged 19.70 fps. 792 of 1,661 measured intervals between successful presents exceeded the 33.33 ms budget for 30 fps. This checkpoint still has visible timing variation.

The render thread records a monotonic timestamp after each successful buffer swap. We count each gap above 1/30 second using the original nanosecond values. A late return can indicate a stall or uneven buffering. These numbers describe when the application finishes each swap. The display can scan out on a different schedule.

| Revision | CSV variant | Gaps | Median ms | 99th percentile ms | Over 1/30 s | Over 50 ms | Lowest fps across 30 frames |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `9891387f` | `audio-present` | 1,433 | 39.8 | 74.6 | 1,059 | 336 | 16.21 |
| `14f19f67` | `player-present` | 1,541 | 36.0 | 71.8 | 1,042 | 204 | 16.02 |
| `9891387f` | `uniform-range` | 1,532 | 36.2 | 71.4 | 1,003 | 262 | 17.11 |
| `904cf741` | `object-update` | 1,606 | 34.6 | 74.0 | 906 | 235 | 15.69 |
| `06131627` | `linux-merge` | 1,695 | 33.2 | 70.4 | 819 | 162 | 15.89 |
| `06131627` | `depth-probes` | 1,530 | 37.3 | 68.8 | 1,165 | 172 | 18.67 |
| `47ac2136` | `save-update` | 1,565 | 35.5 | 70.4 | 1,002 | 198 | 17.79 |
| `47ac2136` | `render-timing` | 1,676 | 33.4 | 70.4 | 850 | 160 | 16.69 |
| `47ac2136` | `warm-extra` | 1,661 | 33.0 | 69.6 | 792 | 194 | 17.78 |
| `c6485f25` | `runtime` | 1,454 | 38.9 | 77.6 | 1,105 | 288 | 16.59 |
| `c6485f25` | `queue-wake` | 1,736 | 32.6 | 68.0 | 788 | 143 | 18.18 |
| `803d34d0` | `queue-wake` | 1,609 | 34.1 | 76.6 | 880 | 236 | 16.77 |

The last column uses every consecutive group of 30 gaps. Each test loads the same save. Combat can unfold differently, so a change in one run does not establish a speedup. The CSV contains the five-second summaries. The table above uses the finer timings captured during those same intervals.

### What changed after the decompilation was completed?

[Upstream reported](https://github.com/kirklandsig/halo2-decompiled/tree/444b9da36404797d4d2609d4f669da7fb79f1238) matches for all 11,326 game functions and 1,436 Havok functions. The H700 port still needs its own testing for ARM memory alignment, rendering, sound and frame pacing.

We tested the render queue twice with game code from [c6485f25](https://github.com/kirklandsig/halo2-decompiled/commit/c6485f2591fa16f351868378b58a6ca5ae949684). The second build signaled the render thread only when it was waiting. Mean frame rate rose from 24.12 to 28.81 fps, but the second run also drew fewer triangles per frame, 45,837 versus 60,229. Its worst frame gap was 395 ms. The two runs cannot isolate the effect of the queue change.

The [803d34d0](https://github.com/kirklandsig/halo2-decompiled/commit/803d34d0756816386a291d95fa381cc50b674ed0) test used the newer game code with the same handheld runtime and OpenGL ES renderer. The revision identifies the game source. The desktop graphics changes in the Windows test build were outside this comparison. Four of the twelve intervals reached 30 fps. The longest frame gap was 102 ms.

### Earlier save and game code checks

[Upstream r1644](https://github.com/kirklandsig/halo2-decompiled/commit/904cf7411b3854d9b10d364e997bd648609853fb) recorded 11,325 matched game functions out of 11,326. The [following Linux update](https://github.com/kirklandsig/halo2-decompiled/commit/06131627ac9c78c97fd66169bd728d43d76dcf03) also changes how the game handles an object with no cluster. This campaign test covers a single encounter. Multiplayer remains untested here. The [save update](https://github.com/kirklandsig/halo2-decompiled/commit/47ac2136341b0dd2418186868aae38de033c30be) passed 67 checks with isolated save files under ARM emulation, including 12 interruptions. The Cairo test loads an existing checkpoint. Finishing the campaign and recovery after a handheld power loss still need separate verification.

### Did preparing one more shader remove the hitch?

The two timing runs used the same renderer and save revision. With 66 materials prepared, one new material appeared in combat. With 67 prepared, none appeared in the measured minute. The longest gap between successful buffer swaps fell from 163.27 to 110.28 ms, but the number of gaps over 50 ms rose from 160 to 194. Geometry and effects varied between the runs. This pair shows that we can move the compilation out of combat. It does not establish a sustained speedup.

On the build with 67 prepared materials, the render thread waited an average of 5.96 ms for vertex work on frames over the 30 fps budget, compared with 0.46 ms on frames within budget. The final buffer swap averaged less than 0.4 ms in both groups. These measurements include diagnostic logging. Waiting for vertex work is one contributor to slow frames.

## Recalculate the numbers

Run `python3 tools/cairo.py` from the repository root. The script uses the Python standard library and reads only the published data. Run `python3 -B -m unittest discover -s tools` to verify the published means and check how it handles incomplete or invalid records.

The recorder selects complete reporting intervals between game ticks 2,000 and 3,950. Each row represents roughly five seconds. The tick columns identify the nearest preceding game observations, which arrive separately from frame reports. They are useful for locating a moment in the fight.

- `revision`, `variant` and `resolution` identify the upstream commit, the local test and its internal pixel dimensions.
- `frames` is the change in the presented frame counter. `fps` is the rate in that interval rounded to two decimals. Elapsed time is the sum of the twelve frame counts divided by their respective rates. The mean is total frames divided by that elapsed time.
- `draws_per_frame` and `triangles_per_frame` describe the renderer workload. Use frame counts as weights to compare geometry.
- `run_clock_percent` repeats the simulation speed for the whole run. It uses the change in game ticks divided by 30 times the corresponding wall time. A game clock near 100% can coincide with a low display rate.

The public data contains numeric summaries only. Game files and individual profiles remain local.
