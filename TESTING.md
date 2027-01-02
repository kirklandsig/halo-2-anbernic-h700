# Testing Halo 2 on Anbernic H700 handhelds

[Send a test report](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/new?template=test-report.yml) · [Search existing reports](https://github.com/kirklandsig/halo-2-anbernic-h700/issues?q=is%3Aissue)

We have one RG CubeXX with Knulli. How the port does on an RG40XX H, RG35XX H, RG35XX Pro or RG34XX SP, or with another firmware, we only know when you tell us. A few sentences help, also when everything works.

Install it as the [front page](README.md) says. Leave the clocks as they are, and back up your saves before you change versions.

| Check | What to try | What to tell us |
| --- | --- | --- |
| First start | From the disc image to the main menu | How long it took. If it went back to the handheld's menu: what stood on the screen |
| Picture | The main menu, then any mission | Whether the picture is as large as the screen allows and has the right colors |
| Controls | Every button of the [table](README.md#controls) | What does something else, sticks that drift or are reversed |
| Sound | Speech, music and shots together, on the speakers and with headphones | Crackling, gaps or a delay |
| Speed | The boarding party on Cairo Station, the tank on the Metropolis bridge | Where it stutters, and whether it does so again at the same place |
| Saving | **Save and Quit**, leave the game, start it again, **Resume** | Whether you are back at your checkpoint |
| Leaving | The buttons for your launcher, in the middle of a mission | Whether the handheld's menu comes back, and how fast |
| The campaign | Play on from where you last were | Mission, place and what happened. Whether it happens again after **Revert to Last Checkpoint** |

Every start writes `log.txt` into the game's folder: the first 300 lines and the last 300. Lines that begin with `H2PACE` count the pictures that stayed on the screen too long. Copy the file before the next start, and quote only the lines that matter: reports are public. Leave game files, saves, serial numbers and personal folder names out.

## Report a slowdown

A speed of 30 fps on average can hide a long pause. So tell us how long a stutter was and how often it came, such as twice in three attempts, and whether the game had just started or the place had been played before. The first time a mission is played, the graphics driver may have to translate a few pixel programs that we have not met; they are kept, so the next time is smoother.

### Check for a sustained slowdown

The log has `H2GPU` reports. Copy `h700-ports/halo2/log.txt` to your PC before the next launch. Fully shut down the handheld before removing a card. Run the [local checker](tools/slowdown.py) from this repository with the path to your copy.

```sh
python3 -B tools/slowdown.py "log.txt"
```

The checker reads the log locally. It prints counts and timing numbers. It flags three or more consecutive reports below 5 fps after a report at 15 fps or higher. This skips slow startup reports. A counter reset or malformed GPU report starts the check over. If several runs qualify, it shows the longest by report count. The flags count reports with a nonzero bad material, error or software fallback counter.

A report can cover several frames. The GL number measures time spent in graphics calls, which can include waiting. A complete freeze can prevent the next report from being written. Please describe what you saw even if the checker finds no matching sequence. You can paste the short summary into your report and keep the log on your PC.

## Choose a campaign mission

**Campaign → New Campaign → Select Level** has every mission, also on a new profile. Starting another mission can replace the checkpoint of that profile: use a profile of its own for tests.

# Checks without the game

For developers: the experiments of December 2026 came with helpers and recorded numbers that can be checked on any PC.

## Run the public checks on a PC

From the repository root, use Python 3.10 or newer. On Windows use `py -3` in place of `python3`.

```sh
python3 -B -m unittest discover -s tools
python3 -B tools/cairo.py
```

The tests should end with `OK`. The last command reads the [published CSV](docs/cairo.csv). It summarizes prior measurements and does not measure your computer. Check a row against [the results table](BENCHMARKS.md). Report a mismatch with the revision, variant, resolution and the two values. For a failing test, include the command, operating system, Python version and the short error message after removing personal details.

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
