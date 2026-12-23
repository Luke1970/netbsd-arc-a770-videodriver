#!/bin/sh
# build-mesa-on-netbsd.sh [clean] - build Mesa 24.0.9 (OpenGL) for this driver on
# NetBSD/amd64 itself. Needs the sets comp, xbase and xcomp, and from pkgsrc meson,
# py*-mako and py*-packaging for the Python that meson uses, bison, glslang and pkgconf.
# The result is build/mesa/arc3d.tar; build-on-netbsd.sh and install.sh take it along.
# Nothing is installed, and NetBSD's own Mesa is not touched.
set -eu
P=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$P/build/mesa"; cd "$P/build/mesa"; H=$(pwd); V=24.0.9; M=src/x-mesa-$V/mesa-$V; X=/usr/X11R7
PATH=$PATH:/usr/pkg/bin; export PATH
die() { echo "build-mesa-on-netbsd: $*" >&2; exit 1; }
[ "$(uname -s)" = NetBSD ] && [ "$(uname -m)" = amd64 ] || die "this is not NetBSD/amd64"
command -v cc > /dev/null || die "no compiler (set comp)"
[ -f $X/lib/pkgconfig/libdrm.pc ] || die "no X headers (set xcomp)"
for p in meson ninja bison flex glslangValidator pkg-config; do
	command -v $p > /dev/null || die "$p is missing, see README.md for the packages"
done
py=$(sed -n '1s/^#! *//p' "$(command -v meson)")
$py -c 'import mako, packaging' 2> /dev/null ||
	die "$py, which meson uses, lacks mako or packaging (packages py*-mako, py*-packaging)"

mkdir -p src
T=src/mesa-$V.tar.xz
[ -e $T ] || ftp -o $T https://archive.mesa3d.org/mesa-$V.tar.xz
[ "$(cksum -n -a sha256 $T | cut -d' ' -f1)" = \
  51aa686ca4060e38711a9e8f60c8f1efaa516baf411946ed7f2c265cd582ca4c ] || die "$T is damaged"
if [ ! -e $M ]; then
	rm -rf src/new; mkdir src/new; tar -C src/new -xJf $T
	patch -d src/new/mesa-$V -p1 -N < "$P/work/mesa/patches/mesa-$V-netbsd-arc.patch"
	mv src/new src/x-mesa-$V
fi

# The shim that finds /dev/arc3d, linked into Mesa ahead of libdrm; and .pc files
# for it and for two libraries for which NetBSD has none.
N=$H/native; mkdir -p "$N"
cc -O2 -Wall -fPIC -I$X/include -I$X/include/libdrm -c "$P/work/mesa/arcdrm_netbsd.c" -o "$N/arcdrm.o"
rm -f "$N/libarcdrm.a"; ar rcs "$N/libarcdrm.a" "$N/arcdrm.o"
printf 'Name: expat\nDescription: expat\nVersion: 2.7.1\nLibs: -lexpat\n' > "$N/expat.pc"
printf 'Name: zlib\nDescription: zlib\nVersion: 1.3.1\nLibs: -lz\n' > "$N/zlib.pc"
v=$(sed -n 's/^Version: *//p' $X/lib/pkgconfig/libdrm.pc)
printf 'Name: libdrm\nDescription: libdrm\nVersion: %s\nLibs: -L%s -larcdrm -L%s/lib -ldrm\nCflags: -I%s/include -I%s/include/libdrm\n' \
    "$v" "$N" $X $X $X > "$N/libdrm.pc"
PKG_CONFIG_LIBDIR=$N:$X/lib/pkgconfig:$X/share/pkgconfig; export PKG_CONFIG_LIBDIR

# Mesa looks for "python3"; pkgsrc's has its version in the name.
mkdir -p "$N/bin"; ln -sf "$py" "$N/bin/python3"; PATH=$N/bin:$PATH
B=build-native
if [ "${1:-}" = clean ] || [ ! -e $B/build.ninja ]; then
	rm -rf $B
	L="-L$X/lib -Wl,-z,nodelete -Wl,-rpath,/usr/arc3d/lib -Wl,-rpath,$X/lib"
	# TLS: Mesa's test says yes to "gnu2", but NetBSD/amd64's ld.elf_so cannot
	# load libraries made that way (no R_X86_64_TLSDESC).
	t=-mtls-dialect=gnu
	CFLAGS="$t -Wno-error=format -I$X/include" CXXFLAGS="$t -I$X/include" LDFLAGS="$L" \
	    meson setup $B $M $(cat "$P/work/mesa/mesa-options") > setup-native.log 2>&1 ||
		{ tail -20 setup-native.log; die "setup failed, see $H/setup-native.log"; }
fi
echo "building Mesa"
nice ninja -C $B > build-native.log 2>&1 ||
	{ tail -30 build-native.log; die "build failed, see $H/build-native.log"; }
rm -rf stage-native pack-native
DESTDIR=$H/stage-native ninja -C $B install > install-native.log 2>&1

G=$H/stage-native/usr/arc3d; D=pack-native/usr/arc3d; mkdir -p $D/bin
for f in "$P"/tests/3d/*.c; do
	l=; if grep -q EGL "$f"; then l="-lEGL -lGLESv2 -lm"; fi
	if grep -q X11/ "$f" && [ -n "$l" ]; then l="$l -lX11"; fi
	if grep -q GL/glx.h "$f"; then l="-lGL -lX11"; fi
	cc -O2 -Wall -I"$G/include" -I$X/include -I$X/include/libdrm "$f" -o $D/bin/$(basename "$f" .c) \
	    -L"$G/lib" -L$X/lib -Wl,-rpath,/usr/arc3d/lib -Wl,-rpath,$X/lib -Wl,-rpath-link,"$G/lib" $l
done
cp "$P/scripts/install/arc3d" "$P/tests/3d/arc3d-test" $D/bin/; chmod 755 $D/bin/*
cp -R "$G/lib" "$G/share" $D/; rm -rf $D/lib/pkgconfig
find $D -name '*.so*' -type f -exec strip --strip-unneeded {} \;
# The names under which NetBSD's programs look for the libraries.
ln -s libGL.so.1 $D/lib/libGL.so.3; ln -s libEGL.so.1 $D/lib/libEGL.so.0
tar --uid 0 --gid 0 -C pack-native -cf arc3d.tar usr
if [ -d "$P/arc-install" ]; then cp arc3d.tar "$P/arc-install/"; fi
echo "Mesa $V is ready:"; ls -l "$H/arc3d.tar"
