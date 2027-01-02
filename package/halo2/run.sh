#!/bin/bash
# run.sh: starts Halo 2 from this folder. The launchers call it; what is special to a firmware (clocks, the menu, the way to
# quit) is theirs. The first start copies the game's files out of the player's disc image.
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 1
here=$(pwd -P)
export PYTHONDONTWRITEBYTECODE=1
# A step of the preparation runs beside this script, so that a request to quit ends it at once.
step() { "$@" & wait $!; }
running() { local job; for job in $(jobs -pr); do [ "$job" != "$1" ] || return 0; done; return 1; }
trap '! running $! || kill $!; wait $!; exit 143' HUP INT TERM
fail() { step python3 screen.py wait 60 "Halo 2 could not start" "$1

Press a button to go back."; exit 1; }
# (one at a time: a second one would write into the files of the first. It says so in the log only, as the screen is the first one's.)
exec 8>> /tmp/halo2.lock
! command -v flock > /dev/null || flock -n 8 || { echo "Halo 2 is running already."; exit 1; }
# What the game says: the first lines and the last ones. In between nothing is written, as the card could hold the game up.
# (mawk reads ahead, and would hear of everything late)
awk=(awk); case $(awk -W version 2>/dev/null < /dev/null) in mawk*) awk+=(-W interactive);; esac
short_log() {
	exec 8>&- 9>&-    # (the locks are the game's)
	"${awk[@]}" -v ready="$drive/ready" '/^H2PREPARE count/ { print > ready; close(ready) }
		NR <= 300 { print; fflush(); next } { late[NR % 300] = $0 }
		END { from = NR - 299 > 301 ? NR - 299 : 301; if (from > 301) print "[...]"; for (; from <= NR; from++) print late[from % 300] }'
	cat > /dev/null    # (should that fail, the game still has somebody to talk to)
}

# The game's own files: copied out of the disc image once. (.copying is there while that is not finished.)
whole=1
for file in default.xbe maps/{mainmenu,shared,single_player_shared}.map; do [ -s "disc/$file" ] || whole=0; done
if [ $whole = 0 ] || [ -e disc/.copying ]; then
	shopt -s nullglob nocaseglob
	images=({.,..}/*.iso)
	shopt -u nullglob nocaseglob
	[ ${#images[@]} -gt 0 ] || fail "Copy the disc image of Halo 2 for the Xbox (an .iso file) into this folder, then start Halo 2 again:

$here"
	step python3 disc.py --screen "$here/disc" "${images[@]}" || exit 1
fi

# What the game keeps on the console's drives Z and N: its settings and fonts, and the saved games.
mkdir -p save/profile save/n/sgf save/z/fonts || fail "Its folder cannot be written to: $here"
[ -s save/z/preferences.dat ] || cp defaults.dat save/z/preferences.dat || fail "There is no free space on the SD card."
for n in 0 1; do
	[ -s save/n/savegame$n.bin ] || truncate -s 4239360 save/n/savegame$n.bin || fail "There is not enough free space on the SD card for your saved games."
done

# The drives themselves are in memory, with links to that (the card's file system may have no links). The game's copies of its maps
# are there too: they have the sizes the game wants and hold nothing but what differs from the files on the card.
drive=$(mktemp -d /tmp/halo2.XXXXXX) || fail "There is no memory left for its temporary files. Restart the handheld."
message_off() { ! running "$message" || { kill -KILL "$message"; wait "$message"; } 2>/dev/null; }
trap 'message_off; rm -rf "${drive:?}"' EXIT
mkdir "$drive/n" "$drive/z" && ln -s "$here/save/n/"{savegame0.bin,savegame1.bin,sgf} "$drive/n/" &&
	ln -s "$here/save/z/"{fonts,preferences.dat,player_configuration_cache.dat} "$drive/z/" &&
	truncate -s 188743680 "$drive/z/cache000.map" && truncate -s 545259520 "$drive/z/cache001.map" &&
	truncate -s 83886080 "$drive/n/"cache00{2,3}.map && truncate -s 293601280 "$drive/n/"cache00{4,5}.map ||
	fail "Its temporary files could not be made in $drive."

export HOME="$here/save" TMPDIR="$drive" HALO2_CUBEXX_QUIT="$drive/quit"
export HALO2_PORT_DRIVE_D="$here/disc" HALO2_PORT_ROOT="$here/save/profile" HALO2_PORT_DRIVE_Z="$drive/z" HALO2_PORT_DRIVE_N="$drive/n"
# the picture: drawn at 480 x 360 on the GPU, from threads of its own
export HALO2_CUBEXX_VIDEO=1 HALO2_PORT_WINDOW=1 HALO2_PORT_WINDOW_CAPTURE=0 HALO2_PORT_RASTER_THREADS=1 HALO2_PORT_VULKAN_BUSY_OWN=2
export H2_GPU=1 H2_NATIVE_DISPLAY=1 H2_THREE_QUARTERS=1 H2_QUEUE=1 H2_DIRECT=1 H2_SCOPED=1 H2_MEDIUM=1 H2_DEFER_VIS=1 H2_FIXED_W=1
export H2_VERTEX_VIEW=1 H2_CLIP_W=1 H2_INDEXED=1 H2_PERSISTENT=1 H2_COPY_MAPPED=1 H2_FENCE_GROUPS=1 H2_DRAW_FBO=1 H2_PARAM_STREAM=1
export H2_MAP_PAGES=1
# the pixel programs: which there are comes with the game, the finished ones are made at the first start and kept
export H2_PROGRAMS="$here/programs.list" H2_PROGRAMS_OWN="$here/save/programs.bin"
setting_up="Its graphics are being set up. This takes about a minute and happens once."
[ -s save/programs.bin ] || python3 screen.py show "Preparing Halo 2" "$setting_up"
export HALO2_PORT_SOUND_OUTPUT=auto HALO2_PORT_SOUND_CHANNELS=2 HALO2_PORT_SOUND_TICK_MS=3 H2_AUDIO_COMBINE=1 SDL_AUDIODRIVER=dummy
[ ! -S /var/run/pulse/native ] || export PULSE_SERVER=unix:/var/run/pulse/native
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/var/run}" HALO2_PORT_SOUND_MUSIC_LIBRARY="$here/libavcodec.so.58"
export HALO2_PORT_GAMEPADS=1 HALO2_PORT_GAMEPAD_MAP
HALO2_PORT_GAMEPAD_MAP=$(python3 pad.py)
unset SDL_VIDEODRIVER

# A request to quit lets the game end by itself, so that a save under way is finished. It sees the request when it shows its next
# picture. While its graphics are prepared there is none, and nothing to save: then it is ended at once. (It was started a few
# minutes ago at most, has not said that it is ready, and finished ones are being written to the card.)
preparing() {
	local age=$(($(date +%s) - $(stat -c %Y save/programs.bin 2>/dev/null || echo 0)))
	[ ! -e "$drive/ready" ] && ((SECONDS - started < 600 && age >= 0 && age < 5))
}
quit() {
	trap '' HUP INT TERM
	message_off
	: > "$drive/quit"
	for ((i = 0; i < 10; i++)); do running "$game" || break; ! preparing || kill -KILL "$game"; sleep 1; done
	! running "$game" || kill "$game"
	for ((i = 0; i < 5; i++)); do running "$game" || break; sleep 1; done
	! running "$game" || kill -KILL "$game"
	wait "$game" 2>/dev/null
	exit 143
}
asked= started=$SECONDS whole=$((8300 * $(cat programs.list | wc -l) + 1))
trap 'asked=1' HUP INT TERM    # (until both programs are started)
chmod +x halo2 2>/dev/null
LD_LIBRARY_PATH="$here:/usr/lib32/pulseaudio:/usr/lib32:/lib32:/usr/lib/arm-linux-gnueabihf:$LD_LIBRARY_PATH" ./halo2 > >(short_log) 2>&1 &
game=$!
# (should memory run out, the kernel is to end the game and nothing else)
echo 1000 > /proc/$game/oom_score_adj 2>/dev/null
# (The game clears the screen as it starts. When it has more to prepare than a moment's work, the message is drawn again, with
# how far it is: each material in the list, a line, takes some 8 KB in the file.)
python3 screen.py until "$drive/ready" $$ "Preparing Halo 2" "$setting_up" save/programs.bin $whole 8>&- 9>&- &
message=$!
trap quit HUP INT TERM
[ -z "$asked" ] || quit
wait "$game"
