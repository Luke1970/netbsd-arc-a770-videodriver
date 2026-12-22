# NetBSD Arc A770 videodriver

An experimental video driver for the Intel Arc A770 (DG2 / Alchemist, PCI
8086:56a0) on NetBSD/amd64. NetBSD itself has no support for this card.

## What works (tested on a real Arc A770, NetBSD 11.99.11)

- The monitor's native resolution, 3840x2160 at 60 Hz, instead of the
  firmware's scaled-up 1024x768
- A text console of 240 x 67 characters, with login and keyboard
- X.Org with our own driver: X draws in RAM, the GPU's copy engine fetches the
  changed areas while X continues. Scrolling the whole 4K screen: 1.0 ms
  instead of 4.3 ms
- 3D in X windows: OpenGL 4.6 and OpenGL ES 3.2 with Mesa 24.0.9 (iris). A
  1920x1080 test window runs at about 840 to 1440 frames per second. Tested with small
  programs only (glxgears, glxinfo, our own), no games or browsers yet
- 3D in step with the monitor, without tearing: the driver switches between two
  screen buffers. Measured with the display's own checksum: 150 new pictures in
  150 refreshes, none late
- Several 3D programs at a time: the GPU's interrupts start the next batch, in
  order of arrival. After a hang the engine is reset and the others continue
- All 16 GB of video memory, managed by TTM and the buddy allocator of Linux 6.6

## What does not

- Vulkan and video decoding
- Priorities or time slices between programs: one batch runs at a time. A program
  that hangs the GPU blocks others for 5 s
- The full speed of the Linux driver: 47% of its frame rate with tiny frames
  (512x512), 74% with large ones (4096x4096), in one simple test
- Moving buffers out of video memory when it is full: allocation then fails
- GPU copies and tear-free 3D on screens above 32 MB (such as 5120x2160), and
  any screen above 5120x2880. Only a 3840x2160 60 Hz monitor was really tested;
  1920x1080 only with an emulated card
- Setting a mode: the driver takes over the display that the firmware started,
  on one monitor. No hotplug, no suspend
- Unloading the driver while the console is on it
- Any other card. The code checks for the A770; nothing else was tried

Expect rough edges, and keep another way to boot.

## Layout

| Directory | Contents |
|---|---|
| `work/arc-lx` | Kernel module `arc_lx`: display, console, copy engine, and an emulated card for testing in a VM |
| `work/arc-x` | X.Org driver `arc_drv.so` and test programs |
| `work/fase2-ttm`, `work/fase2-ttm-linux` | Kernel module `drmkms_ttm_lx`: Linux 6.6 TTM with the NetBSD layer below it |
| `work/3d` | Mesa for NetBSD: build scripts, a small patch, a replacement for libdrm's device discovery, tests |
| `work/netbsd-modules` | Makefiles; these belong in `sys/modules` of the NetBSD source tree |
| `work/install` | Installation: start-up script, getty wrapper, installer, test |
| `work/kvm-test` | Tests in QEMU/KVM. QEMU's `ivshmem` device plays the part of the card's memory |
| `work/lexar-modload-bundle`, `work/autoboot` | Test scripts for the real machine and automatic test boots |
| `patches` | A fix for NetBSD: the PAT is only set up on the first CPU, so write-combining does not work on the others (not tested in a kernel yet) |
| `notes` | Work log and design decisions, in Dutch |

## Building

1. Put a NetBSD source tree in `work/nbsd-src` (this was developed on commit
   `492a347c803fde7ef3f6b6932b5ceee6955cde27`), and build the cross tools with
   its `build.sh` into `work/nbsd-tools`, objects in `work/nbsd-obj`.
2. Copy `work/netbsd-modules/*` to `work/nbsd-src/sys/modules/`.
3. `work/build-module.sh drmkms_ttm_lx arc_lx`
4. `work/arc-x/build.sh` builds the X driver. It needs the headers and libraries
   of an installed NetBSD in `work/arc-x/sysroot`.
5. `work/3d/build-mesa.sh`, `build-tests.sh` and `pack.sh` make `arc3d.tar`, to be
   unpacked in `/`. They need the Mesa 24.0.9 source in
   `work/3d/src/x-mesa-24.0.9` with `work/3d/patches` applied, and
   `work/3d/sysroot`. `pc/` (pkg-config files for expat, libdrm, zlib) and the
   shim library are not built by these scripts yet.
6. On NetBSD, `/usr/arc3d/bin/arc3d <program>` runs a program with this Mesa;
   `/usr/arc3d/bin/arc3d-test` checks it.

The modules only fit a kernel of exactly the same version. The scripts contain
the layout of one particular test machine; read them before use.

## Origin and licence

Our own code is under the MIT licence, see `LICENSE`. Files taken from Linux
(TTM, the buddy allocator, parts of i915) are used under their MIT option, and a
few compatibility headers from OpenBSD are in the public domain; these files
keep their own notices. Register use follows Linux's i915 driver and Intel's
Programmer's Reference Manuals for Alchemist.

Written with Claude Code.
