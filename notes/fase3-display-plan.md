# Fase 3 — i915 DG2 display-port: plan & scope (gestart 2026-12-21)

Doel: driver-gestuurd beeld (uiteindelijk 4K/KMS) op de Arc A770 (DG2) onder
NetBSD. Aanpak = dezelfde als TTM: Linux v6.6 als basis (matcht de TTM-basis),
OpenBSD inteldrm als DG2-referentie, compile-probe per laag, gap meten, keuzes
loggen, tegen de Intel-PRM verifiëren.

## Gemeten scope (2026-12-21)
- NetBSD i915 = ~Linux 5.6, hoogste platform Tigerlake (gen12). Kent DG2 NIET
  (0 treffers op 0x56a0/DG2/XE_LPD). Gebruikt het oude `.gen`/GEN()-model.
- DG2 vereist het nieuwe IP-versie-model: `struct intel_ip_version`
  (graphics/media/display .ip.ver), macro's GRAPHICS_VER_FULL / DISPLAY_VER /
  IP_VER. NetBSD heeft die 0x; OpenBSD wel. => WORTEL-afhankelijkheid.
- Linux v6.6 i915 (gestaged in work/fase3-display-linux/): 376 .c, 404 .h,
  waarvan display/ = 109 .c. NetBSD drm2 i915 display/: 57 .c (94k regels);
  OpenBSD display/: 134 .c (165k regels). Delta ~77 nieuwe display-bestanden +
  forward-port van de bestaande.

## Eerlijke inschatting
Dit is veruit de grootste fase (honderden onderling-afhankelijke bestanden),
niet af te ronden in één sessie en niet testbaar zonder de Lexar-hardware. Deze
sessie: het FUNDAMENT leggen en de gap hard meten, laag voor laag, met een
compileerbaar vertrekpunt — net als bij TTM.

## Lagen / werkvolgorde (afhankelijkheidsvolgorde)
1. **device-info / IP-versie / PCI-ID** (WORTEL): `intel_ip_version`,
   GRAPHICS_VER_FULL/DISPLAY_VER/IP_VER, PLATFORM(INTEL_DG2), stepping-tabellen,
   PCI-ID 0x56a0 in i915_pci.c. Alles vertakt hierop. ← EERSTE MIJLPAAL.
2. **MMIO / forcewake / intel_uncore** voor DG2 (register-toegang, GTTMMADR).
3. **GT / GuC** (command submission, firmware) — nodig vóór render, deels ook
   voor display-init (power wells, RC6).
4. **display-core**: intel_display_device (DG2 display-IP), power domains/wells,
   cdclk, pipes/planes/transcoders, DDI/PHY (Type-C + native), DP/HDMI.
5. **KMS-integratie + framebuffer/scanout** op de NetBSD TTM-laag (de nieuwe
   TTM uit Fase 2 levert de scanout-buffers).
6. **modeset bring-up op hardware** (Lexar), iteratief met verbose logging.

## STRUCTURELE BEVINDING (2026-12-21) — compile-probe mijlpaal 1
De compile-probe (`sys/modules/i915_dg2_probe/`) probeerde het wortel-bestand
`intel_device_info.c` (Linux v6.6) te compileren. Resultaat:
- Het is NIET isoleerbaar. `intel_device_info.c` includet `i915_drv.h` = de
  centrale HUB (854 r, 26 includes) die transitief de héle subsysteemboom
  binnentrekt: `gt/`, `gem/`, `display/`, `gt/uc/`, plus `asm/*` en zelfs
  `xen/*`. Eén wortel-bestand compileren = de complete i915-header-infrastructuur
  porten. Anders dan TTM (dat een compileerbare kern-subset had), dwingt i915's
  hub-header het hele type-systeem tegelijk aanwezig te zijn.
- Consequentie: de juiste PORT-EENHEID is de hele i915-boom als geheel (zoals
  NetBSD's eigen import: dist/drm/i915 wordt in één keer geïmporteerd en samen
  gebouwd), niet bestand-voor-bestand.

### Twee haalbare port-strategieën (afweging)
- **S1 — forward-port NetBSD's bestaande i915 (5.6 -> DG2).** NetBSD's i915
  bouwt AL (i915drmkms.kmod = 2,9 MB, 165 .o). Voeg DG2 incrementeel toe:
  device-info/IP-versie-infra + de ~77 nieuwe display-bestanden bovenop. Voordeel:
  vertrekt vanaf een werkende build + bestaande NetBSD-glue. Nadeel: 5.6->13
  display is grotendeels nieuw; veel tussenliggende gen-refreshes.
- **S2 — verse v6.6-port (zoals TTM).** Hele i915-boom v6.6 importeren + shim.
  Voordeel: matcht TTM-basis, één doelversie. Nadeel: de volledige
  header-infrastructuur (gt/gem/display/uc/asm/xen) moet in één keer tegen NetBSD
  worden geshimd voordat ook maar iets compileert — veel grotere "big bang".
- **Voorlopige keuze: S1.** Bouwt voort op een werkende NetBSD-i915 en laat
  incrementele, meetbare mijlpalen toe (eerst: Arc herkennen). Te herzien.

## DG2 device-info DATA (Arc A770) — geverifieerd uit Linux v6.6 + OpenBSD
De isoleerbare, concrete inhoud van mijlpaal 1 (ongeacht S1/S2):
- **PCI-ID 0x56A0** (Arc A770) in INTEL_DG2_G10_IDS: 0x5690/91/92/**56A0**/56A1/56A2.
- **PLATFORM(INTEL_DG2)**, is_dgfx=1.
- **Graphics IP = 12.55** (XE_HP ver 12 rel 50, DG2 override rel 55).
- **Media IP = 12.55**.
- **Display IP = 13** (XE_LPD, descriptor `xe_hpd_display`): 4 pipes +
  transcoders A-D, poorten A/B/C/D_XELPD + TC1, has_ddi, cdclk_squash.
- memory_regions = SMEM | LMEM | STOLEN_LMEM (discrete).
- has_64k_pages=1 (PRM Vol.6 p.661 - 16x4K, zie fase2), has_flat_ccs, has_4tile,
  has_global_mocs (PRM Vol.7, zie fase2), has_gt_uc (GuC), has_llc=0, has_snoop=1.
- dma_mask_size = 46 bit (fysieke DMA-adresbreedte; los van de 48-bit GPU-VA uit
  PRM Vol.6 p.685 - zie notes/intel-prm-verificatie.md).
Concreet concept: work/fase3-display/dg2_device_info.h (English, met PRM-refs).

## i915<->TTM-BRUG — de verplichte schakel naar Fase 2 (2026-12-21)
Gemeten: NetBSD's i915 heeft intel_memory_region.c + i915_gem_region.c (region-
scaffolding) MAAR nul i915_ttm-bestanden en gebruikt de oude gem-shmem-backing.
DG2's VRAM-objecten zijn TTM-backed. Dus de port MOET deze Linux-v6.6-bestanden
toevoegen bovenop de Fase-2-TTM-kern (ontbreken alle in NetBSD):
  gem/i915_gem_ttm.c            1384 r  (TTM-backed GEM-object)
  gem/i915_gem_ttm_move.c        757 r  (migratie SMEM<->LMEM)
  gem/i915_gem_ttm_pm.c          232 r  (suspend/resume van VRAM)
  intel_region_ttm.c             266 r  (region <-> ttm_resource_manager)
  i915_ttm_buddy_manager.c       457 r  (VRAM-buddy-allocator op ttm_resource)
  => ~3100 regels, de directe consument van de Fase-2-TTM.

Dit is de scharnierbevinding tussen Fase 2 en 3: de nieuwe TTM (Fase 2) wordt
door i915 gebruikt via deze brug. Zonder de brug geen LMEM-objecten, zonder
LMEM-objecten geen scanout-buffer in VRAM, zonder scanout-buffer geen beeld.

### Header-infrastructuur = de echte eerstvolgende grote sub-taak
Omdat elk i915-.c via i915_drv.h de hele headerboom binnentrekt, moet VOORDAT
welk i915-.c dan ook compileert de transitieve header-closure (gt/gem/display/
uc/asm/xen) tegen NetBSD+shims geshimd zijn. Dat is een afgebakende maar grote
sub-taak (honderden headers), vergelijkbaar met — maar groter dan — de
TTM-header-cascade van Fase 2. De probe (sys/modules/i915_dg2_probe/) is het
meetinstrument hiervoor; de cascade trok al string_helpers, string_choices,
asm/cacheflush (shim gemaakt) en stopte bij xen/* (volgende shim-stap).

## DEVICE-INFO COMPILE-PROBE: 122-fouten-taxonomie (2026-12-21)
Nadat de header-closure gedekt was (NetBSD's drm2-shim dekt de i915-headerboom
al grotendeels; slechts string_helpers/string_choices + een xen-stub extra),
compileerde intel_device_info.c met 122 fouten. Categorisatie toont dat de
HOOFDMOOT geen device-info-logica is maar een v6.6-vs-5.6 linux-compat-mismatch:
  - atomic_t: NetBSD = struct atomic zonder .counter-member (v6.6 leest .counter) (11x)
  - wait_queue_head_t / wait_queue_entry_t onbekend (NetBSD-shim ouder) (9x)
  - tasklet_struct .count/.state (NetBSD: tl_state) (4x)
  - timer_list .expires, seqcount_mutex_t, poll_table, rcu_lock_map (shim-gaps)
  - scatterlist .offset/.length (NetBSD sg-shim verschilt) (3x)
  - "initializer element is not constant" (12x) = macro/const-expr-verschillen
  - nieuwe PCI-ID-macro's INTEL_DGN_GN_IDS / INTEL_ATS_MN_IDS ontbreken in
    NetBSD's i915_pciids.h (dit is wel device-info/PCI) (4x)
  - xen XENFEAT_*/XN_HYPER_NATIVE = gevolg van mijn lege xen-stub (verwacht)
CONCLUSIE: de v6.6-i915-port vergt eerst een REFRESH van NetBSD's gedeelde
linux-compat-shim (atomic/wait_queue/tasklet/timer/scatterlist/seqcount) naar de
v6.6-API. Dat is gedeelde infrastructuur die heel drm2 ten goede komt, niet
i915-specifiek. Dit is de echte inhoud van mijlpaal 2 (meer shim-refresh dan
header-toevoegen). Volledige log: /tmp/hdr-cascade.log + de probe-module.

## Verfijnde mijlpaal-volgorde (S1/S2-onafhankelijk; bouwt op Fase 2)
1. [x] Scope + device-info-data + strategie (deze sessie).
2. [ ] linux-compat-shim REFRESH naar v6.6-API (atomic.counter, wait_queue,
       tasklet, timer_list, scatterlist, seqcount) — gedeelde infra; de echte
       hoofdmoot. Meetbaar via de probe (122 -> 0 fouten op device-info).
3. [ ] i915<->TTM-brug porten (5 bestanden hierboven) op de Fase-2-TTM.
4. [ ] DG2 device-info/IP-versie/PCI-ID (data in work/fase3-display/
       dg2_device_info.h) inbouwen -> Arc wordt herkend.
5. [ ] MMIO/forcewake/uncore voor DG2.
6. [ ] display-core (xe_hpd, DISPLAY_VER 13): power wells, cdclk, pipes/planes,
       DDI/PHY, DP/HDMI.
7. [ ] KMS + scanout op de TTM-laag; modeset bring-up op de Lexar.

## Status
- [x] Scope gemeten; Linux v6.6 i915 gestaged (376 .c / 404 .h).
- [x] Mijlpaal 1 compile-probe: wortel niet isoleerbaar (hub-header); port-eenheid
      = hele boom. DG2 device-info-data geverifieerd + PRM-gecheckt.
- [x] i915<->TTM-brug-gap gemeten (5 bestanden, ~3100 r) = schakel naar Fase 2.
- [ ] Mijlpaal 2: header-infrastructuur-shim (grote afgebakende sub-taak).
NB: Fase 3 is een meermaands-traject; deze sessie legde fundament + meting, geen
werkend beeld. Testen vereist hoe dan ook de Lexar-hardware.

## MODULE arc_lx (2026-12-22): eigen verticale plak, los van de grote i915-port
work/arc-lx/arc_lx.c + drm_buddy.c en i915_ttm_buddy_manager.c (Linux v6.6, vrijwel
ongewijzigd). Doet: hele VRAM (16 GiB) onder TTM-beheer, versnipperde buffers
verplaatsen, displaystand uitlezen, en met `-b display=true` eigen buffers via de
GGTT op het lopende beeld zetten (PLANE_SURF), bewezen met de pipe-CRC. Zet alles
terug. KVM: nagebootste kaart in arc_fake_*(); draaien met work/arc-kvm.sh [n].
Twee kapotte varianten worden gepakt. Boot 3 test dit op de echte Arc.

### Boot 3 (2026-12-22 01:56): VRAM-beheer GESLAAGD op de Arc, beeldwissel nog niet gedaan
253 buffers van 64 MiB (heel VRAM) correct; versnipperde buffer heen en terug goed.
Beeldstap stopte op een te strenge eigen controle (firmware-PLANE_SURF is
0xfc000000, niet 0); gerepareerd, nepkaart doet dit nu na. Firmware: alleen pipe A,
1024x768 lineair XRGB, GGTT-PTE 0x3 = VRAM 0, ddi 0x9a010106, power wells 0xfc0f.
Boot 4: opnieuw + dump van timing/scaler/watermarks/cdclk (is de lijn al native?).

### Boot 4 (2026-12-22 02:00): EIGEN BEELD OP DE ARC, GESLAAGD
Pipe-CRC: firmware 0x3d1e0fa2 = onze kopie, kleurbalken 0x45c2693a, daarna weer
0x3d1e0fa2. 593 checks, 0 fouten. Log hw-logs/arc-test-20261222-020002.log.
De firmware stuurt de monitor al op 3840x2160@60 aan (htotal 4000, vtotal 2222,
533,25 MHz, DP HBR2 x4, cdclk 285,6 MHz = zelfde als Linux) en schaalt 1024x768 op
met pipe-scaler 1 (0x68180). Native 4K = scaler uit + PIPESRC/PLANE_SIZE/STRIDE;
WM0 (32 blokken) volstaat (formule: 31). Boot 5 test dit (`-b native=true`).

### Boot 5 (2026-12-22 02:06): ECHT 4K OP DE ARC, GESLAAGD
3840x2160@60 zonder scaler: CRC 0x85355bde op twee buffers gelijk, elk van de vier
hoekpixels verandert de CRC, geen FIFO-underrun (pipe status 0x60000000 = alleen
bits 30/29), firmwaremodus daarna exact terug. 609 checks, 0 fouten.
Log hw-logs/arc-test-20261222-020609.log. Volgende: 4K-tekstconsole via genfb(4).

### 4K-tekstconsole (`modload -b console=true arc_lx.kmod`)
Pseudo-device arcfb0 -> genfb/vcons -> wsdisplay1, 240x67 tekens, schaduwkopie in
RAM. genfb0 kan niet losgekoppeld worden, dus kernelmeldingen blijven op wsdisplay0.
Niet te ontladen (EBUSY) tot reboot. sysctl hw.arc.crc / hw.arc.pipestatus = wat er
echt wordt uitgestuurd. Test: lexar-modload-bundle/con-test.sh (KVM groen, mutant
gevangen). Boot 6 = echte Arc. Gebruiker gaf op 2026-12-22 12 extra boots (MAX=17).

### Boot 6 (2026-12-22 02:16): 4K-TEKSTCONSOLE OP DE ARC, GESLAAGD
con-test.sh: 6 van 6 ok, 240x67, lege-scherm-CRC 0x735dd6a8 komt na tekst en na
scrollen exact terug, geen underrun. Toetsenbord (wsmux1) gaat naar wsdisplay1.
Log hw-logs/arc-test-20261222-021612.log. Volgende: X met wsfb op 4K.

### X op 4K via wsfb (stap 7, x-test.sh)
Xorg + wsfb_drv op wsdisplay1 (mmap via arcfb_mmap), geen wijziging in X nodig, config
in /tmp/arc-x/xorg.conf. KVM: groen (run-x.sh), mutant in mmap gevangen, Lexar-repetitie
groen. Onversneld (CPU tekent). Boot 7 = echte Arc.

### Boot 7 (2026-12-22 02:23): X OP 4K OP DE ARC, GESLAAGD
x-test.sh 8/8 ok, 3840x2160, geen underrun, tekstconsole daarna terug. Log
hw-logs/arc-test-20261222-022319.log(.Xorg). x11perf meet hier de CPU, niet de GPU.
Handmatig starten: arc-desktop.sh (nog niet getest). Volgende: fase 4, kopieermachine
(BCS0) opdrachten laten uitvoeren, uitsluitend met videogeheugen.
