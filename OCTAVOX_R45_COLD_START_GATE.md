# OCTAVOX R45 — A NULLA INDÍTÁSI KAPU (Cold-Start Gate) + A PRESET SÁV

**A kör célja (a felhasználó két bejelentése):**

1. *„Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit
   okozza, valamit eltörtünk a feldolgozásban."*
2. *„Preset kezelést sehol nem látom."*

---

## 1. A PATTOGÁS — TÉNYMÉRÉS (nem találgatás)

### Az A/B szonda (a VALÓDI, leszállított R43 és R44 csomagokkal)

Egyréses, gitárszerű bemenettel (110 Hz-es pengetés: 10 harmonikus 1/n^1.3
lecsengéssel, 1.8 s tau, 8 ms pengetés-zaj burst, ±4 cent vibrato), 128-as
blokkokkal, a paraméterek EGYSZER a 0. blokkban tolva (DAH-szerűen — a
korábbi koexisztencia-szondákkal szemben, amelyek minden blokkban újra
tolják a paramétereket és ezzel a dynSamplePos_-t is nullázzák):

| Eset | R44 pattogások | R43 pattogások |
|---|---|---|
| S1 mode 10 (szubharmonikus, alap) | 0–1 | 0–1 (bittel azonos) |
| S2 mode 10 + pitch −12 (eff. −24) | 0–11 | 0–11 (bittel azonos) |
| S3 Subharmonic Bass Stack preset | 0–4 | 0–4 (bittel azonos) |
| **S4 Deep Powerchord preset** | **17–19** | **0** |
| S5 Wide Cathedrals (kórus + pitch −12) | 0 | 0–6 |
| S6 Cathedral Choir (drift) | 1–9 | 0–3 |
| S7 kézi hang −24-en | 0–3 | 0–3 (bittel azonos) |

**A törés hordozója a kórus (S4): a mély (szub) és a duck ÁRTATLAN — a
„mode 1 önmagában" ugyanazt a 19 pattogást hordozza.** A blokkméret
független (64-től 4096-ig azonos pozíciók) → nem vezérlési, hanem
jelfeldolgozási törés. Minden pattogás az indítás utáni első 180 ms-be
esik; a maradék ~30 s tiszta.

### A GYÖKÉROK (a mag-pongaláson kimérve)

A kórus MAGAS szekciója (+7..+16 st, 0.5–0.9 gain — a R44 vékony-hang
elleni törvénye) tette HALLHATÓVÁ egy R15 óta lapuló hibát:

Egy ELFOGADOTT (nem-unison, e > 0) hang kettős koppintója a gyűrűből
késleltetésekkel olvas fel a **base + 2S** mélységig (a B koppintó a
base + frac·S + S-en; fázis közepén ~0.5 súlytal — ez SÚLYOZOTT olvasat).
Amíg a folyam nem ilyen mély, a koppintók a még fel nem tolt (nullás)
régiót söprik, és a hang kimenete be- és kikapcsol:

- a +12 st énekes (slot 10, gain 0.80): **csend 40 ms-ig → egy vékony
  villanás → 14 ms-es RES → 88 ms-nél 0.06 amplitúdójú, RAMPÁLKODÁS NÉLKÜLI
  újrakezdés** — a mért pattogás;
- a wrap-ugrások (a read +S-t ugrik) üres gyűrűrégióba ugranak, majd a
  koppintók visszalépnek az élő jelbe — minden egyes visszalépés
  folytonosságtörés;
- a mért pattogásszám monoton nő a transzponálással: +3 → 2, +5 → 3,
  +7 → 10, +12 → 20, +19 → 25, +24 → 24, +36 → 34, +48 → 44 (a kézzel
  hajt mag-pongalás mátrixa); −12 → 2, −24 → ~0 (a lefelé tolt koppintók
  korán validak — ezért volt a R43-as létra 1/n gainjeivel ez sosem
  hallható).

**A R42/R43 létrák ugyanezt a hibát hordozták** (a +12..+48 st hangok
ugyanígy pattogtak) — de 1/n gainjeiken a zaj a kompozit jel alatt
maradt. A R44 kórusa 2–6× hangosabb magas szekciót adott → a hibát
hallhatóvá tette. „Valamit eltörtünk a feldolgozásban" — pontosan: a
hangzást jobbra toltuk, és a régi seb megnyílt.

## 2. A JAVÍTÁS — A NULLA INDÍTÁSI ÉRVÉNYESSÉGI KAPU

**Config::cold_start_gate (alap: BE).** Hangonkénti, MINTÁNÉNTI kimeneti
tényező (cold_: 0 = tartva, 1 = nyitva; **az 1.0 bit-semleges:
x·1.0 == x**):

- a kötés (bound): `max(base, base_old a bxf alatt) + 2·max(S, grain) + 64`
  — amíg `stream_pos` ez alatt van, a cél 0; utána a cél 1, és a
  meglévő 15 ms-os gain-rampa nyitja fel (kattogásmentes konstrukcióval);
- a köés MINTÁNÉNTI, a blokkfagyott változatból átdolgozva: a blokkméret-
  invariancia (a mag szerződése) megsértése nélkül, ÉS egyetlen hatalmas
  process() hívás alatt is nyílik (offline render);
- **PARKOLT (unison) hangok mentesek**: az integer park-olvasat tiszta
  késleltetés (a késleltetett bemenet-indítás, mint a dry út) — az
  alapértelmezett (mind-unison) felület BIT-IDENTIKUS marad;
- a hang saját DSP-állapotát (fázis, S, wrap) NEM érinti → **a kapu
  lejárta után a motor BIT-IDENTIKUS a kapu nélkülihez** (r45-ben
  rögzítve);
- cold_start_gate = false = a R44-es törvény (a fagyott
  referencia-hash konfiguráció — a négy r15-ös legacy hash ÉRINTETLEN).

### Mért eredmény (a valódi R44/R45 csomagokon, a koexisztencia-szonda)

- Deep Powerchord: **R44 = 19 pattogás → R45 = 2** (a maradék 2 a
  szintetikus bemenet saját burst-indítása a parkolt unison úton — a R43
  is hordozza); stabil állapot: R45 = 0;
- a négy spektrális mód (delay 0) **csak a nulla-indítási ablakon belül
  tér el R44-től; az ablak után BIT-IDENTIKUS** (0 eltoló minta);
  a Subharmonic mód (mind lefelé tolt) még az ablakban is azonos;
- alapértelmezett felület (mode 0): 0/144000 eltoló minta;
- a v7 blob (592 bájt) változatlan, a R44 blob visszaáll R45-be.

### Amit a folyamat még talált (és javított): a BellCloud olvasás a semmiből

A R44 spectral-carrier újraírása után a recept-töltő ciklus
`p->semi[i]`-t olvas 16 slotra — de a `kBellSemi` csak 12 soros.
Az R45-ös ASan-futás derítette ki (global-buffer-overflow, chord.cpp):
a mode 11 inaktív slotjai a tábla végén túl 4 double-t olvastak (0 gain —
hallgathatatlan, de build-enként MÁS érték: determinizmus-kockázat; a R44
ASan-lelete a spectral-átírás ELŐTTI állapotot rögzítette — a kör saját
stale-evidence szakadéka). A javítás: az inaktor slotok az identitás
0 félhangot hordozzák (a R42-es no-stale-state doktrína).

## 3. A PRESET KEZELÉS — LÁTHATÓAN, A SZERKESZTŐBEN

*„Preset kezelést sehol nem látom."* — A 28 gyári program eddig CSAK a
gazda preset-böngészőjében létezett (.vstpreset fájlok a csomagban), a
plugin saját felületén semmi. **R45: a PRESET sáv a fejléc és a globális
panel között** (a nézet 784×656 → **784×688**, minden panel +32 px — a
kör tudatos golden-frame újrarögzítése):

```
[ PRESET ]   [ < ]  Powerchord Wall            [ > ]   4/28
```

- a [<] / [>] végiglépteti a 28 programot (Customból a [>] az elsőre, a
  [<] az utolsóra lép; körbe-körbe);
- a névkijelzőzés ÉLŐ: a felület minden paraméterét összeveti minden
  programéval — a gazda saját preset-betöltése is feloldja a nevet, egy
  kézi módosítás azonnal „Custom"-ra vált;
- a program alkalmazása a többi UI-szerkesztéssel azonos gazda-törvényes
  úton megy (paraméterenként egy begin/perform/end hármas —
  automatizálható, visszavonható);
- **a tábla EGY forrás**: `octavox_presets.h` — a .vstpreset csomag
  írója ÉS a szerkesztő ugyanazt a 28 sort fogyasztja (soha nem
  csúszhatnak szét; a R44 csomag 28 fájljának byte-tartalma a
  refaktor után AZONOS — mérve).

## 4. A MUTATÓK (mind mérve, mind rögzítve)

- **Mag**: 172/172 Release ÉS ASan/UBSan (8 új r45 kapu-törvény: a
  pattogás-törvény, a stabil-állapot bit-identitás, a unison-mentesség,
  a közben-strukturális semlegesség, a kapu-nyitás; a legacy
  impulzus-konstakt esetek a gate-off konfiguráció alatt a régi
  analitikus törvényt rögzítik + az új kapu-törvényt);
  a négy r15-ös legacy hash ÉRINTETLEN; a r19-default cfg2/3
  újrarögzítve (dokumentált ok: a kapu);
- **Wrapper**: 31/31 (az identity-case a R45 verziót rögzíti);
- **Modul-integráció**: 19/19 (784×688); **UI**: 14/14 valódi X11-en
  (az új preset_strip eset + a golden újrarögzítés 0x01c048f2373dbc2d);
  **validátor**: 47/47; **kettős nullteszt**: PASS;
  **koexisztencia R44↔R45**: MINDEN TÖRVÉNY ÁLL;
- ** gépi kód**: ymm=230 vfmadd=11 cpuid=13 xgetbv=1 (a R35–R44
  ikrekkel AZONOS számlálók; méret 536400 → 544592: a kapu + a preset
  tábla);
- **CPU**: mono_12v_choir_dyn 728.51 ns/frame = **28.60× valós idő**
  (R44: 723.63 — a kapu ~0.7%-a, zajban); 0 allokáció.

## 5. A KÉZBESÍTÉS

- **PitchLab_R44 → PitchLab_Lagrange6_Balanced_R45.vst3** (újra-verzionzott
  FUID-mátrix a 9 variánsra, `tools/mint_round_fuids.sh R45`; a két round
  gazdában egymás mellett él), core **16.10.0**, plugin **1.8.0**,
  a v7 blob változatlan (55 paraméter — a kapu és a preset sáv a FELÜLET
  alatt/felett törvény, nem felület);
- a 28 preset beépítve a csomagba + külön PresetPack mappa;
- a R45 koexisztencia-szonda + minden lelet a zipben.

## 6. ŐSZINTE HATÁROK

- A kapu a nulla-indítási ablakban (~200 ms) legfeljebb a
  késleltetés-érzést növeli: a kórus átlépő szekcióként szól be — ez nem
  rejtett kompromisszum, hanem a law sajátja (az információ tényleg nem
  volt még a gyűrűben);
- a „-24 félhangos hang" szóhasználatot a mért törés nem pontosan a −24
  hangon hordozza (a −24-en mért pályák R43↔R44 bittel azonosak) — a
  pattogás a Deep Powerchord-os osztály mély+magas együttesében ült, és a
  user által a mély hangra lokalizálva hallatszott; a javítás az ÖSSZES
  elfogadott hang cold-startját törli, a −24-et is;
- a preset sáv a 28 GYÁRI programot kezeli; a gazda általi tetszőleges
  (nem gyári) preset betöltése helyesen „Custom"-ot mutat.
