# Testing Halo 2 on Anbernic H700 handhelds

[Send a test report](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/new?template=test-report.yml) · [Search existing reports](https://github.com/kirklandsig/halo-2-anbernic-h700/issues?q=is%3Aissue)

You can help with a PC alone. There is no public game download or complete build kit here. If you already have access to a test build and your own game data, you can also check the port on a handheld.

## Check the P1167 launcher

Use the [P1167 launcher package](https://github.com/kirklandsig/halo-2-anbernic-h700/releases/tag/p1167-launcher-20261230) only if the player, all required libraries and your own game data are already installed. The ZIP includes a README, scripts and file checks. It cannot supply the game or upgrade another player version.

With the handheld powered off, mount the card on your PC. Extract the ZIP to your computer. In the extracted folder, run `py -3 update.py E:\` on Windows or `python3 update.py /media/$USER/SHARE` on Linux. Substitute the correct SHARE drive or mount point. The default check leaves the card untouched. If the check succeeds and you want to apply its listed changes, rerun the same command with `--apply`. The updater backs up the old scripts under `h700-ports/halo2/launcher-backups`.

Eject the card safely, boot Knulli and open **Xbox → Halo 2**. Confirm that the controller works in Campaign and that **FN + Start** takes you back to the menu. Report P1167, your model, firmware and the last step that worked. Keep personal information and game files out of reports.

## Run the public checks on a PC

From the repository root, use Python 3.10 or newer. On Windows use `py -3` in place of `python3`.

```sh
python3 -B -m unittest discover -s halo2
python3 -B -m unittest discover -s tools
python3 -B tools/cairo.py
```

Both test suites should end with `OK`. The last command reads the [published CSV](docs/cairo.csv). It summarizes prior measurements and does not measure your computer. Check a row against [the results table](BENCHMARKS.md). Report a mismatch with the revision, variant, resolution and the two values. For a failing test, include the command, operating system, Python version and the short error message after removing personal details.

Small pull requests are welcome. Include the failing example using synthetic inputs, the fix and the commands you ran. Keep each change focused on a single problem.

The tools suite also checks [outdoor combat frame times](docs/battles.csv). Each row records the time in nanoseconds between two presentations. For a five-second comparison, keep each continuous segment separate. Joining two lives across a checkpoint can hide a slowdown.

## Check repeated shader data

The [uniform helper](support/uniform_rows.h) keeps a single copy of adjacent, identical shader data in a graphics batch. Run the [C11 test](support/check_uniform_rows.c) from the repository root on Linux. It uses synthetic bytes and requires no game files or graphics driver.

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror support/check_uniform_rows.c -o /tmp/h700-uniform-check
/tmp/h700-uniform-check
python3 tools/test_cairo_uploads.py
```

The C test checks 1,536 batches covering 587,830 draw ranges. Each row has a 1,024-byte stride. The driver can read the first 992 bytes. The test includes changes in the first byte, the last visible byte and the unused padding. It also checks that the helper stays within the supplied buffers.

The Python check matches [Cairo draw measurements](docs/cairo-draws.csv) to the [display intervals](docs/renderer-gaps.csv). It counts new materials between consecutive display returns and measures the change in the [upload counters](docs/cairo-uniforms.csv) inside the fight. Run `python3 docs/check_renderer.py` to recalculate the frame rates.

## Test texture conversion

Run the [block checks](support/check_blocks.c) on a little-endian Linux machine with a C11 compiler. The [decoder](support/blocks.h) accepts the compressed format number 1, 3 or 5, row pitch, dimensions and both buffer lengths. The tests cover transparency, interpolated colors, both DXT5 alpha modes, image edges and invalid inputs.

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror support/check_blocks.c -o /tmp/h700-blocks
/tmp/h700-blocks
python3 tools/test_texture_counters.py
```

On an ARM64 Linux machine, also run the [NEON checks](support/check_rgba8.c). Keep floating-point contraction disabled so the multiplication in the [converter](support/rgba8.h) rounds before the half-unit offset is added.

```sh
cc -std=c11 -O3 -ffp-contract=off -Wall -Wextra -Werror support/check_rgba8.c -o /tmp/h700-rgba
/tmp/h700-rgba
```

The expected result is 14,807,296 matching channels across 4,096 cases. Both programs use synthetic input. The [counter check](tools/test_texture_counters.py) reads the separately recorded device samples.

## Check vertex bounds and compare the Metropolis drive

The [vertex range helper](support/vertex_limit.h) finds the last usable element of a stream. The [test](support/check_vertex_limit.c) verifies that the element fits and that one more would cross the allocation boundary. It also checks zero stride, invalid widths and offsets above 4 GiB. You can run it on Linux without game files.

```sh
cc -std=c11 -O3 -Wall -Wextra -Werror support/check_vertex_limit.c -o /tmp/h700-vertex-limit
/tmp/h700-vertex-limit
python3 docs/check_renderer.py
python3 tools/cairo_load.py --section approach campaign early
python3 tools/cairo_load.py --section approach indices campaign
python3 tools/cairo_load.py --section approach campaign bounds completed
```

Each comparison weights draw counts that occurred in both drives. The average draw count should match across the two printed rows. Check the [unweighted results](BENCHMARKS.md#moving-approach) for each complete drive and its slowest five seconds. The full tank sample includes the approach, so keep the two sections separate.

## Check memory access after a graphics command finishes

The [standalone check](support/check_completed.c) runs one producer and one consumer over 1,500,000 synthetic commands on Linux. The producer can skip taking the lock for work it already observed as complete. Every read must still see the expected sequence number. The number of lock acquisitions varies with thread scheduling.

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -pthread support/check_completed.c -o /tmp/h700-completed
/tmp/h700-completed
```

The [hardware counters](docs/completion-checks.csv) are cumulative. Each row covers another 8,192 checks. Subtract two rows for the number of operations between them. The first column counts logged frame reports, so a producer event can precede the frame that eventually displays it.

## Test when the vertex worker wakes

The [experimental wake policy](support/transform_wake.h) starts a sleeping worker when four jobs are waiting or one new job has more than 512 vertices. This aims to give a large job a head start before the graphics thread needs it. The current player uses the four-job threshold and can also request a result directly.

Run the [standalone queue check](support/check_transform_wake.c) on Linux with a C11 compiler. It uses synthetic tasks and a POSIX queue.

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -pthread support/check_transform_wake.c -o /tmp/h700-wake-check
/tmp/h700-wake-check
```

Expect `Passed 393216 wake decisions and 500017 ordered tasks`. The first job has 512 vertices. The next has 513 and must wake the worker before the reader requests a result. The check covers the policy, ordering, queue reuse and shutdown. It cannot measure game performance. If the check fails, include the processor, compiler version and last line of output.

## Check the ARM pixel conversion without game files

The [NEON routine](tools/morton32/transfer.h) converts 32-bit pixels between rows and Morton order in 4×4 blocks. The [checker](tools/morton32/check.c) builds a reference image one pixel at a time. It compares each worker's output against the reference, converts the result back and checks the bytes outside the image.

On an ARM64 Linux development machine with NEON and a C compiler, run these commands from the repository root.

```sh
cc -std=c11 -O3 -Wall -Wextra -Werror tools/morton32/check.c -o /tmp/h700-morton-check
/tmp/h700-morton-check
```

On 32-bit ARM Linux with NEON, add `-mfpu=neon` to the compile command. On a PC you can cross-compile and run the checker under QEMU with a matching ARM sysroot. Keep assertions enabled.

Expect 1,060 comparisons covering 295,223,328 bytes. If a check fails, include the compiler version, flags, architecture and first failing assertion in your report. This checks pixel data. Use the [handheld measurements](BENCHMARKS.md) for frame rates.

## Choose a campaign mission

On a CubeXX with **P1167 or the A500 tester build** and your own game data, use a separate test profile. Starting another mission can replace the active checkpoint on that profile.

1. Create a test profile and open **Campaign → New Campaign → Select Level**.
2. Pick a mission. Press Up from **The Heretic** to jump to **The Great Journey**. Select it to open **Choose Difficulty**. You can back out here to check the menu without beginning a mission.
3. To play, choose a difficulty. Record the mission, difficulty, starting point and whether the game had just launched. Selecting a mission does not mark preceding missions as completed.

The fresh-profile hardware check reached difficulty selection for the last of 15 entries. Each mission still needs a play test with its map present. To check the Cairo Station boarding party, try starting from the Armory and, separately, loading the Cairo checkpoint after a restart. Report where motion or sound stopped, whether controls still worked, and whether the game recovered. Keep reports from the two routes separate.

### Enable or disable the tester list

The [menu helper](support/campaign_levels.c) defaults to the full list when `H2_TEST_LEVELS` is unset or exactly `1`. Set `H2_TEST_LEVELS=0` in the player environment before launch to restore normal progression. Other values, including an empty string, also use normal progression. This setting requires a build with the helper linked in.

For maintainers building the ARM player, compile the helper as C and declare `extern "C" int h700_test_levels(void)` on the C++ side. In the campaign list builder, call it once when building the solo list. If it returns true, skip only the comparison against the last unlocked mission. Keep the original checks for valid entries, the original selected mission, and all save and co-op handling. The routine reads the environment and logs the selected mode. It never opens profile files.

On Linux you can check the switch without game files from the repository root.

```sh
cc -std=c11 -Wall -Wextra -Werror support/campaign_levels.c support/check_campaign_levels.c -o /tmp/h700-level-check
/tmp/h700-level-check
```

The last line should read `Campaign settings passed`. This checks the environment setting. The menu and checkpoint checks need a handheld build.

## Try one check on a handheld

Use normal firmware settings. Leave clock and CPU governor settings alone. Note the model, firmware version, build ID and preset. Back up saves before testing and use a separate test profile. Stop if progress looks wrong or the device overheats.

On the RG CubeXX preview with Knulli, hold FN and press Start to return to the handheld menu. Wait for the menu to reappear before reopening the game. In the [updated save system](https://github.com/kirklandsig/halo2-decompiled/commit/47ac2136341b0dd2418186868aae38de033c30be), you may see `port~saves.room` beside the profile folders. Leave it in place. It reserves about 4 MB for saving if the card fills up.

| Check | What to try | What to report |
| --- | --- | --- |
| Controller and exit | Create a test profile. Choose it, quit normally, reopen the game and choose it again. | Wrong button prompts, missed presses, whether the profile persisted and whether the handheld menu returned. |
| Armory | Walk, turn slowly with the right stick and listen to dialogue. | Stick drift, reversed axes, missing sound, crackling or delay. Mention speakers or headphones. |
| Cairo Station | On Normal, play through the first fight for about a minute. Repeat from a checkpoint if possible. | Describe where you stood and what happened on screen at each hitch. Separate the approach from the checkpoint restart. |
| Delta Halo | On Normal, move past the landing rocks and face the troops by the water. | Note which way you faced, whether you were firing and whether effects or audio cut out. Time the approach and reloads separately. |
| Metropolis | On Normal, cross the opening bridge. | Say whether you were on foot or driving the Scorpion. Note which vehicles were in view at the slowest point and whether the delay repeated. |
| Progression | Play beyond the last point you verified. | Give the last successful checkpoint, the next objective and whether a restart reproduced the problem. |

A sentence about a visible pause is useful even without a counter. Include how often it happened, such as twice in three attempts. Specify whether the game had just launched or the scene had already run. Successful tests on another H700 model are useful too.

## Report a slowdown

The first goal is smooth 30 fps throughout gameplay. A 30 fps average can hide a long pause. If your build shows timing, include the measured duration, mean fps and slowest interval **with its length**. Mention any frames over 33.3 ms if you measured individual frame times. Keep simulation speed, frames drawn and frames displayed separate. Leave unknown figures blank. See [how the checkpoint test works](BENCHMARKS.md).

For example, a useful observation would be “Cairo Station, Normal, checkpoint restart. Audio continued while the picture froze briefly when I turned toward the first boarding party. Happened on two of three attempts. No frame counter.”

### Check for a sustained slowdown

If your H700 build writes `H2GPU` reports, copy `h700-ports/halo2/log.txt` to your PC before the next launch. Fully shut down the handheld before removing a card. Run the [local checker](tools/slowdown.py) from this repository with the path to your copy.

```sh
python3 -B tools/slowdown.py "log.txt"
```

The checker reads the log locally. It prints counts and timing numbers. It flags three or more consecutive reports below 5 fps after a report at 15 fps or higher. This skips slow startup reports. A counter reset or malformed GPU report starts the check over. If several runs qualify, it shows the longest by report count. The flags count reports with a nonzero bad material, error or software fallback counter.

A report can cover several frames. The GL number measures time spent in graphics calls, which can include waiting. A complete freeze can prevent the next report from being written. Please describe what you saw even if the checker finds no matching sequence. You can paste the short summary into your report and keep the log on your PC.

## Share the result

Search for the same issue first. Add a comment if your case matches, or [open a test report](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/new?template=test-report.yml) for one new finding. Include what you expected, what happened and the shortest steps to reproduce it.

Reports are public. Share only your observations, measurements and short redacted errors. Keep game files, binaries, maps, keys, saves, profiles, screenshots, full logs, serial numbers and personal paths off GitHub. See the [project scope](NOTICE.md).
