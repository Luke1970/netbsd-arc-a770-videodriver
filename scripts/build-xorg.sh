#!/bin/sh
# build-xorg.sh - cross-compile the X driver and its test programs for NetBSD/amd64 (run as user).
set -eu
cd "$(dirname "$0")/.."; O=build/xorg; mkdir -p $O
CC="build/nbsd-tools/bin/x86_64--netbsd-gcc --sysroot=$PWD/build/sysroot"
$CC -O2 -Wall -Wextra -Wno-unused-but-set-variable -static -o $O/fbbench tests/xorg/fbbench.c
X=$PWD/build/sysroot/usr/X11R7
$CC -O2 -Wall -Wno-unused-parameter -fPIC -shared -o $O/arc_drv.so work/xorg/arc_drv_netbsd.c \
    -Iwork/arc_lx -isystem $X/include/xorg -isystem $X/include/pixman-1 -isystem $X/include
$CC -O2 -Wall -static -o $O/xscroll tests/xorg/xscroll.c -isystem $X/include -L$X/lib \
    -lX11 -lxcb -lXau -lXdmcp
