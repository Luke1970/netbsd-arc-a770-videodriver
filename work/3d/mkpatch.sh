#!/bin/bash
# mkpatch.sh <original mesa tree> - write patches/ from our changed tree
cd "$(dirname "$0")"; M=src/x-mesa-24.0.9/mesa-24.0.9
for f in src/loader/loader.c src/loader/loader_dri3_helper.{c,h} src/egl/drivers/dri2/egl_dri2.c src/glx/dri3_glx.c src/gallium/drivers/iris/iris_{resource,blit}.c; do
	diff -u --label a/$f --label b/$f "$1/$f" $M/$f; done > patches/mesa-24.0.9-netbsd-arc.patch
grep -c '^@@' patches/mesa-24.0.9-netbsd-arc.patch
