#!/bin/sh
# build-on-netbsd.sh [source directory] - build the kernel modules and the X
# driver on NetBSD/amd64 itself, for the kernel that is running. Needs only
# NetBSD's own sets (comp, xbase, xcomp, xserver) and the kernel source, by
# default in /usr/src. Run as a user who may write there, such as root.
# The result is arc-install/ in the top directory; install it with
#     sh arc-install/install.sh arc-install
# 3D (Mesa) is not built here; work/3d/arc3d.tar is taken along if it exists.
set -eu
W=$(cd "$(dirname "$0")" && pwd); S=${1:-/usr/src}; X=/usr/X11R7
die() { echo "build-on-netbsd: $*" >&2; exit 1; }
[ "$(uname -s)" = NetBSD ] && [ "$(uname -m)" = amd64 ] || die "this is not NetBSD/amd64"
[ -f "$S/sys/sys/param.h" ] || die "no kernel source in $S (set syssrc)"
V=$(uname -r)
s=$(sed -n 's/^#define[[:space:]]*__NetBSD_Version__.*NetBSD \([0-9.]*[0-9]\).*/\1/p' "$S/sys/sys/param.h")
[ "$s" = "$V" ] || die "the source is of NetBSD $s, but NetBSD $V is running"
command -v cc > /dev/null || die "no compiler (set comp)"
[ -f $X/include/xorg/xf86.h ] || die "no X server headers (set xcomp)"

D=$W/../arc-install; rm -rf "$D"; mkdir "$D"
for m in drmkms_ttm_lx arc_lx; do
	echo "module $m"
	mkdir -p "$S/sys/modules/$m"
	cp "$W/netbsd-modules/$m/Makefile" "$S/sys/modules/$m/"
	(cd "$S/sys/modules/$m" && make ARC_TOP="$W" cleandir &&
	 make -j "$(sysctl -n hw.ncpuonline)" ARC_TOP="$W" dependall) > "$W/build-$m.log" 2>&1 ||
		{ tail -30 "$W/build-$m.log"; die "$m failed, see $W/build-$m.log"; }
	cp "$(cd "$S/sys/modules/$m" && make ARC_TOP="$W" -V '${.OBJDIR}')/$m.kmod" "$D/"
done
echo "X driver"
cc -O2 -Wall -Wno-unused-parameter -fPIC -shared -o "$D/arc_drv.so" "$W/arc-x/arc_drv.c" \
    -I"$W/arc-lx" -isystem $X/include/xorg -isystem $X/include/pixman-1 -isystem $X/include
echo "$V" > "$D/version"
cp "$W/install/install.sh" "$W/install/arcvideo" "$W/install/arcgetty" "$D/"
if [ -f "$W/3d/arc3d.tar" ]; then cp "$W/3d/arc3d.tar" "$D/"; fi
echo "ready for NetBSD $V:"; ls -l "$D"
