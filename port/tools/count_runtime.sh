#!/bin/bash
# The part of LLVM that records counts in the program itself, for 32-bit ARM, from LLVM's repository at the compiler's own version:
# out/count-runtime/libprofile.a. build.sh runs this for COUNT=1.
set -euo pipefail; cd "$(dirname "$0")/.."; . ./flags.sh
out=out/count-runtime version=$(clang-22 -dumpversion); [ "$(cat $out/made 2>/dev/null)" != "$version" ] || exit 0
echo "LLVM $version's recorder of counts"; rm -rf $out; mkdir -p $out/obj
git -c advice.detachedHead=false clone -q --depth 1 --filter=blob:none --sparse --branch "llvmorg-$version" https://github.com/llvm/llvm-project.git $out/llvm
git -C $out/llvm sparse-checkout set compiler-rt/lib/profile compiler-rt/include
source=$out/llvm/compiler-rt
for f in $source/lib/profile/InstrProfiling*.{c,cpp}; do
	clang-22 "${ARM[@]}" -O2 -fvisibility=hidden -D_FILE_OFFSET_BITS=64 -DCOMPILER_RT_HAS_{ATOMICS,FCNTL_LCK,FLOCK,UNAME}=1 -I$source/include -c $f -o $out/obj/$(basename $f).o
done
llvm-ar-22 rcs $out/libprofile.a $out/obj/*.o; echo "$version" > $out/made
