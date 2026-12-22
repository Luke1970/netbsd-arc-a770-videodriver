#!/bin/bash
# build-tests.sh - cross-compile the test programs in tests/3d
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$P/build/mesa"; cd "$P/build/mesa"; R=$P/build/sysroot; mkdir -p test; G=$PWD/stage/usr/arc3d
CC="../nbsd-tools/bin/x86_64--netbsd-gcc --sysroot=$R -O2 -Wall -I$G/include -I$R/usr/X11R7/include -I$R/usr/X11R7/include/libdrm"
L="-L$G/lib -L$R/usr/X11R7/lib -Wl,-rpath,/usr/arc3d/lib -Wl,-rpath-link,$G/lib -Wl,-rpath-link,$R/usr/X11R7/lib -Wl,-rpath,/usr/X11R7/lib"
for f in "$P"/tests/3d/*.c; do
	l="-lEGL -lGLESv2 -lm"; grep -q 'X11/' "$f" && l="$l -lX11"; grep -q EGL "$f" || l=; grep -q "GL/glx.h" "$f" && l="-lGL -lX11" || :
	$CC "$f" -o "test/$(basename "$f" .c)" $L $l
done
