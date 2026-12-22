# Arc A770 op NetBSD — bronstudie & gap-analyse

Datum: 2026-12-21
Host: build-host (Fedora 45), Arc A770 draait hier onder Linux `i915`.
Doel: Arc A770 (DG2) aan de praat krijgen op NetBSD.

## Hardware (deze machine)
- GPU: Intel DG2 **Arc A770**, PCI `8086:56a0` rev 08 (G10-die).
- Linux-driver in gebruik: `i915` (de `xe`-driver is ook beschikbaar).
- Firmware die Linux laadt: `dg2_guc_70.*.bin`, `dg2_huc_gsc.bin`, `dg2_dmc_ver2_*.bin`.

## Bronnen (lokaal, sparse+shallow git-checkouts)
- Linux (torvalds/master, ~dec 2026):
  - `linux/drivers/gpu/drm/i915/`  (916 bestanden)
  - `linux/drivers/gpu/drm/xe/`    (564 bestanden, moderne driver)
  - `linux/include/drm/`, `linux/include/uapi/drm/`
- NetBSD-current (NetBSD/src trunk):
  - `netbsd/sys/external/bsd/drm2/`  — de DRM/KMS-port
  - geïmporteerde Linux-bron onder `.../drm2/dist/drm/i915/`
  - NetBSD-glue onder `.../drm2/i915drm/`

## Kernbevinding: de port is te oud voor DG2
NetBSD's `drm2` is een **snapshot van Linux ~5.6**. De i915 PCI-id-tabel
(`dist/drm/i915/i915_pci.c`) eindigt bij:

    INTEL_TGL_12_IDS(&tgl_info)   // Tiger Lake, Gen12

Geen DG1, geen **DG2**, geen Alder/Rocket Lake. De Arc (`0x56a0`) komt in de
hele tabel niet voor (de enige "56a0"-treffers zijn toevallige AMD-registers).

In Linux staat DG2 wél volledig: `i915_pci.c` → `DG2_FEATURES` / `dg2_info`,
PCI-ids in `include/drm/intel/pciids.h` (`0x56A0` = DG2_G10). 68 i915-bestanden
en 26 xe-bestanden noemen DG2.

## Waarom dit geen kleine patch is: de vier ontbrekende bouwstenen
DG2 is een **discrete** GPU met eigen VRAM en een nieuw submission-model.
`DG2_FEATURES` in Linux erft van `XE_HP_FEATURES` + `DGFX_FEATURES` en zet o.a.
`has_64k_pages`, `has_guc_deprivilege`, media/graphics IP ver 12 rel 55,
en een engine-mask met compute-engines (CCS0-3).

Tel in de i915-bron (NetBSD vs Linux) de bestanden die deze subsystemen raken:

| Subsysteem                         | NetBSD i915 | Linux i915 | DG2 heeft nodig |
|------------------------------------|-------------|------------|-----------------|
| `lmem` / local memory (VRAM)       | **0**       | 74         | ja — eigen VRAM |
| `ttm_` (TTM buffer-manager)        | **0**       | 29         | ja — lmem via TTM |
| `guc_submission` (GuC-submission)  | **0**       | 33         | ja — verplicht  |
| `flat_ccs` (compressie)            | **0**       | 11         | ja              |

Dus alle vier de pijlers waar DG2 op steunt, ontbreken volledig in de
NetBSD-port. De 5.6-i915 gebruikte nog **execlists** (geen GuC-submission),
had **geen** discrete-VRAM/lmem-concept en **geen** TTM-regio-manager.

Tussen Linux 5.6 en de eerste bruikbare DG2-ondersteuning (~5.16-6.2) zit o.a.:
- introductie van het lokale-geheugen (lmem) + TTM region manager;
- verplichte GuC-firmware & GuC-based submission;
- nieuw display-blok (Xe LPD, display ver 13);
- nieuwe PTE-formaten, 64K-pages, flat-CCS tiling.

## Realistische conclusies / routes
1. **DG2 op de bestaande NetBSD-i915 porten**: niet haalbaar als "driver
   toevoegen" — het vergt het backporten van ~6 kernelreleases i915-evolutie
   (lmem, TTM, GuC-submission, nieuw display) naar een 5.6-codebase. Dat is
   effectief de i915 opnieuw importeren.
2. **De DRM-import in NetBSD verversen** naar een Linux-versie die DG2 kent
   (≥6.2), of de **`xe`**-driver porten. Dit is de "juiste" weg maar groot werk
   op het drm2-raamwerk (linuxkpi-laag in `drm2/linux/` + `drm2/include/`).
3. **Haalbaar tussendoel**: inventariseren wat de linuxkpi-compat-laag van
   NetBSD mist voor een moderne i915/xe (dma-fence, scatterlist, ww_mutex,
   TTM, PCIe BAR-resize, etc.) — dat bepaalt of een herimport überhaupt kan.

## Volgende studiestappen (nog te doen)
- [ ] Linux: `DG2_FEATURES` → `XE_HP_FEATURES`/`DGFX_FEATURES` helemaal uitpluizen.
- [ ] Linux: GuC-submission-pad lezen (`gt/uc/intel_guc_submission.c`) — waarom
      verplicht op DG2.
- [ ] NetBSD: linuxkpi-compatlaag (`drm2/linux/`, `drm2/include/linux/`)
      inventariseren vs wat moderne i915/xe eist.
- [ ] Bekijken of de `xe`-driver makkelijker te porten is dan i915 (nieuwer,
      strakker, maar leunt zwaar op recente Linux-DRM-infra).

## Intel developer-documentatie (gevonden 2026-12-21)

Goed nieuws: Intel publiceert nog steeds officiele, open-source developer-docs
voor DG2/Alchemist. Belangrijkste bronnen:

### 1. Open-Source PRM voor Alchemist/Arctic Sound-M (= DG2/ACM) — DE hoofdbron
Landing: https://www.intel.com/content/www/us/en/docs/graphics-for-linux/developer-reference/1-0/alchemist-arctic-sound-m.html
PRM-index: https://www.intel.com/content/www/us/en/docs/graphics-for-linux/developer-reference/
- Volumes: Command Reference (Instructions, Enumerations, Registers, Structures),
  GPU Overview, Configurations, Memory Data Formats, Memory Views, Memory Cache,
  Workarounds.
- **Licentie: 0BSD** — je mag een implementatie bouwen voor Intel-hardware en
  code uit het document gebruiken. Ideaal voor een BSD-kernelport.
- Let op: op de pagina staat dit onder "Archived Documentation"; inhoudelijk
  nog steeds de juiste set voor ACM/DG2. Geen 2024/2025-herziening gevonden.
- Directe PDF-content (cdrdv2, losse volumes): getcontent/774452, /774496,
  /774488, /774521, /765711 (op cdrdv2.intel.com/v1/dl/getcontent/<id>).

### 2. Xe-HPG architectuur-whitepaper (achtergrond bij de PRM)
https://www.intel.com/content/www/us/en/developer/articles/technical/introduction-to-the-xe-hpg-architecture.html
- Tot 32 Xe-cores / 512 vector-engines (XVE). Architectuurcontext voor DG2.

### 3. GuC/HuC firmware-layout (binair formaat) — via kernel.org Xe-docs
https://docs.kernel.org/gpu/xe/xe_firmware.html
- CSS-layout voor GuC op alle platforms; HuC up-to DG1.
- **DG2/MTL**: HuC gebruikt de GSC-layout; op DG2 laadt de GSC de HuC.
- Firmware zelf: linux-firmware.git (dg2_guc_70.*, dg2_huc_gsc, dg2_dmc).

### 4. Intel discrete-GPU Linux-docs (driverstack)
https://dgpu-docs.intel.com/driver/overview/overview.html
- Overzicht kernel-drivertypes (i915 vs xe), delivered projects, installatie.

### 5. Open-source userspace (ter referentie, niet nodig voor kernel-KMS)
- Mesa (ANV Vulkan + Iris GL) — 3D.
- intel/compute-runtime (OpenCL + Level Zero).
- Intel Media Driver (VAAPI).
- DG2-support in Linux werd stable in **6.2**; vereist Linux ≥6.0,
  linux-firmware.git, Mesa ≥22.2.

### Betekenis voor de NetBSD-port
De PRM (0BSD) dekt registers, commando's en geheugenformaten van DG2 volledig
en openlijk. Dat betekent dat de port niet afhangt van reverse-engineering: de
hardware is gedocumenteerd. De bottleneck blijft de **software-infrastructuur**
in NetBSD's drm2 (lmem/TTM/GuC-submission/display ver13), niet een gebrek aan
hardware-informatie van Intel.

## PRM Vol.4 Configurations — opgehaald (docs/intel-prm/)

Bestand: docs/intel-prm/intel-gfx-prm-osrc-acm-vol04-configurations_rev2.pdf
(18 pag., maart 2023 rev 2.0, 0BSD, sha256 0177b12d...4863a30)

### Product mapping (Alchemist dies)
| Die | Render (XeHPG) | Geheugen           | GTs |
|-----|----------------|--------------------|-----|
| 512 | 8x4x16         | tot 256-bit GDDR6  | 18  |
| 256 | 4x4x16         | tot 192-bit GDDR6  | 16  |
| 128 | 2x4x16         | tot 96-bit GDDR6   | 16  |

Arc A770 = **512-die (G10)**, volledige config 8x4x16 = 32 Xe-cores / 512 EU.

### Steppings & Device IDs (PRM pag. 14) — de PCI-id-tabel die NetBSD mist
| Dev2 ID | SoC         | Xe-cores | EU  | Config  | Gfx String            |
|---------|-------------|----------|-----|---------|-----------------------|
| 0x56A0  | ACM/DG2-G10 | 32       | 512 | 8x4x16  | Arc A770 **(deze kaart)** |
| 0x56A1  | DG2-G10     | 28       | 448 | 7x4x16  | Arc A750              |
| 0x5690  | DG2-G10     | 32       | 512 | 8x4x16  | Arc A770M             |
| 0x5691  | DG2-G10     | 24       | 384 | 6x4x16  | Arc A730M             |
| 0x5692  | DG2-G10     | 16       | 256 | 4x4x16  | Arc A550M             |
| 0x56A5  | DG2-G11     | 8        | 128 | 2x4x16  | Arc A380              |
| 0x56A6  | DG2-G11     | 6        | 96  | 2x3x16  | Arc A310              |
| 0x5693/94/… DG2-G11 (A370M/A350M)                                       |
| 0x5696/97  DG2-G12 (A570M/A530M), 0x56B2/B3 (Pro A60M/A60)              |
(DevID = SGUnit PCIE ID; komt 1-op-1 overeen met Linux `include/drm/intel/pciids.h`
`INTEL_DG2_G10_IDS` etc. NetBSD's `i915_pci.c` kent geen van deze ids.)

### Verdere architectuurfeiten uit Vol.4 (relevant voor een port)
- 48-bit virtuele adresruimte; 36-bit fysiek device-geheugen (**max 64 GB VRAM**),
  46-bit fysiek system-memory → bevestigt discrete-VRAM/lmem-eis.
- A770 (512): 8 slices, 32 DSS, 4096 threads, Device Cache 16 MB (32 banks),
  L1 32x192k, 2 VDBox + 2 VEBox + 2 SFC media-engines.
- Engine-reset timeout 5 ms (alle SKUs).
- GuC, CopyEngine, 4x CCS (compute) zichtbaar in het blokdiagram → bevestigt
  GuC-submission + compute-engines die de 5.6-i915 niet modelleert.

Conclusie blijft: Intel documenteert de hardware volledig en open; het gat zit
in NetBSD's software-infrastructuur, niet in beschikbare kennis.

## Roadmap / werkvolgorde (2026-12-21)

Reframe: "4K-beeld" != "driver die resoluties stuurt". Twee aparte dingen.
- (A) 4K-plaatje: EFI-GOP -> genfb, vaste modus, geen driverwerk. = Fase 0.
- (B) resoluties/modeset echt besturen = KMS display-engine. = midden-mijlpaal.

Afhankelijkheidsketen: display-engine leunt op PCI-attach -> MMIO/BAR ->
scanout-buffer in VRAM (TTM/lmem) -> power/clock/forcewake -> DMC-fw.
Precies de infra die NetBSD's 5.6-i915 mist. Dus 4K kan niet letterlijk eerst.

| Fase | Mijlpaal | Hangt af van |
|------|----------|--------------|
| 0 | genfb/EFI-GOP 4K-console (vaste modus) | niets |
| 1 | PCI-attach + devid 0x56a0 + BAR/MMIO | 0 |
| 2 | GTT/PPGTT + TTM + lmem (1 scanout-buffer) | 1 |
| 3 | Display-engine + DMC + connectors/EDID -> echte KMS, 4K, multi-monitor | 2 |
| 4 | GuC + HuC + GT-engines + command-submission | 2 |
| 5 | Mesa userspace -> 3D/compute | 3+4 |

Strategische keuze: **display vóór render**. Basis-modeset gebruikt display-
registers + DMC, niet GuC-submission -> volledige resolutie-ondersteuning
(incl. 4K, multi-monitor) haalbaar vóór het lastigste stuk (GuC). De xe-driver
leent zich hier beter voor (display is daar een apart herbruikbaar component).

## Metingen op Lexar (nvme2n1) — 2026-12-21, read-only gemount vanuit Fedora

### NetBSD 11.99.9 (p6) — bevestigt: GEEN native driver
dmesg.boot:
  genfb0 at pci3 dev 0 function 0: Intel Arc A770 Graphics (rev. 0x08)
  genfb0: framebuffer at 0x4000000000, size 1024x768, depth 32, stride 4096
  wsdisplay0 at genfb0 ... console (default, vt100 emulation)
  drm at genfb0 not configured
=> genfb (dumb EFI-framebuffer) pakt de Arc, maar **1024x768 vast** (= modus die
   UEFI-GOP doorgaf, geen 4K). "drm at genfb0 not configured" = er is GEEN
   i915/drm voor DG2 in NetBSD. Fase 0 bestaat dus, maar laag en niet-versneld.
   4K via genfb alleen mogelijk als UEFI-GOP zelf op 4K staat.

### OpenBSD 8.0 (p5) — VERRASSING: Arc A770 wordt AL volledig ondersteund
`strings /bsd` (GENERIC.MP-kernel) bevat:
  - 95 `dg2_` symbolen (o.a. dg2_cdclk_table, dg2_crtc_compute_clock,
    dg2_ddi_get_config, dg2_dp_100_tables = display-engine/modeset-code)
  - "Arc A770", "Arc A770M", en de hele A3xx/A5xx-reeks
  - de vier pijlers die NetBSD mist, WEL aanwezig:
      lmem=33, ttm_=360, guc_submission=17, flat_ccs=2   (NetBSD: 0/0/0/0)
  => OpenBSD's inteldrm (sys/dev/pci/drm) is op een veel nieuwere Linux-DRM
     (>=6.x) gebaseerd en kent DG2 volledig.
  Bevestigt memory openbsd-arc-x: X draait op de Arc onder OpenBSD (alleen
  GuC-fw moest via fw_update; startx werkt).

### Gevolg voor de vraag "NetBSD -> OpenBSD makkelijk?"
- OpenBSD hoeft NIET gemaakt te worden: het werkt al vandaag op deze kaart.
- BSD-DRM-ports delen GEEN code: NetBSD `drm2` en OpenBSD `sys/dev/pci/drm`
  zijn onafhankelijke imports met eigen linuxkpi-shims en kernel-API's. Een
  NetBSD-driver druppelt dus NIET zomaar in OpenBSD.
- De juiste leenrichting is omgekeerd: OpenBSD's bestaande DG2-code is de betere
  referentie om NetBSD's drm2 te verversen (beide blijven her-imports van Linux).

## Waarom OpenBSD-acceleratie trager voelt dan Linux (zelfde Arc A770)
Kern: wat we bewezen (inteldrm met dg2/lmem/ttm/guc) is de KERNEL-kant =
modeset + geheugen + submission -> correct beeld op volle resolutie. Maar
3D/compute-ACCELERATIE zit in userspace + tuning, en daar loopt OpenBSD achter:
1. Mesa ouder/conservatiever dan Linux; iris (GL) aanwezig, maar Vulkan (ANV)
   minimaal/afwezig -> Vulkan-apps vallen terug of draaien niet.
2. Geen GPU-compute: intel compute-runtime (OpenCL/Level Zero/oneAPI) niet geport.
3. Geen hardware video-decode: VA-API + iHD-mediadriver niet gewired ->
   AV1/HEVC/H264 decode op CPU (Linux doet dat in hardware). Grootste "voelt zwaar".
4. Conservatief power/clock-beheer (RPS/turbo) -> GPU draait onder boost-clocks.
5. 2D via glamor-op-GL; stack op robuustheid i.p.v. doorvoer getuned;
   geen shader-disk-cache (Linux cachet -> OpenBSD hercompileert = stotter),
   geen mesa_glthread, minder drirc-workarounds; W^X/pledge/unveil kosten iets.
=> Niet "driver kapot": acceleratie is een hele-stack-eigenschap; OpenBSD levert
   bewust de conservatieve subset. Nog te verifieren op deze install (bij volgende
   OpenBSD-boot): glxinfo | grep renderer; pkg_info -Q mesa; vulkaninfo; vainfo.


## GEMETEN op OpenBSD 8.0 /usr (disklabel .f/.g, RO gemount 2026-12-21)
Disklabel geparset (base=660, offsets absoluut-tot-schijf). Gemount via losetup:
/usr=.f (sec 196085760), /usr/X11R6=.g (sec 238028800).

Bevindingen (corrigeert eerdere aannames):
- **Mesa 25.0.7** (recent! niet oud) in /usr/X11R6/lib. iris_dri.so aanwezig.
- **Vulkan ANV AANWEZIG**: libvulkan_intel.so (Mesa 25.0.7) + intel_icd.x86_64.json.
  => mijn eerdere "Vulkan minimaal/afwezig" was FOUT voor deze install.
- **Intel hardware video-decode AFWEZIG**: geen i965_drv_video/iHD in
  lib/modules/dri (alleen AMD r600/radeonsi_drv_video). => Arc-video decodeert
  op CPU. Dit is WEL een echte oorzaak van "voelt zwaar".

Herziene verklaring waarom accel toch minder voelt dan Linux:
1. Geen Intel VA-API -> videodecode op CPU (bevestigd).
2. Conservatief GPU-klok/power-beheer in inteldrm (GT-turbo/RPS niet agressief)
   -> GPU boost niet vol. (hoofdoorzaak voor 3D-"feel"; te meten met Linux
   intel_gpu_top vs OpenBSD bij volgende boot.)
3. Geen GPU-compute (OpenCL/Level Zero/compute-runtime niet in base).
4. Mesa perf-plumbing (shader-disk-cache, mesa_glthread) + X/glamor-pad i.p.v.
   Wayland; security-mitigaties kosten iets.
NIET de oorzaak (weerlegd): Mesa-versheid en Vulkan-beschikbaarheid zijn prima.

## OpenBSD inteldrm-bron opgehaald + CORRECTIE op eerdere cijfers (2026-12-21)

Bron: openbsd/src sys/dev/pci/drm (sparse+shallow). 855 i915-bestanden,
compat-laag drm_linux.c (4186 regels) + include/linux (280 headers).
OpenBSD heeft GEEN xe-driver; het poortte i915 (die kan DG2 wel).

CORRECTIE: mijn eerste NetBSD-meting "lmem/ttm/guc/flat_ccs = 0/0/0/0" was een
GREP-FOUT (grep -E met '\|' = letterlijke pipe -> 0 treffers). Schone cijfers:

Drie-weg (bestanden die term noemen in i915):
| term           | Linux | OpenBSD | NetBSD |
|----------------|-------|---------|--------|
| lmem           | 74    | 74      | 19     |
| ttm_           | 29    | 28      | 0      |
| guc_submission | 33    | 32      | 18     |
| flat_ccs       | 11    | 11      | 0      |

Structureel (bestaat sleutelbestand?):
| bestand                        | OpenBSD | NetBSD |
|--------------------------------|---------|--------|
| DG2 in i915_pci.c (dg2_info)   | JA      | NEE (tabel eindigt bij INTEL_TGL_) |
| gem/i915_gem_ttm.c (TTM)       | JA      | NEE    |
| gt/uc/intel_guc_submission.c   | JA      | JA (ouder model) |
| gem/intel_region_lmem.c        | nee*    | NEE    |
(* lmem-support in OpenBSD/Linux zit verspreid, niet in dat ene bestandsnaam.)

Gecorrigeerde conclusie (kernboodschap ongewijzigd):
- OpenBSD inteldrm = vrijwel verbatim recente Linux-i915 (>=~6.6) MET DG2, TTM,
  flat_ccs, volledige lmem. Daarom werkt de Arc er.
- NetBSD drm2/i915 = ~Linux 5.6 (pci-tabel stopt bij Tiger Lake). Heeft WEL
  guc_submission-code en lmem-scaffolding, maar GEEN TTM, GEEN flat_ccs, en
  vooral GEEN DG2 in de device-tabellen. Dus niet "alle vier pijlers op nul",
  maar wel: geen TTM, geen DG2-device-support -> niet DG2-geschikt.
- Compat-lagen verschillen (OpenBSD drm_linux.c monoliet vs NetBSD drm2/linux
  32 files); code deelt niet tussen de twee BSD's. OpenBSD's i915 is de
  referentie voor een NetBSD-herimport.

## DG2 PORT-DELTA: OpenBSD-i915 vs NetBSD-i915 (bestandsniveau, 2026-12-21)
Vergelijking van de twee geimporteerde i915-bomen (.c/.h):
  OpenBSD 851, NetBSD 489, gedeeld 414, ALLEEN-OpenBSD 437 (= de delta).
LET OP: de 414 gedeelde bestanden zijn NIET "klaar" — OpenBSD's zijn een
nieuwere Linux-basis; de meeste moeten ook ge-upgrade worden, niet alleen de 437
toegevoegd. (bv. i915_pci.c verschilt van vintage: NB 1100 r. zonder DG2 vs OB
1062 r. met DG2.)

Tiers (alleen .c; aan roadmap gekoppeld):
| Tier | Subsysteem                                   | #.c | Roadmap-fase |
|------|----------------------------------------------|-----|--------------|
| A    | geheugen/VRAM: TTM + lmem + buddy + migrate   | ~6  | Fase 2 (fundament) |
| B    | GuC + GSC firmware/submission (gt/uc)        | 16  | Fase 4 (+GSC laadt HuC op DG2) |
| C    | display incl. DMC, display-ver13/Xe-LPD      | 79  | Fase 3 (grootste brok) |
| D    | PXP content-protection                        | 9   | optioneel, stubbaar |
| E    | soc: dram/gmch/rom-detectie                   | 3   | Fase 1-2 |
|      | selftests                                     | 12  | overslaan |

Tier A kernbestanden (het fundament dat NetBSD volledig mist):
  gem/i915_gem_ttm.c, i915_gem_ttm_move.c, i915_gem_ttm_pm.c
  gt/intel_region_lmem.c   (discrete-VRAM regio)
  gt/intel_migrate.c       (blitter-migratie system<->VRAM)
  intel_region_ttm.c, i915_ttm_buddy_manager.c  (VRAM-allocator)

Clock/power (verklaart "Arc boost niet vol" op BSD):
  gt/uc/intel_guc_slpc.c (SLPC = GuC power/clock), gt/uc/intel_guc_rc.c (RC6),
  display/intel_display_rps.c. NetBSD mist deze -> geen dynamische reclocking.

Praktische volgorde voor NetBSD-herimport (met OpenBSD als sjabloon):
1. Verst de drm-core + linuxkpi-shim (drm2/linux) naar OB/Linux-niveau (TTM-core!).
2. Tier A: TTM+lmem+buddy+migrate -> scanout-buffer in VRAM mogelijk.
3. Tier E + device-info/pci: DG2-ids + intel_device_info voor 0x56a0.
4. Tier C(display)+DMC -> KMS/4K (Fase 3-mijlpaal).
5. Tier B: GuC/GSC -> HuC-load + submission + reclocking (Fase 4).
6. Tier D PXP stubben.

## Route-vergelijking: porten vs from-scratch (2026-12-21)
Code-ankers: OpenBSD i915 ~410k r. (display 190k, gt 94k, gem 32k) + drm-core 84k
(TTM 12k) + linuxkpi 17k. NetBSD drm2-i915 (5.6) al 282k r. in boom.

ROUTE A — drm2 i915 porten/verversen (OpenBSD als sjabloon)
  Werk: linuxkpi-shim uitbreiden (TTM-core, dma-resv, ww_mutex, scatterlist) +
    TTM-core binnenhalen + 437 delta-bestanden her-importeren + diverged shared
    updaten + NetBSD autoconf/uvm/bus_dma-glue. ~90% code hergebruikt.
  Aard: integratie-engineering + glue, GEEN algoritme-ontwerp. OpenBSD bewijst pad.
  Levert: uiteindelijk VOLLEDIG (display+GuC+render+Mesa-uAPI => 3D-accel),
    onderhoudbaar, her-sync-baar, upstream-gelijk.
  Zwaarst: VM/dma-fence/locking-impedantie NetBSD<->Linux; big-bang eerste pixel.
  Tijd: groot maar mechanisch; de enige route naar het oorspr. doel.

ROUTE B — native from-scratch, DISPLAY-ONLY KMS
  Werk: nieuw, idiomatisch NetBSD. Geen shim/TTM/GuC/render/Mesa. Implementeer
    DG2-modeset uit Vol.12: cdclk+PLL, pipe, 1 plane, transcoder, DDI/DP-
    linktraining, DMC-fw-load, GMBUS/EDID, hotplug-IRQ + minimale VRAM/GGTT
    (Vol.6/13) voor scanout-buffer. Geschat ~15-40k NIEUWE regels.
  Levert: 4K-console + modeset + multi-monitor. GEEN 3D/compute/video-accel
    (dus feitelijk TRAGER dan huidige OpenBSD voor desktop-apps). Weesdriver,
    geen Mesa, geen upstream.
  Zwaarst: DP-linktraining + DMC-handshake + 52 display-WA's + VRAM/GGTT zonder
    DRM-raamwerk — alles blind opnieuw debuggen tegen echt silicon + ongedoc.
    errata ("errata on request", niet in PRM). Doodlopend richting acceleratie.
  Tijd: eerste pixel sneller dan A, daarna plateau.

AANBEVELING: Route A, maar GESTAGED naar de display-mijlpaal eerst (Fase 3):
  doe de drm2-refresh en mik op werkende KMS-display vóór GuC/render. Dat erft
  alle DP/DMC/WA-correctheid uit OpenBSD's code, geeft 4K-KMS sneller dan
  from-scratch, EN houdt de weg naar 3D open. From-scratch's enige voordeel
  (kleiner/idiomatisch) weegt niet op tegen het blind herimplementeren van
  jaren errata + het opgeven van Mesa/acceleratie.
