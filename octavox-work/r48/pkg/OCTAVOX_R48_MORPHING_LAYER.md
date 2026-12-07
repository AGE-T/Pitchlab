# OCTAVOX R48 — A MORPHING RÉTEG (a Chord Architecture harmadik, feljegyzett szintje)

**A kör célja:** a felhasználó „mehet az r48" utasítása — a worklogban
feljegyzett döntési pontok közül a **morphing réteg** (a harmadik szint,
amelyet az R44-kori terv óta halasztottak a hibajelentések miatt). A
kórus mostantól **folyamatosan átalakulhat**: az élő akkord (az A oldal)
bármelyik másik receptúra (a B oldal, a cél) felé morfolható egyetlen
folyamatos MORPH gombbal — minden hang a saját ülőhelyére siklik át, a
késések és a színpadi pozíciók utaznak, a hangos profilok pedig
teljesítmény-helyesen kereszteződnek.

---

## 1. A MORPH TÖRVÉNYE (chord::morphRecipe — egy tiszta függvény)

A receptúra-térben morfolunk, NEM a kimeneti audióban (két teljes render
keresztezése 32 hangot igényelne — a motor 16-ot tud). A
`morphRecipe(a, b, t)` a **teljes színpadképet** interpolálja:

| Tengely | Törvény |
|---|---|
| semi, delayMs, pan, windowCenter | kétoldalú IEEE-lerp: `a + (b−a)·t` (az utazó tengelyek — a motor saját glide-ja viszi) |
| gain | **teljesítmény-helyes keresztezés**: `wA·gA·compA + wB·gB·compB` |
| nActive | belső t-nél **uniós színpad** (max), a végpontokon a saját száma |

ahol `wA = √(1−t)`, `wB = √t` (az **equal-power súlyok**: wA²+wB² = 1
pontosan), és `compX = √(nMax/nX)` a **számkompenzáció**.

### A három pontos törvény (minden kapu tesztelve, 175/175)

1. **Végpontok BITRE PONTOSAN:** t ≤ 0 → A maga (a kompatibilitási
   törvény: morph 0 = az élő R47 akkord, a motorhoz nyúlás NULLA);
   t ≥ 1 → B maga (a végpont-törvény: a teljes morph A CÉL);
   a == b → A minden t-nél (az identitás-morph: a gomb az UGYANAZZAL a
   receptúrá felé semmit sem változtat).
2. **Equal-power:** a lineáris-gain keresztezés −3 dB-es középső völgyet
   adna — pontosan az a hibaosztály, amit a felhasználó R46-os
   hangosodás-bejelentése („ha több hangunk van, a hangerő drasztikusan
   csökken") megjelölt. √-súlyokkal a dekorelált összteljesítmény
   változatlan marad.
3. **Számkompenzáció:** a motor 1/√(nActive) normalizációja miatt a
   kompenzáció nélküli belső szakasz −10·log₁₀(nA/nMax) dB-es völgyet
   ejtene a végpont szélén (a 4→16 hangú morphnál **−6,02 dB** — mérve,
   elutasítva, a tesztben mint kontraszt rögzítve). A compX pontosan
   kioltja: `g·compA/√nMax = g/√nA` — a végpont elhagyása azt változtatja,
   KI énekel, nem azt, hogy mennyire hangos a kórus.

### Őszinte határ (dokumentálva, tesztben rögzítve)

Mindkét receptúrában azonos hangon ülő hangok (mindkét kórus basszus
alapja) KOHERENSEN adódnak a gomb közepén — legfeljebb **+3,01 dB** a
megosztott hangra (wA+wB = √2 azonos gaineknél). Ez a R44-es
szakasz-duplázási törvény saját fizikája (két énekes egy hangon = egy
hangosabb énekes), nem hiba: a kereszteződés ÁTMENET rajta, és a motor
különböző alap-késései a valódi megosztott hangokat részben dekorelálják.
A mérleg (a szondán, a valódi csomagokon): a Maj9→Cathedrals középső
morph +2,77 dB a hangosabb végpont fölött — a koherens határon belül.

## 2. A FELÜLET (3 új paraméter, MIND APPENDED — id 63..65)

| id | név | tartomány | alap |
|---|---|---|---|
| 63 | Morph Target | 0 (nincs cél — a réteg inert) .. 14 | 0 |
| 64 | Morph Seed | 0..4095 (csak Random célra él) | 0 |
| 65 | **Morph** | [0,1] — a folytonos gomb | 0 |

- **kNumParams 63 → 66**, kMaxQueues 64 → 68; minden régi id és tartomány
  érintetlen (DAW-automatizálási kompatibilitás).
- **Blob v8 → v9** (+3 dupla): minden v1..v8 blob betölt (a morph-slotok
  az inert 0/0/0 alapértéken — a szonda 0/144000 mintán mért).
- **Esemény-útvonal:** a cél mód/mag váltása rétegdefiniáló (a ciklus
  hazaindul, mint az akkord-mód); a **Morph gomb NEM indítja újra a
  ciklust** (mix-pozíció, mint a Voice Spread — az automatizált morph-rampa
  szakadástlan). A réteg csak élő akkordmódban + valódi céllal + 0-nál
  nagyobb amounttal nyúl a motorhoz (morphActive kapu — az alapértelmezett
  felület BITRE AZONOS az R47-tel, 0/144000).
- **UI:** a CHORD panel harmadik sora — MORPH cikláló (a cél neve) +
  T-SEED mező + AMOUNT mező + az ÉLŐ morph-cenzus („-> N voices - M
  tones": az unió-színpad saját száma). A panel 128→160 px, a nézet
  784x712 → **784x744**, a lábléc „R48 - FIXED 784x744".

## 3. A HANGZÁS (mit csinál a zenei fül)

- **Maj9 → Cathedrals morph:** a dzsessz-akkord kórusa a katedrális
  falfelhőjéve oldódik — a hangok a új helyükre siklanak (a motor 15 ms-os
  glide-ja), a doublerek késései és színpadi helyei utaznak, a szakaszok
  teljesítmény-helyesen cserélődnek.
- **A gomb automatizálása a gesztus** (egy sáv alatt átalakuló kórus);
  a MORPH Target a B-oldal, az élő Chord Mode az A-oldal — az A élőben
  cserélhető (a glide viszi), a B cél tetszőleges receptúra (Randomdal és
  saját maggal együtt).
- **Két új preset:** *Choir Morph* (Maj9 → Cathedrals @ 0.5) és
  *Spectral Morph* (Harmonic Series → Natural Harmonic @ 0.5) — a 30-as
  csomag részei.

## 4. A TELJES MÁTRIX (mind helyi, a CI-kapuk)

| Kapu | Eredmény |
|---|---|
| Core suite | **175/175** Release (38,1 s) ÉS **175/175** ASan/UBSan (348 s, nulla riport) — 2 új r48 eset |
| Wrapper | **34/34** (3 új: a morph alkalmazási törvénye BITRE AZONOS a kézzel vezetett maggal — 0/48000; az inert kapuk; a végpont+determinizmus) |
| Module (valódi bundle) | **19/19** (66 paraméter, 784x744) |
| UI (valódi X11) | **16/16** (új morph_row eset; a golden frame tudatos újrapörgése 0x6adb86d6…) |
| Validator | **47/47** |
| Dual nulltest | PASS (R48 FUID-okkal) |
| Machine-code | ymm=230 vfmadd=11 — **az R47-tel AZONOS SIMD-számok** (a morph tiszta skalár dupla) |
| Bench | 23 sor, a 12-tagú kórus+dyn 27,87x realtime (a morph per-blokk költsége: 1 receptúra-építés + 84 dupla művelet — nincs per-minta munka) |

## 5. A KOEXISZTENCIA-SZONDA (a valódi R47 és R48 csomagok, egy folyamatban)

**MINDEN TÖRVÉNY ÁLL** (34 ellenőrzés, 0 hiba):

1. Az identitások egymás mellett élnek (R48 {9F1D258A-…} vs R47
   {4B076C76-…}, a nevek a kör-címkével).
2. **Az append-törvény:** R47 = 63, R48 = 66 paraméter (id 63..65 hozzáfűzve).
3. **Az alapértelmezett felület lockstep:** 0/144000 differing minta.
4. **A MORPH ÉL:** a középső morph mindkét végponttól különbözik
   (144000/144000); friss páron BITRE AZONOS (determinizmus).
5. **A VÉGPONT-TÖRVÉNY KÉT KÖRÖN ÁT:** R48 (mode 4 + cél 2 + amount 1)
   BITRE AZONOS az R47 sima mode 2-jével — a teljes morph A CÉL, két
   különböző modulon.
6. **Az identitás-morph:** cél = mode → 0 differing (a gomb az ugyanarra a
   receptúrára semmit sem változtat).
7. **Az inert kapuk:** amount 0 céllal = 0 differing; amount 1 cél nélkül
   = 0 differing; a sima mode 4 R48 vs R47 = 0 differing.
8. **A v8 blob lánc:** egy AKTÍV R47 állapot (mode 9 + seed 777 + motion
   0.4 + spread 0.7) betölt az R48-ba, a morph-slotok inertek, és a
   visszaállított R48 session 0/144000 mintán azonos az R47 originalval.

## 6. A KÖR SAJÁT LECKÉI (a findingek)

- **A dragTo érzékenységi lánc nyílt végű guardja:** a per-hang késés
  ága `(param − 9) % 4 == 0` alapon illesztett — és a hozzáfűzött
  kMorphAmount (id 65: 56 % 4 == 0) beleesett: a gombot a késés
  0.4/px érzékenységével húzta volna. A morph_row UI-eset fogta meg; a
  guard most a per-hang blokkra (id 9..37) van bekötve.
- **A golden frame két lépésben pörgött:** a MORPH sor után mért hash
  (0xca933c99…) még az R47-es fejléc-címkét hordozta — az identitás-pörgés
  (R48 címke a fejlécben) után a végleges 0x6adb86d6… vált a pin. (Az R47-es
  kör ugyanezt a mintát jegyezte fel.)
- **A szonda session-fegyelme:** a motor-history (a szonda első
  változata ugyanazon a session-n újra-renderelt — 144000 differing;
  minden összehasonlítás friss session-ön fut, az R43-as lecke).
- **A Powerchord Wall 12 énekes, nem 4:** a −6 dB-es kontraszt-kapu
  eredeti receptúra-párja nem mutatta a számított völgyet; a szintetikus
  4-hangú receptúra adja a becsületes −6,02 dB-es mérést.

## 7. AZ AZONOSSÁG

- OCTAVOX_BUILD_TAG_STR „R48", kPluginVersion 1.10.0 → **1.11.0**, core
  16.12.0 → **16.13.0**, R48 FUID-mátrix (a Balanced processor
  {9F1D258A-ADD94896-5E66F254-7AA94123}), a nulltest-állandók újrapöngve.
- A CI workflow a R48-ra gördült (BUNDLE PitchLab_Lagrange6_Balanced_R48,
  175-case core, 34/19/16/47 címkék).
