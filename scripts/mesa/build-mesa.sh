#!/bin/bash
# build-mesa.sh - cross-build Mesa 24.0.9 (iris) for NetBSD/amd64; about 40 s.
# Works in build/mesa. Needs build/sysroot (libraries and headers copied from a NetBSD system with X).
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$P/build/mesa"; cd "$P/build/mesa"
S=src/x-mesa-24.0.9/mesa-24.0.9
if [ "${1:-}" = clean ] || [ ! -e build/build.ninja ]; then
	rm -rf build
	meson setup build $S --cross-file cross.txt $(cat "$P/work/mesa/mesa-options") > setup.log 2>&1 || { tail setup.log; exit 1; }
fi
nice ninja -C build -k 0 > build.log 2>&1 || { grep -E '^FAILED|error:|undefined' build.log | sort | uniq -c | sort -rn | head -30; exit 1; }
rm -rf stage; DESTDIR=$PWD/stage ninja -C build install > install.log 2>&1
find stage -name '*.so*' -type f | xargs ls -la
