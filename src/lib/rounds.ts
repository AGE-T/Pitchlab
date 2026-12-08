// R50: the round metadata registry — the web surface's single source of truth
// for WHAT EACH ROUND IS. Keyed by round identity (never by list index: the
// R47-era delivery cards were indexed by position, and every later round
// silently shifted the copy two rounds stale — the R49 zip wore R47 text and
// an "R44.vst3" bundle badge; this file exists so that class of rot can never
// come back). The server (page.tsx) joins this with the filesystem (docs +
// zips) and hands the enriched model to the client; the client imports only
// the types. If a zip shows up with a key missing here, the card falls back
// to a neutral label instead of inheriting another round's story.

export type RoundGlance = { label: string; value: string }[];

export type RoundInfo = {
  /** round number (49 for R49; 43 for the R43 Windows twin carries win: true) */
  num: number;
  /** short display label — "R49", "R43-W" */
  label: string;
  /** the round's short name (what it delivered) */
  name: string;
  /** one friendly sentence — the "why should I care" line */
  tagline: string;
  /** the shipped bundle name (plugin rounds only) */
  bundle?: string;
  /** platform note shown on the download rows */
  platform?: string;
  /** the current round's at-a-glance rows (the friendly META successor) */
  glance?: RoundGlance;
};

export type RoundDoc = {
  key: string;
  info: RoundInfo;
  markdown: string;
};

export type DeliveryEntry = {
  key: string;
  info: RoundInfo;
  fileName: string;
  url: string;
  sizeBytes: number;
  sha256: string | null;
};

/** The round the page currently headlines (the latest delivery). */
export const CURRENT_ROUND_KEY = "r49";

export const ROUND_META: Record<string, RoundInfo> = {
  r49: {
    num: 49,
    label: "R49",
    name: "A szakaszvándorló színpad",
    tagline:
      "A kórus színpadképe lélegzik: minden regiszterszakasz lassan, egy testként helyet cserél a színpadon — egyetlen Wander-gomb, alapértéken bit-semleges.",
    bundle: "PitchLab_Lagrange6_Balanced_R49.vst3",
    platform: "Linux x64 VST3 (a Windows-ikert a CI építi)",
    glance: [
      {
        label: "A kör",
        value:
          "Round 49 · A szakaszvándorló színpad — a Chord Architecture feljegyzett negyedik szintje („R49 mehet”). A kórus színpadképe mostantól LÉLEGZIK: minden regiszterszakasz lassan helyet cserél, a duplázók Haas-csíója a saját sávján belül leng. Egyetlen folytonos CHORD WANDER gomb [0,1], alapértéke 0 = bit-semleges (a réteg nulla alkalommal nyúl a motorhoz).",
      },
      {
        label: "A törvény",
        value:
          "Csak pan[] és a duplázók delayMs[] mozog (a wander színpadlégzés — ki mit énekel és mennyivel, az sosem a wander dolga), HÁROM független seedelt LFO-családon: a szakasz-blokk séta ±0,40 (25–44 s), a szakaszon belüli kevergés ±0,15 (31–52 s — a leglassabb tengely: egy énekes jó egy percig telepszik a helyére), a duplázó-csíó ±12 ms, mindig a [8,40] ms ságon belül (sosem fésül bele a vezérbe, sosem válik visszhanggá). A vezérek és a spektrális család időben pontosak maradnak.",
      },
      {
        label: "A semlegesség + kompozíció törvényei",
        value:
          "Wander ≤ 0 → a recept bitről bitre, NULLA aritmetikával; tSec ≤ 0 → hazatérés (a réteg-definiáló szerkesztés törvénye, a drift mintájára). A korrek-átfedés végpont-törvénye túléli a réteg beékelését: 0/144000 minta, két különböző modulon (a koexistencia-probe koronája).",
      },
      {
        label: "Felület + kompatibilitás",
        value:
          "1 hozzáfűzött paraméter (id 66 Chord Wander, kNumParams 66 → 67; blob v9 → v10 — minden v1..v9 blob visszatölt, a wander-slot inert). Az editor CHORD paneljén a WANDER sor + az élő séta-cenzus (784×776, a golden keret újra-pin-elve). 2 új preset: Wandering Choir és Processional Morph — a pack 32.",
      },
      {
        label: "Ellenőrzés",
        value:
          "core 177/177 Release (38,2 s) ÉS 177/177 ASan/UBSan (386 s, nulla jelentés) · wrapper 36/36 (a két-blokkos apply-law: a processzor sétáltatott alkalmazása bit-identikus a kézzel vezérelt maggal) · module 19/19 · UI 17/17 · validator 47/47 · nulltest PASS · gépikód R48-identikus SIMD (ymm=230) · a 12-énekes kórus+dyn 27,91× valós időben · a koexistencia-probe a valódi R48+R49 bundle-ökön: ALL LAWS HOLD. A kör saját őszinte auditja két R48-as regressziót fogott és javított (a néma morph-preset-értékek; a vákuous probe [6]).",
      },
    ],
  },
  r48: {
    num: 48,
    label: "R48",
    name: "A morfolózó réteg",
    tagline:
      "A teljes színpadkép folytonosan átúszik bármely célreceptre — minden hang a helyére siklik, a végpontok bitre pontosak.",
    bundle: "PitchLab_Lagrange6_Balanced_R48.vst3",
    platform: "Linux x64 VST3 (a Windows-ikert a CI építi)",
  },
  r47: {
    num: 47,
    label: "R47",
    name: "Hangonkénti pan + középre igazított színpad",
    tagline:
      "A balra-húzást gyökerestül mértük ki: az alaphang most holt középen áll, a parciálok szimmetrikus legyezőben nyílnak — és minden hang saját pan-gombot kapott.",
    bundle: "PitchLab_Lagrange6_Balanced_R47.vst3",
    platform: "Linux x64 VST3 (a Windows-ikert a CI építi)",
  },
  r46: {
    num: 46,
    label: "R46",
    name: "Sztereó link + equal-power hangtörvény",
    tagline:
      "A tükörmotorok egy közös referenciát elemeznek; a sok hangos kórus hangossága a szóló közelébe került (−13,7 dB → −2,9 dB).",
    bundle: "PitchLab_Lagrange6_Balanced_R46.vst3",
    platform: "Linux x64 VST3",
  },
  r45: {
    num: 45,
    label: "R45",
    name: "Cold-start gate + preset sáv",
    tagline:
      "Az indítási pattogás (az R15 óta hordozott hideg-indulási ablak) kapukkal vágva; a szerkesztő alján a 28 gyári preset sávja.",
    bundle: "PitchLab_Lagrange6_Balanced_R45.vst3",
    platform: "Linux x64 VST3",
  },
  r44: {
    num: 44,
    label: "R44",
    name: "A kórus-hangzás",
    tagline:
      "A chord rendszert újrarendeztük énekkarként: regiszterablak [−14,+16] st, szekciós duplázás 8–40 ms Haas-csíókkal — a recept a teljes színpadkép.",
    bundle: "PitchLab_Lagrange6_Balanced_R44.vst3",
    platform: "Linux x64 VST3",
  },
  r43w: {
    num: 43,
    label: "R43-W",
    name: "R43 Windows x64 build",
    tagline:
      "Az R43 teljes felülete Windowsra kereszt-fordítva: valódi PE32+, a Linux-ikertől gépikóddal ellenőrzött apró távolságra.",
    bundle: "PitchLab_Lagrange6_Balanced_R43.vst3",
    platform: "Windows x64 PE32+ VST3 + PDB",
  },
  r43: {
    num: 43,
    label: "R43",
    name: "Chord dynamics",
    tagline:
      "A Shepard-glide, a seedelt drift és a per-voice pan — a chord-réteg mozgó dinamikája, tisztán pin-elt konstans-aritmetikával.",
    bundle: "PitchLab_Lagrange6_Balanced_R43.vst3",
    platform: "Linux x64 VST3",
  },
  r42: {
    num: 42,
    label: "R42",
    name: "Chord architecture",
    tagline:
      "A 16 hangos kapacitás, az R-gomb (minden nyomás új determinisztikus chordot ad) és az első 18 presetes pack.",
    bundle: "PitchLab_Lagrange6_Balanced_R42.vst3",
    platform: "Linux x64 VST3",
  },
  r41: {
    num: 41,
    label: "R41",
    name: "Mély harmonikusok",
    tagline:
      "Az E3-plafon törvénye: a harmonikus bank sosem termel a mély sáv fölé — a középtartományi zúgás konstrukció szerint lehetetlen.",
    bundle: "PitchLab_Lagrange6_Balanced_R41.vst3",
    platform: "Linux x64 VST3",
  },
  r40: {
    num: 40,
    label: "R40",
    name: "Verzionált nevek",
    tagline:
      "Minden kör a plugin identitásába írja magát: kör-tagolt név, bundle-mappa és FUID — a régi buildek sosem írnak felül egy újat.",
    bundle: "PitchLab_Lagrange6_Balanced_R40.vst3",
    platform: "Linux x64 VST3 (a Windows-ikret a CI építette — helyben nem volt Zig toolchain)",
  },
  r38: {
    num: 38,
    label: "R38",
    name: "Valós anyagos harmonikus-javítás + szóló",
    tagline:
      "A pitch-stabilizátor (medián-gyűrű + holt-sáv) és a szóló-törvény: a SUB és a harmonikus generátor külön, önállóan meghallgatható.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 VST3 (a Windows-iker abban a körben elnapolták — nem volt Zig toolchain)",
  },
  r37: {
    num: 37,
    label: "R37",
    name: "Headroom-safety + státuszsor + felvétel",
    tagline:
      "A hozzáadott rétegek auto-headroomja (tiszta anyagon bit-azonos), az editor élő f0 státuszsora és a WAV-felvétel.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 + Windows x64 VST3 + PDB",
  },
  r36: {
    num: 36,
    label: "R36",
    name: "Audit + belehallgatás",
    tagline:
      "A low end szakasz öt mért hibájának javítása — és a böngészős belehallgatási felület megszületése.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 + Windows x64 VST3 + PDB",
  },
  r35: {
    num: 35,
    label: "R35",
    name: "Low end szakasz (sub + basszus-harmonikusok)",
    tagline:
      "A lánc végére a pitch-követett sub-szinusz és harmonikus bank, a meglévő R31 telemetriára hajtva — nulla új analízis a golden path-on.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 + Windows x64 VST3 + PDB",
  },
  r34: {
    num: 34,
    label: "R34",
    name: "Sztereó szélesség",
    tagline:
      "A lánc végén korreláció-adaptív, energiamegőrző width-szakasz: 0 = bit-pontos monó, 1 = változatlan (bit-semleges default).",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 + Windows x64 VST3 + PDB",
  },
  r33: {
    num: 33,
    label: "R33",
    name: "Minimális szerkesztő",
    tagline:
      "A wrapper első GUI felülete: fix 784 széles, szoftveresen renderelt editor — minden paraméter elérhető, élő telemetriával.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x64 + Windows x64 VST3 + PDB",
  },
  r32: {
    num: 32,
    label: "R32",
    name: "Windows x64 build",
    tagline:
      "Az R31 demó Windows-portja, a R24-W kereszt-módszerrel — gépikóddal ellenőrzött iker (ymm=275).",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Windows x64 PE32+ VST3 + PDB",
  },
  r31: {
    num: 31,
    label: "R31",
    name: "Telemetri- & latency-truth demó",
    tagline:
      "Az m02 telemetria-szemantika (ids 7..13) a vendor-felületen, blokk-sebességű pollerrel és latency-truth értesítéssel.",
    bundle: "PitchLab_Lagrange6_Balanced.vst3",
    platform: "Linux x86-64 VST3",
  },
  r30: {
    num: 30,
    label: "R30",
    name: "Végső UNK-lezárás",
    tagline:
      "Az utolsó két nyitott UNK számokkal zárva — a R26–R29 UNK-ledger teljesen feloldva.",
  },
  r29: {
    num: 29,
    label: "R29",
    name: "Host COM-felület + non-immediate census",
    tagline:
      "A U-2 COM-vadászat végrehajtva az utolsó ugrásig; az U-3 immediate-felület mind a négy diszpatch-slot alakban kimerítve.",
  },
  r28: {
    num: 28,
    label: "R28",
    name: "Esemény/lekérdezés protokoll + paramétergraf",
    tagline:
      "Az eseményrendszer újraosztályozva (a router = riportfa-megfigyelő); az m02 teljes dekódolása, a userscale lezárva.",
  },
  r27: {
    num: 27,
    label: "R27",
    name: "Maradék UNK-lezárás",
    tagline:
      "Az élő pan-törvény, a mix-audio kadencia, a softclip — a statikus kép utolsó hézagai számokkal lezárva.",
  },
  r26: {
    num: 26,
    label: "R26",
    name: "Teljes statikus rekonstrukció",
    tagline:
      "Az eredeti bináris legmélyebb statikus auditja: a rekordgyűrű feloldva, a kernel-generátor eliminációk rögzítve.",
  },
  r24: {
    num: 24,
    label: "R24",
    name: "SIMD olvasó-kernel",
    tagline:
      "A pitch-motor olvasó-kernelje AVX2/FMA-ra emelve; a benchmark-mátrix teljes feltérképezése (a 42-es kör forrása).",
  },
  r23: {
    num: 23,
    label: "R23",
    name: "YIN-kutatás + döntési rekord",
    tagline:
      "A kanonikus YIN referencia és a minimum-pitch kutatás — a záró eredménycsomag, 16 dokumentummal.",
  },
  r22: {
    num: 22,
    label: "R22",
    name: "RE-evidence archívum",
    tagline: "Az R23 kiinduló alapvonal bizonyítékarchívuma (638 fájl).",
  },
  r21: {
    num: 21,
    label: "R21",
    name: "Alapvonal-archívum",
    tagline: "A teljes R21 kutatási fa (633 fájl) — a reverse engineering alapvonal.",
  },
};
