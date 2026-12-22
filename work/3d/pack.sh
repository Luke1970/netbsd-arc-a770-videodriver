#!/bin/bash
# pack.sh - put Mesa and the tests in arc3d.tar, to be unpacked in / on NetBSD
set -euo pipefail
cd "$(dirname "$0")"; rm -rf pack; mkdir -p pack/usr/arc3d/bin
cp -a stage/usr/arc3d/lib stage/usr/arc3d/share pack/usr/arc3d/ 2>/dev/null || cp -a stage/usr/arc3d/lib pack/usr/arc3d/
rm -rf pack/usr/arc3d/lib/pkgconfig
find test -maxdepth 1 -type f -perm -100 -exec cp {} pack/usr/arc3d/bin/ \;
find pack -name '*.so*' -type f -exec ../nbsd-tools/bin/x86_64--netbsd-strip --strip-unneeded {} \;
tar --owner=0 --group=0 -C pack -cf arc3d.tar usr; ls -la arc3d.tar
