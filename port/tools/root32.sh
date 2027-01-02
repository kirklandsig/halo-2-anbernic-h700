#!/bin/bash
# The 32-bit system files the player is built with, in root32/ (not in git): Debian 11's, so that the program asks for no newer glibc than
# 2.31. Only headers and libraries are taken out of the packages, nothing of them runs.
set -eu; cd "$(dirname "$0")/.."; mkdir -p root32/debs; cd root32/debs
get(){ # sha256 path: from Debian's archive of all its versions
	local f=${2##*/}
	[ -f "$f" ] || { curl -fsSL --retry 5 --retry-delay 20 -o "$f.new" "https://snapshot.debian.org/archive/debian/$2"; mv "$f.new" "$f"; }
	echo "$1  $f" | sha256sum -c --quiet -
}
d=20240901T000000Z/pool/main
get 2b8a57429fd1999ae15c144a09a37a2c37a02ec1c5a5e07eded65455934e3b08 $d/g/glibc/libc6_2.31-13+deb11u11_armhf.deb
get df0dba727d08f98e4fc187fdad0ed2158b3c14507a1b765a03aec25e423fe151 $d/g/glibc/libc6-dev_2.31-13+deb11u11_armhf.deb
get fd207920cfa0e0322f4b6b1428883ba1f7b4018a086ac61caab1c2957e1e32bc $d/l/linux/linux-libc-dev_5.10.223-1_armhf.deb
get c00e1a23851ebcb64b8d31e309e32399b1132cc7ba8eb55e8fed1c842c65beca $d/g/gcc-10/libstdc++-10-dev_10.2.1-6_armhf.deb
get 74061bfde97be2c26b160cc81292ea58e3867023aa239abc8f35fed585d9c290 $d/g/gcc-10/libgcc-10-dev_10.2.1-6_armhf.deb
get fe3761d124b641ea093de82bc23c20453785daed5c0b40b08d62a8e3c747ce7c 20220110T204955Z/pool/main/s/simde/libsimde-dev_0.7.2-6_all.deb
cd ..; for f in debs/*.deb; do dpkg-deb -x "$f" .; done
# links to /lib/... stay inside root32
find . -type l -lname '/*' | while read -r l; do ln -sfn "$(realpath -m --relative-to="$(dirname "$l")" ".$(readlink "$l")")" "$l"; done
