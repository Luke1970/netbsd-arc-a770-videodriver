# Fase 4: opdrachten op de GPU (kopieermachine BCS0)

- Bron: work/arc-lx/arc_gpu.h (`modload -b gpu=true arc_lx.kmod`), naar Linux 6.6
  gt/intel_execlists_submission.c, intel_lrc.c, gen8_ppgtt.c, intel_reset.c,
  intel_mocs.c, intel_migrate.c. Bewust zonder GuC-firmware (execlists via ELSQ).
- Veiligheid: alles in 1 blok videogeheugen van 128 MiB (arena); GGTT-venster en
  eigen adresruimte bevatten verder niets, dus geen toegang tot systeemgeheugen.
- KVM: eigen strenge emulator (fake_engine) leest dezelfde tabellen/context/ring.
  Bewijst alleen dat onze code klopt met de Linux-bron, NIET dat de Arc zo werkt.
  Mutanten (LM-bit weg, x/y verwisseld) gevangen.
- Valkuil: PAGE_MASK is in drm2 linux/mm.h het omgekeerde van NetBSD's PAGE_MASK.
- Nog niet gedaan: GT-workarounds uit dg2_gt_workarounds_init (o.a. Wa_1509235366).
- Boot 8 (2026-12-22 nacht) = eerste poging op de echte Arc.

## Boot 8 (2026-12-22 02:34): GESLAAGD, eerste keer
BCS0 voert opdrachten uit via execlists zonder GuC. Vullen, deelkopie (1501x1203) en
volledige 4K-kopie kloppen (elke 61e pixel vergeleken); 64 kopieen = 2025 MiB in 63,7 ms
(33 GB/s; CPU schrijft ~4,4 GB/s). 1004 opdrachten, ring loopt rond, bewaker intact.
Geen fout in EIR/IPEIR/FAULT. Console en X daarna ook goed. 737 checks.
Log hw-logs/arc-test-20261222-023423.log.dmesg.

## Boot 9: GPU tekent op het zichtbare scherm (t_gpu_show) + arc-desktop.sh
CPU-beeld en GPU-kopie moeten dezelfde pipe-CRC geven; daarna animatie met dubbele
buffer, gemiste beelden geteld. Stap 9 = arc-desktop.sh een tweede keer in dezelfde
sessie (con-test.sh struikelde over een al bestaand scherm, hersteld). KVM groen,
mutant (1 pixel verschoven) gevangen, repetitie groen.

### Resultaat boot 9 (2026-12-22 02:44): GESLAAGD, alle 9 stappen
CPU-beeld en GPU-kopieen op het scherm: zelfde CRC 0x85355bde, ook na de animatie.
600 beelden in 600 verversingen, 0 te laat, geen underrun. arc-desktop.sh werkt op de Arc
(gestart door het testscript; toetsenbord/muis niet getest). Log
hw-logs/arc-test-20261222-024434.log. 9 van 17 boots gebruikt.

## Keuze voor de volgende fase (gebruiker beslist)
A. 2D-versnelling van console/X met de kopieermachine (klein).
B. Echte DRM-driver + render-engine + GuC + Mesa voor 3D (groot; eerst bus_dma,
   mmap-fault, interrupts, GT-workarounds).
C. Eerst opschonen en PAT-patch (patches/x86-pat-init-ap.diff) testen en indienen.

## Keuze gebruiker (2026-12-22): A, 2D-versnelling
Onbeheerd doorwerken, 20 extra automatische boots (MAX=29, 9 gebruikt). Eerst
console-scrollen, dan vensters verplaatsen in X.

## Boot 10 (2026-12-22 02:57): metingen voor 2D
CPU->scherm (WC, mmap) 6,1 GB/s = 5,5 ms per 4K-scherm; GPU leest RAM 6,3 GB/s (alleen-lezen
blok van 2 MiB, werkt); GPU binnen kaart 33 GB/s = 1 ms; kleine opdracht 45 us; schermgeheugen
lezen 2 MB/s. Console tekent al alleen gewijzigde tekens (VCONS_DRAW_INTR), dus daar geen winst.
Besluit: eigen X-driver "arc" (work/arc-x): schaduw in RAM, scrollen/verplaatsen via GPU.

## X-driver "arc" (work/arc-x/arc_drv.c), boot 11
Schaduw in RAM; fbCopyNtoN + dezelfde kopie door de GPU via ioctl ARCFBIO_COPY
(work/arc-lx/arcfbio.h, arcfb_copy/gpu_copy_fb). Vanaf 96k pixels. Overlap via arena.
Test: x-accel.sh (GPU uit/aan moet dezelfde CRC geven; "verify" vergelijkt alles).
KVM groen, 0 verschillen; mutanten (bron niet bijgewerkt: 154, overlap: 43 verschillen)
gevangen. wsdisplay: eerst SMODE DUMBFB, dan pas mmap.

### Boot 11 (03:09): vastgelopen in stap 9, NIET door de GPU
x-accel.sh schreef `Option "Verify" ""`; leeg = aan in X, dus na elke verversing het hele
scherm teruglezen a 2 MB/s (16 s). Timer van 15 min bracht de pc terug. In KVM bevestigd
("verify on" in elke run). Hersteld; test controleert de instelling; X-stappen max 2 min.

### Boot 12 (03:29): arc X-driver klopt op de Arc, maar ontwerp niet optimaal
Zelfde CRC met en zonder GPU (0x33b385ec). Hele scherm scrollen: GPU uit 1,55 ms (maar 1 op 4
getoond), GPU aan 3,39 ms (X wacht op elke kopie). Nieuw ontwerp: GPU haalt gewijzigde delen
zelf uit de schaduw in RAM (alleen-lezen, 16x 2 MiB) terwijl X doorgaat: ioctl ARCFBIO_SEND.
Oude versie (GPU-scroll) bewaard in work/arc-x/attic.

### Boot 13: ARCFBIO_SEND, GPU haalt beeld uit RAM terwijl X doorgaat
Regels: zolang de GPU bezig is schrijft X NIETS zelf (GPU kan oude pixels later schrijven);
bij hangen: motor uit, X stuurt alles opnieuw (getest met opzettelijk kapotte GPU).
Emulator maakt nu een momentopname bij de opdracht en schrijft die laat (slechtste geval);
zonder dat werd de mutant "schrijven tijdens bezig" niet echt gevangen.

### Resultaat boot 13 (2026-12-22 03:39): GESLAAGD, 3,5 tot 3,9x sneller
Hele scherm scrollen 6,38 -> 1,72 ms; 1200x1200 1,13 -> 0,29 ms; venster 1900x1400 verplaatsen
2,10 -> 0,60 ms; tijd van X voor versturen 1896 -> 1 ms. Zelfde CRC 0x33b385ec. (GPU uit is
wisselend: in boot 12 1,55 ms omdat X toen maar 1 op 4 toonde.) Volgende: arc-desktop.sh met
deze driver (terugval wsfb), test met zichtbare muisaanwijzer.

### Boot 14 (2026-12-22 03:47): GESLAAGD, optie A klaar
Alle 10 stappen; scrollen 6,24 -> 1,75 ms, met zichtbare muisaanwijzer, zelfde CRC
0xdf205fd8. arc-desktop.sh gebruikt de arc-driver, valt terug op wsfb (KVM getest).
14 van 29 boots gebruikt. Open: toetsenbord/muis door gebruiker, vaste installatie,
stuurprogramma laadt nog niet bij het opstarten, arc_lx niet te ontladen met console aan.
