# Route A — Fase-2/3 werkplan (drm2 i915 → DG2/Arc A770)

Doel: NetBSD's drm2-i915 (nu ~Linux 5.6, stopt bij Tiger Lake) zo ver verversen
dat `0x56a0` (DG2-G10) bindt en KMS-display (4K/multi-monitor) werkt — met
OpenBSD's inteldrm (recente Linux, DG2 werkend) als bestand-voor-bestand sjabloon.
3D/GuC-render = Fase 4-5, buiten dit plan.

## Beginsituatie (gemeten 2026-12-21) — belangrijk
- NetBSD drm2 HEEFT al TTM, maar de **OUDE API**: ttm_bo_manager.c aanwezig,
  `ttm_resource.c`/`ttm_device.c` ONTBREKEN. i915-DG2 vereist de **NIEUWE TTM**.
  (radeon/amdgpu/nouveau in NetBSD draaien op de oude TTM → migratiestrategie nodig.)
- Shim is al fors: drm2/linux = 32 .c + 184 include/linux headers; dma-resv,
  dma-fence, ww_mutex, scatterlist, dma-buf, dma-mapping AANWEZIG (op 5.6-niveau).
- NetBSD i915 HEEFT al: i915_gem_lmem.c (stub), i915_gem_region/pages/phys/
  shmem/stolen, gen8_ppgtt, intel_ggtt, intel_gtt, intel_ppgtt,
  i915_pci.c + intel_device_info.c.
- NetBSD i915 display/ bestaat al (57 .c): cdclk, ddi, dp, dpll_mgr, fbdev,
  gmbus, hotplug, vga, atomic_plane — basis t/m TGL.
- MIST (OpenBSD-only, DG2-kritisch): nieuwe-TTM, i915_gem_ttm*, intel_region_ttm,
  i915_ttm_buddy_manager, intel_region_lmem, intel_migrate; display: intel_dmc(_wl),
  intel_snps_phy (DG2-PHY!), intel_snps_hdmi_pll, intel_dpll.c, intel_ddi_buf_trans,
  intel_dp_aux, intel_hotplug_irq, intel_vrr.

Mapping-conventie hieronder: `OB:<pad>` = openbsd/sys/dev/pci/drm/<pad>;
`NB:<pad>` = netbsd/.../drm2/<pad> (dist/drm = geïmporteerde Linux-bron).

---

## FASE 2 — geheugen/VRAM-fundament (eindmijlpaal: driver bindt 0x56a0 + BO in VRAM)

### Stap 2.0  TTM oud→nieuw (KRITIEK PAD, grootste risico)
Waarom eerst: i915_gem_ttm.c compileert alleen tegen de nieuwe TTM-API
(ttm_resource, ttm_device, ttm_operation_ctx, ttm_place-ranges).
- Importeer nieuw: OB:ttm/{ttm_device.c,ttm_resource.c,ttm_bo.c,ttm_bo_util.c,
  ttm_tt.c,ttm_pool.c,ttm_range_manager.c} → NB:dist/drm/ttm/.
- Verwijder/retire oud: ttm_bo_manager.c, ttm_page_alloc*.c, ttm_memory.c.
- Herschrijf NetBSD-TTM-glue op nieuwe API: NB:ttm/ttm_bus_dma.c + ttm_bo_vm.c
  (uvm-fault ↔ ttm_bo_vm; bus_dma ↔ ttm_pool/ttm_tt). Dit is het echte denkwerk.
- Shim bijwerken: dma-resv/ww_mutex naar de versie die nieuwe TTM verwacht
  (reservation-locking via drm_exec kan nodig zijn).
- radeon/amdgpu/nouveau: óf bevriezen op oude TTM via een compat-kopie, óf
  meeliften (groot). Aanbeveling: oude TTM onder eigen naam houden voor die drie,
  nieuwe TTM alleen voor i915 — tijdelijk twee TTM's naast elkaar.
Bron-PRM: Vol.6 (Memory Views), Vol.13 (stolen/aperture).

### Stap 2.1  i915 TTM-objectlaag
- Importeer: OB:i915/gem/{i915_gem_ttm.c,i915_gem_ttm_move.c,i915_gem_ttm_pm.c},
  OB:i915/{intel_region_ttm.c,i915_ttm_buddy_manager.c} → NB-equivalenten.
- Koppel aan NB's bestaande i915_gem_region.c / i915_gem_object.
Bron-PRM: Vol.6, Vol.7 (cache/MOCS).

### Stap 2.2  lmem-regio op gt-niveau
- Importeer OB:i915/gt/intel_region_lmem.c → NB. Wire NB's bestaande
  i915_gem_lmem.c (nu stub) aan de echte VRAM-regio (BAR2/LMEMBAR, resizable BAR).
Bron-PRM: Vol.13 (aperture/BAR), Vol.4 (max 64 GB device memory).

### Stap 2.3  migrate (copy-engine)
- Importeer OB:i915/gt/intel_migrate.c (+ intel_gt_buffer_pool) → NB.
  system↔VRAM blits; nodig om een scanout-buffer te vullen.
Bron-PRM: Vol.10 (Copy Engine).

### Stap 2.4  device-info + pci-binding voor DG2
- In NB:dist/drm/i915/intel_device_info.{c,h}: voeg XE_HP/XE_HPG, DGFX_FEATURES,
  DG2_FEATURES + dg2_info toe (ver=12 rel=55, has_64k_pages, DGFX, engine-mask).
- In NB:dist/drm/i915/i915_pci.c: INTEL_DG2_IDS(... &dg2_info) (0x56a0 e.a.).
- Autoconf: i915drm/i915_pci_autoconf.c een match op 0x56a0 laten accepteren.
Bron-PRM: Vol.3 (overview), Vol.4 (config), Command Ref Vol.2c (registers).

**Mijlpaal F2:** modprobe/attach bindt op 0x56a0, detecteert VRAM via TTM,
alloceert een BO in lmem en mapt 'm via GGTT. Nog geen beeld.

---

## FASE 3 — display/KMS (eindmijlpaal: modeset, 4K, multi-monitor, hotplug)

NetBSD heeft de display-basis al; dit is gericht aanvullen voor display-ver13/Xe-LPD.

### Stap 3.1  display device-info / ver13
- Zet display.ver=13 (Xe LPD) in dg2_info; refresh de gedeelde display-core-
  bestanden (intel_display.c e.a.) naar OB-niveau waar DG2-paden ontbreken.

### Stap 3.2  clocks + PHY (DG2 gebruikt SNPS-PHY — NIEUW voor NetBSD)
- Importeer: OB:i915/display/{intel_snps_phy.c,intel_snps_hdmi_pll.c,
  intel_dpll.c,intel_ddi_buf_trans.c} → NB. Update NB:display/intel_cdclk.c.
Bron-PRM: Vol.12 §Clocks (p.120) + §Mode Set.

### Stap 3.3  DMC firmware (display-power microcontroller)
- Importeer OB:i915/display/{intel_dmc.c,intel_dmc_wl.c} → NB.
  Laadt dg2_dmc_ver2_*.bin (al in linux-firmware). Zonder DMC geen stabiele modeset.
Bron-PRM: Vol.12 §Central Power (p.151).

### Stap 3.4  DDI + DisplayPort + hotplug
- Update NB:display/intel_ddi.c, intel_dp.c (linktraining DG2); importeer
  intel_dp_aux.c, intel_hotplug_irq.c. Verifieer intel_gmbus.c (EDID via I2C).
Bron-PRM: Vol.12 §DDI/§DisplayPort Transport + §South Display (GMBUS/Hot Plug).

### Stap 3.5  pipe / plane / transcoder → scanout
- Update pipe/plane/transcoder naar ver13; primaire plane scant de VRAM-BO uit
  Fase 2. Watermark-programming (Vol.12 p.360). Surface-formats Vol.5.

### Stap 3.6  console-overgang
- genfb → native KMS fbdev (NB:display/intel_fbdev.c) overnemen; wsdisplay erop.

### Stap 3.7  display-workarounds
- Pas de Display-WA's uit Vol.14 toe (bv. LACE-vblank) tijdens bovenstaande.

**Mijlpaal F3:** `0x56a0` doet echte modeset — 4K, mode-switch, meerdere schermen,
hotplug/EDID. GEEN 3D (dat is Fase 4: GuC/GSC-submission + Mesa-uAPI).

---

## Risico's / beslispunten
1. **TTM oud→nieuw (2.0)** is kritiek pad én raakt radeon/amdgpu/nouveau.
   Mitigatie: twee TTM's tijdelijk naast elkaar; i915 op de nieuwe.
2. **uvm↔TTM/dma-fence-impedantie**: ttm_bo_vm fault-pad + reservation-locking
   zijn het meeste echte denkwerk; OpenBSD's drm_linux.c is hier het model.
3. **Firmware**: DMC nodig voor display (hebben we). GuC NIET nodig voor basis-
   modeset, maar sommige power-features wel → als "degraded" accepteren in F3.
4. **Volgorde-afhankelijkheid**: F3 scanout vereist F2 (BO in VRAM). Niet omdraaien.
5. **Validatiepad zonder risico voor hoofd-OS**: bouwen/testen op de Lexar-NetBSD,
   nooit op buddy's interne schijven.

## Eerste concrete codestap (voorstel)
Stap 2.0 "skelet": nieuwe TTM-headers+bronnen importeren en een losse
compile-test van ttm_device.c/ttm_resource.c tegen NB's shim — om de exacte
shim-gaps (welke include/linux/*.h-symbolen ontbreken) hard te maken vóór we
i915-code aanraken.
