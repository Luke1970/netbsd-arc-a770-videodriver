#!/bin/bash
# pack.sh - put Mesa and the tests in arc3d.tar, to be unpacked in / on NetBSD
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$P/build/mesa"; cd "$P/build/mesa"; rm -rf pack; mkdir -p pack/usr/arc3d/bin
cp -a stage/usr/arc3d/lib stage/usr/arc3d/share pack/usr/arc3d/ 2>/dev/null || cp -a stage/usr/arc3d/lib pack/usr/arc3d/
rm -rf pack/usr/arc3d/lib/pkgconfig
find test -maxdepth 1 -type f -perm -100 -exec cp {} pack/usr/arc3d/bin/ \;
find pack -name '*.so*' -type f -exec ../nbsd-tools/bin/x86_64--netbsd-strip --strip-unneeded {} \;
cp "$P/scripts/install/arc3d" "$P/tests/3d/arc3d-test" pack/usr/arc3d/bin/
# The names under which NetBSD's programs look for the libraries.
ln -s libGL.so.1 pack/usr/arc3d/lib/libGL.so.3; ln -s libEGL.so.1 pack/usr/arc3d/lib/libEGL.so.0
# Meson leaves the build machine's sysroot in the search path; cut it off.
python3 - "$P/build/sysroot" <<'EOF'
import sys,pathlib
bad=(":"+sys.argv[1]).encode()
for f in pathlib.Path("pack").rglob("*"):
    if f.is_file() and not f.is_symlink():
        b=f.read_bytes(); i=b.find(bad); n=0
        while i>=0:
            e=b.index(0,i); b=b[:i]+bytes(e-i)+b[e:]; n+=1; i=b.find(bad)
        if n: f.write_bytes(b)
EOF
tar --owner=0 --group=0 -C pack -cf arc3d.tar usr; ls -la arc3d.tar
