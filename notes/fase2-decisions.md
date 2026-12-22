# Fase 2 - beslissingslogboek (autonome sessie)

Doel van deze sessie: de TTM-kern (resource/device/pool/...) laten COMPILEREN
tegen NetBSD's drm2-shim, met zo min mogelijk en zo simpel mogelijke code.
Werkwijze: meest logische keuze nemen, hier loggen, periodiek evalueren,
herbeginnen als dat achteraf beter is. Computer draait unattended.

Leidende principes (door gebruiker opgedragen 2026-12-21):
- Minimale code, maximale eenvoud. Hergebruik NetBSD/OpenBSD-bestaand boven nieuw.
- Stubben waar runtime-correctheid later op NetBSD geverifieerd wordt; elke
  aanname als runtime-TODO noteren.
- Compile-probe = maatstaf; runtime-test volgt op de Lexar-NetBSD.
- Engelse comments; manuals expliciet benoemen.

## Basiskeuzes (eerder, samengevat)
- Route A (bron patchen, OpenBSD-patroon) voor de struct-page brok. [gedaan]
- TTM-basis = Linux v6.6 LTS (niet master): DG2 volledig, helft minder code,
  geen list_lru/NR_GPU/folio. [gedaan]

## Beslissingen (nieuw, deze sessie)
(hieronder per stap bijgewerkt)

### Stap: cache-mode-helpers (set_pages_* / PageHighMem) — KLAAR
Keuze: no-op shim. NetBSD past cache-attributen toe op MAP-tijd (pmap-flags in
de tt/bo_vm-glue), niet via een globale page-attribuutwijziging — net als de
bestaande asm/agp.h-stubs. Dus set_pages_wb/array_wc/array_uc = return 0.
PageHighMem = 0 (amd64 heeft geen highmem).
Code: work/fase2-ttm/shim/include/asm/set_memory.h (nieuw, 3 no-ops) +
      linux/highmem.h-override met #include_next + PageHighMem.
Minimaal: hergebruikt NetBSD's eigen highmem.h via #include_next.
Runtime-TODO: tt/bo_vm-glue moet pool-pages mappen met ttm_tt::caching (WC/UC).
Resultaat: ttm_pool.c 57 -> 53, 0 cache-mode-fouten.

### Stap: page-helpers (alloc_pages*/__free_pages/virt_to_page/vmalloc_to_page) — KLAAR
Keuze: prototypes nu, implementatie later in glue-.c (uvm_pglistalloc/-free,
zoals OpenBSD's inteldrm gfp.c). Compile-probe linkt niet, dus prototypes
volstaan. Toegevoegd via #include_next-overrides: linux/gfp.h (alloc_pages,
alloc_pages_node, __free_pages, +alloc_page/__free_page inlines) en linux/mm.h
(virt_to_page, vmalloc_to_page). Minimaal: geen implementatie-code nu.
Resultaat: ttm_pool.c 53 -> 46, 0 page-alloc-fouten.

### EVALUATIE 1 (na cache+page-helpers)
Aanpak werkt goed en blijft minimaal: WSHIM-overrides met #include_next (NetBSD-
eigen headers blijven leidend), prototypes voor wat pas bij link/runtime telt,
no-op waar NetBSD het op map-tijd doet. Geen herstart nodig.
ttm_pool.c-voortgang: master 123 -> v6.6 68 -> brok 57 -> cache 53 -> pagehlp 46.

### Stap: generieke linuxkpi-gaten (batch) — DEELS
Via #include_next-overrides toegevoegd (elk paar regels), 1-op-1 vertaalbaar
naar NetBSD-shim-patches:
 - linux/mmzone.h: MAX_ORDER
 - linux/gfp.h: __GFP_NOMEMALLOC, __GFP_KSWAPD_RECLAIM (=0 hints)
 - linux/mm.h: vm_fault_t + struct vm_fault/vm_area_struct fwd, page_address/
   clear_page/clear_highpage (proto), struct seq_file/dentry fwd
 - linux/atomic.h: atomic_long_add/sub (compose; runtime-TODO echte atomic RMW)
 - linux/bitops.h: __fls (via fls64)
 - linux/dma-mapping.h: dma_map_page/unmap/mapping_error/alloc_attrs/free_attrs
   (proto; impl later in glue-.c), DMA_ATTR_FORCE_CONTIGUOUS
 - linux/build_bug.h: BUILD_BUG_ON -> Linux functie-scope VLA-vorm (NetBSD's
   CTASSERT-bitfield kan de __builtin_constant_p?:-vorm niet folden)
 - linux/moduleparam.h: MTYPE_ulong -> MTYPE_uint (runtime-TODO echte ulong-param)
 - linux/shrinker.h: register_shrinker(…) 2-arg->1-arg macro, SHRINK_EMPTY,
   synchronize_shrinkers no-op
Probe-Makefile: -Wno-pointer-arith (GNU void*-arith; geen shim-code).
MIJLPAAL: ttm_pool.c compileert met 0 fouten. resource 19, device 11 resteren.

### Stap: io/memremap + io-mapping + mutex + scatterlist + debugfs + __iomem + free — KLAAR
 - linux/io.h: ioremap/ioremap_wc/iounmap/memremap/memunmap + MEMREMAP_* (proto),
   __iomem leeg (NetBSD-conventie: per-bestand). Impl later in glue (bus_space).
 - linux/io-mapping.h: io_mapping_map_local_wc -> _atomic_wc; unmap_local = no-op
   (NetBSD-unmap wil de io_mapping-handle; glue doet dit via iter->iomap. TODO).
 - linux/mutex.h: DEFINE_MUTEX(name) -> struct mutex name (runtime mutex_init TODO).
 - linux/scatterlist.h: sg_next (proto).
 - linux/debugfs.h: debugfs_create_dir/remove/create_atomic_t (proto; no-op glue).
 - ttm_resource.c port: #undef free (NetBSD <sys/malloc.h> maakt free(a,t)->
   kern_free(a), botst met ttm_resource_manager_func::free; TTM gebruikt kfree).
Probe-Makefile: -Wno-format (%llu vs LP64 u64; echte port fixt formatstrings).

### MIJLPAAL: TTM-KERN COMPILEERT
ttm_resource.c = 0, ttm_device.c = 0, ttm_pool.c = 0 fouten.
Voortgang pool: master 123 -> v6.6 68 -> 57 -> 53 -> 46 -> 12 -> 7 -> 0.

### EVALUATIE 2
Aanpak schaalt goed: per-header #include_next-overrides + enkele per-bestand
port-patches (Route A). Geen herstart nodig; retarget naar v6.6 was de grote
versimpeling. Volgende: overige TTM-bestanden (tt/bo/bo_util/bo_vm/range/sys/
module/execbuf/agp) toevoegen en meten.

### Beslissing: ttm_agp_backend.c UITGESLOTEN
DG2/Arc is PCIe, geen AGP. ttm_agp_backend.c (AGP-TT) hoort niet in de Arc-build;
NetBSD's module-SRCS laat 'm weg. Scheelt 17 fouten, 0 code. (Linux bouwt 'm ook
alleen met CONFIG_AGP.)

### Overzicht overige TTM-bestanden (na kern-mijlpaal)
0 fouten: resource, device, pool, range_manager, sys_manager.
Resteren: bo(16), bo_util(15), tt(15), module(5), execbuf_util(4), bo_vm(1 fataal
drm_managed.h). Grootste gedeelde cluster: dma_resv (nieuwe usage-API:
DMA_RESV_USAGE_*, dma_resv_add_fence/reserve_fences/wait_timeout/test_signaled/
iter_*). Verder: pgprot_t/atomic_t-zichtbaarheid, page/mem-helpers (put_page,
kunmap_local, copy_highpage, ...), shmem/file (shmem_file_setup, fput, f_mapping,
page_count), drm_vma_node_*, drm_managed.h, vunmap-arity.

### Stap: bo-laag tail (dma_resv + drm_vma/drm_cache + page/file/pgprot helpers) — DEELS
dma-resv.h override: usage-enum + add_fence/reserve_fences/wait_timeout/
 test_signaled + iterator (begin/end/first/next + for_each-macro).
drm/drm_vma_manager.h: drm_vma_node_unmap/reset. drm/drm_cache.h:
 drm_memcpy_from_wc. linux/io.h: +ioremap_cache. linux/highmem.h:
 kmap_local_page_prot/kunmap_local/copy_highpage. linux/mm.h: put_page/
 mark_page_accessed/want_init_on_free. linux/shmem_fs.h: shmem_file_setup/fput.
 linux/pgtable.h: +mm_types (pgprot_t), pgprot_writecombine/noncached (identity;
 runtime-TODO WC/UC op map-tijd), boot_cpu_data (decl). linux/debugfs.h: +atomic.

### EINDSTAND TTM-set (v6.6, Arc-relevant, agp uitgesloten)
0 fouten (8/11): ttm_bo, ttm_device, ttm_execbuf_util, ttm_module, ttm_pool,
  ttm_range_manager, ttm_resource, ttm_sys_manager.
RESTEREN (echte glue, geen pure shim):
  - ttm_bo_util (2): vunmap(ptr) vs NetBSD vunmap(ptr,npages) -> port-patch,
    npage-count op de call-site aanleveren.
  - ttm_bo_vm (fataal): mist drm/drm_managed.h; is de uvm-fault-pad-file
    (vmf_insert/vm_operations) -> Fase-2/3 glue, hoort bij ttm_bo_vm.c-rewrite.
  - ttm_tt (6): shmem-swap-pad; NetBSD struct file heeft geen f_mapping/
    address_space zoals Linux -> uao-gebaseerde glue nodig.

### EVALUATIE 3 (einde autonome run)
Methodiek geslaagd: de memory/allocatie-kern van TTM (resource/device/pool/
range/sys) + bo/execbuf/module compileren schoon tegen NetBSD's shim via
per-header #include_next-overrides + 2 kleine bronpatches (Route A). De
resterende 3 bestanden raken de grens tussen shim en echte uvm/uao-glue
(fault-pad, swap, vunmap-sizing) - dat is de volgende fase, niet meer "shim
aanvullen". Geen herstart nodig; retarget naar v6.6 was de sleutelversimpeling.
Alle shim-toevoegingen staan in work/fase2-ttm/shim/include en zijn 1-op-1
vertaalbaar naar echte drm2-shim-patches.

## FASE 2 GLUE — eerste laadbare TTM-kernmodule (2026-12-21)

### Waarom een hyphen in sommige shim-headernamen
Niet gekozen: de bestandsnaam moet exact matchen wat de Linux-bron #include't
(`#include <linux/dma-resv.h>`). Linux' eigen headernaamgeving is historisch
inconsistent (hyphens in nieuwere subsysteem-headers, underscores in oudere).
Eigen NIEUWE bestanden (glue) gebruiken NetBSD-stijl met underscores.

### Beslissing: verbose logging = __drm_debug + eigen glue-bitmask
Driver-breed: NetBSD heeft al `unsigned int __drm_debug` (in drmkms-module) dat
DRM_DEBUG/drm_dbg gatet -> zetten voor volledige driver-verbositeit, geen eigen
code nodig. Glue-laag: nieuw bestand glue/ttm_netbsd_debug.h met runtime-bitmask
ttm_nb_debug (sysctl hw.ttmnb_debug): INFO/DBG/TRACE + TTM_NB_TODO (logt 1x per
site zodat placeholder-paden zichtbaar zijn tijdens bring-up).

### Beslissing: CTF uit voor de probe (MKCTF=no)
nbctfconvert (CTF-debugdata) faalt in de cross-omgeving NA een geslaagde
compile; daarom lieten eerdere "compiles" geen .o achter. CTF is debug-metadata,
irrelevant voor compile/link -> bouw met `nbmake-amd64 MKCTF=no`. Objecten
landen in work/nbsd-obj/.../drmkms_ttm_lx/.

### Beslissing: glue-strategie = dun wrappen, gelogde TODO-stubs
glue/ttm_netbsd_glue.c levert de nieuwe Linux-compat-symbolen die drm2 NIET al
heeft (de oude TTM alloceerde native via bus_dma/uao). ECHTE wrappers waar een
NetBSD-primitief bestaat:
  - alloc_pages/alloc_pages_node/__free_pages -> uvm_pglistalloc/uvm_pglistfree
    (OpenBSD-template; nsegs=1 = fysiek aaneengesloten; __GFP_DMA32 -> high=4G;
    __GFP_ZERO -> memset via direct map).
  - page_address/virt_to_page -> amd64 PMAP_DIRECT_MAP + VM_PAGE_TO_PHYS /
    PHYS_TO_VM_PAGE, met container_of over struct page::p_vmp.
  - clear_page/clear_highpage/copy_highpage -> memcpy/memset op direct map.
  - kmap_local_page_prot/kunmap_local -> direct map (prot nog genegeerd, TODO WC).
  - dma_resv NIEUWE usage-API -> NetBSD OUDE API: reserve_fences->reserve_shared,
    add_fence->add_excl/add_shared (KERNEL/WRITE=excl, rest=shared),
    wait_timeout/test_signaled->_rcu (wait_all = usage>=READ). Iterator ->
    "geen fences" (idle) tot GPU-submission bestaat.
GELOGDE TODO-STUBS (alleen op runtime-pad, niet bij init; module laadt dus):
  ioremap*/iounmap/memremap (bus_space nog niet gethread), dma_map_page
  (geeft phys terug), drm_vma_node_unmap, drm_memcpy_from_wc iomem-pad,
  shmem_file_setup/fput (uao-swap), sg_next (geen chaining).
Verificatie (nm): alle nieuwe symbolen DEFINED (T); 47 ongebonden symbolen zijn
echte NetBSD/drmkms-symbolen (uvm_pglistalloc, linux_dma_resv_*_fence, printf,
kmem_*) die bij modload oplossen. Geen verdachte Linux-namen meer ongebonden.

### MIJLPAAL
drmkms_ttm_lx.kmod (71 KB) linkt 8/11 TTM-bestanden + glue:
  resource, device, pool, range_manager, sys_manager, bo, execbuf_util, module.
nm toont o.a. ttm_device_init, ttm_bo_validate, ttm_bo_init_reserved,
ttm_eu_reserve_buffers gedefinieerd. Dit is het eerste laadbare TTM-artefact.
NOG NIET in de module (echte glue nodig): bo_util (vunmap-arity),
bo_vm (drm_managed.h + uvm fault-pad), tt (uao shmem-swap).
NB: testen = alleen op de Lexar-NetBSD met de Arc; build-host kruiscompileert enkel.

## FASE 2 GLUE — vervolg: 9/11 linkt; bo_vm + tt zijn native-rewrite

### Beslissing: bo_util vunmap-arity = kleine Route-A-patch (geen struct-wijziging)
De nieuwe code heeft `bo` bij de hand; vmap gebruikt ttm->num_pages. Dus de 2
vunmap-sites krijgen `bo->ttm->num_pages` mee (#ifdef __NetBSD__). Correct voor
whole-object kmap; sub-range-kmap = runtime-TODO. bo_util.c: 0 fouten.

### Beslissing: ttm_bo_vm.c en ttm_tt.c (swap) = NIET shimbaar, native rewrite
ttm_bo_vm.c = 69 fouten: de volledige Linux mmap/fault-machinerie
(struct vm_area_struct, struct vm_fault, vm_operations_struct{fault/open/close},
vmf_insert_pfn_prot, VM_DONTDUMP/DONTEXPAND, mmap_read_lock). NetBSD's CPU-fault
-model (uvm_fault/udv_fault) is fundamenteel anders -> niet te shimmen. NetBSD's
bestaande drm2 heeft hiervoor dan ook een EIGEN, native ttm_bo_vm.c. Idem de
tt-swap-pad: NetBSD gebruikt een uvm_object (uao), geen Linux struct file +
f_mapping (zie linux/pagemap.h + shmem_fs.h: mapping == struct uvm_object *).
Conclusie: schone architectuurgrens -> 9 bestanden portbaar via shim+glue; 2
bestanden (bo_vm fault, tt swap) zijn inherent OS-specifiek en worden met de
hand als NetBSD-native glue geschreven in de volgende fase. drm_managed.h-shim +
drmm_add_action_or_reset-stub staan al klaar voor die bo_vm-rewrite.

### MIJLPAAL (eind autonome run)
drmkms_ttm_lx.kmod = 82 KB, 105 gedefinieerde functies, 90 ongebonden (alle
echte NetBSD/drmkms-symbolen die bij modload oplossen). Linkt 9/11 TTM-bestanden
+ glue: resource, device, pool, range_manager, sys_manager, bo, bo_util,
execbuf_util, module. nm bevestigt o.a. ttm_device_init, ttm_bo_validate,
ttm_bo_vmap/vunmap, ttm_eu_reserve_buffers.
Load-tijd nog te dekken (als het non-DMA-pad ze niet mijdt): dma_alloc_attrs/
dma_free_attrs (DMA-pool) -> bus_dma-impl in de glue. Overige stubs loggen via
TTM_NB_TODO zodra geraakt.

## MODLOAD-VOORBEREIDING (2026-12-21)

### Beslissing: modload op de Lexar, niet in een VM
Reden: (1) -current module-ABI is versie-gebonden (kern_module.c
module_compatible() eist exacte 11.99.x-match) -> modules laden alleen op de
bijgeleverde 11.99.11-kernel. (2) Linux kan NetBSD-FFS niet schrijven (alle
ufstypes falen) -> geen VM-root vanaf build-host zonder volledige trage userland-
build. (3) Een VM heeft geen Arc-GPU. De Lexar heeft al 11.99.9-userland
(backward-compat met 11.99.11-kernel). Gebouwd: GENERIC-kernel 11.99.11 (31 MB,
build.sh kernel=GENERIC) + alle modules (build.sh modules, MKCTF=no).

### Beslissing: NetBSD MODULE() toegevoegd aan de glue
De Linux ttm_module.c heeft geen NetBSD MODULE(); zonder metadata geen modload.
Toegevoegd in glue: MODULE(MODULE_CLASS_DRIVER, drmkms_ttm_lx, "drmkms") + modcmd.
Keten: drmkms_ttm_lx -> drmkms -> {drmkms_linux->i2cexec, sysmon_power->sysmon}.

### Beslissing: ttm_tt.c swap-functies guarden i.p.v. hele bestand uitsluiten
ttm_tt_mgr_init + ttm_kmap_iter_tt_init (nodig door device/bo_util) staan buiten
het falende shmem-swap-pad. Alleen ttm_tt_swapin/swapout onder #ifdef __NetBSD__
gestubt (pr_warn_once + -ENOSYS; uao-swap = runtime-TODO). Zo compileert tt.c en
leveren we de echte manager/kmap-symbolen. -> 10/11 bestanden in de module.

### Glue-stubs toegevoegd om load-compleet te worden
vmalloc_to_page (ECHT: pmap_extract -> PHYS_TO_VM_PAGE), dma_alloc_attrs/
dma_free_attrs (placeholder, non-DMA-pool is default op discrete GPU),
debugfs_create_dir/remove/create_atomic_t (no-op; NetBSD heeft geen debugfs).

### PRE-FLIGHT (statisch, nm): modload zou slagen
Alle 79 ongebonden symbolen van drmkms_ttm_lx zijn gedefinieerd in kernel +
module-stack (0 onoplosbaar). Zie work/lexar-modload-bundle/ (kernel + modules +
load-ttm.sh + README). Dit is een LAAD-test (geen GPU-consument van deze TTM),
succes = schone load + banner.

### Intel-PRM-verificatie van glue-keuzes
Zie notes/intel-prm-verificatie.md: 4 KB-paginakorrel (Vol.6 p.604), 64 KB =
16 aaneengesloten 4 KB-pagina's -> rechtvaardigt nsegs=1-contiguïteit (Vol.6
p.661), 48-bit adressering -> selectieve __GFP_DMA32 (Vol.6 p.685), cachemode via
MOCS/PTE i.p.v. CPU-paginakenmerken -> set_pages_* no-op correct (Vol.7 p.205-229).

## CORRECTIE (2026-12-22): KVM-test altijd eerst
De beslissing "modload op de Lexar, niet in een VM" was fout. De drm-modules
zitten ingebouwd in GENERIC (geen Arc nodig voor een laadtest) en de Lexar kan
read-only als backing van een qcow2-overlay dienen (geen FFS-schrijven nodig).
De Lexar-test van 2026-12-22 faalde op 27 dubbele ttm_*-symbolen (oude TTM is
ingebouwd in GENERIC); de statische pre-flight controleerde alleen ongebonden
symbolen. Oplossing: glue/ttm_lx_namespace.h (ttm_* -> ttmlx_*) en
work/fase2-ttm/preflight.sh. Regel voortaan: eerst KVM, dan pas echte hardware.
KVM-resultaat 2026-12-22: geslaagd (3 VM's, elk 2x modload/modunload, oude TTM
actief ernaast). Module daarna op de Lexar gezet. Herhaalbaar via
work/kvm-test/kvm-test.sh <module.kmod>. Test op echte hardware staat nog open.

## ZELFTEST (2026-12-22): ttm_lx_selftest.kmod
Aparte module (work/fase2-ttm/selftest/) die de nieuwe TTM van buitenaf gebruikt
zoals i915 dat zal doen; VRAM = 8 MiB gewoon geheugen. Bouwen en draaien:
`sudo -u user work/build-module.sh drmkms_ttm_lx ttm_lx_selftest` en dan
`work/selftest.sh 4` (4 VM's, ~10 s). Eindstand: 4/4 VM's geslaagd, ~2980 checks.
Gevonden en hersteld (alles zat in de glue/aanpassing, niet in de Linux-TTM):
1. page_address() gaf NULL: PMAP_DIRECT_MAP bestaat niet in modules -> crash bij
   de eerste ttm_device_init(). Nu mm_md_direct_mapped_phys().
2. alloc_workqueue(max_active=16): NetBSD paniekt boven 1 -> crash. Nu 1.
3. drm_memcpy_from_wc() kopieerde stilzwijgend niets bij iomem -> dataverlies.
4. atomic_long_add/sub waren niet atomair (tellers liepen fout op).
5. dma_resv: een bezige KERNEL-fence werd genegeerd zodra er een READ-fence was,
   en een nieuwe KERNEL-fence gooide bezige READ-fences weg -> geheugen vrij
   terwijl de GPU het nog gebruikt. Nu in de glue opgevangen.
6. ttm_bo_kunmap() van een deel van een BO ontkoppelde ook andermans mappings.
7. virt_to_page(): linux/mm.h herdefinieert PAGE_MASK omgekeerd, dus
   trunc_page()/round_page() van NetBSD zijn fout in alle code met linux/mm.h.
Zonder testbewijs ook hersteld (codelezing): ttm_global_mutex werd nooit
geinitialiseerd; drm_vma_node_reset() initialiseerde de rwlock niet; hoge orders
in alloc_pages() konden lang blokkeren in plaats van snel te falen.
Niet gedekt: ioremap/memremap (stubs), bus_dma, mmap-fault (ttm_bo_vm.c), swap,
WC/UC-cachemodes, fence-iterator (stub), echte GPU.

## VIDEOGEHEUGEN-MAPPING (2026-12-22): klaar in KVM, Arc-test klaargezet
Nieuw in de glue: ioremap/_wc/_cache, iounmap, memremap (eigen KVA +
pmap_kenter_pa; bewust niet bus_space_map, dat botst met genfb op dezelfde BAR),
paginagewijze io_mapping, WC/UC in pgprot_t + cacheflush bij typewissel, swap via
uao, dma_resv-fence-iterator. Zelftest heeft nu een tweede ronde op een PCI-BAR:
QEMU ivshmem-plain met 16 GiB (zoals de Arc: BAR2 0x4000000000, 16 GiB).
KVM: 3/3 geslaagd, 3752 checks; drie opzettelijk kapotte versies worden gepakt;
hostcontrole: alleen het venster van 8 MiB is beschreven.
Op de Lexar (p2:/arc-ttm/arc-test.sh), generale repetitie in KVM geslaagd
(work/kvm-test/lexar-rehearsal.cmds). Stap 1 leest alleen registers, stap 2
schrijft 8 MiB VRAM op BAR-offset 4 GiB + 64 MiB.
Alleen echte hardware kan tonen: registerwaarden/VRAM-indeling, of WC echt werkt
(snelheid UC versus WC), en cache-aliasing WB/WC op gewoon geheugen (KVM maakt
alles write-back). Nog open: bus_dma, mmap-fault (ttm_bo_vm.c),
drm_vma_node_unmap; sg-tabellen hebben op NetBSD maar 1 sgl-element, dus
versnipperde VRAM-objecten vragen bij de i915-brug een aanpassing.

## AUTOMATISCHE TESTBOOTS (2026-12-22)
`work/autoboot/arm.sh --reboot` (root) doet één testboot: BootNext (Boot0008) ->
NetBSD-lader -> boot.cfg default=4 (staat op p1, de EERSTE ESP: "esp:") ->
/etc/rc.local-haak -> p2:/arc-ttm/autorun/autorun.sh -> arc-test.sh -> reboot ->
rEFInd -> Fedora -> arc-resume.service (tmux -L arc) -> Claude hervat sessie-id
uit work/autoboot/session-id. Maximaal 6 boots (boots.count). Zonder RUN/RESUME-
bestand gebeurt er niets. Origineel op NetBSD: /etc/rc.local.pre-arc.
Uitzetten: `systemctl disable arc-resume` en het blok uit rc.local halen.
Les: QEMU hard afschieten beschadigt een qcow2-overlay; POWEROFF=1 gebruiken als
de overlay bewaard blijft.

## EERSTE TEST OP DE ECHTE ARC (2026-12-22 01:42): GESLAAGD
3753 checks, 0 fouten; log work/hw-logs/arc-test-20261222-014212.log*. Registers:
GU_CNTL 0x180, 0x4900=0x80001001 (16 GiB), 0x4910=0x3fa0011 (bruikbaar 16288 MiB).
Schrijven/lezen van 8 MiB echte VRAM klopt. MAAR: WC even traag als UC (102/101
MB/s, lezen 4 MB/s). Oorzaak: NetBSD-bug, IA32_PAT wordt alleen op cpu0 gezet
(cpu_attach draait op de boot-CPU, cpu_hatch roept pat_init niet aan); in KVM
bevestigd met rdmsr per CPU. Kernelpatch voor upstream: patches/x86-pat-init-ap.diff
(nog niet in een kernel getest). Module omzeilt het zelf (ttm_nb_pat_init).
Ook nieuw: MOVNTDQA-lezen in drm_memcpy_from_wc. Boot 2 meet of het nu snel is.

## TWEEDE TEST OP DE ARC (2026-12-22 01:47): WC WERKT
WC op 31 extra CPU's aangezet; schrijven 4443 MB/s tegen 103 MB/s uncached (43x).
Lezen blijft traag: 4 MB/s, met MOVNTDQA 11 MB/s; de driver moet daarvoor de
blitter gebruiken. 3750 checks, 0 fouten. Log work/hw-logs/arc-test-20261222-014740.log.
