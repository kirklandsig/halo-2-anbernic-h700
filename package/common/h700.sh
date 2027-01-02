# h700.sh: what the launchers of all H700 ports share. Source it, then: h700_run <name> <program> [arguments]
# Fast clocks while the game runs (the CPU's own top speed, never more), the battery saver held off, the handheld's own
# controls for SDL, FN (Menu) + Start to quit, and everything put back at the end.

h700_common="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
h700_cpu=${H700_CPU:-/sys/devices/system/cpu/cpufreq/policy0/scaling_governor}
h700_gpu=${H700_GPU:-/sys/class/devfreq/gpu}
h700_state=${H700_STATE:-/var/run}
h700_saved=$h700_state/h700-port-clocks   # a folder: one file per setting we changed, holding what it was

# h700_set <name> <file> <value>: changes a setting once what it was is noted, and only then. A note that is still there after
# h700_restore holds the real value of a setting that could not be put back: it stays, and so does the setting.
h700_set() {
	local was; [ ! -e "$h700_saved/$1" ] || return 0
	was=$(cat "$2" 2>/dev/null)
	[ -n "$was" ] && [ -n "$3" ] || return 0
	mkdir -p "$h700_saved" && printf '%s\n%s\n' "$2" "$was" > "$h700_saved/$1" && sync "$h700_saved/$1" 2>/dev/null
	[ "$(sed -n 2p "$h700_saved/$1" 2>/dev/null)" = "$was" ] || { rm -f "$h700_saved/$1"; echo "$1: left alone, its value could not be noted"; return 0; }
	{ echo "$3" > "$2"; } 2>/dev/null
}

# Puts every noted setting back. A note goes once its setting is back; what fails is tried again at the next launch.
h700_restore() {
	local note file was
	for note in "$h700_saved"/*; do
		[ -f "$note" ] || continue
		{ read -r file && read -r was; } < "$note" && [ -n "$was" ] || { rm -f "$note"; continue; }
		{ echo "$was" > "$file"; } 2>/dev/null
		[ "$(cat "$file" 2>/dev/null)" = "$was" ] && rm -f "$note"
	done
	rmdir "$h700_saved" 2>/dev/null
	rm -f "$h700_state/battery-saver/h700-port.pause"
}

# The GPU's governor leaves it at the lowest of its steps (240 of 696 MHz) during games: hold the top one.
h700_fast() {
	h700_set cpu "$h700_cpu" performance
	h700_set gpu "$h700_gpu/min_freq" "$(tr ' ' '\n' < "$h700_gpu/available_frequencies" 2>/dev/null | sort -n | tail -n 1)"
	mkdir -p "$h700_state/battery-saver" && touch "$h700_state/battery-saver/h700-port.pause"
}

# h700_memory [MB]: before h700_run, for games that fill the memory. Starting any small process takes 16 KB of it in one piece.
# With the system's own reserve of 4 MB there may be none late in a level, and the kernel then ends the game: 20 MB are kept
# free while it runs. (Not more: what cannot be had is searched for without end.) With MB, that much of what is seldom used
# can be kept compressed as well. Half of that room is filled before the game starts, with what nobody needs meanwhile, most
# of all the menu: in the middle of a level the search for it was seen to take a whole processor core.
h700_memory() {
	h700_reserve=20480; h700_zram=${1:-}
}
h700_squeeze() {
	local i name size was used=0 there=0 spare=/proc/sys/vm/extra_free_kbytes
	[ -n "$h700_reserve" ] || return 0
	h700_set reserve /proc/sys/vm/min_free_kbytes "$h700_reserve"
	[ -n "$h700_zram" ] || return 0
	if [ -e "$h700_state/h700-port-zram" ]; then
		h700_squeezed=1                          # (from a launcher that was killed outright)
	elif [ ! -e /sys/block/zram0 ] && modprobe zram num_devices=1 2>/dev/null; then
		h700_squeezed=1; : > "$h700_state/h700-port-zram"
		echo lz4 > /sys/block/zram0/comp_algorithm 2>/dev/null
		echo "${h700_zram}M" > /sys/block/zram0/disksize && mkswap /dev/zram0 > /dev/null && swapon /dev/zram0
	fi
	grep -q '^/dev/zram0 ' /proc/swaps || { h700_unsqueeze; return 0; }
	h700_set swappiness /proc/sys/vm/swappiness 100
	# As long as more is asked for than there is, the kernel leaves the files in memory alone and puts away what is idle, 80 MB
	# a second. (Only as much more as is wanted: what other programs ask for meanwhile is measured against it, too.)
	while read -r name size _; do
		case $name in MemFree: | 'Active(file):' | 'Inactive(file):') there=$((there + size)) ;; esac
	done < /proc/meminfo
	h700_set spare $spare $((there + h700_zram * 512))
	[ -e "$h700_saved/spare" ] || return 0
	exec 8<> <(:)                                # (nobody writes to it: reading waits without starting a process)
	for ((i = 0; i < 40 && used < h700_zram * 512; i++)); do
		read -r -t 0.05 -u 8
		while read -r name _ _ size _; do [ "$name" != /dev/zram0 ] || used=$size; done < /proc/swaps
	done
	exec 8>&-
	{ read -r _; read -r was; } < "$h700_saved/spare"; echo "$was" > $spare
}
h700_unsqueeze() {
	[ -n "$h700_squeezed" ] || return 0
	h700_squeezed=
	# This takes seconds, for which the menu need not wait. The next start does: this one's lock is held until it is done.
	{ { ! grep -q '^/dev/zram0 ' /proc/swaps || swapoff /dev/zram0; } && echo 1 > /sys/block/zram0/reset && rmmod zram &&
		rm -f "$h700_state/h700-port-zram"; } < /dev/null > /dev/null 2>&1 &
}

# The handheld's number of analog sticks, for games that play differently without them. Unknown models say nothing.
h700_sticks() {
	local model; model=$(cat /boot/boot/knulli.board /boot/boot/batocera.board 2>/dev/null; { tr -d '\0' < /proc/device-tree/model; } 2>/dev/null)
	case "$(echo "$model" | tr 'A-Z ()' 'a-z-  ')" in
	*rg34xx-sp* | *rg34xxsp*) echo 2 ;;
	*rg28xx* | *rg34xx* | *rg35xx-sp* | *rg35xxsp* | *rg35xx-plus* | *rg35xxplus* | *rg35xx-2024* | *rg-sp*) echo 0 ;;
	*rg40xx-v* | *rg40xxv*) echo 1 ;;
	esac
}

h700_run() {
	local name=$1 game combo code log=log.txt; shift
	[ -f "$1" ] || { echo "$name: $(pwd)/$1 is missing"; return 1; }
	# one game at a time: a second start would note the fast clocks as the normal ones
	exec 9> "$h700_state/h700-port.lock"
	# (the one before may still be giving its compressed memory back: h700_unsqueeze. Not every flock can wait by itself.)
	if command -v flock > /dev/null; then
		for ((code = 0; code < 20; code++)); do flock -n 9 && break; sleep 0.5; done
		[ $code -lt 20 ] || { echo "$name: another game is still running"; return 1; }
	fi
	h700_restore   # a launcher that was killed outright left its notes
	trap 'trap "" HUP INT TERM; h700_restore; h700_unsqueeze' EXIT
	trap 'trap "" HUP INT TERM; kill $(jobs -p) 2>/dev/null; wait 2>/dev/null; exit 143' HUP INT TERM
	h700_fast
	h700_squeeze
	[ -n "$ANALOG_STICKS" ] || ANALOG_STICKS=$(h700_sticks)
	[ -n "$ANALOG_STICKS" ] && export ANALOG_STICKS
	sh "$h700_common/stick_fix.sh" 9>&-
	export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/var/run}"
	[ -n "$SDL_GAMECONTROLLERCONFIG" ] || SDL_GAMECONTROLLERCONFIG="$(python3 "$h700_common/sdl_mapping.py" 2>/dev/null)"
	export SDL_GAMECONTROLLERCONFIG
	chmod +x "$1" 2>/dev/null
	{ : > $log; } 2>/dev/null || log=/dev/null   # (a card that cannot be written to: the game says so on the screen)
	# (both add to it: neither writes over the other's lines)
	"$@" >> $log 2>&1 9>&- &
	game=$!
	python3 "$h700_common/exit_combo.py" "$game" >> $log 2>&1 9>&- &
	combo=$!
	wait "$game"; code=$?
	kill "$combo" 2>/dev/null
	# FN + Start ends it with SIGTERM, which the games take as a normal end
	[ $code = 143 ] && code=0
	[ $code = 0 ] || echo "$name ended with code $code: see $(pwd)/log.txt"
	return $code
}

# h700_disc: the name of the disc image in the game's folder.
h700_disc() {
	local f
	for f in disc.rvz disc.wia; do [ -f "$f" ] && { echo "$f"; return 0; }; done
	echo "$(pwd): no disc.rvz here" >&2; echo disc.rvz
}
