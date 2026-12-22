# Fase 2 — Stap 2.0 eerste resultaat: TTM oud→nieuw shim-gap

Datum 2026-12-21. Statische analyse (geen compiler; NetBSD niet gebouwd).
Nieuwe-TTM-bron (OpenBSD) klaargezet in work/fase2-ttm/.
Conclusie vooraf: de **shim/header-gap is klein**; het echte werk is de .c-migratie
+ de NetBSD-glue herschrijven. Geen onoverkomelijke ontbrekende infrastructuur.

## A. TTM .c-bestanden
NIEUW te importeren (ontbreken in NetBSD): het hart van de nieuwe TTM
  ttm_device.c, ttm_resource.c, ttm_pool.c, ttm_range_manager.c,
  ttm_sys_manager.c, ttm_backup.c
VERVANGEN (NetBSD heeft oude versies):
  ttm_bo.c, ttm_bo_util.c, ttm_bo_vm.c, ttm_tt.c, ttm_execbuf_util.c,
  ttm_agp_backend.c, ttm_module.c
RETIREN (bestaan niet meer in nieuwe TTM):
  ttm_bo_manager.c, ttm_page_alloc.c, ttm_page_alloc_dma.c, ttm_memory.c
→ alle nieuwe .c staan in work/fase2-ttm/ttm/ (13 .c), headers in .../include/drm/ttm/ (11).

## B. drm/ttm/-headers
Alle 11 nieuwe headers ontbreken in NetBSD (het heeft de OUDE namen
ttm_bo_api.h/ttm_bo_driver.h). Nieuw: ttm_bo.h, ttm_resource.h, ttm_device.h,
ttm_pool.h, ttm_range_manager.h, ttm_tt.h, ttm_placement.h, ttm_caching.h,
ttm_execbuf_util.h, ttm_kmap_iter.h, ttm_backup.h. → geïmporteerd in work/.

## C. linux/-shim headers (NetBSD splitst over drm2/include + common/include)
Van alle TTM-afhankelijkheden: 32 AANWEZIG, 7 echt ontbrekend — en klein:
| header               | OpenBSD-omvang | aard |
|----------------------|----------------|------|
| linux/page-flags.h   | 0 r. (leeg)    | triviale stub |
| linux/pgtable.h      | 8 r.           | triviaal |
| linux/mmzone.h       | 14 r.          | triviaal |
| linux/cc_platform.h  | 16 r.          | stub (confidential-compute, retourneer false) |
| linux/cgroup_dmem.h  | 47 r.          | stub (dmem-cgroup) |
| linux/cleanup.h      | 58 r.          | __free/guard-macro's (zorgvuldig overnemen) |
| linux/iosys-map.h    | 149 r.         | ECHTE: IO/sys-geheugen-pointerabstractie |
→ overneembaar uit OpenBSD; alleen iosys-map.h + cleanup.h vergen aandacht.

## D. Kern-API-structs: wat NetBSD (niet) kent
| struct                   | NetBSD bekend? | rol in nieuwe TTM |
|--------------------------|----------------|-------------------|
| ttm_place                | JA (20)        | plaatsingsvoorkeur (meegenomen) |
| ttm_operation_ctx        | JA (51)        | operatiecontext (meegenomen) |
| ttm_device               | NEE (0)        | device-brede TTM (vervangt ttm_bo_device) |
| ttm_resource             | NEE (0)        | KERN: resource (vervangt ttm_mem_reg) |
| ttm_resource_manager     | NEE (0)        | per-type manager (vervangt ttm_mem_type_manager) |
| ttm_pool                 | NEE (0)        | page-pool (vervangt ttm_page_alloc) |
→ exact de 4 nieuwe abstracties; komen mee met de .c+headers hierboven.

## E. Niet nodig (opluchting)
- drm_exec: NIET door TTM-core gebruikt (pas i915-niveau). NetBSD mist het, maar
  blokkeert TTM niet.

## F. Het echte werk (na import) — niet triviaal
1. NetBSD-TTM-glue herschrijven op nieuwe API:
   - ttm/ttm_bus_dma.c  → tegen ttm_pool/ttm_tt (bus_dma ↔ pages).
   - ttm/ttm_bo_vm.c    → uvm-fault ↔ nieuwe ttm_bo + ttm_resource.
2. radeon/amdgpu/nouveau draaien op OUDE TTM → coëxistentie:
   aanbeveling = oude TTM onder eigen naam bevriezen, i915 op nieuwe TTM.
3. files.ttm / Makefile-glue in drm2 bijwerken (build-lijsten).
4. nbsd-namespace.h symbol-renames aanvullen voor nieuwe symbolen.

## Volgende concrete stap
Headers overnemen (C) + een los syntax-/symbool-trace van ttm_resource.c tegen
de aangevulde shim om de EERSTE echte ontbrekende functiesymbolen (niet-headers)
te vinden — dat is pas te verifiëren met een NetBSD-crossbuild (src/ op de
Lexar-NetBSD of een cross-toolchain), niet op Fedora.

## Vervolg (geverifieerd) — headers overgenomen + diepere gaps

### Shim-headers overgenomen → work/fase2-ttm/shim/include/linux/
page-flags.h, pgtable.h, mmzone.h, cc_platform.h, cgroup_dmem.h, cleanup.h,
iosys-map.h. TTM-set is nu HEADER-compleet in work/.

### drm/-core-headers (geverifieerd, pad gecorrigeerd)
NetBSD heeft ze in drm2/dist/include/drm/. Van de 8 deps: 7 aanwezig
(drm_device/gem/mm/print/drv/cache/util.h). **Echt ontbrekend: drm_managed.h**
(de drmm_*-managed/devres-API) → 1 header toevoegen.

### Echte API-transitie-gaps in de shim (geverifieerd)
- dma_resv_wait_timeout : NetBSD heeft de OUDE naam dma_resv_wait_timeout_rcu
  (16×) → rename/alias nodig.
- shmem_read_folio_gfp  : NetBSD heeft shmem_read_mapping_page_gfp (4×) →
  onderdeel van de bredere **page→folio-transitie**. Dit is een terugkerend
  thema: moderne TTM/i915 gebruikt folios, NetBSD's shim is page-based.
  => grootste niet-triviale shim-aanpassing van Fase 2 (naast de glue-rewrite).

### Geverifieerde Fase-2 shim-takenlijst
1. [gedaan, staged] 7 linux-headers + 11 drm/ttm-headers + 13 TTM .c.
2. drm_managed.h toevoegen (drmm_*).
3. dma_resv_wait_timeout alias; overige dma_resv-rename-check.
4. page→folio-adaptielaag (of folio-shim) voor TTM's shmem/backup-paden.
5. NetBSD-glue herschrijven: ttm_bus_dma.c + ttm_bo_vm.c op nieuwe API.
6. radeon/amdgpu/nouveau coëxistentie (oude TTM bevriezen).

### GRENS van statische analyse (eerlijk)
Verdere functiesymbool-gaps zijn alleen betrouwbaar te vinden met een
NetBSD-crossbuild (src/ op Lexar-NetBSD of cross-toolchain op Fedora).
Grep geeft false-positives/negatives (twee padartefacten al gecorrigeerd).
Volgende echte mijlpaal = compileerbare TTM-laag, niet nog meer grep.

## MIJLPAAL: cross-toolchain + baseline-build groen (2026-12-21)
- Cross-toolchain: work/nbsd-tools/ (357 MB), x86_64--netbsd-gcc 14.4.0 + nbmake,
  doel NetBSD 11.99.11 amd64. Gebouwd met build.sh -m amd64 -U -j32 tools (3 min).
- Volledige NetBSD-src (trunk, 4,3 GB) in work/nbsd-src/.
- BASELINE: `nbmake-amd64 dependall` in sys/modules/i915drmkms →
  **i915drmkms.kmod gebouwd, 2,9 MB, 165 .o, 0 errors**.
  (dit is de OUDE i915: oude TTM, geen DG2 — bevestigt dat keten+headers kloppen.)
- Keten gevalideerd: we kunnen nu ECHT compileren i.p.v. grep-giswerk.

### Nu mogelijk — de echte Fase-2 compile-test
Volgende: drmkms_ttm-module als baseline bouwen, dan de nieuwe-TTM-bron uit
work/fase2-ttm/ erin schuiven en compileren → de eerste harde lijst ontbrekende
functiesymbolen/type-mismatches (geen grep meer).
Build-commando-patroon:
  cd work/nbsd-src/sys/modules/<mod>
  work/nbsd-tools/bin/nbmake-amd64 obj && nbmake-amd64 -j32 dependall

## RONDE 1 compile-resultaat (ttm_resource.c) — 2026-12-21
Opzet: experiment-module work/nbsd-src/sys/modules/drmkms_ttm_new (kopie, baseline
blijft schoon), nieuwe-TTM-bron via -I naar work/fase2-ttm/. Gebouwd met nbmake.

Header-cascade ONDIEP: slechts 1 extra header nodig (linux/nodemask.h, uit OpenBSD)
→ daarna echte fouten. 25 error: in ttm_resource.c.

### Triage van de 25 fouten
TYPE A — echte nieuwe-TTM/shim-gaten (porten we sowieso):
  - io_mapping_map_local_wc / io_mapping_unmap_local : NetBSD-shim heeft de OUDE
    namen io_mapping_map_atomic_wc/_unmap_atomic → _local-aliassen toevoegen.
  - sg_next : scatterlist-helper ontbreekt/anders in shim.
  - class_ttm_bo_lru_cursor_t (unknown type) : komt uit cleanup.h guard/CLASS-
    macro's → NetBSD's cleanup.h-shim onvolledig.
  - void* pointer-arith (8×, -Werror) + %llu vs uint64_t (BSD: long, niet long long)
    → iosys/printf-adaptaties, klein.

TYPE B — OpenBSD-ismen uit de OpenBSD-TTM-HEADERS (niet uit de .c!):
  - vm_fault_t, vm_page_t (3+1×) : OpenBSD/uvm-types in ttm_*.h; Linux-TTM
    gebruikt struct page / vm_fault_t-shim die NetBSD al heeft.
  - mtx_init : OpenBSD mutex-API (NetBSD: mutex_init).
  - ttm_resource_manager_func::kern_free/kern_bind : OpenBSD-SPECIFIEKE extra
    struct-members in OpenBSD's ttm_resource.h.
  (Bevestigd: de .c bevat deze amper; ze zitten in OpenBSD's gestagede headers.
   OpenBSD's TTM is inline verbouwd, zónder __OpenBSD__-guards.)

### STRATEGISCHE CONCLUSIE (belangrijk)
OpenBSD's TTM-bron/headers zijn door-en-door OpenBSD-specifiek. Ze als import-basis
voor NetBSD gebruiken = dubbel vertalen (OpenBSD→NetBSD) en ruis in het signaal.
De JUISTE import-basis is **Linux's upstream TTM** (drivers/gpu/drm/ttm +
include/drm/ttm): dat is precies NetBSD's methodiek (dist/drm = rauwe Linux +
nbsd-namespace-shim). OpenBSD blijft nuttig als REFERENTIE voor HOE te adapteren,
niet als bron om te kopiëren.
De echte shim-gaten (TYPE A) gelden ongeacht de bron en blijven staan:
io_mapping_*_local-aliassen, sg_next, cleanup.h-CLASS-macro's, drm_managed.h,
dma_resv_wait_timeout-alias, page→folio.

### Volgende stap
Linux's upstream TTM ophalen (ontbrekende sparse-paden: drivers/gpu/drm/ttm,
include/drm/ttm) en RONDE 2 draaien tegen NetBSD's shim → de zuivere TYPE-A-lijst.

## RONDE 2 compile-resultaat (Linux upstream TTM, ttm_resource.c) — 2026-12-21
Module work/nbsd-src/sys/modules/drmkms_ttm_lx (Linux-bron i.p.v. OpenBSD).
Bevestigd: Linux ttm_resource.h bevat GEEN OpenBSD-types (vm_page_t/kern_free=0).
Header-cascade: 1 echte nieuwe dep + 1 meet-stub:
  - linux/list_lru.h : ontbreekt in BEIDE BSD's. Linux-TTM gebruikt list_lru voor
    de resource/pool-LRU + shrinker (9 functies: list_lru_add/count/destroy/init/
    isolate/isolate_move/walk/walk_node + struct list_lru_one). ttm_resource.c
    heeft alleen het TYPE nodig (embed in ttm_pool.h). Meet-stub geschreven:
    work/fase2-ttm/shim/include/linux/list_lru.h (Engels, verwijst naar Linux
    include/linux/list_lru.h + mm/list_lru.c). ECHTE impl = afgebakende subtaak.

### 43 fouten → gecategoriseerd
ECHTE shim-functionaliteit die toegevoegd moet worden (Type A):
  1. I/O-map-familie: ioremap/ioremap_wc/iounmap, memremap/memunmap,
     MEMREMAP_WB/WC/WT  → NetBSD-shim mist de memremap-API.
  2. io_mapping_map_local_wc / io_mapping_unmap_local → shim heeft oude namen
     (_atomic_wc/_unmap_atomic); aliassen nodig.
  3. iosys_map_set_vaddr_iomem → signatuur-mismatch (onze iosys-map-stub klopt
     nog niet); echte iosys-map-shim nodig.
  4. sg_next → scatterlist-helper ontbreekt.
  5. vm_fault_t / struct vm_fault / struct vm_area_struct → Linux mm-fault-types
     voor het TTM vm-fault-pad; NetBSD-shim mist deze (nodig voor ttm_bo_vm).
  6. cleanup.h CLASS()/guard-macro's (class_ttm_bo_lru_cursor_t) → echte
     cleanup.h-shim met Linux __free/CLASS-semantiek nodig.
  7. list_lru (zie boven) → subsysteem-shim.

MECHANISCHE import-adaptatie (GEEN functioneel gat; standaard NetBSD-importstap):
  8. struct-member 'free' botst met NetBSD kernel free() → nbsd-namespace.h
     hernoemt naar kern_free. Bevestigt: de echte port MOET door NetBSD's
     import-pijplijn (external/bsd/drm2/prepare-import.sh + nbsd-namespace.h),
     niet rauwe bestanden neerzetten.
  9. '%llu' vs uint64_t (BSD = long): printf-format, PRIx64/cast. Triviaal.
 10. void* pointer-arith (8×, -Werror=pointer-arith): cast of flag. Klein.
 11. __ctassert width not constant (2×): artefact van de list_lru-meet-stub
     (incomplete grootte); verdwijnt met echte list_lru.

### Conclusie ronde 2
Het zuivere Type-A-gatenbeeld voor de TTM-kern is nu bekend en AFGEBAKEND:
een handvol shim-subsystemen (memremap/io-map, iosys-map, scatterlist sg_next,
mm-fault-types, cleanup.h-macro's, list_lru) + de standaard nbsd-namespace
import-bewerking. Geen verrassingen, geen bodemloze put.
Volgende: ttm_device.c + ttm_pool.c door dezelfde probe halen voor de rest van
de functie-gaten, daarna de shim-onderdelen één voor één invullen.

## RONDE 2 vervolg: ttm_device.c + ttm_pool.c (Linux upstream) — 2026-12-21
Interne Linux-headers ook gestaged (drivers/gpu/drm/ttm/*.h: ttm_bo_internal.h,
ttm_module.h, ttm_pool_internal.h). Resultaat: device 41, pool 123 fouten
(geen fatale). list_lru-stub-prototypes RESOLVEN schoon (geen implicit-decl voor
list_lru_* meer) → de 9-functie-prototypeset is correct afgebakend.

### GECONSOLIDEERDE Fase-2 shim-werklijst (3 kernbestanden samen)
Gerangschikt naar omvang/risico.

GROOT — het echte denkwerk:
  * struct page-members 'lru' + 'private' (pool: 17×). Linux' page-pool rijgt
    pages aan via page.lru en gebruikt page.private. NetBSD's struct-page-shim
    mist deze. Dit IS de page/folio-adaptatie uit het werkplan. Grootste brok.
  * mm-NUMA/zone-internals (pool): pg_data_t, NUMA_NO_NODE, MAX_NUMNODES,
    MAX_NR_ZONES, node_zones, zone_managed_pages, dev_to_node. NetBSD is
    niet-NUMA → non-NUMA-stubs (1 node) volstaan, maar moeten er zijn.
  * shrinker-API-refresh (pool/device): shrink_control.nid, SHRINKER_NUMA_AWARE,
    SHRINK_EMPTY, DECLARE_RWSEM, pool_shrink_rwsem. NetBSD-shim heeft een ouder/
    simpeler shrinker-model → bijwerken of overbruggen.
  * list_lru (subsysteem, uit ronde-2a): 9 functies + struct, LRU/shrinker.

MIDDEL — afgebakende helpers/constanten:
  * page-helpers: alloc_page, __free_page, vmalloc_to_page.
  * per-node GPU-stats (nieuw in Linux 6.x): NR_GPU_ACTIVE, NR_GPU_RECLAIM → stub.
  * debugfs: debugfs_create_dir/remove/create_atomic_t (NetBSD stubt debugfs al
    deels; aanvullen).
  * gfp/dma-flags: __GFP_NOMEMALLOC, DMA_ATTR_FORCE_CONTIGUOUS.
  * io/memremap-familie + iosys-map + sg_next + mm-fault-types (uit ronde-2a).
  * cleanup.h CLASS()/guard-macro's (uit ronde-2a).

MECHANISCH — standaard NetBSD-import (nbsd-namespace.h / prepare-import.sh):
  * struct-member 'free' → kern_free (ronde-2a).
  * LIST_HEAD: NetBSD queue.h heeft LIST_HEAD(name,type) (2 arg); Linux
    LIST_HEAD(name) (1 arg, declareert+init). Klassieke namespace-botsing.
  * DEFINE_MUTEX / DECLARE_RWSEM → implicit-int: shim-macro moet de statische
    mutex/rwsem correct declareren.
  * CONFIG_FAULT_INJECTION (config-guard), MTYPE_ulong (malloc-type-artefact).
  * %llu vs uint64_t, void* pointer-arith, __ctassert-artefacten.

### Betekenis
De TTM-KERN (resource+device+pool) is nu volledig afgetast. Geen bodemloze put:
één grote brok (struct-page/folio + mm/NUMA/shrinker) + een rij afgebakende
helpers + de standaard NetBSD-import-hernoemingen. Alles heeft een naam en een
Linux-referentie. ttm_pool.c is veruit het zwaarst omdat het het diepst in
Linux' mm-internals grijpt; resource/device zijn aanzienlijk lichter.

## BOUW-stap 1: NUMA-shim (non-NUMA, node 0) — 2026-12-21
GEBOUWD (echte shim-headers, bestemd voor drm2, niet wegwerp):
  work/fase2-ttm/shim/include/linux/numa.h   (NEW): NUMA_NO_NODE, MAX_NUMNODES=1,
    numa_node_id()=0, first_online_node=0, dev_to_node()=NUMA_NO_NODE,
    page_to_nid()=0. Ref: Linux include/linux/numa.h.
  work/fase2-ttm/shim/include/linux/mmzone.h (uitgebreid): MAX_NR_ZONES=1,
    struct zone{managed_pages}, zone_managed_pages(), pg_data_t{node_zones[]},
    extern linux_numa_node0 + NODE_DATA(). De shim-.c vult
    node_zones[0].managed_pages uit uvmexp.npages (totaal uvm-pages) → ttm_pool
    leidt daar de default pool-grootte uit af. Ref: Linux include/linux/mmzone.h.

Veiligheid: alle per-node arrays (allocated_pages[MAX_NUMNODES] etc.) worden met
genormaliseerde nid geïndexeerd (NUMA_NO_NODE → numa_node_id()=0); met
MAX_NUMNODES=1 altijd index 0 → veilig.

RESULTAAT (compiler-geverifieerd): alle NUMA/zone-fouten verdwenen.
  ttm_pool.c : 123 -> 113 error  (-10)
  ttm_device.c: 41 -> 39 error  (-2)
Nog te doen voor linux_numa_node0: shim-.c met init uit uvmexp.npages (hoort bij
de latere glue/.c-stap, niet nodig om .o te compileren).
Resterende pool-fouten vallen nu in de bekende categorieën: struct page.lru/
.private (page/folio), shrinker-API, gfp/dma-flags, NR_GPU-stats (vmstat).

## ANALYSE brok: struct page .lru / .private — 2026-12-21
NetBSD struct page (drm2/include/linux/mm_types.h):
    struct page { struct vm_page p_vmp; };
en shmem_fs.h doet container_of(vm_page, struct page, p_vmp) → struct page IS
dezelfde opslag als uvm's struct vm_page (p_vmp op offset 0, eigendom van uvm's
page-array). Gevolg: je kunt .lru/.private NIET zomaar aan struct page toevoegen
voor uvm-afkomstige pages — dat schrijft buiten de vm_page-opslag.
struct vm_page (uvm/uvm_page.h) heeft alleen pageq/pdqueue (link-unions voor
uvm-queues), GEEN vrij scratch-woord. alloc_page/__free_page bestaan nog niet in
de NetBSD-shim (implicit-decl) → de pool-page-allocatie is nog onbepaald.

Pool-gebruik:
  .private (unsigned long): per-page scratch = order OF (ttm_pool_dma *) cast.
  .lru (struct list_head): vrije pages aan pool-list_lru rijgen
     (INIT_LIST_HEAD/list_lru_add/container_of(.,struct page,lru)/list_del_init).

Hoe OpenBSD het doet:
  .private : OpenBSD's page-representatie HEEFT een private-veld → behouden.
  .lru     : WEGGEPATCHT uit ttm_pool.c. Side-node per page:
             struct ttm_pool_type_lru { LIST_ENTRY entries; struct page *pg; },
             malloc per page, op een gewone BSD-LIST. List-linkage losgekoppeld
             van struct page. (Verklaart waarom ronde-1/OpenBSD deze fout niet gaf.)

Twee NetBSD-routes (ONTWERPKEUZE, bepaalt veel vervolgwerk):
  A) OpenBSD-stijl, bewezen: ttm_pool.c patchen (side-node voor .lru) + een
     private-scratch in de shim-page-representatie. Houdt uvm met rust; maar
     dist/ Linux-bron divergeert (NetBSD-patch, via import-pijplijn beheerd).
  B) Pure shim: TTM-pool-pages worden shim-eigen struct page-objecten met echte
     .lru/.private members; alloc_page/__free_page leveren die. Houdt ttm_pool.c
     ongewijzigd (pure Linux-bron); maar vereist dat ELKE struct page* die de
     pool raakt shim-eigen is (niet uvm-aliased), en zorgvuldige afstemming met
     de gem/shmem-page-weg die juist wél uvm-aliast.

## BASISVERSIE-bevinding: master vs v6.6 LTS — 2026-12-21
Gestaged was torvalds/master (bleeding edge). ttm_pool.c daar = 1565 regels met
list_lru (5 sites), NR_GPU-stats/mod_lruvec, folios, per-node arrays — een pool-
herschrijving die NA DG2 kwam. OpenBSD's werkende Arc-driver heeft dit NIET.
v6.6 LTS ttm_pool.c = 807 regels, list_lru=0, NR_GPU/NUMA-stats=0, folio=0,
page->lru 2×, page->private 6×. DG2/Arc is stabiel sinds ~6.2; v6.6 ondersteunt
hem volledig.

Gevolg voor Fase 2 bij retarget master->v6.6:
  - list_lru-shim (9 functies+struct) VERVALT.
  - NR_GPU-stats / mod_lruvec_page_state VERVALLEN.
  - folio-adaptatie in de pool VERVALT.
  - De struct-page .lru-brok krimpt tot OpenBSD's simpele side-node (bewezen).
  - ttm_pool.c halveert → minder onderhoud.
Verfijning van de ronde-2-conclusie: import-basis = upstream Linux op een
DG2-tijdperk LTS-tag (v6.6), NIET master. Consistent met OpenBSD's praktijk en
met wat een NetBSD-import realistisch zou kiezen.
De NUMA-shim (bouwstap 1) blijft nuttig (6.6 gebruikt geen NODE_DATA in de pool,
maar numa.h-basis blijft elders van pas); list_lru-stub wordt dan overbodig.

## BROK OPGELOST (Route A, v6.6) — 2026-12-21
Retarget master->v6.6 LTS uitgevoerd: TTM-bron her-gestaged uit tag v6.6
(12 .c + ttm_module.h + 10 drm/ttm-headers), list_lru-stub verwijderd.
v6.6-baseline per bestand: resource 45, device 38, pool 68
(pool was 113 op master → -45 door wegvallen list_lru/NR_GPU/folio).

Patch op work/fase2-ttm-linux/ttm/ttm_pool.c (Route A, OpenBSD-patroon):
  .private (6 sites): portable macro TTM_PG_PRIVATE(p).
     #ifdef __NetBSD__ -> (p)->p_vmp.offset  (ongebruikt scratch-woord van deze
     wired, object-loze pool-pages); #else -> (p)->private (Linux bouwt door).
  .lru (give/take/count): side-node struct ttm_pool_page_link { list_head link;
     struct page *pg; } i.p.v. page.lru. kmalloc/kfree (GFP_KERNEL slaapt op
     NetBSD). Vermijdt container_of op het page .lru-lid (dat blokkeerde het).
RESULTAAT (compiler-geverifieerd): struct page .lru/.private-fouten 11 -> 0,
geen nieuwe fouten. ttm_pool.c 68 -> 57.
Runtime-TODO (op Lexar-NetBSD): verifieer dat niets anders vm_page.offset van
pool-pages aanraakt.

Resterende 57 pool-fouten = andere (bekende) categorieën, GEEN page-struct meer:
  page-helpers: alloc_pages_node/virt_to_page/vmalloc_to_page (implicit->int),
  set_pages_wb/array_wc/array_uc + PageHighMem (cache-mode, x86 set_memory),
  mm-fault-types (vm_fault_t/vm_fault/vm_area_struct), shrinker-API
  (register_shrinker-args/SHRINK_EMPTY/synchronize_shrinkers), flags
  (DMA_ATTR_FORCE_CONTIGUOUS/MAX_ORDER), debugfs (seq_file/dentry),
  void*-arith/__ctassert (mechanisch).

## EINDSTAND autonome run (2026-12-21) — TTM-kern compileert
Zie notes/fase2-decisions.md voor het volledige beslissingslogboek.
Basis: Linux v6.6 LTS, Arc-relevant (agp uitgesloten).
SCHOON (0 fouten, 8/11): ttm_bo, ttm_device, ttm_execbuf_util, ttm_module,
  ttm_pool, ttm_range_manager, ttm_resource, ttm_sys_manager.
RESTEREN (echte uvm/uao-glue, geen pure shim meer):
  ttm_bo_util(2 vunmap-arity), ttm_bo_vm(fault-pad, mist drm_managed.h),
  ttm_tt(6 shmem-swap/f_mapping).
Shim-deliverable: 28 headers in work/fase2-ttm/shim/include (#include_next-
overrides + enkele nieuwe) + 2 bronpatches (Route A) in ttm_pool.c (.lru side-
node + .private scratch) en ttm_resource.c (#undef free). 1-op-1 vertaalbaar
naar echte drm2-shim-patches.
Belangrijkste runtime-TODO's (op Lexar-NetBSD te verifiëren): glue-.c met echte
implementaties (uvm_pglistalloc voor alloc_pages, bus_space voor ioremap/
memremap, bus_dma voor dma_map_page, uao voor shmem-swap), WC/UC op map-tijd,
DEFINE_MUTEX runtime-init, atomic_long echt-atomair, vunmap-npages.
