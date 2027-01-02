#!/bin/bash
# test-vertex-code.sh [programs] [seed]: tests src/vertex-code.c with random programs (test-vertex-code.c), here in qemu. out/test-vertex-code runs on the handheld too.
set -e; cd "$(dirname "$0")/.."; . ./flags.sh; mkdir -p out
"${FAST[@]}" -Wall -Wextra src/vertex-code.c tools/test-vertex-code.c -no-pie --ld-path=/usr/bin/ld.lld-22 -static-libgcc -lm -pthread -o out/test-vertex-code
qemu-arm-static -L root32 out/test-vertex-code "$@"
