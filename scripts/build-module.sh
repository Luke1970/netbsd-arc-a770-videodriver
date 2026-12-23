#!/bin/sh
# build-module.sh - cross-build NetBSD modules by name (run as user).
# MKCTF=no: nbctfconvert fails in this cross environment.
# SRC, OBJ, TOOLS: other trees than nbsd-*; upgrade-kernel.sh uses them.
set -eu
W=$(cd "$(dirname "$0")/.." && pwd)
S=${SRC:-$W/build/nbsd-src}; O=${OBJ:-$W/build/nbsd-obj}; T=${TOOLS:-$W/build/nbsd-tools}
unset SRC OBJ TOOLS		# make(1) would take these from the environment
export ARC_TOP="$W/work"
S=$(realpath "$S"); O=$(realpath "$O")	# make(1) derives the object directory from the real path
"$W/scripts/linux-source.sh"
for m in "$@"; do
	d=$W/work/$m; [ -e "$d/Makefile" ] || d=$W/tests/$m
	mkdir -p "$S/sys/modules/$m"
	cmp -s "$d/Makefile" "$S/sys/modules/$m/Makefile" || cp -f "$d/Makefile" "$S/sys/modules/$m/"
	(cd "$S/sys/modules/$m" &&
	 "$T/bin/nbmake-amd64" -j8 MKCTF=no obj &&
	 "$T/bin/nbmake-amd64" -j8 MKCTF=no dependall) \
	 > "$O/build-$m.log" 2>&1 || {
		echo "BUILD FAILED: $m"; grep -E 'error|undefined' "$O/build-$m.log" | head -40; exit 1; }
	echo "built $m"
done
