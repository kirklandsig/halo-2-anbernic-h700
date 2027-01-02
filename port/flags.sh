# Compiler setup. Sourced by build.sh and tools/ffmpeg.sh, which run in the top folder.
CPU=(-target arm-linux-gnueabihf -mcpu=cortex-a53 -mfloat-abi=hard -mfpu=neon-fp-armv8)
CODE=(-fno-pie -fno-pic -fno-strict-aliasing -ffp-contract=off -fno-math-errno -fno-strict-float-cast-overflow -ffunction-sections -fdata-sections)
ARM=("${CPU[@]}" --sysroot=root32 --gcc-toolchain=root32/usr)
TARGET=("${ARM[@]}" "${CODE[@]}")
HERE=(-ffile-prefix-map="$PWD/"= -ffile-prefix-map="$PWD"=.)      # no name of this computer's folders in the program
C11=(-std=gnu11 -fms-extensions -D_FILE_OFFSET_BITS=64 -Wno-ignored-attributes -Wno-unknown-attributes -Wno-incompatible-pointer-types -Wno-deprecated-non-prototype)
# what is worked on for speed
FAST=(clang-22 "${TARGET[@]}" "${HERE[@]}" -O3 -gline-tables-only "${C11[@]}")
# the port's other units
PORT=(clang-22 "${TARGET[@]}" "${HERE[@]}" -O2 "${C11[@]}")
# what lets the game run on ARM, and the shaders' generator
PLAIN=(clang-22 "${ARM[@]}" "${HERE[@]}" -O2 -fno-pie -fno-pic -fno-strict-aliasing -ffp-contract=off -fno-math-errno -ffunction-sections -fdata-sections -Wno-ignored-attributes)
# the texts of the shaders: SPIRV-Cross and what calls it
CROSS=(clang++-22 "${ARM[@]}" "${HERE[@]}" -std=c++17 -O2 -fno-pie -ffunction-sections -fdata-sections -Ithird_party/SPIRV-Cross)
WRAP=-Wl,--gc-sections,--wrap=main,--wrap=port_window_present,--wrap=port_raster,--wrap=port_raster_copy,--wrap=port_raster_copy_wait,--wrap=port_raster_clear,--wrap=port_target_draw,--wrap=port_memory_changes,--wrap=port_raster_finish,--wrap=port_raster_wait_memory,--wrap=port_visibility_software,--wrap=port_vulkan_queries_settle,--wrap=port_host_physical_protect_call
