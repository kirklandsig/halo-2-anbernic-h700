# Halo 2 on the Allwinner H700: how this program is built

This tree builds a player for Halo 2 (Xbox, 2004) for handhelds with an Allwinner H700: 32-bit ARM code, pictures by the Mali GPU through OpenGL ES 3.1. It is based on [halo2-decompiled](https://github.com/kirklandsig/halo2-decompiled) and under the GPL (`LICENSE`, `licenses/`). The game itself is not here, and the build does not need it. The program reads `default.xbe` and `maps/` of the player's own disc.

## Building

On Ubuntu 24.04 (64-bit PC, also inside WSL):

    sudo apt install build-essential curl git patch python3 xz-utils
    # LLVM 22 from https://apt.llvm.org (noble, llvm-toolchain-noble-22)
    sudo apt install clang-22 lld-22 llvm-22 llvm-22-dev

    tools/upstream.sh      # halo2-decompiled at three commits        -> upstream/
    tools/thirdparty.sh    # SPIRV-Cross                              -> third_party/SPIRV-Cross/
    tools/root32.sh        # Debian 11's 32-bit headers and libraries -> root32/
    tools/ffmpeg.sh        # the music decoder                        -> out/libavcodec.so.58, out/libavutil.so.56
    ./build.sh             # the player                               -> out/halo2

`JOBS=n` sets the number of compilers at once. Everything fetched is pinned: git commits, and SHA-256 sums for the Debian packages and FFmpeg. The folders on the right are not in git. They take about 600 MB.

The compiler used is `1:22.1.8~++20260714014902+ca7933e47d3a-1~exp1~20260714135019.80`. With it the same sources give the same files, in any folder:

    a5b7875d09d77b8222c129c1699999cd33a2b8d1c37c564bebcc9c83dc334cd2  out/halo2
    20ceb00149abb873277f99c7a09303bc384117a7a7f3ec447ad2fd87b1c0a049  out/libavcodec.so.58
    1ee6bff6984e92dcae475fe86557c70a3b2f9f4bcd5c576f66d6ec182621bca9  out/libavutil.so.56

Another version of LLVM makes other code. The program then also makes its stored shader programs anew (`h2_texts` in `build.sh`).

## What is where

| Folder | What |
|---|---|
| `src/` | our own code: the device's thread (`device.c`), vertices (`draw.c`, `rows.c`, `vertex-code.c`), the picture's timing (`pace.c`), the GPU (`gl/`), the mixer's loops (`sound/`), what the port's files include (`port/`, among it how maps are read), what the game needs on ARM (`game/`) |
| `patches/` | our changes to halo2-decompiled, each with a line on what it is for |
| `tools/` | the scripts above; `tree.py` applies the patches; `game/` turns the game's C++ into ARM code; `test-vertex-code.sh` and `materials-list.c` belong to the vertex programs and materials (below); `compare.py` compares object files |
| `third_party/` | headers of EGL, OpenGL ES and xxHash |
| `licenses/` | the licenses of everything that is in the program or beside it |

**Three commits of halo2-decompiled** are used, because the program grew over several days: `cc5e616f` for the port (graphics, files, input, window), `c6485f25` for its sound, console, drives, saved files and player, `6f2a777c` for the game. They differ in hundreds of files, so one commit for all would be another program.

**The game's code** (1833 C++ files written for Microsoft's compiler and x86) takes four steps in `tools/game/build.py`: clang reads it with Microsoft's rules and x86's sizes and writes LLVM IR; `lower.py` replaces x86's calling conventions, inline assembler and SSE instructions, and limits the counts of shifts as x86 does; `layout.cpp` keeps x86's offsets in structures; clang makes ARM code of it.

**Odd addresses:** the game packs its data, and x86 reads a word at any address. ARM does too, but not with every instruction. `build.py` tells the compiler that nothing is aligned. What it missed all the same is done in the fault handler (`src/odd.c`), which then goes on behind the access; the log has a line with `H2ODD` for the first eight places.

## Objects, their sources, and the comparison

This tree was made from a working copy that linked about 95 object files of earlier builds. Each of them was compiled again from the sources here and compared with `tools/compare.py`: every function's instructions, and for every address in them what it points to. For that comparison the system files were the earlier ones too (Ubuntu 24.04, glibc 2.39). "Same" counts functions / named pieces of data. Flags are the names in `flags.sh`.

| Object in `out/obj` | Source | Patches | Flags | Same |
|---|---|---|---|---|
| `rows`, `vertex_code`, `vertex_splits` | `src/rows.c` and so on | | FAST | (f) |
| `draw`, `gl`, `device` | `src/draw.c`, `src/gl/h2-gpu.c`, `src/device.c` | | FAST, `-mthumb` | 427 / 738 (a, f) |
| `pace`, `framebuffer`, `diag`, `code_pages` | `src/pace.c`, `src/h2-framebuffer.c`, `src/h2-diag.c`, `src/code-pages.c` | | FAST | 24 / 47 |
| `clip` | `src/gl/h2-clip.c` | | FAST | 15 / 2 |
| `graphics_device`, `_memory`, `_visibility` | port | `port/06` | FAST, `-O2` | 62 / 44 |
| `graphics_pixel`, `_resources`, `_target` | port | `port/01`, `03` to `05` | FAST | 277 / 155 |
| `graphics_frames`, `_level`, `_push`, `_raster`, `_record`, `_shader`, `_shapes`, `_state`, `_time`, `_vulkan` | port | `port/01`, `02` | PORT | 391 / 543 |
| the units of `library/`, `link/`, `online/`, `runtime/`, `window/` | port | | PORT | 267 / 214 |
| `gamepad_script` | port | | PORT | (b) |
| `console`, `drives`, `paths`, `player`, `msvc_runtime` | sound | `sound/01` | PORT | 128 / 62 |
| `files` | sound | `sound/03` | FAST | (c) |
| `sound_buffer`, `_common`, `_deep`, `_device`, `_effects`, `_environment`, `_filter`, `_mixer`, `_modulation`, `_reverb`, `_routing`, `_samples`, `_stream`, `_voice_source` | sound | `sound/02` | FAST | 134 / 36 |
| `sound_alsa`, `_decoder`, `_host_output`, `_music`, `_music_linux`, `_output`, `_pulse` | sound | | FAST | 53 / 83 |
| `game/*.cpp` and `sound_restart` | game, `src/game/sound-restart.c` | `game/01` to `09` | `tools/game/build.py` | 14,504 / 4,602 (d) |
| `game/member_tables`, `start`, `online_offline` | port | | `tools/game/build.py` | 155 / 12 |
| `native`, `geometry`, `vectors`, `fault_stack` | `src/game/` | | PLAIN | 32 / 5 |
| `levels` | `src/game/levels.c` | | FAST | 1 / 0 |
| `gles_shader` | port's `graphics_shader.c` | `gles-shader` | PLAIN, `-O3` and three more | 37 / 3 |
| `cross` | `src/gl/h2-cross.cpp` | | CROSS | 24 / 0, the same file |
| `spirv_glsl`, `_cfg`, `_cross`, `_parser`, `_cross_parsed_ir` | SPIRV-Cross | | CROSS | 2376 / 217 (e) |

Nothing is missing. What differs from the earlier program:

- (a) Three functions name an include file that is now called `h2-slices.inc`, and six have a line number for a failed check.
- (b) The earlier program had a gamepad for our tests in this unit. It is left out.
- (c) Was the same, and was then changed: the two copies of the code for missions in memory are one file now, `src/port/map-pages.inc`. It also does the main menu's and the multiplayer maps, and works with a file the game has just created. Since then a map is not copied any more (below).
- (d) Two functions of the campaign's list of missions: the earlier program had them from a commit one day older. Two others only name their source file differently. After the comparison, log lines about saved files, which were ours, were taken out of six functions. Patches 10 to 12 are newer than the comparison.
- (e) 74 functions name their source file in the text of an assertion.
- (f) The vertex programs' code was compiled from C that a script wrote from the disc, and was the same as in the earlier program. Since then the handheld makes it (below), and `gl` has lines for its materials.
- A sampling profiler, a function for log lines that nothing calls any more, and an empty object (`link/stand_ins.cpp`) are left out.

**The release's system files are Debian 11's**, so that the program asks for no newer glibc than 2.30. Compared with the same sources on the earlier system files:

- The game's code is the same.
- `time_t` has 32 bits there. Functions that hold such times have smaller variables. No calculation with seconds is done in 32 bits.
- 47 functions call `stat` and its relatives through glibc 2.31's wrappers, read a number with `strtoul` instead of its newer name, or have the size of the signal stack as a constant.
- SPIRV-Cross is compiled with the C++ library of GCC 10 instead of 13. All 369 shaders' texts made from the 110 recorded materials with three settings are the same.

**Tried without a handheld**, with `qemu-arm-static`, Debian 11's libraries and the files of a disc:

- A first start without any files of the game's, up to the main menu.
- The code that `vertex-code.c` makes for all 356 programs of the disc, and for 14,700 random ones, against the interpreter, with random values, among them NaN, infinities and the largest numbers: the same results. (Only numbers below 1.2e-38 can make a difference: some of the processor's instructions take them for zero, others do not.)
- The GPU's parts of the 22 divided programs: the same text as from the scripts that wrote them before.
- The lines for 693 materials, read back from the disc: the same settings. On the handheld all 731 of the driver's programs made from them are the same, byte for byte.
- The maps in memory against plain files: ten runs of 3000 random reads, writes, resizes and reopenings each, the same content every time. A start with the files of an earlier run.
- The build from nothing in a new folder: the same three files.

## What saves work

What `src/gl/` and `src/draw.c` leave out for this processor and GPU, apart from the vertex programs (below):

- **Draws are joined.** Vertices are worked out on the processor, so draws with the same state can become one call. The walls of a level mostly differ in one thing, their baked light: a small palette texture each. `h2-gpu-light.inc` copies those into one large texture as they come into view, and every vertex carries the place of its light. Of some 450 calls in the busiest views about 100 are left.
- **Meshes are kept.** What the vertex programs read is packed once and used again as long as the game does not change it (`inc/h2-kept.inc`).
- **Passes are not broken up.** The GPU works tile by tile, and each change of the target costs it a pass. Clears are made part of the pass, small targets drawn side by side, and a target that is taken up again right away is not begun anew.
- **The pixel programs** divide only where a coordinate needs it.

## Counts

`counts.profdata` tells the compiler how often each part of the code runs in play: it makes fast what runs often, keeps the rest small, and `tools/order.py` has the linker put the busiest functions next to each other. (The processor spends up to a third of a thread's time waiting for code from memory.) The file has the names of functions, those of halo2-decompiled and of `src/`, a number that stands for each one's shape, and counts. It was recorded on an RG CubeXX in the main menu and in four missions: Cairo Station, Metropolis, Delta Halo, Gravemind.

A function that has changed since is compiled without its counts. To record anew:

    COUNT=1 ./build.sh counting              # out/counting: counts, and is about half as fast
    LLVM_PROFILE_FILE=FILE ...               # play; it writes FILE when it is ended with HALO2_CUBEXX_QUIT (device.c: quit_if_asked)
    llvm-profdata-22 merge -o counts.profdata FILE...

`tools/count_runtime.sh` builds the part of LLVM that records.

## Files that belong beside the program

| File | From |
|---|---|
| `halo2` | this tree. In it: libstdc++ and libgcc (Debian `libstdc++-10-dev` and `libgcc-10-dev` 10.2.1-6), glibc's start files (`libc6-dev` 2.31-13+deb11u11), SPIRV-Cross |
| `libavcodec.so.58`, `libavutil.so.56` | FFmpeg 4.4.9, unchanged, built by `tools/ffmpeg.sh` with one decoder (Windows Media Audio 2); LGPL 2.1 or later |
| `licenses/` | this tree |

Their folder has to be in `LD_LIBRARY_PATH`. The handheld has the rest as 32-bit libraries: libc, libm, libdl and libpthread, and, opened by name, `libEGL.so.1`, `libGLESv2.so.2` and `libpulse-simple.so.0` or `libasound.so.2`. Nothing uses libX11.

The game writes its own files: settings, saved games, copies of maps and fonts. None of them has to come with the program, and the copies must not: they are the disc's data. A package may hold the settings as they are after a first start (`defaults.dat`, 508 bytes, copied to `preferences.dat` on drive Z): a version and a build number, two switches, the date of a font file, and a checksum.

**The game's copies of maps.** At its start the game looks at six files in this order. If one has another size than this, it deletes all that come after it and makes them anew:

| Drive | File | Bytes |
|---|---|---|
| Z | `cache000.map`, `cache001.map` | 188743680, 545259520 |
| N | `cache002.map`, `cache003.map` | 83886080 each |
| N | `cache004.map`, `cache005.map` | 293601280 each |

`cache000.map` gets `shared.map`, `cache001.map` `single_player_shared.map`, `cache002.map` the main menu, `cache003.map` a multiplayer map, the last two the missions.

The launcher makes these six before each start, in memory (`/dev/shm` or `/tmp`), with their sizes and without content (`truncate -s`), so they take no room. They stay like that: where the game would copy a map, `src/port/map-pages.inc` notes that this copy is that map (`h2_map_same`), and what the game then reads comes from the map. Pages the game writes itself are kept in the copy. That saves the card 730 MB, and the wait for the copying. A link in place of such a file is left alone; then the file is an ordinary one.

**Reading the maps.** These systems have their games on an exFAT partition, which a program in front of the kernel reads (FUSE). Each megabyte costs the processor about 45 ms there, and the game reads up to 11 MB a second while the player turns around. So `src/port/card.inc` looks up in the partition's own tables where a map lies, compares samples, and reads it from the partition's device itself, which costs a third or less. It only reads. Whole sectors go straight into the game's memory (`O_DIRECT`): what passes through the kernel's cache has to be cleared out of it again later, and that took up to a fifth of a core while the textures of a new view came in. A folder that is mounted at a second place is understood, too. Where all this is not possible (another file system, no right to open the device, a sample that differs), maps are read as files. `H2_CARD=0` switches it off, `H2_CARD=cache` only the direct way.

**Checkpoints.** At a checkpoint the game copies its state, 4 MB, into a part of its texture cache and writes it from there in the background. If no part was free it waited until all of it was on the card, 150 ms in the middle of a fight. With `patches/game/12-checkpoint-memory.patch` the copy has memory of its own.

## Parts for looking into it

They do nothing unless asked for:

- `H2_TRACE=file` (`H2_TRACE_AFTER`, `H2_TRACE_DELAY`, `H2_TRACE_FAULTS`): a timeline of all threads (`src/trace.h`).
- `H2_TEXTS=file`: the shaders' texts. `H2_DRIVER_TIMES=n`, `H2_STAGES=1`: more lines in the log.
- `H2_LIGHT=0`, `H2_KEPT=0`, `H2_CARD=0`: without the large texture for lights, the kept meshes, the direct way to the maps. `H2_LIGHT=2`, `H2_KEPT=2`: with them, and every vertex compared.

Lines in the log that begin with `H2` are counters. `H2_TEST_LEVELS=0` gives the game's own list of missions; otherwise all can be chosen.

## The game's vertex programs

The console's GPU ran small programs for every vertex. They lie in the disc's map files, 356 different ones with 4 to 136 instructions. The processor has to run them here, and that is fast only if each has code of its own. Nothing of them is in this repository or in the program, neither the instructions nor the code: the player makes the code on the handheld, when the game hands over a program for the first time.

`src/vertex-code.c` does that. A vertex program has no branches, so it is a graph of values. From that come the processor's vector instructions, for four vertices at a time, in an order that suits a Cortex-A53 and with registers for what is needed soon. Each program is arranged in two ways and the one with fewer cycles is kept. That takes 2 ms. Its code needs 41 % of the time that clang's code for the same programs needed.

- Every operation gives the same bits as the interpreter in `rows.c`, and `rows.c` compares the first blocks of every program with that. If one differed, the interpreter would take over. `HALO2_PORT_VERTEX_CODE=check` compares everything, `=0` runs without the code.
- `tools/test-vertex-code.sh` does the same with random programs on a PC, without anything of the game.
- Some programs are divided between processor and GPU: the GPU works out colours and the places in textures, where that saves most. `src/vertex-splits.c` names them by digest, with the place where the disc has them, and `vertex_split()` writes the GPU's part as GLSL.

## What comes from the game

Nothing. halo2-decompiled publishes no game data, and the objects made from it have none beyond what its C++ has (one of the vertex programs stands in `default.xbe`, and so in that source). Textures, sounds, fonts, maps and keys are the player's own. Values the game's physics starts with are read from the player's `default.xbe`.

We do publish what we learned about the game while it ran:

- **Which materials its missions use** (`src/gl/styles.inc` and, beside the program, `programs.list`), so that the GPU's programs can be made before they are needed. A line has the settings: how many textures, which comparison, which blending. The pixel programs of the game's shader passes are not in it. It says where the player's disc has them, and the player reads them there (`src/gl/h2-material-line.h`). `tools/materials-list.c` writes these lines.
- Digests, offsets and counts.

## Licenses

| Part | License | File |
|---|---|---|
| halo2-decompiled and our own code | GPL 3.0 or later | `GPL-3.0.txt`, `halo2-decompiled.txt` |
| SPIRV-Cross | Apache 2.0 or MIT | `SPIRV-Cross.txt` |
| SIMDe (headers) | MIT | `SIMDe.txt` |
| xxHash (header) | BSD 2-Clause | `xxHash.txt` |
| EGL and OpenGL ES headers | Apache 2.0, MIT | `Khronos.txt` |
| zlib 1.1.4, rebuilt in the game's code | zlib | `zlib.txt` |
| libstdc++, libgcc | GPL 3.0 or later with the GCC runtime exception | `GCC-runtime.txt` |
| glibc's start files | LGPL 2.1 or later with an exception for linking | `glibc.txt` |
| FFmpeg (separate libraries) | LGPL 2.1 or later | `FFmpeg.txt` |
