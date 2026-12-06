# PITCHLAB ROUND 44 — FINDINGS
## A kórus-hangzás tervezési protokollja: a regiszter-ablak, a szekciós duplázás, és a két kapu-tervezési hiba amit a tesztek kiszúrtak

**A kör dokumentuma:** OCTAVOX_R44_CHOIR_VOICING.md (a szállítási leírás).
Ez a protokoll-record a TÖRVÉNYEK tervezéséről és a hibákról szól, amiket a
kapuk kiszúrtak — a hagyomány szerint a rossz első vázlatok ugyanolyan
értékesek, mint a végleges törvények.

---

## P1. A FELADAT ANATOMIÁJA

A felhasználó kérése öt egymásra épülő törvényt adott:

1. **Regiszter-fegyelem**: „Nem lenne szabad hagyni, hogy a hangok -24+24
   félhang felé menjenek" — a hangok ne a teljes skálán szóródjanak.
2. **Illeszkedés**: „csak olyan hangokat kellene hagyni működni, amelyek
   hangzása illik a másikhoz" — a hangkészlet zenei egység.
3. **Létszám-fegyelem**: „Nem az volt a cél, hogy mindig bent legyen a 16
   hang" — az nActive a zeneé.
4. **A duplázás törvénye**: „egy adott hang ugyanabban a tartományban szól,
   csak vagy időben kissé el van tolva, vagy a pan-ja el van tolva kissé.
   Pl. -3 félhangból szól egyszerre három. Egy 30 ms-el eltolva, egy 0ban
   egy pedig pannolva jobbra vagy balra" — a részletek egy konkrét számmal
   (30 ms).
5. **A metafora**: „Képzeld azt, mintha egy énekes kar lenne előtted. Mély
   hangok, közép, magas hangok a szinpadon" — az SATB-elrendezés.

A fordításunk: **két család** (a kórus- és a spektrális — utóbbi fizikai
parciálsorozat, nem kórus; áthangolni a pusztításuk lenne) + a kórus-családra
**[-14, +16] st ablak** (2,5 oktáv, SATF-elrendezéssel) + **szekciós
duplázás** (vezető 0 ms-on a center-sávban, duplázók 8..40 ms-mal a
side-okon — a 30 ms a felhasználó példája, betűre a Powerchord
közép-alap szekciójában) + **nActive = a létszám-eloszlás törvénye** (a
generátor 7..16, tömeg 9..12).

## P2. A KÉT CSALÁD DÖNTÉSE (és amiért nem volt vita)

Az első vázlat az „minden preset kórus legyen" volt — a spektrális módok
(Harmonic Series +48 st-ig) is az ablakba hajolnának. Ez **elvetve**:
(a) a spektrális presetek identitása a parciálsorozat (az R41 óta a
mély-harmonikus doktrína részei), (b) a felhasználó panasza a VÉKOSSÁGRA és
a felfelé-létrás RAJZOLÁSRA vonatkozott — nem a spekttrum-hatásokra, (c) a
kompatibilitási törvény (delay 0 + az R43 pan-rács + az R43 ablak) miatt a
négy spektrális mód **bit-identikusan** szól tovább — a coexistence probe
pontosan ezt méri (0/144000 mind a négyen).

## P3. A PAN-TÖRVÉNY ÚJRAHASZNOSÍTÁSA (a bit-exakt ekvivalencia trükkje)

Az R43 pan-törvénye (`panGains(v, 16, pan)`) a pozíciót a HANG INDEXÉBŐL
számolta: `a = (2v-15)/15`. Az R44-nek a RECEPT SAJÁT pozíciója kellett. A
két törvény egyesítésének kulcsa: az új `panGainsPos(pos, spread)` a
`dev = |pos|·spread` útvonalat pontosan azokkal az IEEE-műveletekkel
számítja, mint a régi — így a spektrális receptekbe írt pan-konstansok (a
`double(2i-15)/15.0` kifejezés pontos eredményei) **bit-exaktan**
reprodukálják az R43 mezőt. A core-teszt 16 pozíció × 17 pan-érték
akkumulátorban pin-eli az ekvivalenciát. Tanulság: két törvény egyesítése
nem kompromisszum, ha a lebegőpontos útvonalak azonosak.

## P4. A SHEPARD-ABLAK KÖZÉPRE IGAZÍTÁSA (a −3 st mérés)

Az R43 [0, 48) ablakán a kórus anyaga széthajlik: a −3 st hang +45 st-ra
csomósodna 0.125-ös env-vel (a sáv széle) — pontosan a jelentett vékonyság.
A megoldás az általánosított `shepardVoice(..., windowCenter)`: az ablak
lo-éle `center − 24`; a default center 24-nél a `24 − 24 = 0` pontosan,
így a wrap-kifejezés az R43 saját alakjába degenerál — **az R43 törvény
hívásonként bit-exakt** (a 4-arg explicit forma == a 3-arg hívás,
minden pin-elt ponton). A kórus center = 0: a [−24, +24) ablak, a teljes
burkoló a bemenetnél. A kör mért ténye: ugyanaz a −3 st hang 0.875 env-t
visz (7×). A teszt mindkét számot pin-eli — a javulás dokumentált, nem
állított.

## P5. A KÉT ELÉGTELEN ELSŐ KAPU (a tesztek kiszúrták)

**P5.a — a burst-envelóp mérés.** A probe első [4c]-je a kórus duplázóinak
bizonyítására burst-bemenet „növekedési arányát" mérte (a kései/ korai
energia). HIBÁS: (1) az első onset a hideg-indulási glide alatt zajlik
(semmi sincs parkolva, minden olvasás elkenődött), (2) a második onsetes
változat detektor-rampái dominálnak — az R43 „aránya" NAGYOBB lett az R44
mellett (2.92 vs 2.01), (3) a zaj-bemenetes korrelációs változat azt
fedte fel, hogy a motor zajra EGYÁLTALÁN nem énekel (az engagement-törvény:
nincs záródó hang-becslés → a wet szinte nulla). A HAMIS KAPU három
iterációja után az őszinte megoldás: **a delay-törvény bizonyítási láncát
szétosztottuk a szintekre** — a core pontosan méri (30 ms → 1440 ± 8 minta,
tiszta parkolt setupban), a wrapper bit-exakt ellenőrzi a processzort a
kézzel vezetett törvény ellen, és a probe a **két oldalt** méri: a
spektrális módok bit-identitása (az azonos-értékű pushok semlegessége) +
a kórus-módok eltérése (a lemaradás ÉLŐ audió). Tanulság: ha egy mérés
háromszor átdolgozva sem tisztul, a mérés NEM a helyes rétegben van.

**P5.b — a whole-stage power sáv.** A probe pan-kapuja először az R43
±2%-os sávját örökölte — a kórusnál 0.87-et mért (FAIL). A hiba nem a
mérés, hanem a MODELL: az equal-power-×2 törvény HANGONKÉNT áll; a kórus
szekcióinak duplázói a vezetőikkel MAGASAN korreláltak (pontos késleltetett
másolatok!), így az összeg kereszt-tagjai átrendeződnek (a vezető az egyik
oldalon, a duplázó a másikon). A hangonkénti törvény core-ban bit-exakt
pin-elt; a modul-szintű kapu az őszinte [0.80, 1.05] sáv — a mérőszám
(0.883) és a magyarázat a probe-ban dokumentált.

## P6. A KÖR LEGMÉLYEBB FINDINGJE: az azonos-értékű delay-push NEM no-op

A probe első futásán a NÉGY spektrális mód 144000/144000 mintával eltért —
pedig a recept, a felület és az engine változatlan volt. A gyökér a motor
`applyPendingSurface`-ében: a pending base-delay apply **újraszámolja a
parkoló hangok park-célpontját az AKTUÁLIS tört-fázisukból**
(`parkVoice`), akkor is, ha a tolt érték == a jelenlegi — így a blokkonként
ismételt azonos-értékű push (aminek a R43 semlegességet kellett volna
megtartania) megbontotta a parkolt olvasásokat. A javítás wrapper-szinten:
**change-gated push** (`chordDelayCache_` — csak változáskor hívja a
setVoiceBaseDelay-et; a cache-et az applyManualVoices és az applyFullSurface
érvényteleníti). Ezzel a spektrális módok 0/144000 — ÉS a diagnózis maga a
dokumentált törvény: „a motor setVoiceBaseDelay-je nem no-op azonos
értéknél". (A core-réteg változatlan — az r15 hash-ek és minden engine-pin
áll; a viselkedés-kompatibilitás a wrapper change-gating-jével áll vissza.)

## P7. A LÉTSZÁM-ELoszlÁS MÉRÉSE (a „nem mindig 16" törvény számszerűsítése)

A generátor első vázlata 8..16 között húzott volna szabadon. A mérés: 4096
seeden a hisztogram **7:32 · 8:175 · 9:509 · 10:822 · 11:867 · 12:731 ·
13:525 · 14:322 · 15:93 · 16:20** — a tömeg 10..12-nél, a teli 16-os
0.49%. Ez lett a pin-elt törvény (a core-teszt a `random_full16_fraction <
25%` kapuval őszi 512 seeden). A diversitás kapuja (az r42-es 230/256)
átmegy: 236/256 distinct — a szignatúra-tér (minőség × elrendezés ×
létszám × duplázás) bővebb, mint valaha.

## P8. AZ R44 OROKSÉGE (mit visz a jövő)

1. **A recept mostantól teljes színpadkép** {semi, gain, delayMs, pan,
   windowCenter} — a morphing (az eredeti R44-terv, R45+ felé adva)
   pontosan ezeken a tengelyeken interpolál majd.
2. **A change-gated push mint minta**: minden jövőbeli per-blokk
   ismételt alkalmazásnál mérni kell, hogy a motor setter-e tényleg
   idempotens-e az azonos értéken — az R44 ezt a delay-nél bizonyította
   NEM az.
3. **A pozíció-pan** (`panGainsPos`) a manuális rétegre is kiterjeszthető
   (a 8 hang saját pozíciói) — felvételre érdemes döntési pont.
4. **A szekció-vándorlás** (a szekciók lassan átrendeződnek a színpadon)
   a dynamics modul következő természetes törvénye — a pan-pozíciók már
   recept-hordozók.

## P9. A MÁTRIX VÉGSŐ ÁLLAPOTA

core **171/171** Release (29.8 s) ÉS **171/171** ASan/UBSan (a négy r15
hash + minden pre-R44 pin változatlan; 8 új r44 kapu) · wrapper **31/31** (a
korona: a processzor kórus-alkalmazása bit-exakt a kézzel vezetett törvény
ellen) · module integration **19/19** · UI **13/13** (golden re-pin
0x8cd815cdec01781e) · validator **47/47** · dual-nulltest **PASS** ·
coexistence R43-vs-R44 **ALL LAWS HOLD** · machine-code azonos SIMD-számok
(ymm=230 vfmadd=11) · CPU: mono 12v kórus+dyn **29.04×** realtime.
