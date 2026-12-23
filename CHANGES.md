# Changes

Newest first. `git log` has the details of each commit. Results of the driver itself,
step by step, are in `notes` (in Dutch).

## 2026-12-23: trace in the X driver; skipped frames under Xfce explained

New option for the X driver, off by default: `Option "Trace" "file"`. It records when
frames arrive and when they are sent to the monitor, and writes that to the file when X
ends. `tests/vsync-trace.py` reads it and shows per run where frames got lost.

New tests: `tests/on-netbsd/vsync-compositor.sh` runs `vsync.c` with the compositor of
Xfce (xfwm4) off and on, and puts the user's setting back. It is now part of the automatic
boot test. `tests/autoboot/arm.sh --installed --vsync-many` does 40 such runs with a trace.

Result on NetBSD 11.99.11 without a VM: with the compositor off all 20 runs passed, with it
on 14 of 20 failed. This is the fault of `vsync.c` in the entry below. The frames are not
lost in our driver: in the failed runs fewer frames reach it, because xfwm4 asks for its
own frame too late. Those requests lie 10 ms apart, one clock tick of NetBSD (`HZ` 100), so
a short timer in xfwm4 is the likely reason. That is not proven. Nothing in the driver was
changed for it.

Not explained: one run with the compositor on showed four different pictures instead of two.

## 2026-12-23: missing triangles in larger programs fixed

**Every version before this one draws wrongly in larger programs: rebuild and install
`arc_lx` again.** In OpenArena, SuperTuxKart and Firefox triangles and parts of letters
were missing. The small test programs did not show it.

Cause: the driver did not answer Mesa's question for the hardware configuration
(`DRM_I915_QUERY_HWCONFIG_BLOB`). Mesa then assumed 768 KB of URB, the memory between the
shader stages; this card has 480 KB. Programs that pass much data from vertex to pixel
shader ran past its end. The driver now answers with the values that Linux reports for
this card (`gem_hwconfig[]` in `work/arc_lx/arc_gem_netbsd.h`).

Also fixed: the driver cleared the multicast bit of three steering registers, so that some
settings, such as the TLB invalidation mode, reached only one of several units. This was
not the cause of the missing triangles. `mcr_check()` now reads every unit at the start.

New tests, which compare every pixel: `tests/3d/scene.c` (twelve ways of drawing, as games
do) and `tests/3d/stream.c` (new data in every frame). `tests/kvm/run-big.sh` runs the
larger programs in X.

Tested on a real A770 lent to a virtual machine: before, two of the twelve modes of
`scene.c` failed in every run; now all have 0 wrong frames, also with four programs at a
time and beside a program in X. The pictures of the three larger programs are complete.
glmark2 and Neverball were not repeated.

Also tested on NetBSD 11.99.11 without a VM: `scene.c` and `stream.c` have 0 wrong frames
and Firefox draws the WebGL page completely. In that boot one other test failed,
`tests/3d/vsync.c`: 50 new pictures in 150 refreshes instead of 150, without tearing. The
desktop was Xfce with its compositor on; before, with ctwm, the test passed. That the
compositor is the cause is likely but not proven.

The automatic boot test now includes these tests (`tests/on-netbsd/installed-3d.sh`) and
keeps its logs after a hang; `tests/kvm/installed-rehearsal.sh` rehearses it in a VM.

## 2026-12-23: new code separated from that of others

New code now has `_netbsd` in the name of the file or its directory. Files of others are in
`work/third-party`, exactly as in the original, and our changes in Linux's files became
a patch, `work/patches/linux-6.6.patch`. `scripts/linux-source.sh` puts them together in
`build/linux-6.6`; the build scripts run it.

| Before (in `work`) | Now (in `work`) |
|---|---|
| `arc_lx/arc_lx.c` | `arc_lx/arc_lx_netbsd.c` |
| `arc_lx/arc_{gem,gpu,rcs,sched,vbl}.h`, `arcfbio.h` | the same with `_netbsd.h` |
| `arc_lx/compat` | `arc_lx/include_netbsd` |
| `arc_lx/linux`, `arc_lx/include/drm` | `third-party/linux-6.6` |
| `arc_lx/include/arc_i915_drm.h` | `third-party/mesa-24.0.9/include/drm-uapi/i915_drm.h` |
| `drmkms_ttm_lx/linux` | `third-party/linux-6.6` |
| `drmkms_ttm_lx/glue/ttm_netbsd_glue.c` | `drmkms_ttm_lx/ttm_glue_netbsd.c` |
| `drmkms_ttm_lx/glue/ttm_netbsd_debug.h` | `drmkms_ttm_lx/ttm_debug_netbsd.h` |
| `drmkms_ttm_lx/glue/ttm_lx_namespace.h` | `drmkms_ttm_lx/ttm_namespace_netbsd.h` |
| `drmkms_ttm_lx/shim/include` | `drmkms_ttm_lx/include_netbsd`; seven headers from OpenBSD: `third-party/openbsd` |
| `drmkms_ttm_lx/shim/include/drm/ttm` | removed: second copies that were not used |
| `xorg/arc_drv.c` | `xorg/arc_drv_netbsd.c` |
| `mesa/shim/arcdrm.c` | `mesa/arcdrm_netbsd.c` |

Two mixed files were split: `linux/pgtable.h` (OpenBSD's, and ours that includes it and
adds to it), and Mesa's `i915_drm.h`, in which we had changed one `#include`.

The names of what is installed did not change.

Tested: the compiled code of both modules is the same as before, instruction by
instruction; only names of source files in messages differ. The X driver and Mesa build,
the four VM tests pass, and so does the README followed literally on a clean NetBSD
11.99.11 in a VM, Mesa included. Not repeated on the real card.

## 2026-12-22: new layout, history rewritten

### The directories

`work` used to hold everything. It now holds only the source that is compiled.
The code of the driver did not change; only paths in scripts, Makefiles, one `#include`
and a few comments did.

| Before | Now |
|---|---|
| `work/arc-lx` | `work/arc_lx` |
| `work/fase2-ttm-linux` | `work/drmkms_ttm_lx/linux` |
| `work/fase2-ttm/glue`, `shim` | `work/drmkms_ttm_lx/glue`, `shim` |
| `work/netbsd-modules/<module>/Makefile` | next to the source of the module |
| `work/arc-x/arc_drv.c` | `work/xorg/arc_drv.c` |
| `work/3d`: patch, shim, options | `work/mesa` |
| `work/3d`: scripts | `scripts/mesa` |
| `work/3d/test`, `arc3d-test`, `t.sh`, `x.sh` | `tests/3d` |
| `work/3d/arc3d` | `scripts/install/arc3d` |
| `work/build-*.sh`, `get-sysroot.sh`, `upgrade-kernel.sh`, `mktree.py` | `scripts` |
| `work/fase2-ttm/preflight.sh` | `scripts/preflight.sh` |
| `work/arc-x/build.sh` | `scripts/build-xorg.sh` |
| `work/install` | `scripts/install`; `collect.sh` in `scripts`, `installed-test.sh` in `tests` |
| `work/kvm-test` | `tests/kvm` |
| `work/lexar-modload-bundle` | `tests/on-netbsd` |
| `work/autoboot` | `tests/autoboot` |
| `work/fase2-ttm/selftest` | `tests/ttm_lx_selftest` |
| `work/arc-kvm.sh`, `selftest.sh` | `tests` |
| `work/arc-x/fbbench.c`, `xscroll.c` | `tests/xorg` |
| `work/arc-x/attic` | `notes/attic` |
| downloads and build results, in `work` | `build` |

Also new: `work/README.md`, and `scripts/build-module.sh` now copies the Makefile into
NetBSD's source tree itself.

Tested with the new layout: both modules, the X driver and Mesa built on Linux; the
four VM tests (TTM, `arc_lx`, console and X, X with the GPU); and the README followed
literally on a clean NetBSD 11.99.11 in a VM, Mesa included. Not repeated on the real card.

### Mappings of pages that are not contiguous

A new test in the TTM self-test, after a question in issue #1. It shuffles the pages of a
buffer, compares the physical address of every page, writes through the mapping and reads
back through the direct map; for `vmap()` and for whole and partial buffer mappings. It
found no error. It does fail, as it should, when `vmap()` is broken on purpose. Run in a
VM only, not on the real card.

### The history

The commit messages named Claude as co-author, so GitHub listed it as a contributor.
Only a person can be responsible for this work, so those lines were removed, together
with links to the working sessions. That Claude Code was used is stated in the README.

All commits up to then got a new number. Their content, author and date are the same.
A clone from before this change does not fit any more: clone again, or run
`git fetch` and `git reset --hard origin/main` (this discards your own changes).

| Old | New | Commit |
|---|---|---|
| `a1a1b71` | `2b55277` | Intel Arc A770 driver for NetBSD: 4K console and GPU-assisted X |
| `6d6a505` | `e28055c` | Run commands on the render engine (RCS0); test the real card in KVM |
| `76ed396` | `dddecb4` | 3D: /dev/arc3d with the i915 calls Mesa's iris needs; Mesa draws on NetBSD |
| `b3599ba` | `2667682` | 3D in X windows: DRI3/Present in the X driver, shared buffers, GLX |
| `eacf4b3` | `3eb2768` | Boot test with 3D programs in X, checked by the pipe CRC |
| `66794cb` | `cc27a2b` | Install 3D: arcvideo, /dev/arc3d, arc3d command, deploy script |
| `4c01498` | `3aaab00` | README and notes: 3D works, installed and checked on the real card |
| `19fd55a` | `74afff2` | 3D: GPU clock control, batches in the background with interrupts |
| `e97e697` | `46f5c9f` | Vertical blanking: frames in step with the monitor |
| `61581d1` | `60db35a` | Two screen buffers against tearing; monitors that need no scaling |
| `d23e3af` | `20f4310` | See a flip as soon as the plane has it; copy covered boxes once |
| `bd91b29` | `487f36c` | Tear-free 3D verified on the monitor; installed version tested |
| `319b524` | `bb2e5f4` | Keyboard in X, kernel upgrade script, complete build instructions |
| `64c10db` | `e2957dd` | Build and install on NetBSD itself; that is now the primary way |
| `e8d2cf5` | `761b287` | Notes: building on NetBSD itself |
| `80f95f0` | `346b7ff` | Build Mesa on NetBSD itself |
| `f0b868c` | `1398926` | Notes: search path of the Mesa built on NetBSD |
| `82d45a4` | `80543e0` | Mesa built on NetBSD draws on the real card |
| `84c9996` | `419b9eb` | Notes: the driver built on NetBSD has the same instructions as the cross-built one |
| `0722a91` | `91919d8` | Notes: keyboard confirmed on the real machine |
