#!/bin/sh
# build-module.sh - cross-build NetBSD modules by name (run as user).
# MKCTF=no: nbctfconvert fails in this cross environment.
set -eu
W=$(cd "$(dirname "$0")" && pwd)
for m in "$@"; do
	(cd "$W/nbsd-src/sys/modules/$m" &&
	 "$W/nbsd-tools/bin/nbmake-amd64" -j8 MKCTF=no obj &&
	 "$W/nbsd-tools/bin/nbmake-amd64" -j8 MKCTF=no dependall) \
	 > "$W/nbsd-obj/build-$m.log" 2>&1 || {
		echo "BUILD FAILED: $m"; grep -E 'error|undefined' "$W/nbsd-obj/build-$m.log" | head -40; exit 1; }
	echo "built $m"
done
