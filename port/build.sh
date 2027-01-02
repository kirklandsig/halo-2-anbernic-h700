#!/bin/bash
# Builds the player: build.sh [name]. The program is out/<name>, "halo2" unless given. NOTES.md tells what it needs.
# Only what has changed is compiled again. JOBS=n: n compilers at once.
# COUNT=1: a program that counts how often each part of its code runs (NOTES.md: "Counts"); counts.profdata has what such a program counted.
set -eu -o pipefail; cd "$(dirname "$0")"; . ./flags.sh
name=${1:-halo2}; export JOBS=${JOBS:-$(nproc)}; o=out/obj counts=() counted=() recorder=() order=(); link=("${FAST[@]}")
if [ "${COUNT:-}" = 1 ]; then
	o=out/obj-count counts=(-fprofile-generate) recorder=(-Wl,-u,__llvm_profile_runtime out/count-runtime/libprofile.a); tools/count_runtime.sh
elif [ -f counts.profdata ]; then
	counted=(counts.profdata) counts=(-fprofile-use=counts.profdata -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-backend-plugin)
fi
FAST+=("${counts[@]}"); PORT+=("${counts[@]}"); PLAIN+=("${counts[@]}"); export OBJ=$o; mkdir -p $o out/tools
for d in upstream/port upstream/sound upstream/game third_party/SPIRV-Cross root32/usr; do
	[ -d $d ] || { echo "$d is missing: run tools/upstream.sh, tools/thirdparty.sh and tools/root32.sh first" >&2; exit 1; }
done
python3 tools/tree.py port sound game                     # upstream's sources with our patches: out/port, out/sound, out/game
P=out/port/port S=out/sound/port
trap 'kill $(jobs -rp) 2>/dev/null || true' EXIT

unit(){ # object source compiler and flags...
	local n=$1 s=$2; shift 2
	if [ -f $o/$n.o ] && [ "$(cat $o/$n.cmd 2>/dev/null)" = "$*" ] && [ -z "$(find "${counted[@]}" $(sed 's/^[^:]*://; s/\\$//' $o/$n.d) -newer $o/$n.o 2>/dev/null | head -1)" ]; then return; fi
	while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
	echo "compile $n"; compile "$n" "$s" "$@" &
}
compile(){
	local n=$1 s=$2; shift 2; rm -f $o/$n.o
	"$@" -MD -MF $o/$n.d -MT $o/$n.o -c "$s" -o $o/$n.raw
	# Microsoft's names are full of '@', which marks a version for ELF linkers: it becomes '..at..'
	llvm-nm-22 --format=just-symbols $o/$n.raw | grep '@' | sort -u | awk '{t=$0; gsub("@","..at..",t); print $0" "t}' > $o/$n.names || true
	llvm-objcopy-22 --redefine-syms=$o/$n.names $o/$n.raw $o/$n.o
	rm $o/$n.raw $o/$n.names; echo "$*" > $o/$n.cmd
}

# --- our own units
own=(-include src/where.h -Isrc -Iout -I$P/graphics -I$P/platform -I$P/runtime -Isrc/inc -Ithird_party -Ithird_party/khronos)
unit rows src/rows.c "${FAST[@]}" "${own[@]}"
for n in code splits; do unit vertex_$n src/vertex-$n.c "${FAST[@]}" "${own[@]}"; done
unit draw src/draw.c "${FAST[@]}" -mthumb "${own[@]}"
unit gl src/gl/h2-gpu.c "${FAST[@]}" -mthumb "${own[@]}" -Isrc/gl
unit device src/device.c "${FAST[@]}" -mthumb "${own[@]}"
unit pace src/pace.c "${FAST[@]}" "${own[@]}"
unit framebuffer src/h2-framebuffer.c "${FAST[@]}" "${own[@]}"
unit diag src/h2-diag.c "${FAST[@]}" "${own[@]}"
unit odd src/odd.c "${FAST[@]}" "${own[@]}"
unit code_pages src/code-pages.c "${FAST[@]}" "${own[@]}"
unit clip src/gl/h2-clip.c "${FAST[@]}" -I$P/graphics -I$P/platform -I$P/runtime
unit levels src/game/levels.c "${FAST[@]}"
unit sound_restart src/game/sound-restart.c "${FAST[@]}" -marm
for n in native geometry vectors; do unit $n src/game/$n.c "${PLAIN[@]}" -Isrc/port; done
unit fault_stack src/game/fault-stack.c "${PLAIN[@]}" -I$P/runtime

# --- upstream's port with patches/port and patches/sound
fast=(-include src/where.h -Isrc -Isrc/port -I$P/graphics -I$P/platform -I$P/runtime)
unit graphics_device $P/graphics/graphics_device.c "${FAST[@]}" -O2 "${fast[@]}"
for n in memory visibility; do unit graphics_$n $P/graphics/graphics_$n.c "${FAST[@]}" -O2 "${fast[@]}"; done
for n in pixel resources target; do unit graphics_$n $P/graphics/graphics_$n.c "${FAST[@]}" -Isrc/port -I$P/graphics -I$P/platform -I$P/runtime; done
for n in frames level push raster record shader shapes state time vulkan; do unit graphics_$n $P/graphics/graphics_$n.c "${PORT[@]}" -Isrc/port -I$P/platform; done
for n in library/{blocks,checksum,encode,movie,pages,startup} link/{data_folder,game_runtime,pad,thread_start,time_limit} online/{menu_pad,online_host,voice_codec,voice_sound} \
	runtime/{clock_threads,errors,gamepad_evdev,gamepad_script,handles,input,memory,times} window/{window,window_library,window_system}; do
	unit "${n#*/}" $P/$n.c "${PORT[@]}" -I$P/platform
done
for n in compat/msvc_runtime runtime/{console,drives,paths,player}; do unit "${n#*/}" $S/$n.c "${PORT[@]}" -Isrc/port -I$S/platform; done
unit files $S/runtime/files.c "${FAST[@]}" -Isrc/port -I$S/platform
sound=(-I$P/graphics -I$P/platform -I$P/runtime -Isrc/sound -I$S/sound)
for n in buffer common deep device effects environment filter mixer modulation reverb routing samples stream voice_source; do
	unit sound_$n $S/sound/$n.c "${FAST[@]}" -include src/where.h -Isrc "${sound[@]}"
done
for n in alsa decoder host_output music music_linux output pulse; do unit sound_$n $S/sound/$n.c "${FAST[@]}" "${sound[@]}"; done

# --- the texts of the shaders for OpenGL ES: upstream's generator once more, changed for the GPU's own texture unit, and SPIRV-Cross
if [ patches/gles-shader.patch -nt out/gles-shader.c ] || [ $P/graphics/graphics_shader.c -nt out/gles-shader.c ]; then
	patch -s -F0 -o out/gles-shader.c $P/graphics/graphics_shader.c patches/gles-shader.patch
fi
unit gles_shader out/gles-shader.c "${PLAIN[@]}" -O3 -fstrict-aliasing -fmath-errno -fms-extensions -I$P/graphics -I$P/platform
unit cross src/gl/h2-cross.cpp "${CROSS[@]}"
for n in glsl cfg cross parser cross_parsed_ir; do unit spirv_$n third_party/SPIRV-Cross/spirv_$n.cpp "${CROSS[@]}"; done
while [ -n "$(jobs -rp)" ]; do wait -n; done

# --- the game, and what lets it run on ARM (tools/game/build.py tells how)
[ out/tools/layout -nt tools/game/layout.cpp ] ||
	clang++-22 $(llvm-config-22 --cxxflags) -O2 tools/game/layout.cpp $(llvm-config-22 --ldflags --libs core irreader support) -o out/tools/layout
python3 tools/game/build.py "${CPU[@]}" "${CODE[@]}"

# --- the program
objs(){ local n; for n in "$@"; do echo $o/$n.o; done; }
port=($(objs msvc_runtime graphics_device draw graphics_{frames,level,memory,pixel} rows graphics_{push,raster,record,resources,shader,shapes,state,target,time,visibility,vulkan} \
	blocks checksum encode movie pages startup data_folder game_runtime pad thread_start time_limit menu_pad online_host voice_codec voice_sound clock_threads \
	console drives errors files gamepad_evdev gamepad_script handles input memory paths player times \
	sound_{alsa,buffer,common,decoder,device,effects,environment,filter,host_output,mixer,modulation,music,music_linux,output,pulse,reverb,routing,samples,stream,voice_source} \
	window window_library window_system) $o/game/{member_tables,start,online_offline}.cpp.o $(objs sound_deep native geometry vectors fault_stack))
ld.lld-22 -r -o $o/port.0 "${port[@]}"
# The game calls Direct3D under Microsoft's names, and device.c has them. It hands the calls to the port's functions of the same names, which get the prefix dev_.
globals(){ llvm-nm-22 --format=just-symbols -g --defined-only $1 | sort -u; }
comm -12 <(globals $o/port.0) <(globals $o/device.o) | awk '{print $0" dev_"$0}' > $o/dev.names
llvm-objcopy-22 --redefine-syms=$o/dev.names $o/port.0 $o/port.o
# In the game: the tables of the console's graphics state are device.c's, the wait for the screen is pace.c's, two tables are the port's (member_tables.cpp),
# and wcslen is the one for Microsoft's 16-bit characters.
ld.lld-22 -r -o $o/game.0 $(cat $o/game/units.txt) $o/sound_restart.o
llvm-objcopy-22 $(for n in RenderState TextureState DirtyFlags; do echo --redefine-sym=D3D__$n=game_D3D__$n; done) --redefine-sym=_D3DResource_IsBusy..at..4=h2_observe_busy1036 \
	--redefine-sym=wcslen=port_wcslen "--weaken-symbol=?main_time_wait_for_vblank..at....at..YIXXZ" \
	"--weaken-symbol=?g_479860..at....at..3PBXB" "--weaken-symbol=?g_479864..at....at..3PBXB" $o/game.0 $o/game.o
ld.lld-22 -r -o $o/all.o $o/game.o $o/port.o $o/device.o $o/levels.o
llvm-objcopy-22 --localize-symbol=port_four_divisors $o/gles_shader.o $o/gles_shader_own.o
llvm-objcopy-22 --keep-global-symbol=h2_native_reclip $o/clip.o $o/clip_own.o
if [ -n "${counted[*]}" ]; then
	python3 tools/order.py counts.profdata $o/dev.names $o/order.txt; order=(-Wl,--symbol-ordering-file=$o/order.txt,--no-warn-symbol-ordering)
fi
texts=($(objs gl vertex_{code,splits} gles_shader_own cross spirv_{glsl,cfg,cross,parser,cross_parsed_ir}))      # all that has a part in the shaders' texts: h2_texts marks the lists and programs kept from them
"${link[@]}" -no-pie --ld-path=/usr/bin/ld.lld-22 $WRAP,--as-needed,--defsym=h2_texts=0x$(cat "${texts[@]}" | sha1sum | cut -c1-8),--export-dynamic-symbol=ioctl \
	$(objs framebuffer diag odd code_pages pace) "${texts[@]}" $o/clip_own.o $o/all.o "${recorder[@]}" "${order[@]}" -static-libgcc -l:libstdc++.a -lm -lrt -ldl -pthread -o out/$name
glibc=$(llvm-nm-22 -D out/$name | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
echo "$(wc -l < $o/dev.names) calls go through device.c; out/$name: $(stat -c %s out/$name) bytes, $(sha256sum out/$name | cut -c1-16); needs $glibc: $(llvm-readelf-22 -d out/$name | grep NEEDED | grep -o '\[.*\]' | tr -d '[]' | tr '\n' ' ')"
