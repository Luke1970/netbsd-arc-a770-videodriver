# Arc A770 → NetBSD: status en eerlijke roadmap (2026-12-21)

Dit document geeft de echte stand van zaken en de afstand tot een driver die je
kunt uitproberen. Beslissingslogboek: `fase2-decisions.md`. Technische gaten:
`fase2-ttm-shim-gap.md`.

## Waar we nu staan

**Fase 2 (TTM-fundament) — grotendeels gelegd.** De nieuwe Linux-6.6 TTM-kern
compileert en **linkt** tegen NetBSD's drm2-shim + onze glue tot een echte
laadbare kernelmodule:

- `drmkms_ttm_lx.kmod` (82 KB), gebouwd met de cross-toolchain (NetBSD 11.99.11
  amd64), 105 gedefinieerde functies.
- 9 van de 11 TTM-bestanden zitten erin: resource, device, pool, range_manager,
  sys_manager, bo, bo_util, execbuf_util, module.
- Verbose logging: driver-breed via `__drm_debug`; glue-laag via sysctl
  `hw.ttmnb_debug` (zie `glue/ttm_netbsd_debug.h`), met `TTM_NB_TODO` dat elk
  nog-niet-geïmplementeerd pad één keer logt — precies bedoeld voor bring-up.

**Belangrijk:** dit is cross-compile + link. Er is **niet** getest op hardware.
Testen kan alléén op de Lexar-NetBSD met de Arc A770 erin; build-host (Fedora)
kruiscompileert enkel.

## Wat er nog aan de TTM-laag ontbreekt

1. **`ttm_bo_vm.c` — native herschrijven** (uvm-fault). De Linux mmap/fault-code
   (vm_area_struct, vm_fault, vmf_insert_pfn_prot) heeft geen NetBSD-equivalent;
   NetBSD's uvm_fault-model is anders. NetBSD's eigen drm2 heeft hiervoor een
   handgeschreven bestand — dat patroon volgen. (`drm_managed.h`-shim staat al
   klaar.)
2. **`ttm_tt.c` swap-pad — native** (uao). Linux `struct file + f_mapping` ↔
   NetBSD `struct uvm_object *` (uao). Alleen nodig onder geheugendruk.
3. **Echte implementaties achter de gelogde TODO-stubs in de glue:** bus_space
   voor `ioremap*`/`memremap`; bus_dma voor `dma_map_page`/`dma_alloc_attrs`;
   uao voor `shmem_file_setup`; `drm_vma_node_unmap`; WC/UC-cachemode op
   map-tijd; echte `dma_resv`-fence-iterator. Elk is afgebakend en gelogd.

## De veel grotere afstand tot een "driver die je kunt uitproberen"

TTM is **één bouwsteen**. Een Arc die daadwerkelijk beeld geeft op NetBSD
vereist nog, grofweg in deze volgorde:

- **drm-core verversen** waar de nieuwe i915/TTM het nodig heeft (drm2 ≈ Linux
  5.6; DG2-code verwacht 6.x op diverse punten).
- **De i915 DG2-driver importeren en porten** — honderden bestanden: GEM
  (objectbeheer), GT + GuC (command submission/firmware), lmem/stolen, en de
  **display/KMS-laag** (modeset, connectors, DP/HDMI) die uiteindelijk 4K levert.
- **PCI-attach + firmware** (DG2 GuC/HuC) op NetBSD.
- **Bring-up op de Lexar-hardware**, iteratief, met de verbose logging.

Dit is realistisch een groot, meerfasen-traject (de omvang die eerder is
geschat als de grootste BSD-grafische portinspanning). Het is **niet** iets dat
puur via kruiscompileren, onbemand en zonder de hardware is af te ronden. De
eerlijke verwachting: we hebben het fundament van Fase 2 staand en linkbaar; de
weg naar "uitproberen" loopt via bovenstaande fasen en vereist werk op de
Lexar-machine zelf.

## Logische volgende stappen (wanneer je verder wilt)

1. **Op de Lexar-NetBSD** de glue-TODO's invullen en `drmkms_ttm_lx` echt
   `modload`-en met `hw.ttmnb_debug` aan — zien hoe ver init komt.
2. `ttm_bo_vm.c` + tt-swap native schrijven (NetBSD drm2 als sjabloon).
3. Pas daarna de i915 DG2-import starten (eigen, groot deelproject).

Alles staat in de projectmap (`~/dev/arc-a770-netbsd/`); er is niets op interne
schijven of aan de laptops gewijzigd.
