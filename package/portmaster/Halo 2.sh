#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

# (a 32-bit program)
export PORT_32BIT="Y"

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR=/$directory/ports/halo2
BINARY=halo2

cd "$GAMEDIR" || exit 1

# One game at a time: a second start would take the fast clocks for the normal ones. (The game holds the lock, too.)
exec 9> /tmp/h700-port.lock
if command -v flock > /dev/null && ! flock -n 9; then exit 1; fi

> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt" 9>&-) 2>&1

# While the game runs: the CPU at its own top frequency and the GPU at its top step (its governor otherwise keeps it at its
# lowest), and 20 MB of memory kept free (with the system's 4 MB no process can start late in a long level, and the kernel
# ends the game). Everything is put back at the end, also when the launcher itself is stopped; the note is for the next start,
# should it be killed outright.
settings=(/sys/devices/system/cpu/cpufreq/policy0/scaling_governor /sys/class/devfreq/gpu/min_freq
  /proc/sys/vm/min_free_kbytes)
wanted=(performance "$(tr ' ' '\n' 2>/dev/null < /sys/class/devfreq/gpu/available_frequencies | sort -n | tail -n 1)" 20480)
note=/tmp/h700-settings
[ -s $note ] || for i in ${!settings[@]}; do cat ${settings[i]} 2> /dev/null || echo; done > $note
mapfile -t before < $note
put() { [ -z "$2" ] || echo "$2" | $ESUDO tee "$1" > /dev/null 2>&1; }
restore() { for i in ${!settings[@]}; do put ${settings[i]} "${before[i]}"; done; rm -f $note; }
trap restore EXIT
for i in ${!settings[@]}; do [ -z "${before[i]}" ] || put ${settings[i]} "${wanted[i]}"; done

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"

pm_platform_helper "$GAMEDIR/$BINARY" 9>&-

quit=
trap 'quit=1' TERM INT HUP
bash ./run.sh &
run=$!

# gptokeyb2 ends a program with kill -9. It gets a stand-in, and when that is gone the game is asked to end by itself, so that
# it finishes a save under way. This also works while the first start prepares the game. A game that hangs is stopped after a
# while: nothing else would bring the menu back.
exec 7<> <(:)   # (nobody writes to it: reading waits without starting a process)
bash -c 'echo "$0" > /proc/$$/comm; read -r -u 7' "quit-$BINARY" 9>&- &
standin=$!
$GPTOKEYB2 "quit-$BINARY" -c "$GAMEDIR/halo2.ini" 9>&- &
while [ -z "$quit" ] && kill -0 $run && kill -0 $standin; do read -r -t 1 -u 7; done 2> /dev/null
kill $standin $run 2> /dev/null
for ((i = 0; i < 25; i++)); do kill -0 $run 2> /dev/null || break; read -r -t 1 -u 7; done
kill -0 $run 2> /dev/null && kill -9 $(pgrep -P $run) $run 2> /dev/null
wait $run; code=$?
[ $code = 0 ] || [ $code = 143 ] || echo "Halo 2 ended with code $code."

pm_finish
