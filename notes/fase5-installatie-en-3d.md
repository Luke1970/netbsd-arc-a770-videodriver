# Fase 5: vaste installatie (klaar) en 3D (begonnen) - 2026-12-22

Opdracht gebruiker: vast installeren, project op GitHub, daarna 3D; max 20 extra echte boots
(MAX=34, 14 gebruikt bij de start). Eerst altijd KVM.

## Vaste installatie (Lexar, netbsd-root)
- /netbsd.arc (11.99.11), /netbsd (11.99.9) ongewijzigd; modules in /stand/amd64/11.99.11/modules.
- /etc/rc.d/arcvideo + arcvideo=YES in rc.conf; ttyF0-regel in /etc/ttys (kopieen *.pre-arc).
- /usr/libexec/arcgetty, arc_drv.so, /etc/X11/xorg.conf.d/90-arc.conf (elke boot nieuw geschreven).
- Beveiliging: /var/db/arcvideo.starting; blijft die staan (crash), dan slaat de volgende boot over.
  Herstel: /etc/rc.d/arcvideo onereset.
- arcvideo slaat de testkernel over (machdep.booted_kernel). boot.cfg: item 1 = nieuw, 4 = test.
- Ongedaan maken: work/install/backup-blocks (blocks.bin + ranges.json, alleen direct erna veilig),
  of de *.pre-arc bestanden terugzetten; boot.cfg.pre-arc4k op Lexar p1.
- Toetsenbord: consoletoetsenbord wil niet naar een ander scherm (wskbd_set_display EBUSY);
  arc_lx zet me_dispdv zelf (con_take_keyboards).
- Test: work/install/installed-test.sh; KVM: kvm-test/run-multi.py; echt: autoboot/arm.sh --installed --reboot

## GitHub
https://github.com/Luke1970/netbsd-arc-a770-videodriver (prive; openbaar maken = keuze gebruiker).
Bijwerken: sudo -u user python3 work/publish.py, dan commit + push in ~/dev/netbsd-arc-a770-videodriver.
rsync en ssh-achtige programma's vanuit deze sessie: SELinux beperkt rsync (rsync_t).

## 3D: plan
1. Render-engine RCS0 (0x2000) laten rekenen via execlists, zoals BCS0: eerst MI-opdrachten, dan
   GT-workarounds (Linux 6.6 gt/intel_workarounds.c), dan een echte 3D-driehoek of compute-shader.
2. Kernel-uAPI: deelverzameling van i915 (getparam, query, gem_create_ext, mmap_offset,
   execbuffer2 met softpin, contexts, syncobj) op een eigen apparaat.
3. Mesa: NetBSD heeft 19.1.7 (te oud). Moderne Mesa (iris) kruiscompileren; eerst zonder scherm,
   daarna via X.

### Boot 15 (2026-12-22 06:42): vaste installatie GESLAAGD op de Arc
Alle controles goed; 4 toetsenborden verplaatst; startx als gewone gebruiker met GPU.

## 3D step 1: render engine runs (2026-12-22)

- `work/kvm-test/real-arc.sh`: KVM test with the REAL Arc through VFIO. No reboot
  needed for anything except display work. Fedora lends the card and gets it back
  (host logs one i915 wakeref warning on unbind; card returns normally). Refuses
  when somebody is logged in or the GPU is in use.
- `work/kvm-test/real-build-run.sh`: build arc_lx + run that test.
- `work/arc-lx/arc_rcs.h`: RCS0 via execlists; DG2-G10 C0 workarounds (GT, engine,
  context) applied and read back; 32/32 DSS, 512 EUs; 1000 unprivileged batches in
  the PPGTT. PASSED, 755 checks, on the real card in KVM. No emulation of RCS.

## 3D step 2 and 3: Mesa draws (2026-12-22)

- `work/arc-lx/arc_gem.h`: device `/dev/arc3d` with the i915 calls that iris needs
  (one address space per open file, softpin only, a batch is finished when
  EXECBUFFER2 returns). Module option `-b render=true`. Node: `mknod /dev/arc3d c
  <major from kern.drivers> 0`.
- `work/3d/`: Mesa 24.0.9 cross-built for NetBSD (`build-mesa.sh`, 40 s; prefix
  /usr/arc3d). Mesa source unmodified; `shim/arcdrm.c` replaces libdrm's device
  discovery. `-z nodelete` is needed: NetBSD runs the driver's exit handlers after
  dlclose. `pack.sh` makes arc3d.tar, `t.sh [cmds]` builds and tests on the real Arc in KVM.
- Results in KVM on the real card: `tri` PASSED (OpenGL ES 3.2, ~9200 frames/s of
  512x512), `robust` PASSED (nonsense ioctls, endless batch stopped after 5 s, all
  VRAM used, killed programs).
- Traps: PAGE_MASK (and so round_page) has Linux's meaning under the drm2 headers;
  pmap_enter is a weak symbol, which the module loader does not find.

## 3D step 4: 3D in X windows (2026-12-22)

- Our X driver offers DRI3 1.0 and Present. Programs get /dev/arc3d; finished
  frames arrive as linear buffers in RAM (arc3d buffers as file descriptors,
  PRIME_HANDLE_TO_FD / FD_TO_HANDLE), X copies them into the window, the copy
  engine sends the result to the screen. Batches are synchronous, so no fences.
- `work/3d/patches/mesa-24.0.9-netbsd-arc.patch` (applied to the Mesa source; made with
  `mkpatch.sh`): treats the display as another GPU (linear frames in system
  memory) and does that copy on the render engine.
- Mesa now has GLX: `libGL` with OpenGL 4.6 compatibility.
- Test: `3d/x.sh` (real Arc in KVM, console without a monitor: `-b headless=true`).
  PASSED: `win` (EGL) 1920x1080 ~430-640 frames/s, 3000x2000 ~250; two programs at
  once; one killed while drawing; `glx` with depth buffer. Not yet seen on a monitor.
- Without real vblanks Present uses a timer; swap interval 1 gave 48 frames/s.
- Traps: X in the VM must not see /dev/pci* (libpciaccess moves BARs to size them;
  KVM aborts); an installed 90-arc.conf overrides a test's "Arc" device, so tests
  use an empty -configdir.

Boot 16 (test kernel): arc-test.sh has a new step 9b, 3D programs in X with the
picture checked by the pipe CRC on the real monitor. Rehearsed in KVM: the 3D part
on the real card without a monitor, the sequence on the emulated card.
If it passes: install 3D permanently (arcvideo with render=true, /dev/arc3d,
/usr/arc3d, new arc_drv.so and arc_lx) and check that with an --installed boot.

Boot 16 PASSED (07:18): 3D window on the real monitor (pipe CRC), no underrun;
1920x1080 ~222 frames/s, 800x600 ~740 (slower than in KVM: cause not known yet).

## 3D installed (2026-12-22)
- `install/deploy.sh prepare` (install into an overlay + multi-user boot in KVM), then
  `install/deploy.sh write` (saves changed blocks in install/backup-blocks/<time>, writes).
- /usr/arc3d (Mesa, tests), arcvideo with `-b render=true`, /dev/arc3d made at every
  boot (mode 666; dynamic major). Start programs with `/usr/arc3d/bin/arc3d <program>`;
  check with `/usr/arc3d/bin/arc3d-test`. NetBSD's own Mesa is unchanged.
- KVM on the real card: `kvm-test/real-installed.cmds` PASSED (startx as an ordinary user,
  NetBSD's glxinfo and glxgears on the Arc).
- Boot 17 = check of this installation (--installed).

### Boot 17 (2026-12-22 07:29): installation with 3D PASSED on the Arc
startx as an ordinary user, NetBSD's glxinfo/glxgears and our tests on the Arc, no
underrun, text console returns. 17 of 34 boots used (3 of the last 20).

Open: 1920x1080 runs at 224 frames/s on the real machine, 430-640 in KVM (cause
unknown); no mutant tests of the 3D code yet; only small programs tried;
asynchronous batches with interrupts, eviction, vblank sync, copy engine for Mesa.

## Step A: speed and smoothness (started 2026-12-22)
User chose A with 20 more boots if needed (MAX=37, 17 used at the start). Find the
slowdown on the real machine, share the GPU properly (interrupts, asynchronous
batches), synchronise with the monitor. KVM first, always.

### A1: GPU clock and background batches (KVM on the real card, PASSED)
- The GPU ran at 600 MHz; it can do 300-2400. `arc_sched.h` turns on RP_CONTROL
  (0xa024) and asks through RPNSWREQ (0xa008): 2000 MHz while busy (the card itself
  limits it, PERF_LIMIT_REASONS), 600 MHz after 200 ms idle. sysctl hw.arc.gpufreq.
- One queue for all batches, numbered; completion by MSI (MI_USER_INTERRUPT); the
  interrupt handler starts the next batch; a thread ends hangs (5 s) and lowers the clock.
  Buffers, syncobjs, contexts remember their last batch number. 8 batches ahead per program.
- X waits for a frame before copying it (SourceValidate -> ARCBUFIO_WAIT).
- 512x512: 9,400 -> 24,000 frames/s; 1920x1080 window in KVM: 641 -> 1437.
- `robust` tests order, busy, timeouts, closing a buffer in use, dying with a queue.
- CPU: 5.58 GHz in KVM. NetBSD reports P-states up to "2001 MHz, turbo"; to be measured
  on the real machine with 3d/test/cpuspeed.c (lexar-modload-bundle/speed.sh).

### A2: vertical blanking (KVM PASSED; real monitor: boot 18)
- `arc_vbl.h`: vblank interrupt of the pipe (or a 50 Hz timer without monitor) counts
  pictures, starts the prepared copy (ARCFB_VSYNC), wakes poll(2) on /dev/arc3d.
  ARCVBL_GET / _ARM / _CRC in `arcfbio.h`.
- X: one RandR output, Present with get_ust_msc/queue_vblank. queue_vblank returns an
  X error code (Success = 0), although present.h says Bool.
- X does not change the shadow while the engine reads it (arc_settle).
- Mesa: frame targets came from "outstanding swaps"; during a burst of completion events
  a frame got a target many refreshes ahead, came up after newer ones, and passed the
  error on. Now: previous target + interval, and the count is asked before frame 1.
- Test `vsync` (interval 1: one frame per refresh, two checksums on the monitor; TEAR=1 with
  Option "VSync" "off": must be more than two).
### Compared with Linux (same card, PC, `tri`; Fedora i915, Mesa 26.2.8; ours in KVM)
- 512x512: 23,500 vs 50,400/s; 4096x4096: 11,400 vs 15,500/s; memcpy 15.5 vs 34.6 GB/s.
- Clock under load: 2000 vs 2400 MHz (to be found out). Batches start only after the
  interrupt of the one before.

### Boot 18 (FAILED in 9b): in step, but torn
- The vblank interrupt works on the monitor: 60.01 frames/s at 60.01 Hz, 0 late. But the
  pipe CRC gave 150 different pictures in 150. Copy time measured in KVM: 0.42 ms for
  1920x1080, 1.7 ms for 4K; blanking is about 0.5 ms. Starting a copy at vblank cannot work.
- Now two screen buffers (`flip_*` in arc_vbl.h): the copy goes to the hidden one, plus the
  boxes of the time before; the copy engine's interrupt writes PLANE_SURF, which counts from
  the next vblank. con_flip_test() compares every flip pixel by pixel on the emulated card.
- Mutants (old boxes forgotten; buffer 1 not marked stale) are caught.
- Other monitors: native_mode() refused a monitor that needs no scaling. Fixed; emulated
  1920x1080 (`-b fakehd=true`, kvm-test/arc-accel-hd.cmds) passes. Refresh rate is measured.

### Boot 19: tearing gone; too many repeated pictures
- vsync 1 at 1920x1080: 2 different pictures in 150 (counter-test without VSync: 141). But 126
  changes instead of 150: the vblank interrupt can come before PLANE_SURFLIVE changes, and
  the flip was then seen one refresh late. flip_check() now looks at SURFLIVE whenever asked.
- Bare metal: CPU 5.3 GHz, memcpy 16.6 GB/s (NetBSD libc; glibc 34.6), tri 24,400 and
  11,500/s: the same as in KVM. Boxes of the time before that a new box covers are not
  copied twice any more (4K scroll had gone from 1.30 to 2.98 ms).
- Clock: Linux also asks for 2400 MHz and also gets throttle_reason_pl4 (peak power): 2150-2400;
  we get 2000. Probably the rest is SLPC in the GuC firmware, which we do not load.

### Boot 20: my explanation of the repeated pictures was wrong
- 0 ticks at which the flip was not yet seen, yet only 54 changes. The CRC was read at the
  vblank interrupt, where the register can still hold the previous picture's. Now read at
  the pipe's own "CRC done" interrupt (bit 28, as Linux), and flips are counted as well:
  KVM 250 flips in 250 refreshes. 4K scroll now 1.08 ms.

### Boot 21 PASSED (all 10 steps)
- vsync 1, 1920x1080 and 640x480: 150 changes in 150 pictures, 2 different, 0 late; 300 flips
  in 300 refreshes. So boot 19/20's "repeated pictures" was the measurement.
- 4K scroll 1.00 ms, 1200x1200 0.15 ms, moving a window 0.27 ms (CPU: 4.29, 0.78, 1.36).
- 1920x1080 window 1444 frames/s (boot 16/17: 224); 3000x2000: 481.
- Installed on the Lexar with deploy.sh; boot 22 tests the installed system.

### Boot 22 PASSED: the installed system
- startx as an ordinary user, glxinfo, glxgears, arc3d-test, vsync 1: 300 flips in 300
  refreshes, 150 changes of 150, 0 late. 1920x1080 window 841 frames/s here (boot 21: 1444;
  the difference has not been looked into). 22 of 37 boots used. Step A is finished.

## Keyboard dead in X (reported by the user 2026-12-22 12:22, first real use of X)
- Text console and mouse fine, no key reached X. Xorg.0.log has no error; the clue is
  `Option "Protocol" "standard"`: X's kbd driver then reads its own console (ttyE1 on wsdisplay0),
  but con_take_keyboards() sends all keys to wsdisplay1.
- Fix: InputClass in 90-arc.conf (written by install/arcvideo) with Protocol "wskbd", Device
  "/dev/wskbd". Also in arc-desktop.sh; installed-test.sh checks the protocol.
- KVM with USB keyboard: 0 key events before, 69 after; text console works before and after X.
- Our earlier boots never pressed a key in X, so they could not see this.
- Written to the Lexar 2026-12-22 with deploy.sh (KVM installed test passed); the test order (autorun/RUN) was
  removed again, so the next boot is a normal one.
  Confirmed on the real machine: the user reported on 2026-12-22 that the keyboard works.

## Another kernel version (2026-12-22)
- `work/upgrade-kernel.sh <version>`: fetch (git worktree), build kernel + modules in kernels/<version>, four
  KVM tests; `install <version>` writes it next to the working kernel. Each version has its own tools:
  build.sh writes paths into the nbmake wrapper. About 7 min with new cross tools (two builds at once), test 1 min.
- 11.99.10 (544 kernel files different) and trunk of 2026-12-22 built without a change in the driver and
  PASSED in KVM. Neither was booted on the real card.
- arcvideo looks for modules for the running kernel instead of a fixed version. deploy.sh prepare does not
  write to the disk any more, and write refuses when the disk was used since prepare.
- installed-test.sh presses keys in X in the VM.
- tree.txt in the repository is made by work/mktree.py; publish.py fails when a file has no explanation.

## The README followed literally (2026-12-22)
- `work/kvm-test/readme-test.sh build` (fresh copy, ordinary user) and `install <live image>` run the README's own
  command blocks. PASSED: build in about 8 min on 32 threads; installed on NetBSD's 11.99.11 live image of 2026-12-19,
  started by NetBSD's boot loader from the new menu entry; console, X and keyboard work on the emulated card.
- New: get-sysroot.sh (NetBSD's sets, SHA512), 3d/get-mesa.sh (SHA256, patch, shim, .pc files, cross.txt), install/collect.sh.
- The 3D files built this way were not run: that needs the real card. Same list of files as the installed ones.
- Traps: X needs /dev/ttyE0, which does not exist with a serial console; the live image has no free space
  until its first start; mv, cp and rm are interactive aliases in root's shell here.

## Building on NetBSD itself (2026-12-22)
- `work/build-on-netbsd.sh`: modules and X driver with NetBSD's own compiler and sets, for the running official
  kernel; no own kernel or boot menu change. Now the primary way in the README; Linux is second (still needed for Mesa).
- `readme-test.sh native <live image>` follows the README literally. PASSED in KVM on NetBSD's live image of 2026-12-19
  (console, X, keyboard on the emulated card), also with the driver downloaded from GitHub. Not run on the real card,
  and Mesa was not built on NetBSD.
- `cksum -c` on NetBSD is silent when good; a bad file gives FAILED and exit status 1 (tested).

## Mesa built on NetBSD itself (2026-12-22)
- `work/3d/build-mesa-on-netbsd.sh`; tools are the 11.0 packages from pkgsrc (they run on 11.99.11, with a warning).
  Both ways of building share `mesa-options` and the `arc3d` wrapper.
- PASSED in KVM on the clean live image: README literally, build, `kvm-test/mesa-loads.sh` (all libraries and symbols),
  then console/X/keyboard test. Same list of files and needed libraries as the Linux build;
  the search path ends with a few entries left by Meson (`$ORIGIN/../mapi/...`), which do not exist when installed.
- Drawing on the real card: see the next section. The archive is kept as `work/3d/arc3d-native.tar`.
- Traps: Mesa's configure test picks `-mtls-dialect=gnu2`, but NetBSD/amd64's ld.elf_so has no TLSDESC: we force `gnu`.
  Mesa also needs Python's `packaging`, though its message only names mako. pkgsrc has no plain `python3`.

## Mesa built on NetBSD, on the real card (2026-12-22, 14:14)
- `kvm-test/after-logout.sh`: the real Arc in KVM, VM only, no boot of the machine itself.
- X windows, GLX and vsync with the NetBSD build: PASSED 9/9 (1920x1080 window 1440 frames/s, OpenGL 4.6).
- Triangle test (512x512, 200 frames, one run each): picture correct, `tri: PASSED`; 19081 frames/s with the
  NetBSD build, 18487 with the Linux build: no real difference in one short run.
- The script reported draw-native and draw-linux as FAILED (6/7). That was the test: its last check looked for
  "hangs" and found the good line "0 late, 0 hangs", printed at modunload. The check now skips `, 0 hangs`;
  replayed on the saved logs (pass) and on made-up error lines (fail). The card test itself was not repeated.
- Not tested: this build on NetBSD without a VM.

## Is the driver built on NetBSD the same as the cross-built one? (2026-12-22)
- Same kernel source, same compiler version (gcc 14.4.0 nb4), built in KVM on the live image of 2026-12-19.
- The files are not identical, the instructions are: all 143 + 173 functions of the two modules and all 115 of
  arc_drv.so match, not counting padding (nop) and with addresses masked. `.data` of both modules is equal.
- Differences found: padding (cause not looked for), source paths in messages, CTF debug data (we cross-build with MKCTF=no).
- So a separate test on the real machine of the natively built driver would add little.

## New layout of the project (2026-12-22)
- work/ = driver source only, scripts/, tests/, build/. Old names -> new names: CHANGES.md in the repository.
- History rewritten without Claude as co-author, 20 commits; never add such lines again.
- Self-test: every page of non-contiguous mappings (t_vmap_scattered). Passed in KVM; a deliberately broken vmap() is caught.
- The cross tools contain absolute paths, so locally the big trees stay in work/nbsd-* and work/kernels; build/ has links to them.

## New code separated from that of others (2026-12-23)
- `_netbsd` in the name of a file or directory = new code. work/third-party = files of Linux 6.6, OpenBSD and Mesa, exactly as in the original. Old and new names: CHANGES.md.
- Our 187 lines in 8 files of Linux are now work/patches/linux-6.6.patch. scripts/linux-source.sh makes build/linux-6.6 from it; edit there, then `linux-source.sh diff`.
- Compared before and after with objdump: all instructions of drmkms_ttm_lx, arc_lx and ttm_lx_selftest are the same.

## Larger programs, first in a VM (2026-12-23)
- glmark2 2023.01, neverball 1.6.0, openarena 0.8.8, supertuxkart 1.4 and firefox 154.0.1, packages of pkgsrc for NetBSD 11.0 (2026Q3), on a disk image of their own: build/bigprog/usrpkg.img (tests/kvm/bigprog-install.cmds).
- tests/kvm/run-big.sh runs tests/on-netbsd/x-big.sh in X on the emulated card, drawn in software by NetBSD's own Mesa. All five start and are shown; firefox also passes webgl.html. SuperTuxKart was still loading after 110 s: lighting computed by the CPU. NOT yet run on the real card (REAL=1).
- Firefox needs /var/shm (tmpfs); without it it stops at once. In single user mode x-big.sh mounts it.
- Firefox sometimes crashes in its first seconds with a fresh profile. All traces are in swrast_dri.so (llvmpipe of NetBSD's Mesa 21.3.7), once also on Xvfb without our driver. Not our code; X survived every time. With /usr/arc3d that library is not used.

## Wrong drawing in larger programs: a bug found (2026-12-23, afternoon), real card NOT yet tested
- Pictures of tests/kvm/logs/big-real-1223-141040: in OpenArena the same letter is right in one place and broken in
  another, so its texture is good and the vertices (or their addresses) are not.
- Bug: rcs_engine_init() wrote the steering registers 0xfd0, 0xfd8 and 0xfe0 without bit 31 (multicast). After that,
  writes reached one unit only: 0xcf54 (TLB invalidation mode) and 0xcf2c.. 1 of 4 GAM units, 0x8724 (32-byte access)
  1 of 8 SQIDI units, and at a next load the memory types 0x4800... Linux keeps the bit (__set_mcr_steering()); read on this card
  under Linux: 0x82000000, 0x82000000, 0x88000000. Intel ACM PRM Vol.13, "Multicast Steering and Die Recovery".
- Our wa_check() read back the one unit that was written, so it saw nothing. New: mcr_check() reads every unit, at each start.
- Also as in Linux now: the L3 half of the MOCS table is written again after a reset of the render engine.
- Not proven: that this causes the wrong drawing, and that it causes i915's "TLB invalidation did not complete" flood
  after the card returns (i915 also keeps the bit as it finds it).
- New test tests/3d/stream.c: sends vertices, buffers and textures in six ways and compares every pixel. Passes in
  software and with Linux's i915 on this Arc (300 frames each).
- KVM: arc-kvm.sh, run-accel.sh and run-big.sh openarena pass with the changed module. The emulated card has no render engine.
- Next: tests/kvm/after-logout-stream.sh (real card: driver of today, old one, today's again; then three programs).
- Seen, not changed: new video memory is cleared by the CPU, which does not clear the compression data (flat CCS); Linux does.
  Mesa's iris_resource.c says it can live with that. Three workarounds of newer Linux are missing: Wa_18028616096,
  Wa_14015150844, Wa_14019877138.

## Result on the real card, and a test that draws like the programs (2026-12-23, 15:00)
- tests/kvm/logs/stream-real-1223-145034: the multicast fix does NOT cure the wrong drawing. stream.c has 0 wrong frames with the
  new and the old driver, but OpenArena, SuperTuxKart and Firefox still miss triangles. No TLB errors in Linux after 4 returns.
- New test tests/3d/scene.c: random rectangles in 1920x1080, six frames under way, twelve modes that each add one thing
  (ring buffer, instances, many varyings, meshes, depth, clipping, state, 4 samples ...). Every pixel is compared.
- Linux on this Arc: passes (600 frames per mode, 3 seeds; 4 processes at once); software drawing passes too. With -b (one triangle
  left out) all 12 modes notice it. NOT yet run on NetBSD: whether it shows the fault there is unknown.
- Two faults of the test itself, found by the longer runs: the ring buffer was renewed between vertices and indices of one
  draw; varyings needed `centroid` with four samples.

## scene.c on the real card, and the probable cause: the URB size (2026-12-23, 16:00)
- tests/kvm/logs/scene-real-1223-151213: only `vary` (12 more vectors from vertex to pixel) and `all` fail; the 10 other modes
  have 0 wrong frames. Pixels stay empty. No Mesa debug switch cures it. No hangs, no TLB errors.
- Compared with Linux: the topology answers are the same. Linux also answers DRM_I915_QUERY_HWCONFIG_BLOB (table from the GuC);
  we did not. Mesa then keeps its placeholder (intel_device_info.c, XEHP_FEATURES: "For intel_stub_gpu").
  URB: 768 KB assumed, 480 KB on this card. Pixel threads per PSD: 64 assumed, 96 on this card. The other values are equal.
- Calculated from Mesa's intel_get_urb_config(): a vertex of 64 bytes uses at most 272 KB (fits); from 128 bytes on the limit of
  480 KB is passed; 256 bytes and more use all 768 KB. That fits with which modes fail.
- Changed: gem_hwconfig[] in work/arc_lx/arc_gem_netbsd.h, 16 values, compared by script with Linux's table on this card.
- KVM: run-accel.sh, arc-kvm.sh 2 and selftest.sh 2 pass. The emulated card has no render engine, so the query itself was not run.
- Not proven until scene.c and the programs have run on the real card.

## Proven: the URB size was the cause (2026-12-23, 16:00 run, read at 17:20)
- tests/kvm/logs/scene-real-1223-160000: all 12 modes 0 wrong frames, `vary` and `all` included; also in one program, with four
  programs at once and beside a program in X.
- tests/kvm/logs/stream-real-1223-160222: stream.c 0 wrong; the pictures of OpenArena, SuperTuxKart and Firefox were viewed and are
  complete. No hangs, no TLB errors in Linux after the card came back.
- Not repeated: glmark2, neverball. Not yet tested without a VM.

## Boot test extended with drawing and Firefox (2026-12-23, evening)
- tests/on-netbsd/installed-3d.sh, called by installed-test.sh when /dev/arc3d exists: scene (12 modes, together, 4 programs),
  stream, Firefox with webgl.html and a screenshot. autorun.sh now saves the logs after a hang too (18 minutes).
- Rehearsed with tests/kvm/installed-rehearsal.sh: ok 4 of 4, wrong pictures are reported, a hang keeps its logs. The emulated card
  has no 3D: scene and stream were stand-ins there.
- Firefox crashed in 2 of 7 VM runs; the one trace is in NetBSD's swrast_dri.so (lp_scene_end_rasterization), not in our code.
- Not run on the real machine yet.

## Boot 23, installed system on the real machine (2026-12-23, 20:54; 55 s)
- build/hw-logs/installed-20261223-205505.log. scene (12 modes, together, 4 programs) and stream: 0 wrong frames. Firefox: WebGL 2,
  43 to 45 fps, screenshot viewed, complete, no crash. No hangs, no underrun. The URB fix is proven without a VM.
- FAILED: vsync. 2 different pictures (no tearing), but 50 changes in 150 refreshes and 199 flips; boot 22 had 150 and 300.
  Changed since then: Xfce with use_compositing=true instead of ctwm, and the driver. Likely the compositor, NOT proven.
- To find out: the same test with the compositor off (xfconf-query -c xfwm4 -p /general/use_compositing -s false).

## Vsync without and with the compositor: test prepared (2026-12-23, 21:00)
- New tests/on-netbsd/vsync-compositor.sh, called by installed-test.sh after the existing vsync check (which is unchanged):
  runs vsync.c with xfwm4's compositor off, on, off, in one X session. cm-owner.c confirms each switch; the user's own
  setting is put back. Only the runs with the compositor off decide its verdict. arm.sh and autorun.sh copy it along.
- KVM (installed-rehearsal.sh ok and bad): switching and restoring work, a failing vsync is reported. The emulated
  card has no 3D, so vsync itself was a stand-in: this says nothing yet about the cause.
- Reading the result: off passes, on fails = the compositor; off fails too = look at the driver changes since boot 22.
- Not run on the real machine yet: tests/autoboot/arm.sh --installed --reboot

## Boot 24 PASSED, but the vsync fault of boot 23 is not explained (2026-12-23, 21:04)
- build/hw-logs/installed-20261223-210438.log: everything ok. vsync four times (compositor on as set, off, on, off): each
  150 changes, 300 or 301 flips, 0 late. Scene and stream 0 wrong frames, Firefox 49 fps. Setting of the user put back.
- Same software as boot 23, so the fault comes and goes. With the compositor on: 1 of 3 runs failed; off: 0 of 2, too few
  to say that it only happens with the compositor. "Likely the compositor" above is NOT confirmed.
- Pattern of boot 23: 199 flips in 300 refreshes, 50 changes in 150. That is what two pictures in turn give when every
  third frame is not shown. n_early, n_copying, n_forced were 0: at no refresh was a flip or copy still under way.
- Boot 20 had 54 changes and was put down to the measurement (flips were not counted then). It may have been this fault.
- To look at (not proven): arc_flush() in the X driver waits for the next refresh after EBUSY; the frame drawn meanwhile
  replaces the one that waited. Or xfwm4 itself combines two frames.
- Next: vsync many times with the compositor on and off, counting per run; and in X the EBUSY/EAGAIN answers and frames
  replaced before they were sent.

## Vsync fault: many runs with a trace, prepared (2026-12-23, 21:15)
- New Option "Trace" "file" in the X driver (off by default): times of wake-ups, Present events, changes and sends.
  tests/vsync-trace.py counts per run the frames that reached the shadow, those sent, and those overwritten before that.
- Suspect, from reading the code, NOT proven: arc_vbl_event() hands out the next Present frame before arc_BlockHandler()
  sends one that waited after EBUSY; the waiting one is then overwritten. That needs two frames in one refresh.
- `tests/autoboot/arm.sh --installed --vsync-many`: 40 more vsync runs, compositor off and on in turn, with
  build/xorg/arc_drv.so from /tmp. Nothing is installed; arcvideo writes the X configuration again at the next boot.
  Scene, stream and Firefox are skipped in this mode. About 7 minutes.
- Reading: frames about as many as pictures but fewer sent, overwritten > 0: our driver. Fewer frames too: before our
  driver (Present, compositor, program). If no run fails, it says nothing.
- KVM: run-accel.sh and MANY=1 installed-rehearsal.sh pass. The emulated card has no 3D: Present's part of the trace was
  not run, and vsync was a stand-in. The analysis was tried on made-up traces of the three cases.
- Not run on the real machine yet. Not published.

## Boot 25: the missing frames are not lost in our driver (2026-12-23, 21:14)
- build/hw-logs/installed-20261223-211949.log and .xtrace.gz. Compositor off: 20 of 20 runs passed. Compositor on: 14 of
  20 failed (the first run, also with it on, passed).
- The suspicion against arc_vbl_event() was WRONG: at most 1 frame per run was overwritten there (3 in the first run). In the bad runs
  fewer frames reach the driver at all (213 to 312 for about 318 pictures).
- Trace: the program's frame is there for every picture. xfwm4 asks Present for its own frame about 3.4 ms after the
  refresh in the good runs, but often 13 to 16 ms after it in the bad ones, and then misses the next picture (16.7 ms).
- In the bad runs with a third of the frames missing, those requests lie on a grid of 10.0 ms (concentration 0.68 to 1.00; for 9
  and 11 ms at most 0.04; the program's own requests at most 0.13). In the good runs there is no such grid. 10 ms is one
  clock tick of NetBSD (HZ 100, sys/conf/param.c), so xfwm4 most likely waits for a short timer that becomes
  10 to 20 ms. NOT proven: xfwm4's source was not read, and no kernel with HZ=1000 was tried.
- One run with the compositor on also had 4 different pictures instead of 2; not explained (117 changes).
- For the user: compositor off gives every frame, without tearing. Other way: a kernel with HZ=1000 (untested).

## xfwm4 compositor: stays ON (2026-12-23 21:26)
- The user's decision: the compositor of xfwm4 on the Lexar stays on (use_compositing=true); only off during a test, and
  back on afterwards. It was off in the settings for a short time on 2026-12-23, never used in a session; now on again.
- Known effect (boot 25): with it on, 14 of 20 vsync runs missed frames; off, 20 of 20 passed. Not our driver;
  most likely xfwm4's timing with HZ 100 (not proven). A failing vsync check with the compositor on is therefore expected.
- Decision (2026-12-23 21:48): no changes that only benefit xfwm4. The HZ=1000 kernel is shelved, unless another program
  shows the same 10 ms timing problem.
