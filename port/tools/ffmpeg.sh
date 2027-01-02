#!/bin/bash
# Builds the two libraries that decode the game's music (Windows Media Audio 2) from FFmpeg's release 4.4.9, LGPL-2.1-or-later:
# out/libavcodec.so.58 and out/libavutil.so.56. They lie beside the program, which opens them by name. Needs root32/ (tools/root32.sh).
set -eu; cd "$(dirname "$0")/.."; . ./flags.sh; root=$PWD/root32
version=4.4.9 sum=c85dc1f9f35c34bcd1bbba3fdbb44ece296e13769f822534b28b7b1c7be302a1     # (signed with FFmpeg's release key, FCF986EA15E6E293A5644F10B4322F04D67658D8)
mkdir -p third_party out; f=third_party/ffmpeg-$version.tar.xz
[ -f $f ] || { curl -fsSL -o $f.new https://ffmpeg.org/releases/ffmpeg-$version.tar.xz; mv $f.new $f; }
echo "$sum  $f" | sha256sum -c --quiet -
rm -rf out/ffmpeg-$version; tar -xJf $f -C out; cd out/ffmpeg-$version; export GIT_DIR=none
# (the compiler's flags stand in a script of their own: FFmpeg keeps its configure line, and so nothing of this computer is in it)
cat > cc32 <<E
#!/bin/sh
exec clang-22 ${CPU[*]} --sysroot=$root --gcc-toolchain=$root/usr -ffile-prefix-map=$PWD=. -Wno-incompatible-pointer-types -Wno-deprecated-non-prototype "\$@"
E
printf '#!/bin/sh\nexec ./cc32 --ld-path=/usr/bin/ld.lld-22 -static-libgcc "$@"\n' > ld32; chmod +x cc32 ld32
./configure --prefix=/usr --enable-cross-compile --arch=arm --cpu=cortex-a53 --target-os=linux --cc=./cc32 --as=./cc32 --ld=./ld32 \
	--ar=llvm-ar-22 --nm=llvm-nm-22 --ranlib=llvm-ranlib-22 --strip=llvm-strip-22 \
	--disable-everything --enable-decoder=wmav2 --disable-autodetect --disable-programs --disable-doc --disable-debug --disable-network \
	--disable-avdevice --disable-avformat --disable-avfilter --disable-swscale --disable-swresample --disable-postproc \
	--enable-shared --disable-static --enable-pic --disable-symver \
	--extra-cflags="-fno-strict-aliasing -ffunction-sections -fdata-sections" --extra-ldflags="-Wl,--gc-sections" > configure.log 2>&1 || { tail -n 5 configure.log; tail -n 20 ffbuild/config.log; exit 1; }
make -j"${JOBS:-$(nproc)}" libavcodec/libavcodec.so libavutil/libavutil.so > make.log 2>&1 || { tail -n 20 make.log; exit 1; }
cd ..
for l in avcodec.so.58 avutil.so.56; do
	llvm-strip-22 --strip-unneeded -o lib$l ffmpeg-$version/lib${l%%.*}/lib${l%.*}
	echo "out/lib$l: $(sha256sum lib$l | cut -c1-16), needs $(llvm-nm-22 -D lib$l | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"
done
