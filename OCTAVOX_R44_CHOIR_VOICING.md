# OCTAVOX / PitchLab — R44 THE CHOIR VOICING: a kórus felépítés
## A regiszter-ablak [-14, +16] st, a szekciós duplázás (idő + pan offszet), a zene saját hangszáma

**Round:** R44 · **Core:** octavox-native 16.9.0 · **Plugin identity:** 1.7.0 · **Branch:** r31-telemetry-demo

**A felhasználói kérés, amit ez a kör szolgálja (szó szerint):**

> „Chord rendszerünket finomjtani kellene. Nem lenne szabad hagyni, hogy a
> hangok -24+24 félhang felé menjenek. 16 hangos működésnél csak olyan
> hangokat kellene hagyni működni, amelyek hangzása illik a másikhoz. Nem az
> volt a cél, hogy mindig bent legyen a 16 hang. És azok a teljes -24+24 es
> skálán kint legyenek. A 16 hang lehet úgy is, hogy egy adott hang ugyanabban
> a tartományban szól, csak vagy időben kissé el van tolva, vagy a pan-ja el
> van tolva kissé. Pl. -3 félhangból szól egyszerre három. Egy 30 ms-el
> eltolva, egy 0ban egy pedig pannolva jobbra vagy balra, vagy akár mind a
> két irányba. Jelenleg igen vékony lesz a hang mondjuk 16 hang mellett úgy
> fest csak felfelé transpozálunk. Képzeld azt, mintha egy énekes kar lenne
> előtted. Mély hangok, közép, magas hangok a szinpadon. Adj magadnak erre
> időt kérlek, nem egyszerű feladat ez!"

---

## 1. A KÉT CSALÁD ÉS A KÓRUS-ABLAK TÖRVÉNYE

A 13 fix preset + a Random generátor **két családra** válik szét:

* **A KÓRUS-CSALÁD** (Powerchord Wall, Cathedrals, Suspended, Maj9, Quartal,
  Polychord, Altered, Cluster, Chord Cloud + a Random generátor): minden hang
  a **KÓRUS REGISZTER-ABLAKON** [−14, +16] félhangon belül él — 2,5 oktáv a
* bemenet körül, egy énekeskar SATB-elrendezése a színpadon (mély szekció
  [−14, −5], közép [−4, +7], magas [+8, +16]). Soha többé a teljes ±24-es
  skála, soha többé az R42 [0, +47] felfelé-létra — a vékony,
  „csak felfelé transzponálunk" hangzás pontos gyógyszere.
* **A SPEKTRÁLIS CSALÁD** (Harmonic Series, Subharmonic, Bell Cloud, Natural
  Harmonic) megtartja a saját fizikai parciális-tábláit (a 16. parciális
  +48 st, a 16. részhangzó −48 st — az R41 óta dokumentált anti-aliasing
  tartomány-törvény): ezek nem kórusok, hanem spektrális hatások. A
  kompatibilitásuk törvénye: delayMs = 0 (az R42/R43 elhelyezés),
  pan = az R43 egyenletes index-rácsa (bit-exakt), Shepard-ablak = 24 (az
  R43 törvény) — a négy mód **bit-identikusan** szól R43-ban és R44-ben
  (probe-mért: 0/144000 eltérő minta mind a négy módban).

## 2. A SZEKCIÓS DUPÁLÁS — a felhasználó saját törvénye

Egy akkordhangot több énekes is énekelhet **ugyanabban a regiszterben** —
csak időben vagy térben elcsúsztatva:

* **A szekció vezetője** (section leader): delayMs = 0, a színpad középső
  sávjában (|pan| ≤ 0.55).
* **A duplázók** (doublers): 8..40 ms-mal lemaradva (a Haas/precedence
  sáv — 8 ms alatt a másolat kombósan olvad be a vezetőbe, 40 ms felett
  visszaváltóvá válik; köztük a fül EGY szélesebb szekciót hall) és a
  színpad oldalsávjain (|pan| ≥ 0.4 — balra VAGY jobbra, a táblák
  mindkét irányt használják).
* **A felhasználó példája, betű szerint a Powerchord Wall középső
  alaphang-szekciójában**: három énekes a 0 st hangon — az egyik 0 ms-on a
  középen, az egyik **30 ms-mal eltolva balra**, az egyik **16 ms-mal
  eltolva jobbra** (a core-teszt ezt a szekciót pin-eli:
  `r44_choir_engine_delay`: a 30 ms a motorban **1440 ± 8 minta** valódi
  audió késleltetésként landol).

Az nActive a **zene saját hangszáma** — nem mindig 16: a kórus presetek
10..14 énekest hordoznak (a Cathedrals 12 énekes 7 hangon), és a Random
generátor 7..16 közé húzza a létszámot a 4096 seeden mérve: a tömeg a
9..12-nél van, csak 0,5%-ban fut fel a teljes 16-ra. („Nem az volt a cél,
hogy mindig bent legyen a 16 hang.")

## 3. A CHORDRECIPE KIBŐVÍTÉSE (a core, 16.8.0 → 16.9.0)

A recept a teljes „ki mit énekel, mikor és hol" színpadképpé nő:

```cpp
struct ChordRecipe {
    int    nActive;        // a zene saját hangszáma (1..16)
    double semi[16];       // félhangok a globális hanghoz (a kórus-ablakban)
    double gain[16];       // szekciós szintek (a vezető előre, a duplázók támogatva)
    double delayMs[16];    // R44: az énekes lemaradása ms-ban (0 = a vezető)
    double pan[16];        // R44: a színpadpozíció [-1, +1]
    double windowCenter;   // R44: a Shepard-ablak közepe (24 = R43 / 0 = kórus)
};
```

* **A delay-törvény** a wrapperben (`choirBaseDelaySamples`): a motor SAJÁT
  hangonkénti alap-térközére (cfg.base_delay + 32·v minta) RÁTESZI a recept
  lemaradását — delayMs = 0 esetén a tolt érték egyezik a motor
  alapértelmezésével (**bit-semleges** push, l. §5).
* **A pozíció-pan törvénye** (`dynamics::panGainsPos(pos, spread)`): az
  equal-power-×2 törvény a recept saját színpadpozíciójával — a `dev =
  |pos|·spread` számítása ugyanaz a két IEEE művelet, amit az R43
  `panGains(v, 16, pan)` végzett, így a spektrális receptek pozíciói
  (az R43 rács-konstansai) **bit-exaktan** adják vissza az R43 pan-mezőt
  (core-pin-elve).
* **A középre igazított Shepard-ablak**: az R43 [0, 48) ablaka a −3 st-os
  kórushangot +45 st-ra hajtotta volna össze 0.125-ös burkológörbével —
  pont azt a vékonyságot produkálva, amit a felhasználó jelentett. Az R44
  kórus-ablakja **[−24, +24), a teljes burkoló a bemenet hangjánál**: ugyanaz
  a −3 st-os hang 0.875-ös env-t visz (7× erősebb — a kör saját célja,
  mérve). Az `shepardVoice(..., windowCenter)` 4. paramétere
  alapértelmezésben 24 — **az R43 törvény hívásonként bit-exakt**
  (a lo-él 24−24 = 0 pontosan, így a wrap-kifejezés az R43 saját
  alakjába degenerál).

## 4. A KÓRUS RANDOM GENERÁTOR (mode 14 — ugyanaz a seed, új törvény)

Splitmix64, integer-döntések, bit-exakt determinizmus — de most **kórust
épít**: minőség (10: maj/min/sus/dim/aug + maj7/min7/dom7 + 2×9-ös) →
SATB-elrendezés (basszus: az alap −12-n, 2..3 énekessel + a tiszta kvint
−5-nél húzásra; közép: a minőség hangjai a close-pozíció sávban
[−4, +7]; magas: az alap +12-n + a 9-edik +14 vagy a tizedik +15/+16) →
szekciónkénti duplázás (a bal duplázó 12..30 ms, a jobb 18..34 ms) →
emelkedő sorrendbe rendezés (a basszus elöl) → a 16-slot kapacitás
felülről vágása. A magasszintű törvények (mind core-pin-elve):
ablak [−14, +16], egész-rács, nActive 7..16, a vezető/duplázó
idő-pan-törvény 512 seeden 0 hibával.

## 5. A WRAPPER — változatlan felület, új alkalmazási törvény

* **NINCS új host-paraméter** (kNumParams marad 55, a blob marad v7 —
  592 bájt): a kórus a RECEPT saját törvénye, nem a felületé. Minden id
  (0..54) és domén változatlan — az R43 automatizálások és sessionök
  érintetlenül töltenek vissza.
* **`applyChordToEngine()` R44 alakja**: 16× setVoiceRatio (a recept
  saját Shepard-központjával) → 16× gain (pan 0-n broadcast — az R42
  hívás; pan>0-n a per-channel carrier a recept POZÍCIÓIVAL) → a delayek
  **change-gated** pusholva → setVoices(nActive).
* **A delay-cache törvénye** (a kör legmélyebb findingje): a motor
  `setVoiceBaseDelay`-e **NEM no-op azonos értéknél** — a pending-apply
  újraszámolja a parkoló hangok park-célpontját az AKTUÁLIS tört-fázisukból
  (`applyPendingSurface` → `parkVoice`), így a blokkonkénti azonos-értékű
  push megbontaná az R43 semlegességet (probe-mérve: 144000/144000 minta
  eltért NÉLKÜLE). A chord-réteg ezért **csak változáskor pushol**
  (`chordDelayCache_`), a cache-et a `applyManualVoices` és az
  `applyFullSurface` érvényteleníti — vele a spektrális módok R44-en
  **bit-identikusan** szólnak (0/144000, probe-mért).
* **A UI**: a CHORD panel recept-sora a kórus-szintaxisra nő —
  „12 voices - 7 tones" (az nActive mellett a recipeToneCount, a szekciós
  duplázás látható). A footer-identitás „R44 - FIXED 784x656". Golden
  re-pin: 0x963dd137d244d82a → **0x8cd815cdec01781e** (dokumentált,
  tudatos identitás + recept-sor változás; a layout 784×656 változatlan).

## 6. A TELJES MÁTRIX (mind zöld; `octavox-work/r44/evidence/`)

| láb | eredmény |
|---|---|
| core suite | **171/171 Release** (29.8 s) ÉS **171/171 ASan/UBSan** — a négy r15 referencia-hash és minden pre-R44 pin változatlan; 8 új r44 kapu (a kórus-ablak törvénye; a szekciós duplázás törvénye; a delay/pan domének + a spektrális bit-kompatibilitás + a panGainsPos≡panGains bit-exakt ekvivalencia; a középre igazított Shepard-ablak — a −3 st hang 0.875 env-vel az R43 0.125 ellenében, mérve; a pozíció-pan törvénye — semlegesség, hard side-ok, constant power, tükör, clamp; a delay mint VALÓDI audió késleltetés — a 30 ms → 1440 ± 8 minta; a színpad a sztereó motorban — L/R a táblakonstansokkal és a teljes-pár törvénye; a mester-kapu — a spektrális delay-0 push bit-semleges, a kórus delay-je ÉLŐ audió (94071 eltérő minta), a kórus-váltás kattintásmentes (1.05× a steady slew) |
| wrapper suite | **31/31** (30 + `chord_choir_apply_law`: a processzor kórus-alkalmazása == a dokumentált törvény, **bit-exakt a kézzel vezetett core ellen** — 0/48000; a Cathedrals 12 énekes/7 hang; determinizmus friss páron) |
| module integration (a szállított .so) | **19/19** (55 paraméter, 784×656 editor, az R44 név + FUID) |
| UI suite (valódi X11 Xvfb alatt) | **13/13** — a golden re-pin + a recept-sor |
| Steinberg validator | **47/47** |
| dual-nulltest (R44 Lagrange6 + ObsKernel6) | **PASS** (3/3, identity checks OK) |
| coexistence probe (R43 vs R44, a VALÓDI bundle-ök) | **ALL LAWS HOLD** — l. §7 |
| machine-code record | ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 — AZONOS számok az R35–R43 ikrekkel (méret 528176 → 536400: a kórus-táblák + a cache) |
| CPU (a bench 3 új kórus sora) | mono 12v kórus+dyn **29.04× realtime** (717 ns/frame; a 16v spektrális sor 24.96×-a mellett — a 12 énekes KEVESEBB munka) · stereo 14.62× · 96k 14.60× — kényelmesen valós idejű |

## 7. A KORONA-BIZONYÍTÉK (coexistence probe, `octavox_r44_coexistence.cpp`)

A VALÓDI szállított bundle-ökön (a leszállított R43 zip modulja és ez a
kör), egy folyamatban egyszerre betöltve:

1. **Az oldalsó-azonosítási törvény**: a FUID-k különböznek, a nevek
   pontosan a kör-címkével térnek el (R44 vs R43).
2. **A FELÜLET VÁLTOZATLAN, láthatóan**: mindkét kör 55 paramétert ad — a
   kórus a recept törvénye, nem a felületé.
3. **DEFAULT lockstep BIT-IDENTIKUS**: 144000/144000 (a mode Off kapu).
4. **A KÓRUS, a valódi modulon mérve**: (a) mode 2 (Cathedrals) R44 vs
   R43: 144000/144000 minta eltér — az áthangzás ÉLŐ; a friss páron
   bit-identikusan determinisztikus. (b) **A regiszter-ablak, Goertzel-lel
   mérve**: a 110 Hz-es mély-szekció vonala R44-en **1.3×-erősebb** (a
   duplázott −12 st basszus), az R43 +36 st létra-csúcsa (1760 Hz)
   **4×-re összeroskadt** (a kórus-mennyezet +16 st), a kórus saját
   mennyezet-vonala (+16 st → 554 Hz) jelen van. (c) **A delay-törvény két
   oldala**: mind a 4 spektrális mód **0/144000** mintával eltérő — az
   azonos-értékű delay-pushok bit-semlegesek és a pozíció-pan az R43 mező;
   a kórus-módok eltérése pedig a duplázók 12..30 ms-os lemaradását hordozza
   (a pontos 30 ms → 1440 minta törvény core-pin-elt, a processzor
   alkalmazása wrapper-pin-elt bit-exakt). (d) **A színpad sztereóban**: pan
   1-nél L/R decorrelálódik, a pár-teljesítmény az őszinte 0.88-as sávban
   (a hangonkénti equal-power törvény core-pin-elt; a szekciók korrelált
   duplázói átrendezik az összeg kereszt-tagjait). 
5. **State kör-függetlenség**: a v7 blobok azonos méretűek (592 bájt — a
   kórus SOHA nem a blobban él); az R43 blob visszaáll R44-be és a DEFAULT
   felületet bit-identikusan hajtja; egy AKTÍV kórus-session (mode 2)
   R43-ból R44-be visszatöltve ugyanazokat a paraméter-értékeket hordozza —
   és a két kör EKKOR is másképp szól (a blob a felületet hordozza, a
   HANGZÁS a kód — a régi session kórusa az új kóruson szólal meg).

## 8. AMIT EZ A KŐR TUDATOSAN NEM TETT (rögzítve R45+ felé)

* Nincs morphing (A/B/C recept-mátrixok, folyamatos Morph paraméter) — az
  eredeti terv R44-es pontja átadva; a dynamics-modul tiszta
  függvény-alakja pontosan az a felület, amit egy morph interpolál.
* Nincs manuális 16-hangos felület-bővítés (a host paraméterek 8 hangon
  maradnak — a kórus-réteg már vezeti mind a 16 engine-hangot).
* A 30 ms-nál szélesebb „echo" sáv (40 ms felett) és a seed-függő
  lemaradások nem tárgyak — a felhasználó törvénye a 8..40 ms-os
  Haas-sáv, az fix.
* A szekció-összeolvasztás (a szekciók lassan átvándorolnak a színpadon) —
  egy lehetséges R45+ dinamika.

## 9. A FELHASZNÁLÓNAK (a gyakorlati hallási teszt)

1. Telepítsd a `PitchLab_Lagrange6_Balanced_R44.vst3`-at az R43 mellé —
   mindkettő látszik a hostban, A/B-zhető; az R43 sessionök és presetek
   változatlanul töltenek vissza.
2. **Válaszd a Cathedrals-t**: ahol korábban a 16 hangos felfelé-létra
  szólt, most egy 12 énekes kórus — a mély szekció az oktáv alatt
  duplázva, a középső hangok a bemenet körül, a magas szekció a
  +12/+16 zónában, a duplázók 18..30 ms-mal lemaradva a színpad
  két oldalán. A CHORD panel mutatja: „12 voices - 7 tones".
3. **Nyomd az R-t**: minden nyomás egy ÚJ kórus — más minőség, más
  elrendezés, más létszám (7..16 énekes), de mindig az ablakon belül,
  mindig szekciókkal.
4. **Húzd fel a PAN-t**: a kórus széttárul a színpadra — a vezetők a
   középen, a duplázók a side-okon, constant-power (nincs
   szint-ugrás panozás közben).
5. **MOTION**: a kórus a középre igazított ablakon siklik — a mély és
   magas szekciók a széleken csendülnek át, a tömeg a bemenet körül
   marad hangos (az R43 ablaka itt a −3 st hangot szinte elnyelte volna).
6. **Random seedek**: a seed-draggel a létszám is változik — a 4096 seed
   0.5%-a teli 16-os, a tömege 9..12 énekes: a kórus sosem „mindig
   mindenki".
