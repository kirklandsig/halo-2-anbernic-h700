#!/bin/bash
# Fetches halo2-decompiled (GPL-3.0-or-later) at the three commits this port is made from into upstream/, which git ignores.
#   upstream/port    the Linux port's graphics, files, input, window
#   upstream/sound   the same port one day later: sound, console, player, saved files
#   upstream/game    the game itself, and the reader of disc images
# UPSTREAM=/path/or/url takes the commits from somewhere else, for example a local clone.
set -eu; cd "$(dirname "$0")/.."
url=${UPSTREAM:-https://github.com/kirklandsig/halo2-decompiled.git}
port=cc5e616fc71b21e43b8565229694e263447fe8d6
sound=c6485f2591fa16f351868378b58a6ca5ae949684
game=6f2a777c18b306d80a09c280986099bd4c818baf
mkdir -p upstream; [ -d upstream/git ] || git init -q --bare upstream/git
get(){ # folder commit paths...
	local to=upstream/$1 commit=$2; shift 2
	[ "$(cat "$to/COMMIT" 2>/dev/null)" = "$commit" ] && return
	git -C upstream/git cat-file -e "$commit^{commit}" 2>/dev/null || git -C upstream/git fetch -q --no-tags --depth=1 "$url" "$commit"
	rm -rf "$to"; mkdir -p "$to"
	git -C upstream/git archive "$commit" "$@" | tar -x -C "$to"
	echo "$commit" > "$to/COMMIT"; echo "$to: $commit"
}
get port $port port LICENSE README.md LEGAL.md PROVENANCE.md
get sound $sound port
get game $game src include port/compat port/platform tools/xiso_extract.py
