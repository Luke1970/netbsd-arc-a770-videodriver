#!/bin/bash
# get-sysroot.sh [release directory] - NetBSD's headers and libraries for the X
# driver and Mesa, from NetBSD's own binary sets (about 300 MB to download).
# Makes work/sysroot and lets arc-x/sysroot and 3d/sysroot point to it.
# The X driver must match the X server: use the sets of the NetBSD you run. The
# default is the newest build of NetBSD-current for amd64.
set -euo pipefail
cd "$(dirname "$0")"
U=${1:-https://nycdn.netbsd.org/pub/NetBSD-daily/HEAD/latest/amd64}
[ ! -e sysroot ] || { echo "work/sysroot exists; remove it first"; exit 1; }
# "latest" can change during the download; settle on one build.
U=$(curl -fsSL -o /dev/null -w '%{url_effective}' "$U/binary/sets/"); U=${U%/}
echo "from $U"
mkdir -p sets; curl -fsS -o sets/SHA512 "$U/SHA512"; pids=()
for s in base comp xbase xcomp xserver; do curl -fsS -o "sets/$s.tar.xz" "$U/$s.tar.xz" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p"; done
for s in base comp xbase xcomp xserver; do
	w=$(sed -n "s/^SHA512 ($s.tar.xz) = //p" sets/SHA512)
	echo "$w  sets/$s.tar.xz" | sha512sum -c -
done
rm -rf sysroot.new; mkdir sysroot.new
for s in base comp xbase xcomp xserver; do
	tar -C sysroot.new --no-same-owner --no-same-permissions --exclude=./dev --exclude=./etc --exclude=./var \
	    --exclude=./usr/share --exclude=./usr/tests -xJf "sets/$s.tar.xz"
done
for f in lib/libc.so usr/lib/crt0.o usr/include/stdio.h usr/X11R7/include/xorg/xf86.h usr/X11R7/lib/pkgconfig/x11.pc; do
	[ -e "sysroot.new/$f" ] || { echo "missing $f"; exit 1; }
done
mv sysroot.new sysroot; echo "$U" > sysroot/FROM; rm -r sets
for d in arc-x 3d; do [ -e $d/sysroot ] || ln -s ../sysroot $d/sysroot; done
echo "work/sysroot is ready"
