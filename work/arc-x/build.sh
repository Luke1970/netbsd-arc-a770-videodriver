#!/bin/sh
# build.sh - cross-compile the user programs for NetBSD/amd64 (run as user).
set -eu
cd "$(dirname "$0")"
CC="../nbsd-tools/bin/x86_64--netbsd-gcc --sysroot=$PWD/sysroot"
$CC -O2 -Wall -Wextra -Wno-unused-but-set-variable -static -o fbbench fbbench.c
X=$PWD/sysroot/usr/X11R7
$CC -O2 -Wall -Wno-unused-parameter -fPIC -shared -o arc_drv.so arc_drv.c \
    -I../arc-lx -isystem $X/include/xorg -isystem $X/include/pixman-1 -isystem $X/include
$CC -O2 -Wall -static -o xscroll xscroll.c -isystem $X/include -L$X/lib \
    -lX11 -lxcb -lXau -lXdmcp
