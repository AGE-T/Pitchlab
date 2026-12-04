"use client";

import { useMemo, useState, useEffect } from "react";
import ReactMarkdown from "react-markdown";
import remarkGfm from "remark-gfm";
import { Check, Copy, Download, FileArchive } from "lucide-react";
import { Badge } from "@/components/ui/badge";
import { Button } from "@/components/ui/button";
import { Card, CardContent } from "@/components/ui/card";
import { ScrollArea } from "@/components/ui/scroll-area";
import { cn } from "@/lib/utils";

type Heading = { id: string; text: string; level: number };

type Delivery = {
  fileName: string;
  url: string;
  sizeBytes: number;
  sha256: string | null;
};

function formatBytes(bytes: number): string {
  if (bytes >= 1024 * 1024) {
    return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  }
  if (bytes >= 1024) {
    return `${(bytes / 1024).toFixed(1)} kB`;
  }
  return `${bytes} B`;
}

function extractHeadings(markdown: string): Heading[] {
  const headings: Heading[] = [];
  const seen = new Map<string, number>();
  for (const line of markdown.split("\n")) {
    const m = /^(#{1,3})\s+(.+)$/.exec(line.trim());
    if (!m) continue;
    const text = m[2].replace(/[*`]/g, "").trim();
    let id = text
      .toLowerCase()
      .replace(/[^a-z0-9]+/g, "-")
      .replace(/(^-|-$)/g, "");
    const count = seen.get(id) ?? 0;
    seen.set(id, count + 1);
    if (count > 0) id = `${id}-${count}`;
    headings.push({ id, text, level: m[1].length });
  }
  return headings;
}

function slugify(text: string): string {
  return text
    .toLowerCase()
    .replace(/[*`]/g, "")
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/(^-|-$)/g, "");
}

function childText(node: React.ReactNode): string {
  if (node == null || typeof node === "boolean") return "";
  if (typeof node === "string" || typeof node === "number") return String(node);
  if (Array.isArray(node)) return node.map(childText).join("");
  if (typeof node === "object" && "props" in node) {
    return childText((node as { props?: { children?: React.ReactNode } }).props?.children);
  }
  return "";
}

const META = [
  { label: "Kör", value: "Round 40 · VERZIONÁLT NEVEK — a kör-tagolt plugin-identitás, a felhasználó kérésére („szeretném, ha bevezetnénk egy vst verziózást a névbe… mindig felül kell írjam a régit… nem tudom őket összehasonlítani”) · a gyökérok: a plugin VST3-identitása KÖR-FÜGGETLEN volt — ugyanaz a bundle-mappa (minden új kör FELÜLÍRTA az előzőt), ugyanaz a gyári megjelenítési név (a host listája nem tud két kört megkülönböztetni), és ugyanaz a processor CLASS FUID (aminek a host a plugint azonosítja — két azonos FUID-os build SOSEM létezhet két külön pluginként; a mappa kézi átnevezése semmit sem változtat a host listáján) · A TÖRVÉNY: minden leszállított kör mostantól AZ IDENTITÁS RÉSZE, egyetlen helyről pecsételve (OCTAVOX_BUILD_TAG_STR a build-konfigurációs fejlécben; a CMake a fejlécből olvassa): a név hordozza a taget („PitchLab Harmonizer Lagrange6 Balanced R40”), a bundle PitchLab_Lagrange6_Balanced_R40.vst3 (semmi sem íródik felül), és a class FUID-ok KÖRÖNKÉNT MINTÁLTAK (tools/mint_round_fuids.sh — az R21-es determinisztikus sha256-törvény, bájt-pontosan reprodukálva, mind a KILENC variánsra) · a state blob 'OVR1' v5 kör-FÜGGETLEN (bájt-azonos a körök közt, bizonyítva), a DSP-core (16.6.0) és az 50-paraméteres felület VÁLTOZATLAN — plugin-identitás 1.2.0 → 1.3.0" },
  { label: "A koegzisztencia bizonyítéka", value: "az r40 koegzisztencia-szonda a KÉT VALÓDI leszállított bundle-t (R38 + R40) EGY FOLYAMATBAN tölti be — pontosan az a helyzet, mint amikor a host plug-in mappájában mindkét kör ott van: mindkét gyár a SAJÁT osztályával válaszol (R40: 2463B082…, R38: 6F4E6258… — két külön plugin a hostnak) · a nevek PONTOSAN a kör-taggel térnek el · azonos 50-paraméteres felület · lockstep hang −5 st-el: 144 000/144 000 minta BIT-AZONOS (a kör az identitást változtatta, nem a hangot) · a state blobok BÁJT-AZONOSAK ('OVR1' v5, 552 bájt) és KERESZT-RESTOROLHATÓK (a régi kör szessziója mindkét motort azonosan hajtja) — az A/B összehasonlítás mostantól a hoston belül, két sávon valóban lehetséges" },
  { label: "F7b — a 0 dBFS túllépés (JAVÍTVA)", value: "shape=1-nél a bank legrosszabb esetű csúcsa a key-band burkoló ~2.2-szerese — forró anyagon a HOZZÁADOTT rétegek a szakasz kimenetét a 0 dBFS fölé tolták (a kiszállított 16.5.1-en mérve: 2.9765 lecsengő csúcs = +9.47 dBFS), és a HOST DAC/limiter szakaszán KEMÉNYEN KATTANT · a javítás: HIBRID auto-headroom törvény CSAK a hozzáadott rétegeken (a pass-through SOHA nem érinthető) — a mintapontnyi EGYSÉG-SZÜKSÉGLET, hiányának MIN-TARTÁSA mint sima cél (azonnali felvétel, 150 ms elengedés; le 10 ms / fel 300 ms), és egy mintapontos maradék-megfogó · a beavatkozás PONTOSAN akkor történik, amikor a tényleges összeg a plafon fölé menne — az első tervet (burkolő-párt) a SAJÁT transzparencia-kapunk utasította el (0.84 csúcsú anyagon 0.63-ra vett vissza — a nem-egyidejű burkolő-csúcsok nem jelcsúcsok) · clip-mentes anyagon a gain PONTOSAN 1.0 marad (a szorzás kihagyódik) — a kiszállított 16.5.1 források ellen BÁJT-AZONOS bizonyítva (0/48000 eltérő minta, 4/4 konfiguráció, a cross-version szonda)" },
  { label: "F7a — a láthatatlan ablak (JAVÍTVA)", value: "a generálási ablakokon kívüli anyagon a szakaszok HELYESEN nem csinálnak semmit — de a pluginből ez nem látszott (az R36 audit szavával: „the user cannot SEE that from the plugin”) · a javítás: a Low End panel alján új STATUS sor — élő f0 (ugyanaz az id-7 törvény-érték, amit a szakasz fogyaszt), a konfidencia REFERENCIA (id 11, szándékosan DIM — az állapot-súlyt hordozza, nem a szakág nyers kapu-bemenetét), és a SUB/HARM tartomány-ablak indikátorok (zöld az ablakon belül / piros az okkal / halvány kikapcsolva) — a „miért nem történik semmi” láthatóvá téve · a UI suite új low_end_status esete valódi 110 Hz-szineszel hajtja a processzort és a sáv pixel-szemantikáját ellenőrzi (12 → 13 case; a golden keret tudatosan re-pin-elve, geometria nem mozdult)" },
  { label: "A felvétel — WAV export", value: "az R36 belehallgató felület FELVÉTEL útvonalat kapott: egy párhuzamos tap a worklet kimenetén (pontosan a hallott jel, DSP után) · 120 s plafon a hangvisszahívásban (háttér-fül throttle-biztos), 0.25 s minimum · kliensoldali 16 bites sztereó WAV kódoló (44 bájtos RIFF fejléc, ctx.sampleRate, clamp + kerekítés) időbélyeges letöltéssel — a Play/Stop mellett, élő idő-kijelzős badge-ekkel" },
  { label: "Ellenőrzés", value: "core 147/147 Release (26.2 s) ÉS 147/147 ASan/UBSan (143.3 s) — minden pin-elt érték VÁLTOZATLAN (a négy r15 hash, minden r35–r38 kapu) · wrapper 22 → 23/23 (az új identity_round_tag_r40 eset: a tag-törvény, a név-törvény, a bundle-törvény, a side-by-side törvény — az FUID-ok KÜLÖNBÖZNEK a nyugdíjazott lineage-értékektől — és a verzió-kar) · modul-integráció 19/19 a kiszállított .so-n (valódi dlopen + gyár + interfész-szerződés) · ui 13/13 Xvfb alatt (a golden keret tudatosan re-pin-elve: 0x6ea5817f05d2f2a9 → 0x9574cf7dcb479c22 — a szerkesztő fejlécének variáns-címkéje a „… Balanced R40”) · validator 47/47 · Linux gépikód-rekord AZONOS számlálókkal az R35–R38 ikrekkel (ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1) · a moduleinfo.json a teljes új identitást hordozza" },
];

export function ReportViewer({
  markdown,
  delivery,
  audition,
}: {
  markdown: string;
  delivery?: Delivery[] | null;
  audition?: React.ReactNode;
}) {
  const headings = useMemo(() => extractHeadings(markdown), [markdown]);
  const [activeId, setActiveId] = useState<string>("");
  const [shaCopied, setShaCopied] = useState<string | null>(null);

  const copySha = async (entry: Delivery) => {
    if (!entry.sha256) return;
    try {
      await navigator.clipboard.writeText(entry.sha256);
      setShaCopied(entry.fileName);
      window.setTimeout(() => setShaCopied(null), 2000);
    } catch {
      /* clipboard unavailable — the hash remains selectable/copyable manually */
    }
  };

  useEffect(() => {
    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          if (entry.isIntersecting) {
            setActiveId(entry.target.id);
            break;
          }
        }
      },
      { rootMargin: "-20% 0px -70% 0px" }
    );
    for (const h of headings) {
      const el = document.getElementById(h.id);
      if (el) observer.observe(el);
    }
    return () => observer.disconnect();
  }, [headings]);

  return (
    <div className="flex min-h-screen flex-col bg-background text-foreground">
      <header className="sticky top-0 z-20 border-b bg-background/95 backdrop-blur supports-[backdrop-filter]:bg-background/80">
        <div className="mx-auto w-full max-w-6xl px-4 py-4 sm:px-6">
          <div className="flex flex-wrap items-center gap-3">
            <div className="flex-1 min-w-0">
              <h1 className="truncate text-lg font-semibold tracking-tight sm:text-xl">
                Octavox Research — 40. kör
              </h1>
              <p className="line-clamp-2 text-xs text-muted-foreground sm:text-sm sm:line-clamp-none">
                A 40. kör — VERZIONÁLT NEVEK: a kör-tagolt plugin-identitás, a felhasználó kérésére („mindig felül kell írjam a régit és a vst sem jelenik meg ugyanazzal a névvel, nem tudom őket összehasonlítani”). A gyökérok NEM a fájl-nevekben volt: a plugin VST3-identitása kör-FÜGGETLEN volt — a host a plugint a processor CLASS FUID alapján azonosítja (sosem a mappa vagy a megjelenítési név alapján), és két azonos FUID-os build sosem létezhet két külön pluginként · A TÖRVÉNY: minden leszállított kör az identitás része, egyetlen helyről pecsételve (OCTAVOX_BUILD_TAG_STR a fejlécben — a CMake is onnan olvassa): a megjelenítési név „PitchLab Harmonizer Lagrange6 Balanced R40”, a bundle PitchLab_Lagrange6_Balanced_R40.vst3 (semmi sem íródik felül), és a class FUID-ok KÖRÖNKÉNT determinisztikusan mintáltak (tools/mint_round_fuids.sh — az R21-es sha256-törvény mind a kilenc variánsra) · a state blob kör-FÜGGETLEN (bájt-azonos, kereszt-restorolható), a DSP és az 50-paraméteres felület változatlan (core 16.6.0, identitás 1.3.0) · A BIZONYÍTÉK: a koegzisztencia-szonda a R38-as ÉS a R40-es bundle-t EGY FOLYAMATBAN tölti be — különböző FUID-ok, pontosan a taggel eltérő nevek, BIT-AZONOS lockstep hang (144 000/144 000 minta: a kör az identitást változtatta, nem a hangot), bájt-azonos state blobok · wrapper 22 → 23, golden re-pin 0x9574cf7dcb479c22, minden régi pin-érték változatlan · Eventide Octavox RE statikus reverzibilis projekt
              </p>
            </div>
            <Badge
              className="bg-emerald-600 hover:bg-emerald-600 dark:bg-emerald-500 dark:hover:bg-emerald-500"
              variant="default"
            >
              ROUND 40 · KÉSZ
            </Badge>
          </div>
        </div>
      </header>

      <main className="mx-auto w-full max-w-6xl flex-1 px-4 py-6 sm:px-6 sm:py-10">
        {/* R37: a kör összefoglaló meta-tábla KILÉPETT a sticky fejlécből — a
            hosszabb R37 szövegekkel a fejléc 633 px-re nőtt és a viewport
            jelentős részét lefedte (a böngészős ellenőrzésen a Play gomb
            kattintási pontját is fedte). A sticky fejléc most csak a
            cím-sort hordozza; a meta-tábla itt, a tartalom tetején él. */}
        <section
          className="mb-6 flex flex-col gap-2"
          aria-label="Kör összefoglaló adatok"
        >
          {META.map((m) => (
            <Badge
              key={m.label}
              variant="outline"
              className="h-auto whitespace-normal break-words text-left text-[11px] font-normal leading-relaxed"
            >
              <span className="text-muted-foreground">{m.label}:</span>&nbsp;{m.value}
            </Badge>
          ))}
        </section>
        {audition}
        {delivery && delivery.length > 0 ? (
          delivery.map((entry, di) => (
          <Card key={entry.fileName} className={di === 0 ? "mb-6 border-emerald-600/40 bg-emerald-600/[0.04] dark:border-emerald-500/40 dark:bg-emerald-500/[0.06]" : "mb-6 border-primary/30"}>
            <CardContent className="p-4 sm:p-6">
              <div className="flex flex-col gap-4 sm:flex-row sm:items-start sm:justify-between">
                <div className="min-w-0 flex-1">
                  <div className="flex items-center gap-2">
                    <FileArchive
                      className="size-5 shrink-0 text-emerald-600 dark:text-emerald-500"
                      aria-hidden="true"
                    />
                    <h2 className="text-base font-semibold tracking-tight">
                      {di === 0 ? "R40 verzionált nevek — letöltés (az aktuális kör buildje: Linux, a KÖR-TAGOLT identitással — side-by-side A/B a korábbi körökkel)" : di === 1 ? "R38 valós anyagos harmonikus-javítás + szóló — letöltés (az aktuális kör buildje: Linux, a STABILIZÁLT generátorokkal és a SOLO móddal)" : di === 2 ? "R37 headroom-safety + status sor + felvétel — letöltés (az előző kör buildje: Linux + Windows)" : di === 3 ? "R36 audit + belehallgatás — letöltés (a javított generátorok, a safety nélkül)" : di === 4 ? "R35 low end szakasz (sub + basszus-harmonikusok) — letöltés (az audit ELŐTTI build — összehasonlási alap)" : di === 5 ? "R34.1 sztereo szélesség + voices-stepper hotfix — letöltés" : di === 6 ? "R33 minimalista szerkesztő — letöltés" : di === 7 ? "R32 Windows x64 demó — letöltés" : di === 8 ? "R31 Linux demó VST3 — letöltés" : di === 9 ? "R23 eredménycsomag — letöltés (az utolsó archivált kör)" : di === 10 ? "R22-baseline archívum — letöltés" : "Helyreállított R21-alapvonal — letöltés"}
                    </h2>
                  </div>
                  <p className="mt-1.5 max-w-2xl text-xs leading-relaxed text-muted-foreground sm:text-sm">
                    {di === 0
                      ? "A 40. kör buildje: a PitchLab Harmonizer Linux x64 natív build — AZ ELSŐ KÖR-TAGOLT IDENTITÁSSAL: a bundle neve PitchLab_Lagrange6_Balanced_R40.vst3 (a régi build mellé csomagolva SEMMI SEM ÍRÓDIK FELÜL), a host plug-in listájában „PitchLab Harmonizer Lagrange6 Balanced R40” néven jelenik meg, és a processor class FUID is körönként determinisztikusan mintált ({2463B082-…}) — a host ugyanis a plugint a CLASS FUID alapján azonosítja, nem a mappa vagy a név alapján, ezért két kör CSAK különböző FUID-dal létezhet két külön pluginként (eddig ezért nem lehetett összehasonlítani: a régi bundle mappájának átnevezése semmit sem változtatott a host listáján). A KOEGZISZTENCIA-SZONDA (a csomagban a forrással + kimenettel) a R38-as ÉS a R40-es bundle-t EGY FOLYAMATBAN tölti be: mindkét gyár a saját osztályával válaszol, a nevek pontosan a kör-taggel térnek el, a lockstep hang BIT-AZONOS (144 000/144 000 minta — a kör az identitást változtatta, nem a hangot), a state blobok bájt-azonosok ('OVR1' v5, 552 bájt) és a régi kör szessziója az új körbe restorolva azonosan hajtja a motort. A DSP (16.6.0) és az 50-paraméteres felület változatlan; plugin-identitás 1.2.0 → 1.3.0; a szerkesztő fejléce „… Balanced R40” címkét visel (golden re-pin 0x9574cf7dcb479c22). A HASZNÁLAT: csomagold ki a régi bundle mellé, rescan — MINDKÉT kör külön pluginként megjelenik, két sávon A/B összehasonlítható. ŐSZINTE MEGJEGYZÉS: a Windows PE-ikert a CI építi (itt Zig nincs); a régi körök törölhetők, csak az őket hivatkozó insertekkel együtt tűnnek el."
                      : di === 1
                      ? "A 38. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) Linux x64 natív build — a STABILIZÁLT LOW END SZAKASZZAL (16.6.0): a felhasználó által jelentett „furcsa középtartományos zaj” gyökérokát a VALÓDI motor-detektor adatfolyamán mérte és reprodukálta az r38 flicker-szonda (polifon basszuson a nyers becslés 66/76/139 Hz között villog; a 16.5.1 lineáris EMA-ja köztes hangokra átlagolta + FM-kenődést kent a vonalakra, a re-lock SNAP pedig az épp aktuális jelölthez ugrott). A javítás HÁROM törvény: (1) a HANGMAGASSÁG-STABILIZÁTOR — 7-elemű gördülő medián-gyűrű a nyers becslésekből, medián-alapú re-lock seed, 20 centes deadband 60 cent/s creep-pel (a statikus hiba konvergál), 2500 cent/s LOG-tartományú slew, cél-stabilitási fagyasztás (a váltakozó cél sosem mozgatja a generátort), és sávon-túli ugrásnál 30 ms megerősítés után azonnali adoptálás — a mért eredmény: S3-mix comb-koherencia 0.586 → 0.962, a fésű-f0 vándorlása 11.12 → 1.26 Hz; a 60/90 váltakozó flip a köztes 75 Hz helyett a TÉNYLEGES 60.0 Hz-en tart; (2) a RÉTEG AM-SIMÍTÓ — a generált rétegek a kulcs-burkoló 15 ms one-pole másolatán lovagolnak (a hiányzó-alaphang sávban az AM-áthallás −40.9 → −51.8 dB); (3) a SZÓLÓ TÖRVÉNY — „Low End Solo” paraméter (id 49: 0=ki, 1=csak sub, 2=csak harmonikusok, 3=mindkét réteg): a nyers jel a 5 ms kapu-ramp törvénnyel PONTOSAN nullára fade-el, a szólózott-réteg kapuja zár — a state blob v5 (a v1–v4 szessziók betölthetők, a szóló bit-semleges 0 default). A szerkesztő Low End paneljén SOLO-ciklus kapcsoló (a golden keret tudatosan re-pin-elve), a webes belehallgatás új „Rétegek” módot és stabilizált-f0 telemetriát kapott. A suite 143 → 147 case (négy r38 kapu), MINDEN régi pin-érték változatlan; a mátrix: core 147/147 Release ÉS ASan/UBSan, wrapper 22/22, modul 19/19, ui 13/13, validator 47/47. A csomagban: a Linux .vst3 bundle, README, az R38 riport, az ellenőrzési naplók, a szonda before/after kimenetei és forrása, és az új screenshotok. ŐSZINTE MEGJEGYZÉS: a Windows PE-iker ebben a környezetben nem újraépíthető (a Zig eszközlánc hiányzik) — a Linux bundle száll, a Windows-újraépítés elhalasztva (a riportban dokumentálva)."
                      : di === 2
                      ? "A 37. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — a MEGERŐSÍTETT LOW END SZAKASZZAL (16.5.2): az R36 audit F7b megfigyelése javítássá lépett elő — a HOZZÁADOTT rétegek (sub + harmonikus bank) mostantól HIBRID auto-headroom törvényt hordoznak (a mintapontnyi egység-szükséglet, hiányának min-tartása mint sima cél le 10 ms / fel 300 ms, és egy mintapontos maradék-megfogó), így a szakasz kimenete SOHA nem lépi túl a 0 dBFS-t a rétegek miatt (mérve: a 16.5.1 2.9765 csúcsa → pontosan 1.000000) — miközben a pass-through-t SOHA nem érinti, és clip-mentes anyagon a gain PONTOSAN 1.0 marad (a szorzás kihagyódik — a kiszállított 16.5.1 források ellen 0/48000 eltérő minta, 4/4 konfiguráció). A szerkesztő Low End paneljén új STATUS sor: élő f0, konfidencia-referencia és a SUB/HARM tartomány-ablak indikátorok. A suite 141 → 143 case (r37_headroom_safety + r37_safety_transparent), MINDEN régi pin-érték változatlan; ui 12 → 13 (low_end_status), a golden keret tudatosan re-pin-elve. A csomagban: mindkét .vst3 bundle + PDB, README, az R37 riport, az ellenőrzési naplók, a cross-version szonda kimenete és forrása, és az új screenshotok."
                      : di === 3
                      ? "A 36. kör buildje (az előző kör leszállítása — a mostani e buildet erősíti meg): a PitchLab Harmonizer mindkét platformon a JAVÍTOTT LOW END SZAKASZZAL (16.5.1): az audit mind az öt javításával (az ELŐRE forgó Goertzel-rotáció; a kapuk leülepedéséig halasztott újravetés; a nyers-mid Goertzel-history; a 25 ms hangmagasság-simítás re-lock SNAP-pal; ÉS a FLYWHEEL — a generátorok sosem állnak meg egy mintában). A bit-semleges default megmaradt — a négy r15 referencia-hash érintetlen; a suite 138 → 141 case (3 új r36 kapu). A csomagban: mindkét .vst3 bundle + PDB, README, a teljes R36 AUDIT riport, a naplók, a szonda-kimenetek és a screenshotok."
                      : di === 4
                      ? "Az R35 build (a 35. kör leszállítása — az audit ELŐTTI build, összehasonlási alapként megőrizve): a lánvégén LOW END szakasz — SUB (hangmagasság-követett szub-oktáv szinusz) + HARMONIKUSOK (a hiányzó-alaphang bank) + LOW DUCK — az R31 telemetria meghajtásával, bit-semleges defaulttal, state blob v4-gyel és a LOW END paneles szerkesztővel (784×520). A 36. kör auditja és a 37. kör megerősítése e build generátorit javította. A csomagban: mindkét .vst3 bundle + PDB, README, az R35 riport ÉS a teljes kutatási rekord, a naplók és a screenshotok."
                      : di === 5
                      ? "A 34. kör buildje (R34.1 — a voices-stepper hotfixszel): a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — az ÚJ LÁNC VÉGI SZTEREO WIDTH-SZAKASZSZAL: a \"Stereo Width\" paraméter (id 38, [0,1]) a DSP-lánc legvégén szabályozza a sztereó képet, teljesen monóra összehúzható, ÉS a hang energiáját korrekció-adaptívan megtartja (dual-mono: exakt egység; korrelálatlan: +3 dB; ellentétes fázis: őszinte +6 dB clamp). A default (width=1) BIT-SEMLEGES — az r15acc determinizmus-hash változatlan, a 115 régi core-teszt érintetlen. R34.1 HOTFIX: a jelentett voices-stepper hiba (a gyors azonos-pontos \"+\",\"+\" párt a dupla-kattintás-detektor resetként nyelte el — \"néha nem reagál, néha 1-re áll vissza\") gyökeresen javítva: a diszkrét vezérlők minden kattintásra lépnek/flipelnek, új azonos-pontos regressziós pinekkel pin-elve; a golden render hash változatlan. A csomagban: mindkét .vst3 bundle + PDB, README, az R34 riport (a §7 hotfix-addendummal) ÉS a teljes kutatási rekord (opcióterep A–F + a döntés + a korrekciós jegyzet), az R34.1 ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-képen a WIDTH csúszka 60%-on)."
                      : di === 6
                      ? "A 33. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0, a rögzített R32 pipeline) — az új MINIMALISTA SZERKESZTŐVEL: fix 784×416 szoftveresen renderelt IPlugView, mind a 38 paraméter elérhető a kvantált rácson (dupla-kattintás = gyári alapérték), az R31 vendor-telemetria élő panelje (hangonkénti Hz / cent / konfidencia / glide-arány + dirty-bit LED-ek). Nincs VSTGUI és nincs font-stack: beágyazott 5×7 bitmap-font, core Xlib (Linux) / user32+gdi32 (Windows). A kör korona-vizsgálata az X11 PIXEL-IDENTITÁS: a szerveroldali ablak pixelei bit-azonosak a renderer pufferével valódi X-szerveren; a golden render pin (FNV-1a 0x0f80c7f43a8358ad) a layoutot, a fontot és a palettát rögzíti. A csomagban: mindkét .vst3 bundle + PDB, telepítő- és host-szerzői README, az R33 riport, a teljes ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-preset kép élő telemetriát mutat — nem mock-up, a renderer saját kimenete)."
                      : di === 7
                      ? "A 32. kör Windows buildje — az előző kör leszállítása: a PitchLab Harmonizer Windows x64 PE32+ modulja az R31 telemetriával és a gépikód-ellenőrzött SIMD réteggel (ymm=275). Részletek az R32 riportban. a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 statikus audit leleteivel — m02-stílusú hangmagasság-telemetria (id 7..13: cent C4-től −65535 szeninellel, frekvenciaarány, Q23 n/(n+8), sqrt(frac·(1−2⁻²³)) grain-fázis, konfidencia, kapuzott ∓cent ikrek), hangonkénti blokk-sebességű poller atomic dirty-bit fanout-tal (bit = hang*8 + (id−7), 56 élő bit), vendor-interfész (IPitchTelemetry, IID D1A60F31-…) a queryInterface-n át — a 38 paraméteres automatizálási felület és a state blob byte-ra fagyva —, és a latencia-igazság értesítés (restartComponent(kLatencyChanged) pontosan a változáskor). A csomagban: a .vst3 bundle, telepítő- és host-szerzői README az interfész-specifikációval, az R31 riport és az ellenőrzési naplók."
                      : di === 8
                      ? "A 31. kör demó buildje — az előző kör leszállítása: a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 audit leleteivel, az IPitchTelemetry vendor-interfésszel és a latencia-igazság értesítéssel. Részletek az R31 riportban. 16 dokumentum (forrás-összehasonlítás, kanonikus matematikai levezetés, ablak/lag/latencia tanulmány, variáns-taxonómia, decimáló szűrő tanulmány, confidence/voicing tanulmány, Step-6 valós idejű tanulmány, benchmark protokoll és eredmények, döntési rekord), a kanonikus YIN referencia implementáció (12/12 — FFT-gyorsítás ekvivalenciája 3.7e-9 relatív hibán belül bizonyítva), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix (a motor Decimated módja: 0.02 cent medián, 361 ns/minta síkban 44.1–192 kHz-ig), a független Pitch Control Layer (290/290 elfogadási teszt — lock/hold/outlier/oktáv/jitter/glissando/recovery), az R22 mérési harnes mind a nyolc §27 javítása (58 hamis 2000 Hz-es határcella eltávolítva, a verdiktumok 141/18/31/170 null eltéréssel reprodukálva), és a négy felhasználói tünet gyökérok-vizsgálata: a NaN/Inf propagáció reprodukálva ÉS javítva (rögzített motor-delta), a kattogás-mechanizmus megmérve (spacing-commit ugrások mozgás+jitter alatt — a default 8 ms crossfade véd), a dual-mono sztereó bit-exakt a natív ÉS a valódi VST3-modul szintjén (12/12), a build-különbségek 3.8–58× CPU-n mérve."
                      : di === 9
                      ? "A 23. kör teljes kutatási csomagja: 16 dokumentum, a kanonikus YIN referencia (12/12), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix, a független Pitch Control Layer (290/290) és a négy felhasználói tünet gyökérok-vizsgálata. Részletek az R23 riportban."
                      : di === 10
                      ? "A 22. kör leszállított bizonyítékarchívuma — az R23 kiinduló alapvonala (SHA-256 782e7ab8…, újraellenőrizve). Tartalmazza a Minimum Pitch jelútvonal teljes 8 szintű láncolatát, az egységesített spacing-kaput, a 360 cellás mátrixot és a 100/100 alapvonál-tesztcsomagot — minden, amire az R23 épült."
                      : "A 21. kör bizonyítékarchívuma — a teljes R21 kutatási fa (633 fájl: natív forrás, dokumentumok, PoC-mérések és a háromvariáns Windows-kiadás validációs láncolata: Lagrange6 / ObsKernel6 / Lagrange6+ObsKernel6). A körök közti bináris-azonosság és visszamenőleges alapvonal-ellenőrzés céljából őrizzük meg."}
                  </p>
                  <div className="mt-3 flex flex-wrap gap-2">
                    <Badge variant="outline" className="max-w-full truncate font-mono text-[11px]">
                      {entry.fileName}
                    </Badge>
                    <Badge variant="outline" className="text-[11px]">
                      {formatBytes(entry.sizeBytes)}
                    </Badge>
                    <Badge variant="outline" className="h-auto max-w-full whitespace-normal text-left text-[11px] font-normal leading-relaxed">
                      {di === 0 ? "Linux x64 VST3 · PitchLab_Lagrange6_Balanced_R40.vst3 (a kör-tagolt identitás: semmi sem íródik felül) · core 147/147 (változatlan) · wrapper 22 → 23 (+identity_round_tag_r40) · koegzisztencia-szonda: MINDEN TÖRVÉNY ÁLL · lockstep 144 000/144 000 bit-azonos" : di === 1 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 143/143 (+2 új r37 kapu, minden régi pin változatlan) · a HOT csúcs 2.9765 → pontosan 1.000000 · clip-mentes: 0/48000 eltérő minta a 16.5.1 ellen · ui 13/13 (+low_end_status) · STATUS sor a szerkesztőben" : di === 2 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 141/141 (+3 új r36 kapu) · a 2 kritikus + 3 mérsékelt javítás · 19.6× → 1.0× dip-lépés · fázis-törvény 0.024°-ra pin-elve" : di === 3 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 138/138 (+12 új r35 kapu) · ui 12/12 · modul 19/19 · 25.6× sub-tisztaság · 95× anti-IMD" : di === 4 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 126/126 · ui 11/11 (+same-spot pinek) · modul 18/18 · +0.013 dB energia · R34.1 hotfix" : di === 5 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · pixel-identitás bizonyíték · ui 11/11 · iker 115/115" : di === 6 ? "Windows x64 PE32+ VST3 + PDB · gépikód-ellenőrzött (ymm=275) · iker 115/115" : di === 7 ? "Linux x86-64 VST3 · validator 47/47 · modul 16/16" : di === 8 ? "93 fájl · 16 dokumentum · friss cmake-build 100/100" : di === 9 ? "638 fájl · R23-alapvonal" : "632 fájl · alapvonal"}
                    </Badge>
                  </div>
                  {di === 0 ? (
                    <div className="mt-4 grid gap-4 sm:grid-cols-2">
                      <figure className="min-w-0">
                        <a href="/r40_editor_demo.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r40_editor_demo.png"
                            alt="A PitchLab szerkesztő demo-preset állapotban (R40 build): 4 aktív hang, élő telemetria, a LOW END panelen SUB és HARMONICS bekapcsolva — ÉS a fejléc jobb szélén a KÖR-TAGOLT variáns-címke: „PitchLab Harmonizer Lagrange6 Balanced R40” (a 40. kör látható változása) — a renderer valódi kimenete"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={520}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Demó-preset + ÉLŐ telemetria, a LOW END panelen SUB + HARMONICS bekapcsolva — a renderer valódi kimenete; a fejléc jobb szélén a kör-tagolt variáns-címke „… Balanced R40” (az R40 build saját renderelése — ez a keret van pin-elve a golden render tesztben)
                        </figcaption>
                      </figure>
                      <figure className="min-w-0">
                        <a href="/r40_editor_default.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r40_editor_default.png"
                            alt="A PitchLab szerkesztő R40 gyári alapértékeken: a LOW END panel mindkét szekciója KI (bit-semleges default), a fejléc variáns-címkéje „PitchLab Harmonizer Lagrange6 Balanced R40” — pontosan ez a keret van pin-elve a golden render tesztben (FNV-1a 0x9574cf7dcb479c22)"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={520}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Gyári alapérték felület (mindkét LOW END szekció KI = bit-semleges) — a tudatosan újra-pin-elt golden keret (FNV-1a 0x9574cf7dcb479c22)
                        </figcaption>
                      </figure>
                    </div>
                  ) : null}
                  {entry.sha256 ? (
                    <div className="mt-3 flex items-start gap-2">
                      <p className="min-w-0 flex-1 break-all font-mono text-[11px] leading-relaxed text-muted-foreground">
                        <span className="sr-only">A csomag SHA-256 ellenőrző összege: </span>
                        SHA-256: {entry.sha256}
                      </p>
                      <Button
                        type="button"
                        variant="ghost"
                        size="icon"
                        className="size-7 shrink-0"
                        onClick={() => copySha(entry)}
                        aria-label={
                          shaCopied === entry.fileName
                            ? "SHA-256 a vágólapon"
                            : "SHA-256 másolása a vágólapra"
                        }
                      >
                        {shaCopied === entry.fileName ? (
                          <Check className="size-3.5 text-emerald-600 dark:text-emerald-500" />
                        ) : (
                          <Copy className="size-3.5" />
                        )}
                      </Button>
                      <a
                        href={`${entry.url}.sha256`}
                        download
                        className="shrink-0 self-center whitespace-nowrap text-[11px] font-medium underline underline-offset-4 hover:text-foreground"
                      >
                        .sha256 fájl
                      </a>
                    </div>
                  ) : null}
                </div>
                <Button
                  asChild
                  size="lg"
                  className="bg-emerald-600 text-white shadow-xs hover:bg-emerald-700 dark:bg-emerald-500 dark:text-primary-foreground dark:hover:bg-emerald-600"
                >
                  <a href={entry.url} download>
                    <Download aria-hidden="true" />
                    Letöltés · ZIP
                  </a>
                </Button>
              </div>
            </CardContent>
          </Card>
          ))
        ) : null}
        <div className="flex gap-8">
          <aside className="hidden w-56 shrink-0 lg:block">
            <div className="sticky top-40">
              <p className="mb-2 text-xs font-semibold uppercase tracking-wider text-muted-foreground">
                Tartalom
              </p>
              <ScrollArea className="h-[60vh] pr-3 [&_[data-radix-scroll-area-viewport]>div]:block!">
                <nav className="space-y-1 text-sm">
                  {headings
                    .filter((h) => h.level <= 2)
                    .map((h) => (
                      <a
                        key={h.id}
                        href={`#${h.id}`}
                        className={cn(
                          "block truncate rounded-md px-2 py-1 transition-colors hover:bg-accent hover:text-accent-foreground",
                          h.level === 2 ? "pl-2" : "pl-5 text-[13px]",
                          activeId === h.id
                            ? "bg-accent font-medium text-accent-foreground"
                            : "text-muted-foreground"
                        )}
                      >
                        {h.text}
                      </a>
                    ))}
                </nav>
              </ScrollArea>
            </div>
          </aside>

          <Card className="min-w-0 flex-1 border-shadow-none">
            <CardContent className="p-5 sm:p-8">
              <article className="report-prose max-w-none break-words text-sm leading-relaxed sm:text-[0.95rem]">
                <ReactMarkdown
                  remarkPlugins={[remarkGfm]}
                  components={{
                    h1: ({ children }) => {
                      const id = slugify(childText(children));
                      return (
                        <h1
                          id={id}
                          className="mb-4 mt-2 scroll-mt-32 border-b pb-3 text-xl font-bold tracking-tight sm:text-2xl"
                        >
                          {children}
                        </h1>
                      );
                    },
                    h2: ({ children }) => {
                      const id = slugify(childText(children));
                      return (
                        <h2
                          id={id}
                          className="mb-3 mt-8 scroll-mt-32 text-lg font-semibold tracking-tight sm:text-xl"
                        >
                          {children}
                        </h2>
                      );
                    },
                    h3: ({ children }) => {
                      const id = slugify(childText(children));
                      return (
                        <h3 id={id} className="mb-2 mt-6 scroll-mt-32 text-base font-semibold">
                          {children}
                        </h3>
                      );
                    },
                    table: ({ children }) => (
                      <div className="my-4 max-w-full overflow-x-auto rounded-md border">
                        <table className="w-full border-collapse text-left text-xs sm:text-sm">
                          {children}
                        </table>
                      </div>
                    ),
                    thead: ({ children }) => (
                      <thead className="bg-muted/60 [&_th]:px-3 [&_th]:py-2 [&_th]:font-semibold [&_th]:whitespace-nowrap">
                        {children}
                      </thead>
                    ),
                    tbody: ({ children }) => (
                      <tbody className="[&_td]:px-3 [&_td]:py-2 [&_td]:align-top [&_tr]:border-t [&_tr:hover]:bg-muted/30">
                        {children}
                      </tbody>
                    ),
                    code: ({ className, children }) => {
                      const isBlock = /language-/.test(className ?? "");
                      if (isBlock) {
                        return (
                          <code className="block font-mono text-xs leading-relaxed">
                            {children}
                          </code>
                        );
                      }
                      return (
                        <code className="break-all rounded bg-muted px-1.5 py-0.5 font-mono text-xs">
                          {children}
                        </code>
                      );
                    },
                    pre: ({ children }) => (
                      <pre className="my-4 max-w-full overflow-x-auto rounded-md border bg-muted/40 p-3 sm:p-4">
                        {children}
                      </pre>
                    ),
                    blockquote: ({ children }) => (
                      <blockquote className="my-4 border-l-4 border-border pl-4 text-muted-foreground italic">
                        {children}
                      </blockquote>
                    ),
                    a: ({ children, href }) => (
                      <a
                        href={href}
                        className="font-medium underline underline-offset-4 hover:text-foreground"
                      >
                        {children}
                      </a>
                    ),
                    hr: () => <hr className="my-8 border-t" />,
                    ul: ({ children }) => (
                      <ul className="my-3 list-disc space-y-1 pl-6">{children}</ul>
                    ),
                    ol: ({ children }) => (
                      <ol className="my-3 list-decimal space-y-1 pl-6">{children}</ol>
                    ),
                    p: ({ children }) => <p className="my-3 leading-relaxed">{children}</p>,
                    strong: ({ children }) => <strong className="font-semibold">{children}</strong>,
                  }}
                >
                  {markdown}
                </ReactMarkdown>
              </article>
            </CardContent>
          </Card>
        </div>
      </main>

      <footer className="mt-auto border-t bg-muted/30">
        <div className="mx-auto w-full max-w-6xl px-4 py-4 text-xs text-muted-foreground sm:px-6">
          <p>
            Octavox RE — 23. körös megállapítások · csak statikus elemzés, a cél sosem volt futtatva ·
            forrásfájl: <code className="font-mono">OCTAVOX_ROUND22_FINDINGS.md</code> · csomag:{" "}
            <code className="font-mono">Octavox_RE_evidence_round22.zip</code> +
            <code className="font-mono">Octavox_RE_evidence_round21.zip</code> (alapvonal)
          </p>
        </div>
      </footer>
    </div>
  );
}
