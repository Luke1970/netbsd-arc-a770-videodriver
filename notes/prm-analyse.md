# Intel ACM/DG2 PRM — analyse per volume (voor de NetBSD-port)

Opgehaald 2026-12-21 in docs/intel-prm/ (14 volumes, 18 PDF's, 85 MB, 8700 pag.).
Alles maart 2023, 0BSD-licentie. Tekst geëxtraheerd in docs/intel-prm/txt/.
Doc-ref: IHD-OS-ACM-Vol <n>-3.23. Van toepassing op Arc A770 = DG2-G10, 0x56a0.

## Indeling: naslag vs narratief
- **Command Reference (Vol 2a-2d) = 6892 pag. pure naslag** — NIET lineair lezen:
  - 2a Instructions (1512 p): MI_*, 3D-, media-commando's (bitvelden).
  - 2b Enumerations (134 p): enum-waarden.
  - 2c Registers Part1+2 (1661+2339 p): **ELKE MMIO-register met offset+bitveld**.
  - 2d Structures (1246 p): o.a. GEM/context/LRCA/PPGTT-structs.
  => Dit is je "man-pages": opzoeken per register/commando tijdens het coderen.
- De rest is narratief en hieronder per tier gekoppeld.

## Per volume → port-relevantie

### Vol 3 GPU Overview (10 p) — context
GPU = render + media + **display** engines; discrete = eigen geheugen. Display en
Blitter via directe MMIO-registers; 3D/Media via command-lists in geheugen.
Nuttig als instap; geen register-detail.

### Vol 6 Memory Views (33 p) — ⭐ TIER A (geheugen/VRAM-fundament)
- Twee page-tables: **GGTT** (Global) en **PPGTT** (Per-Process).
- GGTT: base via PGTBL_CTL, 4KB-aligned, **8 MB groot → dekt 4 GB global VA**,
  fysiek contigu ("flat"), **alleen te programmeren via de GTTMMADR-BAR (MMIO)**.
- PPGTT: in geheugen, **multi-level**.
- **64KB-tiles**, TRTT (Tiled Resource TT) 3-level, elke tile 64KB
  (bevestigt DG2_FEATURES has_64k_pages).
=> dit is de spec voor i915_gem_gtt/ppgtt + TTM-regio. Zonder dit geen VRAM-map.

### Vol 7 Memory Cache (9 p) — TIER A/ondersteunend
Cache-/MOCS-achtige info (geheugen-coherentie). Nodig voor correcte PTE/MOCS-
instellingen bij scanout/render.

### Vol 5 Memory Data Formats (126 p) — TIER C-ondersteunend (display/tiling)
Tiling (Linear vs Tiled), **compressed surface formats**, Auxiliary Surfaces,
**CCS Surface Encodings** (flat-CCS). Nodig voor scanout-buffer-layout en de
framebuffer-formaten die de display-engine verwacht (koppelt aan flat_ccs-delta).

### Vol 13 SW/HW System Interface (101 p) — ⭐ FASE 1-2 + TIER B
- **MMIO Space**, Global Address space & Graphics **Aperture**, **GTTMMADR**.
- **Resets**: engine-specific reset (DG2 reset-timeout = 5 ms uit Vol4).
- **Stolen Memory** management.
- **Register Address Maps** (VGA + graphics).
- **GuC**: introductie, **memory-based doorbell queues = primaire submissie-
  mechanisme**, GUCSHIM/**GUC_STATUS**-registers, **DMA-registers** om firmware
  in **GuC WOPCM** te laden. KMD+GuC delen datastruct (ContextID, Doorbell#, LRCA).
=> spec voor PCI-attach/BAR/aperture (Fase 1), stolen/GGTT (Fase 2) én de GuC-
   submissie + firmware-load (Tier B / Fase 4).

### Vol 12 Display Engine (372 p) — ⭐ FASE 3 (KMS/4K — de modeset-bijbel)
Register-roadmap North Display: **Mode Set, Clocks, Shared Functions, Central
Power, Pipe, Planes, DSC, Transcoder, Audio, DisplayPort Transport, Digital
Display Interface (DDI)**. South Display: Panel Power/Backlight, **GMBUS/GPIO**
(EDID via I2C), **Interrupts & Hot Plug**. Plus **Watermark**-berekeningen.
=> precies de volgorde voor modesetting: PLL/clocks → pipe → plane → transcoder →
   DDI/DP-linktraining; GMBUS voor EDID; hotplug-IRQ. 4K/multi-monitor leeft hier.

### Vol 8 Command Stream Programming (64 p) — Fase 4/5
Ring/batch-buffers, context-submissie, scheduling — hoe commando's de engines
bereiken (onder GuC). Nodig voor render/compute, niet voor display-only.

### Vol 9 Render Engine (730 p) — Fase 5 (acceleratie, userspace Mesa)
3D/compute-pipeline, EU-ISA-context. Vooral voor Mesa, niet voor kernel-KMS.

### Vol 10 Copy Engine (48 p) — TIER A-ondersteunend
Blitter/copy-engine = de **migrate**-paden (system↔VRAM, intel_migrate.c).

### Vol 11 Media Engines (259 p) — optioneel
VDBox/VEBox/SFC video de/encode. Alleen relevant als je HW-videodecode wilt
(op BSD nu afwezig — zie accel-analyse).

### Vol 14 Workarounds (17 p) — dwars door alle fases
**52** workaround-vermeldingen, categorieën: **Display / General / System / Media**.
Bv. display-WA "LACE histogram vblank-timing". Dit zijn de DG2-silicon-bugs die
de driver MOET implementeren (intel_workarounds.c + display-WA's). Direct naast
de code leggen tijdens elke fase.

## Samengevat: welke PRM hoort bij welke port-fase
| Fase / Tier | Primaire PRM-volumes |
|-------------|----------------------|
| 1 PCI/MMIO/aperture | Vol 13, Vol 2c (registers) |
| 2 TTM/lmem/GGTT/PPGTT (Tier A) | **Vol 6**, Vol 7, Vol 10, Vol 2d (structs) |
| 3 Display/KMS/4K (Tier C) | **Vol 12**, Vol 5 (formats) |
| 4 GuC/GSC submission (Tier B) | **Vol 13** (GuC), Vol 8 |
| 5 Render/compute (Mesa) | Vol 9, Vol 2a (instructions) |
| dwars: workarounds | **Vol 14** |
| naslag altijd | Vol 2a-2d Command Reference |
