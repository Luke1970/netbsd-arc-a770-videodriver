# Driver source

Everything that is compiled for the driver is here. The scripts that do it are in
`../scripts`, tests are in `../tests`.

| Directory | Becomes | What it is |
|---|---|---|
| `arc_lx` | kernel module `arc_lx.kmod` | The driver for the card: display, console, copy and 3D engines. Start reading in `arc_lx.c` |
| `drmkms_ttm_lx` | kernel module `drmkms_ttm_lx.kmod` | Video memory: TTM from Linux 6.6 (`linux`), our code that connects it to NetBSD (`glue`), and headers that NetBSD lacks (`shim`) |
| `xorg` | X.Org driver `arc_drv.so` | One file, `arc_drv.c`; it also uses `arc_lx/arcfbio.h` |
| `mesa` | OpenGL in `/usr/arc3d` (optional) | Only our changes: a patch, a small addition and the options. Mesa itself is downloaded |

On NetBSD, with the kernel source in `/usr/src`, this compiles the first three:

    sh scripts/build-on-netbsd.sh

Our own code is `arc_lx/*.[ch]`, `drmkms_ttm_lx/glue`, most of `drmkms_ttm_lx/shim`,
`xorg` and `mesa/shim`. The rest comes from Linux or Mesa, nearly unchanged; see
"Origin, licences and references" in the main README.
