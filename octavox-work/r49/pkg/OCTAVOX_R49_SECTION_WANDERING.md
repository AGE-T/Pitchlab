# OCTAVOX / PITCHLAB — R49: A SZAKASZVÁNDORLÓ SZÍNPAD (a Section-Wandering Stage)
## A kórus térlégzése — a Chord Architecture feljegyzett negyedik szintje

**Kör:** R49 · **Core:** octavox-native 16.14.0 · **Plugin-identitás:** 1.12.0 · **Ág:** r31-telemetry-demo

**A kör a felhasználó »R49 mehet« utasítására készült** — a feljegyzett döntési pontok
(a section-wandering szint; a morph-presetek mélyebb feltárása) alapján.

---

## 1. A TÖRVÉNY (a receptértér-térben maradunk — az R48 doktrína)

A kórus mostantól **élő színpadkép**: minden szekció lassan helyet cserél a
színpadon, és a szekció duplázói lélegzenek. Egyetlen folytonos **CHORD
WANDER** gomb [0,1] (alapértelmezés 0 = bitsemleges — a réteg NULLA
alkalommal nyúl a motorhoz):

* **A SZAKASZBLOKK-SÉTA** (±0,40): minden regiszterszakasz (basszus ≤ −5 st,
  közép, magas ≥ +8 st — az R44 határok, a RECEPT saját hangjaiból, család-
  függetlenül) egy saját, seedelt háromszög-LFO-n (periódus 25..44 s) vándorol
  a színpadon — a szakasz EGY TESTKÉNT cserél helyet: a section összes
  énekese ugyanazt a blokk-eltolást hordozza.
* **A SZAKSZÓN BELÜLI SZÓRÁS** (±0,15): minden énekes a mozgó szakasz körül
  vándorol a saját LFO-ján (31..52 s — a leglassabb tengely: egy énekes
  percek alatt telepedik be a helyére).
* **A DUPLÁZÓ-CSÚSZKA** (±12 ms, az [8, 40] ms sávba szorítva): a
  szakaszduplázók Haas-csíója lélegzik — sosem fésülködnek bele a vezetőbe
  (8 ms alatt), sosem válnak le visszhanggá (40 ms felett). A VEZETŐK
  (delayMs = 0) és a spektrális család időben PONTOSAK maradnak (az R46
  doktrína a járáson is).

Wander 1-nél egy hely ±0,55-öt utazik az ülőhelye körül — egy szakasz
átsétál a színpad túlnyoló részén, sosem szakadva (a clamp a mezőn tartja).

## 2. A NEUTRALITÁS ÉS A DETERMINIZMUS (a bit-exaktság törvénye)

* **wander ≤ 0 (vagy NaN) → a recept BITRŐL BITRE** (zéró aritmetika); a
  szerkesztés rétegdefiniáló (a ciklus hazaindul, mint a driftnél — az
  időfüggő rétegek törvénye).
* **tSec ≤ 0 → a recept BITRŐL BITRE** (a ciklus honfázisa — a bemelegés
  törvénye, a drift saját kapu-alakja).
* Csak `pan[]` és a duplázók `delayMs[]` változik — a semi/gain/windowCenter/
  nActive a recept saját törvénye (a vándorlás TÉRLÉGZÉS, nem szólambelépés).
* **Determinizmus:** ugyanaz a (recept, seed, wander, tSec) → bitre azonos,
  minden platformon (splitmix64 egészkulcsok; az egyetlen lebegtetett művelet
  a +, *, /, floor, fabs — mind pontosra kerekített IEEE-alap; NINCS libm
  transzcendens). **Három FÜGGETLEN stream-család** (a szakasz-, a
  énekes- és a csúszka-tengely saját sói) — sosem korrelálnak az R43
  hangdriftjével.
* A seed, ami a kórust rögzíti, a színpad-járást is rögzíti (egy identitás,
  egy viselkedés — az R43 doktrína).

## 3. A FELÜLET + KOMPATIBILITÁS (a hozzáfűzés törvénye)

* **1 ÚJ PARAMÉTER HOZZÉFŰZVE** (id 66 Chord Wander [0,1] — kNumParams
  66 → 67, kMaxQueues 68 → 69; minden régi id és domén változatlan,
  DAW-automatizálás-kompatibilis).
* **BLOB v9 → v10** (+1 dupla): minden v1..v9 blob visszatölt, a
  wander-slot a semleges 0-n (szonda-mért: egy AKTÍV R48 állapot — élő
  morph-céllel — betölt az R49-be és a két kör BITRE AZONOSAN renderel,
  0/144000).
* **A MORPH TÖRVÉNYE TÚLÉLI A WANDER RÉTEGET** (a kör koronája,
  szonda-mért): R49 (morph 1,0 + wander 0) BITRE AZONOS az R48 sima
  cél-módjával — 0/144000 két különböző modulon; a wander beszúrásával a
  kompozíció törvénye pont akkor marad érintetlen, amikor a réteg inaktív.
* UI: a CHORD panel negyedik sora (a panel 160 → 192 px, a nézet 784x744 →
  784x776): a WANDER mező + az ÉLŐ járási cenzus (»-> a szakaszok ±0,55-öt
  járnak · a csúszkák ±12,0 ms-t« — a törvény felső határai az aktuális
  gombállásnál); a lábléc »R49 - FIXED 784x776«; a golden keret tudatos
  újrapöngése 0x6aafba2d0a27333a.
* **2 ÚJ PRESET** (a csomag 30 → 32): **Wandering Choir** (a Maj9 kórus
  átalakul a színpadon) és **Processional Morph** (a mélyebb morph-feltárás:
  a kórus ÁTALAKUL (Cathedrals → Maj9 @ 0,45) miközben a színpad LÉLEGZIK —
  a két receptértér-transzform komponálva, az R49 törvényének saját
  bemutatója).
* IDENTITÁS: R49 FUID-mátrix (a Balanced processzor
  {39D5EB3E-140662C1-4CF51779-8EC99CDD}), plugin 1.11.0 → 1.12.0, core
  16.13.0 → 16.14.0.

## 4. A KÖR SAJÁT KÉT MEGLEPETÉSE (a hibás-első-kapu leckéi)

1. **Az R48 preset-csomag regressziója** (a dekódolási audit találta): az
   R48 morph-presetek (Choir Morph, Spectral Morph) a morph-szerkesztéseiket
   CSAKBIN LÁTHATATLANUL ELDÖNTVE érkeztek — a
   `setSurfaceFieldPlain` sosem kapta meg az R48 id-ket (csak a getter
   bővült); a kiszállított blobok morphMode 0 / amount 0 hordoztak, a
   »Choir Morph« sima Maj9-nek szólt. A setter most minden id-t lefed (morph
   ÉS wander), és az R49 csomag dekódoltan hordozza a javítást.
2. **Az R48 koexistencia-szonda [6]-jának üressége**: az R48 szonda az
   aktív felületét `setParamNormalized`-dal állította — ami a CONTAINER-t
   éri el, sosem a hangszál-tükröt; a mentett blob az ALAPÉRTELMEZETT
   felületet hordozta, a lánc-ellenőrzés üresen futott. Az R49 szonda a
   felületet a HOST-SORON át vezeti (ahogy egy gazda teszi), és a lánc
   törvénye a BECSATOLÁSI utat hasonlítja mindkét körön (0/144000).

## 5. AZ ELLENŐRZÉSI MÁTRIX (mind helyi, a CI kapuk)

| láb | eredmény |
|---|---|
| core | **177/177 Release** (38,2 s) ÉS **177/177 ASan/UBSan** (386 s, NULLA jelentés) — 2 új r49 eset |
| wrapper | **36/36** (34 + 2 új: a korona `chord_wander_apply_law` — a processzor járt alkalmazása BITRE AZONOS a kézzel vezetett maggal, két blokkon: a honfázis majd az 1 s-es járási fázis; `chord_wander_inert_and_determinism` — a semleges kapuk + a fázis-visszaállítás törvénye) |
| modul-integráció (a szállított .so) | **19/19** (67 paraméter, 784x776) |
| ui (valódi X11 Xvfb alatt) | **17/17** — az új `wander_row` eset + a golden újrapöngése 0x6aafba2d0a27333a |
| SDK validátor | **47/47** |
| dual-nulltest (R49 Lagrange6 + ObsKernel6) | **PASS** (3/3, identity OK) |
| gépikód (Linux) | ymm=230 vfmadd=11 — AZONOS SIMD-számlálók az R47/R48-tal (a járás tiszta skalár; méret 556880 → 565072) |
| CPU-mérleg (őszinte) | a 22 soros bench változatlan osztály: a 12-énekes kórus+dyn **27,91x** realtime (R48: 27,87) — a járás per-alkalmazási költsége 1 recept-építés + 36 skalár dupla művelet (nincs mintánkénti munka) |
| koexistencia-szonda (a VALÓDI R48+R49 csomagok, egy folyamat) | **MINDEN TÖRVÉNY ÁLL** — l. §6 |

## 6. A KORONA-BIZONYÍTÁS (a koexistencia-szonda, `r49_coexistence.cpp`)

A VALÓDI kiszállított csomagokon (az R48 delivery és ez a kör), EGY
folyamatban betöltve — pontosan úgy, mint egy gazda, amelyiknek a
pluginkönyvtárában mindkét kör ott van:

1. **A hozzáfűzés törvénye, láthatóan**: az R49 67 paramétert mutat — az R48
   66-ja változatlanul (id 0..65) + a felcsatolt wander-slot (id 66).
2. **ALAPÉRTELMEZETT ZÁRT MENET BITRE AZONOS**: 0/144000 (a wander réteg
   NULLA alkalommal nyúl a motorhoz az alapértékeken).
3. **A JÁRÁS ÉL + DETERMINISZTIKUS**: az R49 (mode 4 + seed 1977 + wander
   0,85) minta-mintára eltér a sima recepttől; friss páron BITRE AZONOS.
4. **A KERESZT-KÖRI MORPH-TÖRVÉNY WANDER 0-NÁL** (a korona): az R49 (morph
   1,0, wander 0) BITRE AZONOS az R48 sima cél-módjával — 0/144000 két
   különböző modulon: a morph végpont-törvénye TÚLÉLI a wander réteg
   beszúrását.
5. **A semleges kapuk**: wander 0 élő kórusnal = a sima recept bitre; a
   változatlan felület körökön át azonosan renderel (R49 plain == R48
   plain, 0/144000).
6. **A v9 blob-lánc**: egy AKTÍV R48 felület (élő morph-céllel, a HOST-SORON
   át vezetve) betölt az R49-be — a wander-slot a semleges 0-n, a chord- ÉS
   morph-felület szó szerint túlélve; a becsatolt blob MINDKÉT KÖRT BITRE
   AZONOSAN vezet (0/144000).

## 7. A FELHASZNÁLÓNAK (a gyakorlati hallási teszt)

1. Telepítsd a `PitchLab_Lagrange6_Balanced_R49.vst3`-at az R48 mellé —
   mindkettő megjelenik a gazdában (»…Balanced R48« / »…Balanced R49«),
   A/B-hető; az R48 szessziók és presetek változatlanul betöltnek az R49-be.
2. Nyisd meg a szerkesztőt: a CHORD panel új WANDER sora (a MORPH sor
   alatt). Állíts be egy kórust (pl. Cathedrals), vond fel a WANDER-t
   0,5-re — és VÁRJ: a szekciók tíz másodperc alatt láthatóan (hallhatóan)
   átrendezik a színpadot; a duplázók csíója légzik.
3. Kombináld a MORPH-fal: a »Processional Morph« preset — a kórus
   átalakul, miközben a színpad lélegzik (a két réteg együtt).
4. Nyomd meg az R-t más-más seedre: minden seed más járást ad (a seed, ami
   a kórust rögzíti, a járást is rögzíti).
5. WANDER vissza 0-ra: a kórus pontosan a régi helyére áll vissza (a
   semlegesség törvénye — a réteg kikapcsolva marad, a hangzás az R48-é).

Eventide Octavox RE statikus reverzibilis projekt — nincs célkód; az eredeti
bináris sosem futott.
