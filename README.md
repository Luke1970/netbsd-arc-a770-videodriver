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
  1920x1080 test window runs at about 840 to 1440 frames per second
- Larger programs: Firefox (WebGL 2, one test page) draws complete pictures. So do
  OpenArena and SuperTuxKart, but those were only tested on a real A770 that was lent
  to a virtual machine. A few minutes in all
- 3D in step with the monitor, without tearing: the driver switches between two
  screen buffers. Measured with the display's own checksum: 150 new pictures in
  150 refreshes, none late. With the compositor of Xfce on, frames are
  sometimes skipped (14 of 20 test runs; with it off 0 of 20). They are not lost in our
  driver: the compositor asks for its frames too late (see CHANGES.md)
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

`tree.txt` lists every file with a short explanation. `CHANGES.md` tells what changed. The main directories:

| Directory | Contents |
|---|---|
| **`work`** | **The driver source: everything that is compiled.** `arc_lx` (kernel module), `drmkms_ttm_lx` (kernel module), `xorg` (X driver), `mesa` (changes to Mesa); `third-party` (unchanged files of Linux, OpenBSD and Mesa) and `patches` (our changes in them) |
| `scripts` | Building and installing |
| `tests` | Tests in virtual machines and on the real card; not needed to use the driver |
| `patches` | A fix for NetBSD: the PAT is only set up on the first CPU, so write-combining does not work on the others (not tested in a kernel yet) |
| `notes` | Work log and design decisions, in Dutch. They use the directory names of before 2026-12-22 |

Everything that is downloaded or built goes to `build`, which is not in the repository.

## Tested kernel versions

| NetBSD/amd64 (GENERIC) | On a real Arc A770 | In a VM (KVM) |
|---|---|---|
| 11.99.11, source of 2026-12-21 (commit `492a347c803f`) | yes: console, X, 3D | yes |
| 11.99.11, source of 2026-12-22 (commit `fc84f23a9f95`) | no | yes |
| 11.99.11, NetBSD's own build of 2026-12-19, driver built on NetBSD | no | yes |
| 11.99.10, its last source (commit `bfefb47cce58`) | no | yes |

Other versions, NetBSD 10 and older included, were not tried.
The VM has an emulated card: it tests loading, memory management, console, X and
the keyboard, but not the real display hardware or 3D.

## The parts, and how X finds the driver

| Part | Name | Task | Depends on the kernel version |
|---|---|---|---|
| Kernel module | `arc_lx` | the card: screen, console, copy and 3D engines | **yes** |
| Kernel module | `drmkms_ttm_lx` | video memory (TTM), loaded first | **yes** |
| X.Org driver | `arc` (`arc_drv.so`) | draws X on the card | no, but on the X server's driver ABI |
| OpenGL | Mesa `iris` in `/usr/arc3d` | 3D, through `/dev/arc3d` | no |

X does not find the `arc` driver by itself. `/etc/rc.d/arcvideo` loads the kernel
modules at boot and then writes `/etc/X11/xorg.conf.d/90-arc.conf`, which selects
`Driver "arc"` and makes X read the keyboard from `/dev/wskbd`. After that a plain
`startx` is enough. The file is written again at every boot, so make lasting
changes in `/etc/rc.d/arcvideo`. With a kernel for which there are no Arc modules
the file is removed, and X chooses a driver as if this one were not installed.

## Building and installing on NetBSD

This is the normal way. The driver is built for the kernel that is running, so there is
no new kernel to install. The console and X need nothing but NetBSD's own sets; OpenGL,
which is optional, also needs a few tools from pkgsrc.

### 1. NetBSD

NetBSD/amd64 11.99.11 (NetBSD-current) with the sets `comp`, `xbase`, `xcomp`,
`xetc`, `xfont` and `xserver`; a full installation and NetBSD's live image have them.
`uname -r` shows the version. Do everything below as root.

### 2. The kernel source

It must be of the same version as the running kernel. For NetBSD-current:

```sh
cd /var/tmp
ftp https://nycdn.netbsd.org/pub/NetBSD-daily/HEAD/latest/source/sets/syssrc.tgz
ftp https://nycdn.netbsd.org/pub/NetBSD-daily/HEAD/latest/source/sets/SHA512
grep syssrc SHA512 | cksum -c
tar -xzpf syssrc.tgz -C /
```

`cksum` prints nothing when the file is good, and `FAILED` when it is not. The source
ends up in `/usr/src/sys` and `/usr/src/common`. If `ftp` says "certificate verify
failed", run `certctl rehash` first: it installs NetBSD's certificates.

When `latest` has moved on to a newer version than yours, take a directory with an
older date there, or upgrade NetBSD first. A source tree from CVS or git is fine too.

### 3. This driver

```sh
ftp -o arc.tgz https://github.com/Luke1970/netbsd-arc-a770-videodriver/archive/refs/heads/main.tar.gz
tar -xzf arc.tgz
cd netbsd-arc-a770-videodriver-main
```

### 4. OpenGL (optional)

Skip this if the console and X are enough. The tools, as ready-made packages of
NetBSD 11.0, which also run on 11.99.11:

```sh
export PKG_PATH=https://cdn.netbsd.org/pub/pkgsrc/packages/NetBSD/amd64/11.0/All
pkg_add meson py313-mako py313-packaging bison glslang pkgconf
```

`mako` and `packaging` must be for the version of Python that `meson` uses; the script
below says so if they are not. Then fetch, check, patch and build Mesa 24.0.9:

```sh
sh scripts/mesa/build-mesa-on-netbsd.sh
```

It installs nothing yet, and it leaves NetBSD's own Mesa alone.

Tested so far: it builds in a VM with NetBSD 11.99.11, and it draws correctly on a real
A770 that was lent to such a VM, also in X windows. In a small drawing test it is as
fast as the Mesa that was built on Linux. It was not yet used on NetBSD without a VM.

### 5. Build

```sh
sh scripts/build-on-netbsd.sh
```

If the source is not in `/usr/src`, give its directory as an argument. The script
first checks the version. By hand, it comes down to `sh scripts/linux-source.sh`, which
puts Linux's files and our changes together, and then this for both modules,
`drmkms_ttm_lx` and `arc_lx`:

    mkdir -p /usr/src/sys/modules/arc_lx
    cp work/arc_lx/Makefile /usr/src/sys/modules/arc_lx/
    cd /usr/src/sys/modules/arc_lx
    make ARC_TOP=/var/tmp/netbsd-arc-a770-videodriver-main/work dependall

and one `cc` command for the X driver, `work/xorg/arc_drv_netbsd.c`.

### 6. Install

```sh
sh arc-install/install.sh arc-install
```

This puts the modules in `/stand/amd64/<version>/modules`, the X driver in
`/usr/X11R7/lib/modules/drivers`, and `/etc/rc.d/arcvideo`, and adds one line each to
`/etc/rc.conf` and `/etc/ttys` (the originals are kept as `*.pre-arc`).

### 7. Use it

Reboot. The text console appears at the monitor's own resolution. Then `startx`, as
an ordinary user. With OpenGL installed:

    /usr/arc3d/bin/arc3d-test           # in an xterm: checks 3D
    /usr/arc3d/bin/arc3d glxgears       # runs a program with this Mesa

If the machine stops while the driver starts, the next boot skips the driver and
uses the normal console. `/etc/rc.d/arcvideo onereset` makes it try again.

To remove the driver, put `arcvideo=NO` in `/etc/rc.conf` and put
`/etc/ttys.pre-arc` back.

## Which files are needed

| For | Needed |
|---|---|
| Kernel module `arc_lx` | `work/arc_lx`, `work/third-party`, `work/patches`, and the headers in `work/drmkms_ttm_lx` |
| Kernel module `drmkms_ttm_lx`, without which `arc_lx` does not load | `work/drmkms_ttm_lx`, `work/third-party`, `work/patches` |
| X driver | `work/xorg`, and `work/arc_lx/arcfbio_netbsd.h` |
| OpenGL (optional) | `work/mesa`, `scripts/mesa`, `tests/3d` |
| Building | `scripts/linux-source.sh` and `scripts/build-on-netbsd.sh`, or the other `scripts/build-*.sh` on Linux |
| Starting at boot, configuring X | `scripts/install`: `install.sh`, `arcvideo`, `arcgetty` |

The rest is for testing and for the machine it was developed on.

## Cross-building on Linux

The other way. It also builds a kernel, for a NetBSD that runs another version.

Everything is compiled on 64-bit Linux (Fedora 45 here), and then installed on NetBSD.
Run the commands from the top directory of this repository, as an ordinary user. The whole build takes about 10 minutes on a fast PC and 8 GB of disk.

### 0. What you need on Linux

git, curl, tar, xz, patch, make, a C and C++ compiler; for 3D also meson, ninja,
bison, flex, pkg-config, glslangValidator and Python's mako and packaging. On Fedora:

    sudo dnf install git curl tar xz patch make gcc gcc-c++ meson ninja-build \
        bison flex pkgconf-pkg-config glslang python3-mako python3-packaging

### 1. NetBSD's source, tools, kernel and modules

This takes the source with which the driver was tested. For another version, see
"A new kernel" below.

```sh
git clone --depth 1 https://github.com/NetBSD/src.git build/nbsd-src
git -C build/nbsd-src fetch --depth 1 origin 492a347c803fde7ef3f6b6932b5ceee6955cde27
git -C build/nbsd-src checkout -q FETCH_HEAD
```

```sh
cd build/nbsd-src
B="./build.sh -U -u -j $(nproc) -m amd64 -T ../nbsd-tools -O ../nbsd-obj -V MKCTF=no"
$B tools > ../build-tools.log 2>&1
$B kernel=GENERIC > ../build-kernel.log 2>&1
$B modules > ../build-modules.log 2>&1
```

### 2. The kernel modules

```sh
scripts/build-module.sh drmkms_ttm_lx arc_lx
scripts/preflight.sh build/nbsd-obj/sys/arch/amd64/compile/GENERIC/netbsd \
    build/nbsd-obj/sys/modules/drmkms_ttm_lx/drmkms_ttm_lx.kmod
```

The last command checks that the kernel has every symbol the module needs. The
modules are in `build/nbsd-obj/sys/modules/<name>/<name>.kmod`.

### 3. The X driver

NetBSD's headers and libraries come from its own binary sets (about 300 MB):

```sh
scripts/get-sysroot.sh
scripts/build-xorg.sh
```

This takes the newest build of NetBSD-current. The driver must match the X server:
for another NetBSD give the directory of its release, the one that contains
`binary/sets`, as an argument to `get-sysroot.sh`.

### 4. 3D (optional)

```sh
scripts/mesa/get-mesa.sh
scripts/mesa/build-mesa.sh
scripts/mesa/build-tests.sh
scripts/mesa/pack.sh
```

`get-mesa.sh` fetches Mesa 24.0.9, checks and patches it. The result is
`build/mesa/arc3d.tar`.

### 5. Collect the files

```sh
scripts/collect.sh --kernel
```

Copy `build/arc-install.tar` to the NetBSD machine. Without `--kernel` the kernel and
NetBSD's own modules are left out; do that only when NetBSD already runs exactly
this version.

### 6. Install on NetBSD

You need NetBSD/amd64 with the X sets. It takes about 200 MB in all. As root, in the directory with the file:

```sh
# on NetBSD
tar -xf arc-install.tar
sh arc-install/install.sh arc-install
```

This adds files, and one line each to `/etc/rc.conf` and `/etc/ttys` (the originals
are kept as `*.pre-arc`). The new kernel is `/netbsd.arc-<version>`; your present
kernel is not touched. Give the new one a place in the boot menu:

```sh
# on NetBSD
v=$(cat arc-install/version)
cp -p /boot.cfg /boot.cfg.pre-arc
echo "menu=NetBSD $v with the Intel Arc driver:rndseed /var/db/entropy-file;boot netbsd.arc-$v" > /boot.cfg
cat /boot.cfg.pre-arc >> /boot.cfg
```

It is now the first entry. If `/boot.cfg` has a line `default=`, its number counts
the entries, so check it. On a machine that starts with EFI the boot loader first
looks for `/EFI/NetBSD/boot.cfg` on the EFI partition; if that exists, change it there.

Then reboot and use it as above. To remove it, also put `/boot.cfg.pre-arc` back.

## Testing these instructions

`tests/kvm/readme-test.sh` runs the commands above as they stand here and tests the
result in a VM, on NetBSD's live image, which never had this driver: `native` for the
first way, `build` and `install` for the second.

## A new kernel

After an upgrade of NetBSD, repeat steps 2, 3, 5 and 6 of "Building and installing on
NetBSD" with the new source, while the new kernel is running. Is compiling the driver again
enough?

- **Same version, built again with the same options:** nothing to do, normally.
- **New version (11.99.11 to 11.99.12):** build both kernel modules again, with the
  source of exactly that kernel. NetBSD refuses modules of another version. The X
  driver and Mesa stay as they are.
- **NetBSD changed an internal interface:** then the driver source must be adapted
  first. This can happen at any new version of NetBSD-current.
- **A new X server with another driver ABI:** build `arc_drv.so` again.

On Linux, `scripts/upgrade-kernel.sh` does the work for a new version:

    scripts/upgrade-kernel.sh list                 # versions on NetBSD's trunk
    sudo scripts/upgrade-kernel.sh 11.99.12        # fetch, build, test in KVM
    sudo scripts/upgrade-kernel.sh install 11.99.12

It builds everything in `build/kernels/<version>/` and leaves the existing build
alone. `install` puts the kernel on the disk as `/netbsd.arc-<version>`, next to the
working one, saves the disk blocks that it changes, and makes it the first entry of
the boot menu; the previous kernel keeps an entry. It will not replace a version that
is installed already. Building works on any Linux machine with step 1 done. The
tests and `install` know the disk of one test machine, by its serial number: read
`tests/kvm/kvm-test.sh` and `scripts/install/deploy.sh` before you use them.

## Origin, licences and references

Our own code is under the MIT licence, see `LICENSE`. Files taken from elsewhere keep
their own notices. In `work`, those are in `third-party`, unchanged; `_netbsd` in a name
means new code:

| Taken from | What | Licence |
|---|---|---|
| Linux 6.6 | TTM, the buddy allocator, i915's TTM buddy manager | MIT (for dual-licensed files: that option) |
| Mesa 24.0.9 | `i915_drm.h`, i915's interface for programs; the patched files | MIT |
| OpenBSD | seven small compatibility headers | public domain |
| NetBSD | `tests/autoboot/rc.local.new`, a changed `rc.local` | [NetBSD's licence](https://www.netbsd.org/about/redistribution.html) (BSD, 2 clauses) |

The modules are compiled against the NetBSD kernel source and use its Linux
compatibility layer, [`sys/external/bsd/drm2`](https://github.com/NetBSD/src/tree/trunk/sys/external/bsd/drm2).
That source is not in this repository and has NetBSD's own licences.

What the driver is based on, and where to read more:

- **Intel's manuals:** *Intel Arc A-Series Graphics and Intel Data Center GPU Flex
  Series, Open-Source Programmer's Reference Manual*, code name "Alchemist" (ACM /
  DG2), March 2023, 14 volumes, on
  [Intel's site](https://www.intel.com/content/www/us/en/docs/graphics-for-linux/developer-reference/1-0/alchemist-arctic-sound-m.html).
  Most used here: 2 (commands and registers), 6 (memory views), 7 (memory cache),
  8 (command streams), 10 (copy engine), 12 (display engine), 14 (workarounds).
- **Linux's driver for the Arc:** i915 in Linux 6.6,
  [`drivers/gpu/drm/i915`](https://github.com/torvalds/linux/tree/v6.6/drivers/gpu/drm/i915), with
  [`drivers/gpu/drm/ttm`](https://github.com/torvalds/linux/tree/v6.6/drivers/gpu/drm/ttm);
  [documentation](https://docs.kernel.org/gpu/i915.html). The register use and the order
  of the steps in `arc_lx` follow it.
- **OpenBSD's driver for the Arc:** [inteldrm(4)](https://man.openbsd.org/inteldrm.4),
  [`sys/dev/pci/drm/i915`](https://github.com/openbsd/src/tree/master/sys/dev/pci/drm/i915),
  a port of Linux's. It was used for comparison: it shows that this card can work on a BSD.
- **Mesa:** [mesa3d.org](https://www.mesa3d.org/), driver iris.

This project is not connected with Intel, NetBSD, OpenBSD or the Linux developers.

Written with Claude Code.
