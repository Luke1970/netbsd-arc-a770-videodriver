#!/bin/bash
# get-mesa.sh - fetch and patch Mesa 24.0.9, and make what its build needs
# besides the sysroot: the libarcdrm shim, pkg-config files and cross.txt.
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$P/build/mesa"; cd "$P/build/mesa"; V=24.0.9; T=src/mesa-$V.tar.xz; D=src/x-mesa-$V; W=$P/build
mkdir -p src pc shim
[ -e $T ] || curl -fsS -o $T https://archive.mesa3d.org/mesa-$V.tar.xz
echo "51aa686ca4060e38711a9e8f60c8f1efaa516baf411946ed7f2c265cd582ca4c  $T" | sha256sum -c -
if [ ! -e $D ]; then
	rm -rf $D.new; mkdir $D.new; tar -C $D.new -xJf $T
	patch -d $D.new/mesa-$V -p1 -N < "$P/work/mesa/patches/mesa-$V-netbsd-arc.patch"
	mv $D.new $D
fi
R=$W/sysroot; B=../nbsd-tools/bin/x86_64--netbsd
$B-gcc --sysroot="$R" -O2 -Wall -fPIC -I"$R/usr/X11R7/include" -I"$R/usr/X11R7/include/libdrm" -c "$P/work/mesa/arcdrm_netbsd.c" -o shim/arcdrm.o
rm -f shim/libarcdrm.a; $B-ar rcs shim/libarcdrm.a shim/arcdrm.o
# NetBSD has no .pc files for these two, and ours puts the shim before libdrm.
printf 'prefix=/usr\nName: expat\nDescription: expat\nVersion: 2.7.1\nLibs: -lexpat\nCflags:\n' > pc/expat.pc
printf 'prefix=/usr\nName: zlib\nDescription: zlib\nVersion: 1.3.1\nLibs: -lz\nCflags:\n' > pc/zlib.pc
v=$(sed -n 's/^Version: *//p' ../sysroot/usr/X11R7/lib/pkgconfig/libdrm.pc)
cat > pc/libdrm.pc <<EOF
prefix=/usr/X11R7
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libdrm
Description: Userspace interface to kernel DRM services
Version: $v
Libs: -L$PWD/shim -larcdrm -L\${libdir} -Wl,-R/usr/X11R7/lib -ldrm
Cflags: -I\${includedir} -I\${includedir}/libdrm
EOF
sed "s|@WORK@|$W|" "$P/scripts/mesa/cross.txt.in" > cross.txt
echo "Mesa $V is ready to build"
