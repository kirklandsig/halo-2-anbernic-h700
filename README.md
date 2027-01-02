# Halo 2 on Anbernic H700 handhelds — native port for the RG CubeXX, RG40XX H, RG35XX H, RG35XX Pro and RG34XX SP

Yes, Halo 2 runs on the Anbernic RG CubeXX: the campaign of the original Xbox game, natively, at a steady 30 fps. The game's decompiled code is built for the handheld's own processor and draws with its Mali-G31 graphics chip. There is no emulation and no overclocking. You need your own disc image; the downloads here hold no game files.

**Whose work this is:** the game comes from [halo2-decompiled](https://github.com/kirklandsig/halo2-decompiled), where **kirklandsig**, **coldspear**, **andrewnakas**, **averycpawelek**, **Banshee64** and [many others](https://github.com/kirklandsig/halo2-decompiled/graphs/contributors) turned the Xbox program back into C++ and ported it to computers. This repository adds what the handheld needs: graphics, vertex and sound code for its chip. Halo 2 itself is by Bungie.

[Download](https://github.com/kirklandsig/halo-2-anbernic-h700/releases/latest) · [Install](#install) · [Controls](#controls) · [How fast is it?](#how-fast-is-it) · [Known problems](#known-problems) · [Build it yourself](#build-it-yourself) · [Report a problem](https://github.com/kirklandsig/halo-2-anbernic-h700/issues/new?template=test-report.yml)

## What you need

- **Your own disc image of Halo 2 for the Xbox** (an `.iso` file): the retail disc of 2004, unchanged. The PC version's files do not work.
- **A handheld with the Allwinner H700 and two analog sticks**: Anbernic RG CubeXX, RG40XX H, RG35XX H, RG35XX Pro or RG34XX SP. We test on an RG CubeXX.
- **A custom firmware with ARM's Mali driver and 32-bit libraries.** We test with [Knulli](https://knulli.org/).
- **Free space on the SD card:** 4.5 GB, and for the first start also the disc image itself (4 to 8 GB).

## Install

Choose one of the two downloads. Both hold the same game.

### Knulli

On Knulli the card's user partition is `/userdata`; over the network it is `\\KNULLI\share` (switch SAMBA on first, in **System Settings**, **Services**).

1. Download `h700-halo2-….zip` and unpack it. It holds the folder `h700-ports` and the launcher `Halo 2.sh`.
2. Copy `h700-ports` to `/userdata/h700-ports`.
3. Copy your disc image into `/userdata/h700-ports/halo2`.
4. Copy `Halo 2.sh` to `/userdata/roms/ports` and update the game list.
5. Start Halo 2 from Ports. ([It can also have its place in an Xbox section](https://github.com/kirklandsig/h700-ports#a-wii-gamecube-3ds-or-xbox-section-in-the-menu), with box art.)

### PortMaster

1. Download `halo2.zip` and copy it, as it is, into PortMaster's `autoinstall` folder (on Knulli: `/userdata/system/.local/share/PortMaster/autoinstall`).
2. Open PortMaster once. It installs the game into Ports.
3. Copy your disc image into `ports/halo2`.
4. Start Halo 2 from Ports.

**The first start takes about a quarter of an hour.** It copies the game's files out of the disc image and prepares the graphics for your handheld, with its progress on the screen. Then you can delete the disc image.

Copying is faster on a PC: unpack the disc image there, for example with [extract-xiso](https://github.com/XboxDev/extract-xiso), and copy `default.xbe` and the folder `maps` into the folder `halo2/disc` on the card. Then the first start only prepares the graphics, in about a minute, and the image is not needed on the card.

If the game goes back to the menu, the reason is on the screen for a minute, or in `log.txt` in its folder.

## Controls

| Handheld | Game |
| --- | --- |
| Left stick | Move |
| Right stick | Look |
| R2 | Fire |
| L2 | Throw a grenade, or fire the left weapon |
| B (bottom) | Jump, accept |
| A (right) | Melee, back |
| Y (left) | Reload, action; hold: enter a vehicle, swap a weapon |
| X (top) | Change the weapon; hold: pick up a second one |
| L1 | Flashlight; camouflage as the Arbiter |
| R1 | Change the grenade |
| L3 | Crouch |
| R3 | Zoom |
| Start | Pause menu |
| FN + Start | Quit (with PortMaster: Select + Start) |

Look sensitivity, inverted look and other layouts are under **Settings**, **Player Profiles**, **Edit**, **Controls**. Every mission can be chosen under **Campaign**, **Select Level**, also in a new profile. Your saves are in the folder `save` beside the game.

## How fast is it?

Measured on one RG CubeXX at its normal 1.5 GHz, with the time that each picture stayed on the screen. At 30 fps that is two refreshes of the screen; a picture is late when it stays for a third.

| Fight | Time | Average | Late pictures | Longest |
| --- | ---: | ---: | ---: | ---: |
| Cairo Station, the boarding fight | 85 s | 29.99 fps | 0 | 35 ms |
| Metropolis, the tank fight on the bridge | 271 s | 29.99 fps | 0 | 37 ms |

We also went through every mission: the player was put at 380 places, with the enemies and allies who belong there, for six seconds each.

| Mission | Places | Pictures | Late | Slowest place |
| --- | ---: | ---: | ---: | ---: |
| The Armory | 7 | 1,026 | 1 (0.10 %) | 30 fps |
| Cairo Station | 38 | 5,765 | 5 (0.09 %) | 29 fps |
| Outskirts | 25 | 3,783 | 5 (0.13 %) | 27 fps |
| Metropolis | 14 | 2,139 | 8 (0.37 %) | 28 fps |
| The Arbiter | 29 | 4,314 | 1 (0.02 %) | 29 fps |
| The Oracle | 38 | 5,784 | 5 (0.09 %) | 28 fps |
| Delta Halo | 24 | 3,588 | 2 (0.06 %) | 26 fps |
| Regret | 34 | 5,100 | 2 (0.04 %) | 28 fps |
| Sacred Icon | 24 | 3,665 | 4 (0.11 %) | 28 fps |
| Quarantine Zone | 37 | 5,591 | 4 (0.07 %) | 28 fps |
| Gravemind | 39 | 5,926 | 7 (0.12 %) | 26 fps |
| Uprising | 15 | 2,217 | 3 (0.14 %) | 28 fps |
| High Charity | 23 | 3,379 | 3 (0.09 %) | 28 fps |
| The Great Journey | 33 | 4,935 | 6 (0.12 %) | 28 fps |
| **All** | **380** | **57,212** | **56 (0.10 %)** | |

What remains are single longer pictures: when an area is loaded, when the SD card takes a pause, and when the graphics driver meets a material for the first time (it is kept, so that happens once). One view stays below 30: in Metropolis, from the beach over the whole city, it is about 24 fps for half a second when you first turn to it.

How the port got from 15 fps to 30 is in [BENCHMARKS.md](BENCHMARKS.md).

## Known problems

- **Tested on one RG CubeXX with Knulli.** The other handhelds have the same chip, but we have not tried them.
- **We have tested parts of every mission, and with a test switch that wins a mission every change to the next one up to the end. We have not played the whole campaign from start to end.**
- The picture is drawn at 480×360 and enlarged to the screen. The campaign uses the game's own detail settings for four-player split screen: simpler models in the distance and fewer lights.
- Multiplayer is hardly tested: a split-screen match with one player works from the lobby to the results. We have not tried it with more controllers. System Link and Xbox Live do not work: the game says that it finds no network connection.
- The RG28XX is not supported: its screen is mounted sideways, and it has no analog sticks.

## Questions

**Is this an emulator?**
No. The game's own code, decompiled to C++, is compiled for the ARM processor. The Xbox's graphics and sound chips are replaced by code made for this handheld.

**Do I need to overclock?**
No. Everything here was measured at the normal 1.5 GHz.

**Can I use the PC version?**
No, the port reads the Xbox game's files.

**Will it run on the RG35XX Plus or RG35XX SP?**
They have the same chip but no analog sticks, which Halo 2 cannot do without.

**Where do I get the game?**
Copy it from your own disc. We cannot help with anything else.

## How it works

- **The game's code** is C++ again, 1,833 files of it. It is compiled for 32-bit ARM with the memory layout of the Xbox, so the game reads the disc's own map files.
- **Vertices:** the Xbox's graphics chip ran a small program for every vertex. Here the processor does that, four vertices at a time, with ARM vector code that the handheld makes for each of these programs when the game first uses it. For some materials the Mali takes over a part.
- **Pixels:** the Xbox combined textures and colours in fixed steps. Each of the game's combinations, about 600, is turned into an OpenGL ES shader. The finished shaders are kept on the card, so they are only made at the first start.
- **Four cores:** the game, its calls to the graphics chip, the vertices, the drawing and the driver each have a thread of their own. A picture stays on the screen for two refreshes, which gives 30 fps without judder.
- **Missions** are read straight from the disc's files. The Xbox copied each one to its hard disk before it was played. On an exFAT card the program looks up where these files lie and reads them from the card's partition itself, which takes a third of the work. It only reads there.
- **Memory:** all code is read at the start and stays in memory. Reading a piece of it from the card in the middle of a fight takes longer than a picture may.

## Build it yourself

The complete source is in [`port`](port). On Ubuntu 24.04, also inside WSL:

```sh
sudo apt install build-essential curl git patch python3 xz-utils
# clang-22, lld-22, llvm-22 and llvm-22-dev come from https://apt.llvm.org
cd port
tools/upstream.sh      # halo2-decompiled
tools/thirdparty.sh    # SPIRV-Cross
tools/root32.sh        # Debian 11's 32-bit headers and libraries
tools/ffmpeg.sh        # the music decoder
./build.sh
```

The result is `port/out/halo2`. Nothing of the game is needed for it. Everything is fetched from its authors and checked against fixed checksums. With the same compiler you get the same files as in the releases.

[`port/NOTES.md`](port/NOTES.md) tells what is where, and how the program was checked. [`package`](package) has the launchers of the two downloads.

## Licenses

| Part | From | License |
| --- | --- | --- |
| The game and its port to other systems | [halo2-decompiled](https://github.com/kirklandsig/halo2-decompiled) | GPL-3.0-or-later |
| Graphics, vertex and sound code for the H700 | this repository | GPL-3.0-or-later |
| Shader translation | [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Apache-2.0 or MIT |
| Music decoder (`libavcodec`, `libavutil`) | [FFmpeg](https://ffmpeg.org/) 4.4.9 | LGPL-2.1-or-later |
| Vector instructions, checksums | [SIMDe](https://github.com/simd-everywhere/simde), [xxHash](https://github.com/Cyan4973/xxHash) | MIT, BSD-2-Clause |
| OpenGL ES and EGL headers | [Khronos](https://registry.khronos.org/) | Apache-2.0, MIT |
| Unpacking of the map files | [zlib](https://zlib.net/) 1.1.4, as part of the game's code | zlib |
| C and C++ runtime | GCC's libstdc++ and libgcc, glibc's start files (Debian 11) | GPL-3.0 with the runtime exception, LGPL-2.1 |

The downloads hold no game files. Their `programs.list` names the combinations of graphics settings that the campaign uses, so that the first start can prepare the shaders for them; where these take a program of the game's, it says only where your disc has it. `defaults.dat` has the game's settings as they are before anybody changes them.

This project has no connection to Microsoft, Bungie, Halo Studios or Anbernic. All names belong to their owners.
