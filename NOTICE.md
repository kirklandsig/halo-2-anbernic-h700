# Sources and licenses

**The game's code** is a separate project, [halo2-decompiled](https://github.com/kirklandsig/halo2-decompiled) by its contributors: Halo 2 for the Xbox as C and C++ source, and a port of it to other systems. It is licensed under the GPL-3.0-or-later. `UPSTREAM_COMMIT` names the revisions that the releases are built from. `port/tools/upstream.sh` fetches them, and `port/build.sh` applies the patches in `port/patches` and adds our own code from `port/src`.

**What is in this repository** is under the [GPL-3.0-or-later](LICENSE), unless a file says otherwise.

| Folder | What it is |
| --- | --- |
| `port` | The complete source of the program in the releases: the build scripts, patches, our own code. Nothing of the game is needed to build it |
| `package` | The launchers for Knulli and PortMaster, and the script that reads the disc image |
| `support`, `tools`, `docs` | Helpers, checks and recorded numbers of the experiments in [BENCHMARKS.md](BENCHMARKS.md) |

**Parts of others in the released program:**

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

Their texts are in the `licenses` folder of every download, and in `port/licenses`.

This is an independent community project. Halo and its associated names belong to their respective owners. This repository and its downloads hold no game files: no executable of the original game, disc image, maps, sound or save data.
