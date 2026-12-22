# Intel-PRM-verificatie van glue-keuzes (2026-12-21)

Bron: Intel Arc A-Series / DC GPU Flex "Alchemist" (ACM/DG2) Open-Source PRM,
maart 2023, lokale PDF's in `docs/intel-prm/`. Hieronder de hardware-afhankelijke
keuzes in de TTM-glue, geverifieerd tegen de PRM.

## 1. Paginakorrel 4 KB — BEVESTIGD
Vol.6 "Memory Views", p.604: *"...accessed by HW, using a page size of 4KB. The
GGTT is a flat, single-level table."*
→ `glue/ttm_netbsd_glue.c:alloc_pages()` alloceert in `PAGE_SIZE` (4 KB) eenheden.
Correct: 4 KB is de basis-GTT-paginagrootte van DG2.

## 2. 64 KB-pagina = 16 aaneengesloten 4 KB-pagina's — BEVESTIGD, stuurt ontwerp
Vol.6, p.661: *"a 64KB page must be programmed as 16 consecutive 4KB pages with
LM='1'"* (LM = local memory / VRAM).
→ `alloc_pages()` gebruikt `uvm_pglistalloc(..., nsegs=1, ...)` = **fysiek
aaneengesloten** run van 2^order pagina's. Voor `order=4` levert dat 16
opeenvolgende 4 KB-pagina's = precies één 64 KB lmem-pagina. De
contiguïteitskeuze is dus PRM-correct voor toekomstige 64 KB-VRAM-pagina's.

## 3. 48-bit adressering (256 TB) — BEVESTIGD, rechtvaardigt selectieve DMA32
Vol.6, p.685: per-process VA-ruimte = *"256TB (48b address width)"*.
→ De GPU adresseert ver voorbij 4 GB. Daarom legt `alloc_pages()` de 4 GB-grens
(`high = 0xffffffff`) **alleen** op als TTM `__GFP_DMA32` zet (selectief, voor
specifieke legacy/firmware-structuren), niet als algemene limiet. Consistent met
48-bit adressering.

## 4. Cachemode via MOCS/PTE, niet via CPU-paginakenmerken — BEVESTIGD
Vol.7 "Memory Cache", p.205-229: cacheability wordt bepaald door **MOCS** (Memory
Object Control State), een index in programmeerbare tabellen vanaf xB020h;
MOCS[6:1] stuurt L3-cacheability; elk niveau kan cacheable/uncacheable vragen.
→ GPU-zijde-caching is MOCS/PTE, los van de CPU-zijde. Dat valideert de keuze dat
`asm/set_memory.h` (`set_pages_wb/wc/uc`) **no-ops** zijn en dat CPU-WC/UC op
map-tijd via pmap-flags hoort (de `pgprot_writecombine/noncached`-TODO in
`linux/pgtable.h`). Twee onafhankelijke cache-controls: CPU (pmap) en GPU (MOCS).

## Nog te verifiëren bij de hardware-facing glue (nu nog TODO-stubs)
- VRAM-BAR-mapping (`ioremap_wc`): Vol.13 "SW/HW System Interface" (GTTMMADR-
  aperture, BAR-layout, stolen memory) — bij implementatie van de bus_space-ioremap.
- GGTT-programmering + PTE-formaat: Vol.6 p.1170-1397 (PTE voor 64 KB/4 KB).
- MOCS-tabelwaarden: Vol.7 (indices) — bij het zetten van de daadwerkelijke
  cache-modes voor scanout/render-buffers.
