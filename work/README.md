# Driver source

Everything that is compiled for the driver is here. The scripts that do it are in
`../scripts`, tests are in `../tests`.

**What is new, and what comes from others?** `_netbsd` in the name of a file or directory
means: new code, written for this driver. `third-party` holds files of others, exactly
as in the original. Our changes inside files of others are in `patches` and `mesa/patches`.

| Directory | Becomes | What it is |
|---|---|---|
| `arc_lx` | kernel module `arc_lx.kmod` | The driver for the card: display, console, copy and 3D engines. Start reading in `arc_lx_netbsd.c` |
| `drmkms_ttm_lx` | kernel module `drmkms_ttm_lx.kmod` | Makes Linux's video memory manager (TTM) run on NetBSD |
| `xorg` | X.Org driver `arc_drv.so` | One file, `arc_drv_netbsd.c`; it also uses `arc_lx/arcfbio_netbsd.h` |
| `mesa` | OpenGL in `/usr/arc3d` (optional) | Only our changes: a patch, a small addition and the options. Mesa itself is downloaded |
| `patches` | | Our changes in Linux's files |
| `third-party` | part of both kernel modules | TTM and the buddy allocator of Linux 6.6, small headers from OpenBSD, one header from Mesa |

Headers in `include_netbsd` cannot have `_netbsd` in their own names, because Linux's code
asks for them by name, such as `<linux/mm.h>`. Their first line says that they are new.
"New" is about the text: which registers are used, and in which order, follows Linux's
i915; see "Origin, licences and references" in the main README.

On NetBSD, with the kernel source in `/usr/src`, this compiles the first three:

    sh scripts/build-on-netbsd.sh

To change a file of Linux: run `scripts/linux-source.sh`, edit the file in
`build/linux-6.6`, build and test, and run `scripts/linux-source.sh diff`. That puts the
change in the patch.
