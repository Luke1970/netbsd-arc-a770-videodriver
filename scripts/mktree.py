#!/usr/bin/python3
"""mktree.py <repository> - write tree.txt: every file, with a short explanation.
Fails when a file has no explanation here, or an explanation has no file.
publish.py runs it."""
import sys
from pathlib import Path

D = """
.gitignore | Build results and source trees that do not belong in git
CHANGES.md | What changed in this repository, and when
LICENSE | MIT licence for our own code
README.md | What this is, what works, how to build, install and upgrade
tree.txt | This list
work/README.md | What is compiled from where
work/ | Driver source: everything that is compiled, and nothing else
work/arc_lx/ | Kernel module arc_lx: the driver for the card
work/drmkms_ttm_lx/ | Kernel module drmkms_ttm_lx: manages video memory; Linux's TTM and what makes it run on NetBSD
work/xorg/ | X.Org driver
work/mesa/ | OpenGL: our changes to Mesa 24.0.9
work/patches/ | Our changes inside files of Linux
work/patches/linux-6.6.patch | These changes; scripts/linux-source.sh applies them
work/third-party/ | Files of others, exactly as in the original
work/third-party/linux-6.6/ | From Linux 6.6, at the same place as there: TTM and the buddy allocator
work/third-party/linux-6.6/drivers/ | (directory level as in Linux)
work/third-party/linux-6.6/drivers/gpu/ | (directory level as in Linux)
work/third-party/linux-6.6/drivers/gpu/drm/ | (directory level as in Linux)
work/third-party/linux-6.6/drivers/gpu/drm/i915/ | From Linux's Intel driver
work/third-party/openbsd/ | From OpenBSD's port of Linux's graphics drivers
work/third-party/openbsd/include/ | (directory level as in OpenBSD)
work/third-party/openbsd/include/linux/ | Small general kernel headers
work/third-party/mesa-24.0.9/ | From Mesa
work/third-party/mesa-24.0.9/include/ | (directory level as in Mesa)
work/third-party/mesa-24.0.9/include/drm-uapi/ | (directory level as in Mesa)
work/third-party/mesa-24.0.9/include/drm-uapi/i915_drm.h | Interface of i915 for programs
scripts/linux-source.sh | Puts Linux's files and our patch together in build/linux-6.6; "diff" makes the patch again
scripts/ | Building and installing
scripts/mesa/ | Fetching and building Mesa
scripts/install/ | What is installed besides the driver, and the installer
tests/ | Tests; not needed to build or use the driver
tests/3d/ | 3D test programs
tests/xorg/ | Test programs for console and X
notes/ | Work log and design decisions, mostly in Dutch
notes/STATUS-en-roadmap.md | Early status and roadmap (2026-12-21), overtaken by phases 4 and 5
notes/analyse.md | First study: what NetBSD lacks for this card, compared with Linux and OpenBSD
notes/dg2-delta-openbsd-only.txt | List of i915 source files that OpenBSD has and NetBSD does not
notes/fase2-decisions.md | Phase 2, memory management: decisions and the bugs that were found
notes/fase2-ttm-shim-gap.md | Phase 2: what the new TTM needs that NetBSD's Linux layer lacks
notes/fase3-display-plan.md | Phase 3, display: plan, results on the real card
notes/fase4-gpu-engine.md | Phase 4: running the copy engine, X acceleration
notes/fase5-installatie-en-3d.md | Phase 5: installation, 3D, speed, tear-free pictures, keyboard, kernel upgrades
notes/intel-prm-verificatie.md | Choices in the memory code checked against Intel's manuals
notes/prm-analyse.md | What is in each volume of Intel's manuals for this card
notes/route-A-werkplan.md | The original work plan: refreshing NetBSD's i915 driver
patches/ | Changes for NetBSD itself
patches/x86-pat-init-ap.diff | Set up the PAT on every CPU, so that write-combining works on all (untested)
tests/arc-kvm.sh | Test arc_lx in one or more VMs with an emulated card
scripts/build-module.sh | Cross-build kernel modules by name, on Linux
scripts/build-on-netbsd.sh | Builds the modules and the X driver on NetBSD itself
scripts/get-sysroot.sh | Fetches NetBSD's headers and libraries for the X driver and Mesa
scripts/mktree.py | Writes tree.txt
tests/selftest.sh | Run the TTM self-test in one or more VMs
scripts/upgrade-kernel.sh | Fetch, build, test and install the driver for another NetBSD version
scripts/install/arc3d | Runs a program with this driver's Mesa instead of NetBSD's own
tests/3d/arc3d-test | Checks 3D on an installed system, from an X session
scripts/mesa/build-mesa-on-netbsd.sh | Fetches, patches and builds Mesa and the tests on NetBSD itself
scripts/mesa/build-mesa.sh | Cross-build Mesa 24.0.9 with the iris driver
scripts/mesa/build-tests.sh | Cross-build the programs in tests/3d
scripts/mesa/cross.txt.in | Meson's description of the cross compiler; get-mesa.sh fills in the paths
scripts/mesa/get-mesa.sh | Fetches and patches Mesa, makes what its build needs
work/mesa/mesa-options | How Mesa is configured, for both ways of building
scripts/mesa/mkpatch.sh | Make the Mesa patch from a changed source tree
scripts/mesa/pack.sh | Pack Mesa and the tests into arc3d.tar
tests/3d/t.sh | Build arc_lx and run the 3D test on the real card in a VM
tests/3d/x.sh | Build arc_lx and run 3D in X on the real card in a VM
work/mesa/patches/ | Changes to Mesa
work/mesa/patches/mesa-24.0.9-netbsd-arc.patch | X windows through DRI3 and frame timing on NetBSD
work/mesa/arcdrm_netbsd.c | Answers libdrm's question "which cards are there?" with /dev/arc3d
tests/3d/cpuspeed.c | Measures the real clock speed of the CPU, and its memory
tests/3d/glx.c | Desktop OpenGL in a window through GLX, checks the depth buffer
tests/3d/robust.c | Feeds /dev/arc3d wrong and hostile requests
tests/3d/scene.c | Draws random scenes the way games do, several frames under way, checks every pixel
tests/3d/stream.c | Sends new vertices, buffers and textures in every frame, checks every pixel
tests/3d/tri.c | Draws without a screen, checks the pixels, measures the speed
tests/3d/vsync.c | Are frames in step with the monitor, without tearing?
tests/3d/win.c | A turning triangle in a window through EGL, checks what arrives
work/arc_lx/arc_lx_netbsd.c | Main file: finds the card, video memory, display, console, emulated card
work/arc_lx/arc_gpu_netbsd.h | Runs the copy engine: page tables, context, command ring
work/arc_lx/arc_rcs_netbsd.h | Runs the render (3D) engine, with the workarounds the chip needs
work/arc_lx/arc_sched_netbsd.h | Queue of 3D work, interrupts, hang detection, GPU clock
work/arc_lx/arc_gem_netbsd.h | /dev/arc3d: the part of Linux's i915 interface that Mesa uses
work/arc_lx/arc_vbl_netbsd.h | Vertical blanking and switching between two screen buffers
work/arc_lx/arcfbio_netbsd.h | Private interface between the console and the X driver
work/arc_lx/include_netbsd/ | New code: stand-ins for Linux headers
work/arc_lx/include_netbsd/i915_gem.h | The one macro of i915 that the buddy manager needs
work/third-party/linux-6.6/include/drm/drm_buddy.h | Header of the buddy allocator
work/third-party/linux-6.6/drivers/gpu/drm/drm_buddy.c | Buddy allocator: divides video memory into blocks
work/third-party/linux-6.6/drivers/gpu/drm/i915/i915_ttm_buddy_manager.c | Connects the buddy allocator to TTM
work/third-party/linux-6.6/drivers/gpu/drm/i915/i915_ttm_buddy_manager.h | Its header
work/xorg/arc_drv_netbsd.c | The X.Org driver "arc"
scripts/build-xorg.sh | Cross-build the X driver and its test programs, on Linux
tests/xorg/fbbench.c | How fast can a program write to the 4K console?
tests/xorg/xscroll.c | Moves pieces of the screen in X, to check and time the driver
notes/attic/ | An earlier design, kept for reference; not built
notes/attic/arc_drv-gpu-scroll.c | X driver that let the GPU scroll inside video memory
notes/attic/arc_gpu-gpu-scroll.h | The matching copy engine code
tests/autoboot/ | Automatic test boots of the real machine
tests/autoboot/arm.sh | On Linux: prepare one test boot of NetBSD, and start it if asked
tests/autoboot/autorun.sh | On NetBSD: run the tests once, then reboot
tests/autoboot/check-hook.cmds | VM commands: check the changed rc.local
tests/autoboot/fetch-logs.sh | Copy test logs from the NetBSD disk
tests/autoboot/install-hook.cmds | VM commands: install the changed rc.local
tests/autoboot/rc.local.new | NetBSD's rc.local with the start of autorun.sh added
tests/autoboot/stage.sh | Copy tested modules to the NetBSD disk
work/third-party/linux-6.6/include/ | Its headers
work/third-party/linux-6.6/include/drm/ | (directory level as in Linux)
work/third-party/linux-6.6/include/drm/ttm/ | TTM headers
work/third-party/linux-6.6/include/drm/ttm/ttm_bo.h | Buffer objects
work/third-party/linux-6.6/include/drm/ttm/ttm_caching.h | Kinds of CPU caching
work/third-party/linux-6.6/include/drm/ttm/ttm_device.h | One device and the functions its driver supplies
work/third-party/linux-6.6/include/drm/ttm/ttm_execbuf_util.h | Reserving a list of buffers
work/third-party/linux-6.6/include/drm/ttm/ttm_kmap_iter.h | Mapping a buffer page by page
work/third-party/linux-6.6/include/drm/ttm/ttm_placement.h | Where a buffer may be
work/third-party/linux-6.6/include/drm/ttm/ttm_pool.h | Pool of free pages
work/third-party/linux-6.6/include/drm/ttm/ttm_range_manager.h | Simple address range manager
work/third-party/linux-6.6/include/drm/ttm/ttm_resource.h | A piece of memory and its manager
work/third-party/linux-6.6/include/drm/ttm/ttm_tt.h | Pages in RAM behind a buffer
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ | TTM source
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_agp_backend.c | AGP cards; not built
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_bo.c | Buffer objects: create, move, evict, destroy
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_bo_util.c | Copying and mapping buffers
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_bo_vm.c | Page faults of programs on Linux; not built, NetBSD works differently
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_device.c | Set-up per device, and freeing memory when it is short
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_execbuf_util.c | Reserving a list of buffers
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_module.c | Module information and choice of caching
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_module.h | Private header
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_pool.c | Pool of free pages
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_range_manager.c | Simple address range manager
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_resource.c | Memory pieces, managers, least-recently-used lists
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_sys_manager.c | Manager for ordinary RAM
work/third-party/linux-6.6/drivers/gpu/drm/ttm/ttm_tt.c | Pages in RAM behind a buffer, swapping
scripts/preflight.sh | Does the kernel have every symbol that a module needs?
work/drmkms_ttm_lx/ttm_namespace_netbsd.h | Renames all ttm_ symbols: the kernel has an old TTM with the same names
work/drmkms_ttm_lx/ttm_debug_netbsd.h | Log messages, switched with sysctl hw.ttmnb_debug
work/drmkms_ttm_lx/ttm_glue_netbsd.c | Linux functions made from NetBSD's: pages, mappings, locks, swap
tests/ttm_lx_selftest/ | Test module
tests/ttm_lx_selftest/ttm_lx_selftest.c | Tests TTM as a driver would use it, about 3000 checks
work/drmkms_ttm_lx/include_netbsd/ | New code: headers that NetBSD lacks or has in an older form; searched before NetBSD's own
work/drmkms_ttm_lx/include_netbsd/asm/ | Processor-dependent headers
work/drmkms_ttm_lx/include_netbsd/asm/cacheflush.h | Flushing CPU cache lines
work/drmkms_ttm_lx/include_netbsd/asm/set_memory.h | Changing how pages are cached
work/drmkms_ttm_lx/include_netbsd/drm/ | DRM headers
work/drmkms_ttm_lx/include_netbsd/drm/drm_cache.h | Adds copying from write-combined memory
work/drmkms_ttm_lx/include_netbsd/drm/drm_managed.h | Clean-up when a device goes away
work/drmkms_ttm_lx/include_netbsd/drm/drm_vma_manager.h | Adds two helpers for mmap offsets
work/drmkms_ttm_lx/include_netbsd/linux/ | General kernel headers
work/drmkms_ttm_lx/include_netbsd/linux/atomic.h | Adds adding to and subtracting from atomic longs
work/drmkms_ttm_lx/include_netbsd/linux/bitops.h | Adds __fls, the highest bit that is set
work/drmkms_ttm_lx/include_netbsd/linux/build_bug.h | Checks at compile time, in a form TTM accepts
work/third-party/openbsd/include/linux/cc_platform.h | Encrypted guest memory: never
work/third-party/openbsd/include/linux/cgroup_dmem.h | Limits per control group: none
work/third-party/openbsd/include/linux/cleanup.h | Automatic clean-up at the end of a block
work/drmkms_ttm_lx/include_netbsd/linux/debugfs.h | Debug files: do nothing
work/drmkms_ttm_lx/include_netbsd/linux/dma-mapping.h | Adds memory for access by devices
work/drmkms_ttm_lx/include_netbsd/linux/dma-resv.h | Adds the newer interface for waiting on buffers
work/drmkms_ttm_lx/include_netbsd/linux/gfp.h | Adds allocation of pages
work/drmkms_ttm_lx/include_netbsd/linux/highmem.h | Adds PageHighMem: never on amd64
work/drmkms_ttm_lx/include_netbsd/linux/io-mapping.h | Adds newer names for mapping device memory
work/drmkms_ttm_lx/include_netbsd/linux/io.h | Adds ioremap and memremap
work/third-party/openbsd/include/linux/iosys-map.h | A pointer to RAM or to device memory
work/drmkms_ttm_lx/include_netbsd/linux/mm.h | Adds finding the page of an address
work/drmkms_ttm_lx/include_netbsd/linux/mmzone.h | Memory zones: one
work/drmkms_ttm_lx/include_netbsd/linux/moduleparam.h | Adds parameters of type unsigned long
work/drmkms_ttm_lx/include_netbsd/linux/mutex.h | Adds DEFINE_MUTEX
work/third-party/openbsd/include/linux/nodemask.h | Number of memory nodes: one
work/drmkms_ttm_lx/include_netbsd/linux/numa.h | Memory nodes: one
work/third-party/openbsd/include/linux/page-flags.h | Empty; only has to exist
work/drmkms_ttm_lx/include_netbsd/linux/pgtable.h | Adds caching as part of the page protection
work/third-party/openbsd/include/linux/pgtable.h | Only has to exist; ours includes it
work/drmkms_ttm_lx/include_netbsd/linux/scatterlist.h | Adds sg_next
work/drmkms_ttm_lx/include_netbsd/linux/shmem_fs.h | Adds swap files, made from NetBSD's memory objects
work/drmkms_ttm_lx/include_netbsd/linux/shrinker.h | Freeing memory on request, in the newer form
work/drmkms_ttm_lx/include_netbsd/xen/ | (directory level as in Linux)
work/drmkms_ttm_lx/include_netbsd/xen/include/ | (directory level as in Linux)
work/drmkms_ttm_lx/include_netbsd/xen/include/public/ | (directory level as in Linux)
work/drmkms_ttm_lx/include_netbsd/xen/include/public/features.h | Empty stand-in, left from an experiment with i915
scripts/install/arcgetty | Login prompt on the Arc console; waits when there is none
scripts/install/arcvideo | Start-up script /etc/rc.d/arcvideo: loads the driver, configures X
scripts/install/boot.cfg | Boot menu of the test machine, with the Arc entry
scripts/install/boot.cfg.pre-arc4k | The boot menu before that
scripts/install/bootmenu.py | Puts a new kernel first in the boot menu, keeps the old one
scripts/collect.sh | Puts everything for install.sh in one tar file
scripts/install/deploy.sh | Installs on the NetBSD disk through a tested copy in a VM
scripts/install/install.cmds | VM commands: run install.sh and check the result
scripts/install/install.sh | The installer proper, runs on NetBSD
tests/installed-test.sh | Checks an installed system: console, X, keyboard, 3D
tests/kvm/ | Tests in virtual machines; .cmds files are typed into NetBSD line by line
tests/kvm/after-logout.sh | Waits until nobody is logged in, then tests the Mesa built on NetBSD on the real card
tests/kvm/arc-accel-hd.cmds | X driver on an emulated 1920x1080 monitor
tests/kvm/arc-accel.cmds | X driver: with and without the GPU the same picture
tests/kvm/arc-con.cmds | The 4K text console
tests/kvm/arc-desk.cmds | arc-desktop.sh, also with a broken X driver
tests/kvm/arc-lx.cmds | Loading and unloading arc_lx with several options
tests/kvm/arc-x.cmds | Console, and X with NetBSD's own wsfb driver
tests/kvm/grub.cfg | Boot menu of the test VM
tests/kvm/kvm-test.sh | Runs a .cmds file in a VM; the disk is only read
tests/kvm/lexar-rehearsal.cmds | Rehearsal of arc-test.sh as it stands on the NetBSD disk
tests/kvm/mesa-loads.sh | On NetBSD: do the installed OpenGL libraries load completely?
tests/kvm/readme-test.sh | Follows the README literally, then tests in a VM with a clean NetBSD
tests/kvm/real-3d.cmds | Real card: draw without a screen
tests/kvm/real-arc.sh | Lends the real card to a VM (VFIO); the monitor is dark meanwhile
tests/kvm/real-async.cmds | Real card: speed, then wrong and hostile requests, with the console on
tests/kvm/real-build-run.sh | Build arc_lx and run a .cmds file with the real card
tests/kvm/real-gpu.cmds | Real card: the copy engine
tests/kvm/real-installed.cmds | Real card: installation, X and 3D as an ordinary user
tests/kvm/real-robust.cmds | Real card: wrong and hostile requests, without the console
tests/kvm/real-speed.cmds | Real card: speed only
tests/kvm/real-scene.cmds | Real card: scene.c, mode by mode
tests/kvm/after-logout-scene.sh | Real card, after logging out: scene.c alone, then beside a program in X
tests/kvm/real-stream.cmds | Real card: stream.c with this driver, and with an older one to compare
tests/kvm/after-logout-stream.sh | Real card, after logging out: stream.c and three larger programs
tests/kvm/real-vsync.cmds | Real card: frame timing in X
tests/kvm/real-x3d.cmds | Real card: 3D in X windows
tests/on-netbsd/scene.sh | Runs scene.c in parts with time limits, and again with Mesa's debug switches
tests/on-netbsd/installed-3d.sh | On the installed system: scene.c, stream.c and Firefox beside the user's X session
tests/on-netbsd/vsync-compositor.sh | On the installed system: vsync.c without and with the compositor of Xfce
tests/vsync-trace.py | Reads the X driver's trace: where frames get lost, per run of vsync.c
tests/on-netbsd/cm-owner.c | Prints whether a compositor is running
tests/kvm/installed-rehearsal.sh | Rehearse the automatic boot test in a VM, on a layer over the real disk
tests/on-netbsd/x-big.sh | On NetBSD: larger programs in X (benchmark, three games, Firefox), with screenshots
tests/on-netbsd/webgl.html | WebGL page that checks its own picture and measures the speed
tests/kvm/run-big.sh | Run x-big.sh in a VM, on an emulated card or on the real one
tests/kvm/after-logout-big.sh | Wait until nobody is logged in, then run the larger programs on the real card
tests/kvm/bigprog-install.cmds | VM commands: install the larger programs on a disk image of their own
tests/kvm/bigprog-soft.cmds | VM commands: run them, drawn in software
tests/kvm/bigprog-real.cmds | VM commands: run them on the real card
tests/kvm/run-accel.sh | Runs arc-accel.cmds with an emulated card
tests/kvm/run-multi.py | Boots a complete NetBSD in a VM and presses keys
tests/kvm/run-x.sh | Runs arc-x.cmds with an emulated card
tests/kvm/run.py | Boots the VM and types the commands; used by kvm-test.sh
tests/kvm/ttm-load.cmds | Loading and unloading drmkms_ttm_lx
tests/kvm/ttm-selftest.cmds | The TTM self-test
tests/on-netbsd/ | Test scripts that run on NetBSD
tests/on-netbsd/arc-desktop.sh | Start console and X by hand, without installing
tests/on-netbsd/arc-test.sh | The complete test on the real machine, with a log
tests/on-netbsd/con-test.sh | Checks the console with the display's own checksum
tests/on-netbsd/load-ttm.sh | First test: load drmkms_ttm_lx with much logging
tests/on-netbsd/speed.sh | Clock speeds and frames per second
tests/on-netbsd/x-3d.sh | 3D programs in X, with a check of the monitor's picture
tests/on-netbsd/x-accel.sh | X driver: correctness and speed
tests/on-netbsd/x-test.sh | X with NetBSD's wsfb driver
work/arc_lx/Makefile | How the module is built, inside NetBSD's source tree
work/drmkms_ttm_lx/Makefile | How the module is built, inside NetBSD's source tree
tests/ttm_lx_selftest/Makefile | Builds the TTM self-test
"""
desc = dict(l.split(" | ", 1) for l in D.strip().splitlines())
R = Path(sys.argv[1])
seen, out = set(), []

def walk(d, pre):
    e = sorted((p for p in d.iterdir() if p.name != ".git"), key=lambda p: (p.is_dir(), p.name.lower()))
    if d == R and not any(p.name == "tree.txt" for p in e):
        (R / "tree.txt").touch(); return walk(d, pre)
    for i, p in enumerate(e):
        last = i == len(e) - 1
        k = str(p.relative_to(R)) + ("/" if p.is_dir() else "")
        seen.add(k)
        out.append((pre + ("└── " if last else "├── ") + p.name + ("/" if p.is_dir() else ""), desc.get(k, "?")))
        if p.is_dir():
            walk(p, pre + ("    " if last else "│   "))
walk(R, "")
miss, gone = sorted(seen - set(desc)), sorted(set(desc) - seen)
for k in miss: print("mktree: no explanation for", k)
for k in gone: print("mktree: no such file:", k)
w = min(max(len(a) for a, _ in out), 56)
files = sum(not k.endswith("/") for k in seen)
(R / "tree.txt").write_text(f"NetBSD Arc A770 videodriver: all {files} files. Written by scripts/mktree.py.\n\n.\n"
    + "".join(f"{a:<{w}}  {b}\n" for a, b in out))
sys.exit(bool(miss or gone))
