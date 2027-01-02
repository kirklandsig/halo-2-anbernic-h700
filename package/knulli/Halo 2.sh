#!/bin/bash
# Halo 2: starts the native port in /userdata/h700-ports/halo2
ports=/userdata/h700-ports
if [ ! -f "$ports/common/h700.sh" ]; then
	python3 "$ports/halo2/screen.py" wait 60 "Halo 2 could not start" "The folder h700-ports/common is missing. It is in the zip file of the game: copy it beside h700-ports/halo2.

Press a button to go back."
	exit 1
fi
cd "$ports/halo2" && . "$ports/common/h700.sh" && h700_memory 192 || exit 1
h700_run "Halo 2" ./run.sh
