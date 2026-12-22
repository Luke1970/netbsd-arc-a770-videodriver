#!/bin/sh
# build-module.sh - cross-build NetBSD modules by name (run as user).
# MKCTF=no: nbctfconvert fails in this cross environment.
# SRC, OBJ, TOOLS: other trees than nbsd-*; upgrade-kernel.sh uses them.
set -eu
W=$(cd "$(dirname "$0")" && pwd)
S=${SRC:-$W/nbsd-src}; O=${OBJ:-$W/nbsd-obj}; T=${TOOLS:-$W/nbsd-tools}
unset SRC OBJ TOOLS		# make(1) would take these from the environment
export ARC_TOP="$W"
for m in "$@"; do
	(cd "$S/sys/modules/$m" &&
	 "$T/bin/nbmake-amd64" -j8 MKCTF=no obj &&
	 "$T/bin/nbmake-amd64" -j8 MKCTF=no dependall) \
	 > "$O/build-$m.log" 2>&1 || {
		echo "BUILD FAILED: $m"; grep -E 'error|undefined' "$O/build-$m.log" | head -40; exit 1; }
	echo "built $m"
done
