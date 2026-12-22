#!/usr/bin/python3
"""mktree.py <repository> - write tree.txt: every file, with a short explanation.
Fails when a file has no explanation here, or an explanation has no file.
publish.py runs it."""
import sys
from pathlib import Path

D = """
.gitignore | Build results and source trees that do not belong in git
LICENSE | MIT licence for our own code
README.md | What this is, what works, how to build, install and upgrade
tree.txt | This list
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
work/ | Everything that is built or run
work/arc-kvm.sh | Test arc_lx in one or more VMs with an emulated card
work/build-module.sh | Cross-build kernel modules by name, on Linux
work/build-on-netbsd.sh | Builds the modules and the X driver on NetBSD itself
work/get-sysroot.sh | Fetches NetBSD's headers and libraries for the X driver and Mesa
work/mktree.py | Writes tree.txt
work/selftest.sh | Run the TTM self-test in one or more VMs
work/upgrade-kernel.sh | Fetch, build, test and install the driver for another NetBSD version
work/3d/ | OpenGL: Mesa for NetBSD, and tests
work/3d/arc3d | Runs a program with this driver's Mesa instead of NetBSD's own
work/3d/arc3d-test | Checks 3D on an installed system, from an X session
work/3d/build-mesa-on-netbsd.sh | Fetches, patches and builds Mesa and the tests on NetBSD itself
work/3d/build-mesa.sh | Cross-build Mesa 24.0.9 with the iris driver
work/3d/build-tests.sh | Cross-build the programs in test/
work/3d/cross.txt.in | Meson's description of the cross compiler; get-mesa.sh fills in the paths
work/3d/get-mesa.sh | Fetches and patches Mesa, makes what its build needs
work/3d/mesa-options | How Mesa is configured, for both ways of building
work/3d/mkpatch.sh | Make the Mesa patch from a changed source tree
work/3d/pack.sh | Pack Mesa and the tests into arc3d.tar
work/3d/t.sh | Build arc_lx and run the 3D test on the real card in a VM
work/3d/x.sh | Build arc_lx and run 3D in X on the real card in a VM
work/3d/patches/ | Changes to Mesa
work/3d/patches/mesa-24.0.9-netbsd-arc.patch | X windows through DRI3 and frame timing on NetBSD
work/3d/shim/ | Additions linked into Mesa
work/3d/shim/arcdrm.c | Answers libdrm's question "which cards are there?" with /dev/arc3d
work/3d/test/ | 3D test programs
work/3d/test/cpuspeed.c | Measures the real clock speed of the CPU, and its memory
work/3d/test/glx.c | Desktop OpenGL in a window through GLX, checks the depth buffer
work/3d/test/robust.c | Feeds /dev/arc3d wrong and hostile requests
work/3d/test/tri.c | Draws without a screen, checks the pixels, measures the speed
work/3d/test/vsync.c | Are frames in step with the monitor, without tearing?
work/3d/test/win.c | A turning triangle in a window through EGL, checks what arrives
work/arc-lx/ | Kernel module arc_lx: the driver for the card
work/arc-lx/arc_lx.c | Main file: finds the card, video memory, display, console, emulated card
work/arc-lx/arc_gpu.h | Runs the copy engine: page tables, context, command ring
work/arc-lx/arc_rcs.h | Runs the render (3D) engine, with the workarounds the chip needs
work/arc-lx/arc_sched.h | Queue of 3D work, interrupts, hang detection, GPU clock
work/arc-lx/arc_gem.h | /dev/arc3d: the part of Linux's i915 interface that Mesa uses
work/arc-lx/arc_vbl.h | Vertical blanking and switching between two screen buffers
work/arc-lx/arcfbio.h | Private interface between the console and the X driver
work/arc-lx/compat/ | Stand-ins for Linux headers
work/arc-lx/compat/i915_gem.h | The one macro of i915 that the buddy manager needs
work/arc-lx/include/ | Headers from elsewhere
work/arc-lx/include/arc_i915_drm.h | i915 interface definitions (from Mesa 24.0.9)
work/arc-lx/include/drm/ | DRM headers from Linux 6.6
work/arc-lx/include/drm/drm_buddy.h | Header of the buddy allocator
work/arc-lx/linux/ | Source from Linux 6.6, nearly unchanged
work/arc-lx/linux/drm_buddy.c | Buddy allocator: divides video memory into blocks
work/arc-lx/linux/i915_ttm_buddy_manager.c | Connects the buddy allocator to TTM
work/arc-lx/linux/i915_ttm_buddy_manager.h | Its header
work/arc-x/ | X.Org driver and its test programs
work/arc-x/arc_drv.c | The X.Org driver "arc"
work/arc-x/build.sh | Cross-build the driver and the test programs
work/arc-x/fbbench.c | How fast can a program write to the 4K console?
work/arc-x/xscroll.c | Moves pieces of the screen in X, to check and time the driver
work/arc-x/attic/ | An earlier design, kept for reference; not built
work/arc-x/attic/arc_drv-gpu-scroll.c | X driver that let the GPU scroll inside video memory
work/arc-x/attic/arc_gpu-gpu-scroll.h | The matching copy engine code
work/autoboot/ | Automatic test boots of the real machine
work/autoboot/arm.sh | On Linux: prepare one test boot of NetBSD, and start it if asked
work/autoboot/autorun.sh | On NetBSD: run the tests once, then reboot
work/autoboot/check-hook.cmds | VM commands: check the changed rc.local
work/autoboot/fetch-logs.sh | Copy test logs from the NetBSD disk
work/autoboot/install-hook.cmds | VM commands: install the changed rc.local
work/autoboot/rc.local.new | NetBSD's rc.local with the start of autorun.sh added
work/autoboot/stage.sh | Copy tested modules to the NetBSD disk
work/fase2-ttm-linux/ | TTM, the video memory manager of Linux 6.6, nearly unchanged
work/fase2-ttm-linux/include/ | Its headers
work/fase2-ttm-linux/include/drm/ | (directory level as in Linux)
work/fase2-ttm-linux/include/drm/ttm/ | TTM headers
work/fase2-ttm-linux/include/drm/ttm/ttm_bo.h | Buffer objects
work/fase2-ttm-linux/include/drm/ttm/ttm_caching.h | Kinds of CPU caching
work/fase2-ttm-linux/include/drm/ttm/ttm_device.h | One device and the functions its driver supplies
work/fase2-ttm-linux/include/drm/ttm/ttm_execbuf_util.h | Reserving a list of buffers
work/fase2-ttm-linux/include/drm/ttm/ttm_kmap_iter.h | Mapping a buffer page by page
work/fase2-ttm-linux/include/drm/ttm/ttm_placement.h | Where a buffer may be
work/fase2-ttm-linux/include/drm/ttm/ttm_pool.h | Pool of free pages
work/fase2-ttm-linux/include/drm/ttm/ttm_range_manager.h | Simple address range manager
work/fase2-ttm-linux/include/drm/ttm/ttm_resource.h | A piece of memory and its manager
work/fase2-ttm-linux/include/drm/ttm/ttm_tt.h | Pages in RAM behind a buffer
work/fase2-ttm-linux/ttm/ | TTM source
work/fase2-ttm-linux/ttm/ttm_agp_backend.c | AGP cards; not built
work/fase2-ttm-linux/ttm/ttm_bo.c | Buffer objects: create, move, evict, destroy
work/fase2-ttm-linux/ttm/ttm_bo_util.c | Copying and mapping buffers
work/fase2-ttm-linux/ttm/ttm_bo_vm.c | Page faults of programs on Linux; not built, NetBSD works differently
work/fase2-ttm-linux/ttm/ttm_device.c | Set-up per device, and freeing memory when it is short
work/fase2-ttm-linux/ttm/ttm_execbuf_util.c | Reserving a list of buffers
work/fase2-ttm-linux/ttm/ttm_module.c | Module information and choice of caching
work/fase2-ttm-linux/ttm/ttm_module.h | Private header
work/fase2-ttm-linux/ttm/ttm_pool.c | Pool of free pages
work/fase2-ttm-linux/ttm/ttm_range_manager.c | Simple address range manager
work/fase2-ttm-linux/ttm/ttm_resource.c | Memory pieces, managers, least-recently-used lists
work/fase2-ttm-linux/ttm/ttm_sys_manager.c | Manager for ordinary RAM
work/fase2-ttm-linux/ttm/ttm_tt.c | Pages in RAM behind a buffer, swapping
work/fase2-ttm/ | What makes TTM run on NetBSD
work/fase2-ttm/preflight.sh | Does the kernel have every symbol that a module needs?
work/fase2-ttm/glue/ | Our code between TTM and NetBSD
work/fase2-ttm/glue/ttm_lx_namespace.h | Renames all ttm_ symbols: the kernel has an old TTM with the same names
work/fase2-ttm/glue/ttm_netbsd_debug.h | Log messages, switched with sysctl hw.ttmnb_debug
work/fase2-ttm/glue/ttm_netbsd_glue.c | Linux functions made from NetBSD's: pages, mappings, locks, swap
work/fase2-ttm/selftest/ | Test module
work/fase2-ttm/selftest/ttm_lx_selftest.c | Tests TTM as a driver would use it, about 3000 checks
work/fase2-ttm/shim/ | Linux headers that NetBSD lacks or has in an older form
work/fase2-ttm/shim/include/ | Searched before NetBSD's own; most include that one and add to it
work/fase2-ttm/shim/include/asm/ | Processor-dependent headers
work/fase2-ttm/shim/include/asm/cacheflush.h | Flushing CPU cache lines
work/fase2-ttm/shim/include/asm/set_memory.h | Changing how pages are cached
work/fase2-ttm/shim/include/drm/ | DRM headers
work/fase2-ttm/shim/include/drm/drm_cache.h | Adds copying from write-combined memory
work/fase2-ttm/shim/include/drm/drm_managed.h | Clean-up when a device goes away
work/fase2-ttm/shim/include/drm/drm_vma_manager.h | Adds two helpers for mmap offsets
work/fase2-ttm/shim/include/drm/ttm/ | Older copies of the TTM headers; those in fase2-ttm-linux are found first
work/fase2-ttm/shim/include/drm/ttm/ttm_bo.h | Older copy
work/fase2-ttm/shim/include/drm/ttm/ttm_caching.h | Copy
work/fase2-ttm/shim/include/drm/ttm/ttm_device.h | Copy
work/fase2-ttm/shim/include/drm/ttm/ttm_kmap_iter.h | Copy
work/fase2-ttm/shim/include/drm/ttm/ttm_pool.h | Copy
work/fase2-ttm/shim/include/drm/ttm/ttm_resource.h | Copy
work/fase2-ttm/shim/include/linux/ | General kernel headers
work/fase2-ttm/shim/include/linux/atomic.h | Adds adding to and subtracting from atomic longs
work/fase2-ttm/shim/include/linux/bitops.h | Adds __fls, the highest bit that is set
work/fase2-ttm/shim/include/linux/build_bug.h | Checks at compile time, in a form TTM accepts
work/fase2-ttm/shim/include/linux/cc_platform.h | Encrypted guest memory: never
work/fase2-ttm/shim/include/linux/cgroup_dmem.h | Limits per control group: none
work/fase2-ttm/shim/include/linux/cleanup.h | Automatic clean-up at the end of a block
work/fase2-ttm/shim/include/linux/debugfs.h | Debug files: do nothing
work/fase2-ttm/shim/include/linux/dma-mapping.h | Adds memory for access by devices
work/fase2-ttm/shim/include/linux/dma-resv.h | Adds the newer interface for waiting on buffers
work/fase2-ttm/shim/include/linux/gfp.h | Adds allocation of pages
work/fase2-ttm/shim/include/linux/highmem.h | Adds PageHighMem: never on amd64
work/fase2-ttm/shim/include/linux/io-mapping.h | Adds newer names for mapping device memory
work/fase2-ttm/shim/include/linux/io.h | Adds ioremap and memremap
work/fase2-ttm/shim/include/linux/iosys-map.h | A pointer to RAM or to device memory
work/fase2-ttm/shim/include/linux/mm.h | Adds finding the page of an address
work/fase2-ttm/shim/include/linux/mmzone.h | Memory zones: one
work/fase2-ttm/shim/include/linux/moduleparam.h | Adds parameters of type unsigned long
work/fase2-ttm/shim/include/linux/mutex.h | Adds DEFINE_MUTEX
work/fase2-ttm/shim/include/linux/nodemask.h | Number of memory nodes: one
work/fase2-ttm/shim/include/linux/numa.h | Memory nodes: one
work/fase2-ttm/shim/include/linux/page-flags.h | Empty; only has to exist
work/fase2-ttm/shim/include/linux/pgtable.h | Caching as part of the page protection
work/fase2-ttm/shim/include/linux/scatterlist.h | Adds sg_next
work/fase2-ttm/shim/include/linux/shmem_fs.h | Adds swap files, made from NetBSD's memory objects
work/fase2-ttm/shim/include/linux/shrinker.h | Freeing memory on request, in the newer form
work/fase2-ttm/shim/include/xen/ | (directory level as in Linux)
work/fase2-ttm/shim/include/xen/include/ | (directory level as in Linux)
work/fase2-ttm/shim/include/xen/include/public/ | (directory level as in Linux)
work/fase2-ttm/shim/include/xen/include/public/features.h | Empty stand-in, left from an experiment with i915
work/install/ | Installing on NetBSD
work/install/arcgetty | Login prompt on the Arc console; waits when there is none
work/install/arcvideo | Start-up script /etc/rc.d/arcvideo: loads the driver, configures X
work/install/boot.cfg | Boot menu of the test machine, with the Arc entry
work/install/boot.cfg.pre-arc4k | The boot menu before that
work/install/bootmenu.py | Puts a new kernel first in the boot menu, keeps the old one
work/install/collect.sh | Puts everything for install.sh in one tar file
work/install/deploy.sh | Installs on the NetBSD disk through a tested copy in a VM
work/install/install.cmds | VM commands: run install.sh and check the result
work/install/install.sh | The installer proper, runs on NetBSD
work/install/installed-test.sh | Checks an installed system: console, X, keyboard, 3D
work/kvm-test/ | Tests in virtual machines; .cmds files are typed into NetBSD line by line
work/kvm-test/after-logout.sh | Waits until nobody is logged in, then tests the Mesa built on NetBSD on the real card
work/kvm-test/arc-accel-hd.cmds | X driver on an emulated 1920x1080 monitor
work/kvm-test/arc-accel.cmds | X driver: with and without the GPU the same picture
work/kvm-test/arc-con.cmds | The 4K text console
work/kvm-test/arc-desk.cmds | arc-desktop.sh, also with a broken X driver
work/kvm-test/arc-lx.cmds | Loading and unloading arc_lx with several options
work/kvm-test/arc-x.cmds | Console, and X with NetBSD's own wsfb driver
work/kvm-test/grub.cfg | Boot menu of the test VM
work/kvm-test/kvm-test.sh | Runs a .cmds file in a VM; the disk is only read
work/kvm-test/lexar-rehearsal.cmds | Rehearsal of arc-test.sh as it stands on the NetBSD disk
work/kvm-test/mesa-loads.sh | On NetBSD: do the installed OpenGL libraries load completely?
work/kvm-test/readme-test.sh | Follows the README literally, then tests in a VM with a clean NetBSD
work/kvm-test/real-3d.cmds | Real card: draw without a screen
work/kvm-test/real-arc.sh | Lends the real card to a VM (VFIO); the monitor is dark meanwhile
work/kvm-test/real-async.cmds | Real card: speed, then wrong and hostile requests, with the console on
work/kvm-test/real-build-run.sh | Build arc_lx and run a .cmds file with the real card
work/kvm-test/real-gpu.cmds | Real card: the copy engine
work/kvm-test/real-installed.cmds | Real card: installation, X and 3D as an ordinary user
work/kvm-test/real-robust.cmds | Real card: wrong and hostile requests, without the console
work/kvm-test/real-speed.cmds | Real card: speed only
work/kvm-test/real-vsync.cmds | Real card: frame timing in X
work/kvm-test/real-x3d.cmds | Real card: 3D in X windows
work/kvm-test/run-accel.sh | Runs arc-accel.cmds with an emulated card
work/kvm-test/run-multi.py | Boots a complete NetBSD in a VM and presses keys
work/kvm-test/run-x.sh | Runs arc-x.cmds with an emulated card
work/kvm-test/run.py | Boots the VM and types the commands; used by kvm-test.sh
work/kvm-test/ttm-load.cmds | Loading and unloading drmkms_ttm_lx
work/kvm-test/ttm-selftest.cmds | The TTM self-test
work/lexar-modload-bundle/ | Test scripts that run on NetBSD
work/lexar-modload-bundle/arc-desktop.sh | Start console and X by hand, without installing
work/lexar-modload-bundle/arc-test.sh | The complete test on the real machine, with a log
work/lexar-modload-bundle/con-test.sh | Checks the console with the display's own checksum
work/lexar-modload-bundle/load-ttm.sh | First test: load drmkms_ttm_lx with much logging
work/lexar-modload-bundle/speed.sh | Clock speeds and frames per second
work/lexar-modload-bundle/x-3d.sh | 3D programs in X, with a check of the monitor's picture
work/lexar-modload-bundle/x-accel.sh | X driver: correctness and speed
work/lexar-modload-bundle/x-test.sh | X with NetBSD's wsfb driver
work/netbsd-modules/ | Makefiles for sys/modules of the NetBSD source
work/netbsd-modules/arc_lx/ | Module arc_lx
work/netbsd-modules/arc_lx/Makefile | Builds work/arc-lx
work/netbsd-modules/drmkms_ttm_lx/ | Module drmkms_ttm_lx
work/netbsd-modules/drmkms_ttm_lx/Makefile | Builds TTM with the NetBSD layer
work/netbsd-modules/ttm_lx_selftest/ | Module ttm_lx_selftest
work/netbsd-modules/ttm_lx_selftest/Makefile | Builds the TTM self-test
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
(R / "tree.txt").write_text(f"NetBSD Arc A770 videodriver: all {files} files. Written by work/mktree.py.\n\n.\n"
    + "".join(f"{a:<{w}}  {b}\n" for a, b in out))
sys.exit(bool(miss or gone))
