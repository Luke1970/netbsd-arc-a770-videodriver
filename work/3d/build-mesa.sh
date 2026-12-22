#!/bin/bash
# build-mesa.sh - cross-build Mesa 24.0.9 (iris) for NetBSD/amd64; about 40 s.
# Needs sysroot/ (libraries and headers copied from a NetBSD system with X).
set -euo pipefail
cd "$(dirname "$0")"
S=src/x-mesa-24.0.9/mesa-24.0.9
if [ "${1:-}" = clean ] || [ ! -e build/build.ninja ]; then
	rm -rf build
	meson setup build $S --cross-file cross.txt --buildtype=release \
	    --prefix=/usr/arc3d -Dplatforms=x11 -Dgallium-drivers=iris \
	    -Dvulkan-drivers= -Dllvm=disabled -Dglx=disabled -Degl=enabled \
	    -Dgbm=enabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true \
	    -Dshared-glapi=enabled -Dvalgrind=disabled -Dlibunwind=disabled \
	    -Dzstd=disabled -Dgallium-va=disabled -Dgallium-vdpau=disabled \
	    -Dbuild-tests=false -Dglvnd=false -Dlmsensors=disabled \
	    -Dxmlconfig=enabled > setup.log 2>&1 || { tail setup.log; exit 1; }
fi
nice ninja -C build -k 0 > build.log 2>&1 || { grep -E '^FAILED|error:|undefined' build.log | sort | uniq -c | sort -rn | head -30; exit 1; }
rm -rf stage; DESTDIR=$PWD/stage ninja -C build install > install.log 2>&1
find stage -name '*.so*' -type f | xargs ls -la
