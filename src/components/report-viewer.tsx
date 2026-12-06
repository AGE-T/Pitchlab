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
  { label: "Kör", value: "Round 45 · THE COLD-START GATE (a nulla-indítási kapu) + A PRESET SÁV — a felhasználó két bejelentésére: \"Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit okozza, valamit eltörtünk a feldolgozásban.\" + \"Preset kezelést sehol nem látom.\" · A PATTOGÁS GYÖKÉROKA (a VALÓDI R43/R44 bundle-ökön mért A/B szondával): a kórus-presetek (Deep Powerchord) 17..19 pattogást hordoznak minden indításkor az első ~180 ms-ben — R43-ban nulla; a blokkméret független; a mély/spektrális módok bittel azonosak · A MAG OKA: egy elfogadott (transzponált) hang kettős koppintója base+2S mélységig olvas a gyűrűből — amíg a folyam nem ilyen mély, a koppintók a fel nem tolt nullás régiót söprik: rés, villanás, RAMPÁLKODÁS NÉLKÜLI újrakezdés (a +12 st énekes: csend 40 ms-ig, 14 ms-es rés, 0,06 amplitúdójú restart 88 ms-nél; a pattogásszám a transzponálással nő: +48 st → 44) — R15 ÓTA LAPULÓ hiba, amit a R44 hangos magas szekciója tett hallhatóvá · A JAVÍTÁS: Config::cold_start_gate — hangonkénti, mintánkénti kimeneti tényező (0 = tartva, 1 = nyitva; x·1,0 BIT-SEMLEGES), ami a koppintók érvényes olvasatáig tartja a hangot, majd a 15 ms-os rampával nyitja; PARKOLT (unison) hangok mentesek (a default felület bittel azonos: 0/144 000); a kapu lejárta után MINDEN render BIT-AZONOS a kapu nélküli törvénnyel" },
  { label: "A korona-bizonyíték", value: "az r44 koegzisztencia-szonda a KÉT VALÓDI leszállított bundle-t (R43 + R44) EGY FOLYAMATBAN tölti be: a FELÜLET VÁLTOZATLAN (mindkét kör 55 paraméter — a kórus a RECEPT saját törvénye, nem a felületé), a DEFAULT lockstep BIT-AZONOS (144 000/144 000 — a mode Off kapu), az ÁTHANGZÁS ÉL (mode 2: minden minta különbözik; friss páron bit-azonosan determinisztikus), A REGISZTER-ABLAK GOERTZEL-LEL MÉRVE (a 110 Hz-es mély-szekció vonala az R44-en 1,3×-erősebb — a duplázott −12 st basszus; az R43 +36 st létra-csúcsa 4×-re összeroskadt; a kórus saját +16 st mennyezet-vonala jelen van), a DELAY-TÖRVÉNY KÉT OLDALA (mind a 4 spektrális mód 0/144 000 — az azonos-értékű delay-pushok bit-semlegesek és a pozíció-pan az R43 mező; a kórus-módok eltérése hordozza a duplázók 12..30 ms-os lemaradását — a pontos 30 ms → 1440 minta törvény core-pin-elt, a processzor alkalmazása wrapper-pin-elt bit-exakt), a SZÍNPAD SZTEREOBAN (pan 1: L/R dekorelálódik; a pár-teljesítmény az őszinte 0,88-as sávban — a hangonkénti equal-power törvény core-pin-elt, a szekciók korrelált duplázói átrendezik az összeg kereszt-tagjait), és a STATE-LÁNC (a v7 blobok azonos méretűek 592 bájt — a kórus SOHA nem a blobban él; az R43 blob visszaáll és a default felületet bit-azonosan hajtja; egy AKTÍV kórus-session ugyanazokat a paraméter-értékeket hordozza — és a két kör ekkor is másképp szól: a blob a felületet hordozza, a HANGZÁS a kód)" },
  { label: "Kompatibilitás", value: "NINCS új host-paraméter — kNumParams 55, a blob v7 (592 bájt): az R43 (és minden korábbi) sessionök, presetek és DAW-automatizálások érintetlenül visszatöltenek · a négy SPEKTRÁLIS mód BIT-AZONOS az R43-ban (probe-mérve 0/144 000 — a delay-törvény delayMs=0 pushjai a motor SAJÁT alapértelmezésére esnek, a pozíció-pan pedig az R43 index-törvénye bit-exakt) · A KÖR LEGMÉLYEBB FINDINGJE: a motor setVoiceBaseDelay-je NEM idempotens azonos értéken (a pending-apply újraszámolja a parkoló hangok park-célpontját az aktuális törtszakaszukból) — a wrapper ezért CHANGE-GATED pushol (chordDelayCache_), a cache-et a kézi réteg visszavételekor és a teljes-felület újraalkalmazáskor érvénytelenítve · a kórus-váltás kattanás-mentes (a delay-ek a 12 ms-os motor-crossfade-en lovagolnak — mért 1,05× a steady slew) · a Random seed-determinizmusa változatlan (ugyanaz a seed = ugyanaz a kórus, bit-exakt) · a Chord Pan paraméter most a RECEPTEK színpadképét skálázza (0 = mindenki a középen — a bit-semleges R43 törvény)" },
  { label: "Windows build (R43-W; az R44 Windows-ikret a CI építi a push után)", value: "a user kérésére („Buildeljünk majd egy friss windows vst3-at is.”) a 43. kör TELJES felülete Windows x64-en is leszállítva: a rögzített zig 0.13.0 cross-deviationnal (clang/LLVM 18.1.6 + lld + mingw-w64, statikus libc++) épített VALÓDI PE32+ x86-64 DLL (Microsoft x64 ABI, 712 192 bájt) — a 55 paraméteres felület, a v7 state blob, az IPitchTelemetry vendor-interfész, A 24 PRESETES PACK a bundle Resources/Presets mappájában, és a WIN32 SZERKESZTŐ-RÉTEG ELŐSZÖR SZÁLLÍTOTT BINÁRISA (user32+gdi32 importok — az R33 óta authorolt út). A gépikód-rekord: ymm=275 vfmadd=26 cpuid=3 xgetbv=1 — AZONOS számlálókkal az R32-W rekorddal és minden R35–R43 Linux-ikerrel (minden 256-bites utasítás a két ISA-kernel-TU-ból; a chord/dynamics/low_end/stereo_width objektumok nulla kötelező AVX2/FMA); az R43 FUID {204236E4-…} 3×-os, a telemetria-IID megtalálva; az importok 12 Windows rendszer-DLL (kernel32 + ucrt api-setek + USER32 + GDI32 + ole32); a moduleinfo.json bájt-azonos a Linux ikerrel. Az ellenőrzési osztály a rögzített R24-W/R32-W módszer: az azonos források+definíciók Linux-ikerén a TELJES mátrix (163/163 Release ÉS ASan/UBSan, wrapper 30/30, modul 19/19, validator 47/47, ui 13/13 valódi X11-en, koegzisztencia MINDEN TÖRVÉNY ÁLL, preset-regeneráció 24/24 bájt-azonos) + a Windows modul saját strukturális rekordja. ŐSZINTE MEGJEGYZÉS: cross-build (nem MSVC-native), a PE-végrehajtás a sandboxban le van tiltva — a források MSVC-kész maradtak" },
  { label: "Ellenőrzés", value: "core 163 → 171/171 Release (29,8 s) ÉS 171/171 ASan/UBSan — NYOLC új r44 kapu (a kórus-ablak törvénye; a szekciós duplázás törvénye — vezető 0 ms / duplázók [8,40] ms és |pan| ≥ 0,4; a delay/pan domének + a spektrális bit-kompatibilitás + a panGainsPos ≡ panGains bit-exakt ekvivalencia-battéria; a középre igazított Shepard-ablak — a −3 st hang 0,875 env-vel az R43 0,125-ével szemben, mérve és pin-elve; a pozíció-pan törvénye — semlegesség, hard side-ok, constant power, tükör, clamp; a delay mint VALÓDI audió késleltetés — a 30 ms → 1440 ± 8 minta; a színpad a sztereó motoron — L/R a táblakonstansokkal és a teljes-pár törvénye; a mester-kapu — a spektrális delay-0 push bit-semleges, a kórus delay-je ÉLŐ audió (94 071 eltérő minta), a kórus-váltás kattanás-mentes 1,05×) · wrapper 30 → 31/31 (a KORONA: chord_choir_apply_law — a processzor kórus-alkalmazása BIT-AZONOS a kézzel vezetett core-dzsel, 0/48 000; a Cathedrals 12 énekes / 7 hang; friss-pár determinizmus) · modul-integráció 19/19 · ui 13/13 valódi X11-en (a golden re-pin: 0x963dd137d244d82a → 0x8cd815cdec01781e — a recept-cenzus sor \"N voices - M tones\" + a körtag; a layout 784×656 változatlan) · validator 47/47 · dual-nulltest PASS · koegzisztencia R43 vs R44 MINDEN TÖRVÉNY ÁLL · Linux gépikód AZONOS SIMD-számlálókkal (ymm=230 vfmadd=11 cpuid=13 xgetbv=1; méret 528 176 → 536 400 bájt: a kórus-táblák + a cache) · CPU: mono 12-énekes kórus+dyn 48 kHz-en 28,79× realtime (723,63 ns/minta — a 12 énekes KEVESEBB munka, mint a 16-os spektrális sor), stereo 13,88×, 96 kHz 14,56×" },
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
                Octavox Research — 46. kör
              </h1>
              <p className="line-clamp-2 text-xs text-muted-foreground sm:text-sm sm:line-clamp-none">
                A 46. kör — A SZTEREO LINK + AZ EQUAL-POWER HANGTÖRVÉNY: a felhasználó audit-kérése és két hibabejelentése · NEM VAKON: egy 7 részes MÉRT próba a valódi magon + érett referencia-projektek auditja (signalsmith-stretch: egy megosztott energia-döntés az összes csatorna összegéből; SoundTouch: egy WSOLA offszet az egész interleaved keretre) — a vezérlés MEGOSZTOTT, csak a hang útja csatornánkénti · 1. HIBA GYÖKÉROKA MÉRVE: egy 1-LSB csatornaközi bemeneti különbség (bármely valódi »dual mono« render float32 kvantálása) 25× RMS / 400× CSÚCS ERŐSÍTÉssel jutott át a kimenetre — a csatornánkénti detektorok határeseteken szétválnak, a spacing-commitok szétsétálnak, a kettős csapok (S ~ 42..128 ms távolság!) más fázisban váltanak L-ben és R-ben = a »folyamatosan mozgó sztereó kép + Haas effekt« · A JAVÍTÁS: A SZTEREO LINK — a tükörmotorok detektora a referenciacsatornát elemzi (setDetectionSource); bit-semleges valódi dual-mono esetén (0 eltérő minta, újamérve); az erősítő ~1×-re esik (63..134× csökkenés) · 2. HIBA GYÖKÉROKA MÉRVE: az 1/nActive törvény a 8 hangos spread akkordot -9,1 dB-re, a 12 énekes kórust -13,7 dB-re csillapította a szólóhoz képest (a dekorrelált összeg 1/n teljesítményt hordoz); az azonos pitchű duplázás statikus fésűvel további ~8 dB-t vágott (a szekció 0,47× a szólónak — az R44-es törvény megfordult) · A JAVÍTÁSOK: AZ EQUAL-POWER HANGTÖRVÉNY (norm = 1/sqrt(nActive): a 8 hangos akkord most -0,1 dB, a kórus -2,9 dB; minden egyszólamú render BIT-IDENTIKUS maradt) + A DUPLÁZÓ MIKRO-DETUNE (+4/-3/+5/-4 cent a 8..40 ms-os késő énekeseken — a valódi kórusok ensemble-szórása; a vezénekesek és a spektrális család PONTOSAK maradnak) · core 16.11.0, identitás 1.9.0, R46 FUID-ok; őszinte CPU-mérleg: mono 27,45× / sztereó 13,79× valós idejű (a link +3,8% a sztereó úton) · 172/172 Release + ASan/UBSan, wrapper 31/31, modul 19/19, UI 14/14, validátor 47/47 · Eventide Octavox RE statikus reverzibilis projekt</p>
            </div>
            <Badge
              className="bg-emerald-600 hover:bg-emerald-600 dark:bg-emerald-500 dark:hover:bg-emerald-500"
              variant="default"
            >
              ROUND 46 · KÉSZ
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
        {audition}        {delivery && delivery.length > 0 ? (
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
                      {di === 0 ? "R45 cold-start gate + preset sáv — letöltés (a friss kör buildje: A PATTOGÁS-JAVÍTÁS a motor szintjén — a nulla indítási érvényességi kapu; + A PRESET SÁV a szerkesztőben (‹ NÉV ›, 28 gyári program); az R44 build mellé csomagolva A/B összehasonlítható; a default felület és a spektrális módok stabil állapota bittel azonos)" : di === 1 ? "R44 kórus-hangzás — letöltés (az előző kör buildje: A REGISZTER-ABLAK [−14,+16] st + A SZEKCIÓS DUPÁLÁS (0 ms vezető + 8..40 ms duplázók a színpad oldalságain) + A LÉTSZÁM A ZENÉÉ (10..14 énekes a presetekben) + A 28 PRESETES PACK)" : di === 2 ? "R43 chord dynamics — WINDOWS x64 BUILD — letöltés (a friss Windows-leszállítás: a teljes R43 chord-architektúra Windows x64 PE32+ modulon — A SHEPARD GLIDE + A SEEDED DRIFT + A PER-VOICE PAN + A 24 PRESETES PACK + A WIN32 SZERKESZTŐ-RÉTEG ELŐSZÖR WINDOWS-ON)" : di === 3 ? "R43 chord dynamics — letöltés (a kör Linux buildje: A SHEPARD GLIDE + A SEEDED DRIFT + A PER-VOICE PAN + A 24 PRESETES PACK — az R42 build mellé csomagolva A/B összehasonlítható)" : di === 4 ? "R42 chord architecture — letöltés (az előző kör buildje: Linux, A 16 HANG + AZ R GOMB + A 18 PRESETES PACK — az R41 build mellé csomagolva A/B összehasonlítható)" : di === 5 ? "R41 mély harmonikusok — letöltés (az előző kör buildje: Linux, az E3-PLAFON TÖRVÉNYÉVEL)" : di === 6 ? "R40 verzionált nevek — letöltés (a KÖR-TAGOLT identitással — side-by-side A/B a korábbi körökkel)" : di === 7 ? "R38 valós anyagos harmonikus-javítás + szóló — letöltés (a STABILIZÁLT generátorokkal és a SOLO móddal)" : di === 8 ? "R37 headroom-safety + status sor + felvétel — letöltés (Linux + Windows)" : di === 9 ? "R36 audit + belehallgatás — letöltés (a javított generátorok, a safety nélkül)" : di === 10 ? "R35 low end szakasz (sub + basszus-harmonikusok) — letöltés (az audit ELŐTTI build — összehasonlási alap)" : di === 11 ? "R34.1 sztereo szélesség + voices-stepper hotfix — letöltés" : di === 12 ? "R33 minimalista szerkesztő — letöltés" : di === 13 ? "R32 Windows x64 demó — letöltés" : di === 14 ? "R31 Linux demó VST3 — letöltés" : di === 15 ? "R23 eredménycsomag — letöltés (az utolsó archivált kör)" : di === 16 ? "R22-baseline archívum — letöltés" : "Helyreállított R21-alapvonal — letöltés"}
                    </h2>
                  </div>
                  <p className="mt-1.5 max-w-2xl text-xs leading-relaxed text-muted-foreground sm:text-sm">
                    {di === 0
? "A 45. kör buildje: a PitchLab Harmonizer Linux x64 natív build — THE COLD-START GATE (a nulla indítási kapu) + A PRESET SÁV. (1) A PATTOGÁS-JAVÍTÁS: a felhasználó által jelentett indítási pattogás (\"Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit okozza, valamit eltörtünk a feldolgozásban.\") gyökéroka A/B szondával MÉRVE a VALÓDI R43/R44 bundle-ökön: a kórus-presetek (Deep Powerchord) 17..19 második-differencia-tüskét hordoznak minden indítás után az első ~180 ms-ben (R43-ban nulla; a blokkmérettől független; a mély-szekció és a spektrális módok bittel azonosak — a törés NEM a R44 chord-rétegében ült). A mag oka: egy elfogadott (transzponált) hang kettős koppintója a gyűrűből base+2S mélységig olvas — amíg a folyam nem ilyen mély, a koppintók a fel nem tolt nullás régiót söprik, és a hang kimenete be- és kikapcsol (a +12 st énekes: csend 40 ms-ig, vékony villanás, 14 ms-es rés, majd 0,06 amplitúdójú RAMPÁLKODÁS NÉLKÜLI újrakezdés 88 ms-nél; a tüskeszám a transzponálással monotón nő: +12 → 20, +48 → 44). Ez R15 óta a motorban lapult — a R42/R43 létrák 1/n gainjein hallgathatatlan, a R44 hangos magas szekciója (a user által kért vékony-hang elleni törvény) tette hallhatóvá. A JAVÍTÁS a MOTOR szintjén: Config::cold_start_gate (alapból BE) — hangonkénti, MINTÁNÉNTI kimeneti tényező (0 = tartva, 1 = nyitva; az 1,0 BIT-SEMLEGES: x·1,0 == x), ami a koppintók érvényes olvasatáig (max(base, base_old) + 2·max(S, grain) + 64) tartja a hangot, majd a meglévő 15 ms-os gain-rampával nyitja. PARKOLT (unison) hangok MENTESEK — a default felület BIT-AZONOS marad (a valódi bundle-ökön mérve 0/144 000). A kapu sosem érinti a hang saját DSP-állapotát → a kapu lejárta után MINDEN render BIT-AZONOS a kapu nélküli törvénnyel (a négy spektrális mód a mérés szerint 0 eltoló mintával az ablak után). A mérleg a valódi modulokon: a pattogás 19 → 2 (a maradék kettő a szintetikus teszt-bemenet saját burst-indítása a parkolt unison úton — a R43 is hordozza), a stabil állapot 0 tüske. (2) A PRESET SÁV (\"Preset kezelést sehol nem látom.\"): a 28 gyári program most a szerkesztő SAJÁT felületén is elérhető — a új PRESET sáv a fejléc alatt (‹ NÉV › + sorszám; a nézet 784×656 → 784×688), a léptetés a 28 programot járja körbe, a névkijelzőzés ÉLŐ (a TELJES paraméter-felületet hasonlítja minden programhoz — a gazda saját preset-betöltése is feloldja a nevet, egy kézi módosítás azonnal \"Custom\"-ra vált), az alkalmazás gazda-törvényes (paraméterenként begin/perform/end — automatizálható, visszavonható). A tábla EGY forrás (octavox_presets.h): a .vstpreset csomag írója ÉS a szerkesztő ugyanazt a 28 sort fogyasztja — a refaktor után a 28 fájl tartalma BÁJT-IDENTIKUS a R44 csomagéval (mérve). (3) A kör saját ASan-futása fogta és javította a BellCloud-recept táblán-túli olvasását (kBellSemi[12] olvasva 16 slotig — a gain-0 slotokon hallgathatatlan, de build-enként más érték: determinizmus-kockázat; a R44 ASan-lelete a spectral-átírás ELŐTTI állapotot rögzítette). Core 16.9.0 → 16.10.0, identitás 1.7.0 → 1.8.0, R45 FUID-mátrix ({C83D5D7A-…}); a négy r15-ös legacy referencia-hash ÉRINTETLEN (a legacy konfiguráció a R45-előtti indítási törvényt rögzíti), a két r19-default eltolós hash újrapin-elve (dokumentált ok). Mátrix: core 172/172 Release ÉS ASan/UBSan (az új r45_cold_start_gate eset: a pattogás-törvény, a stabil-állapot bit-identitás, a unison-mentesség, a közben-strukturális semlegesség, a kapu-nyitás), wrapper 31/31, modul 19/19 (784×688), ui 14/14 valódi X11-en (az új preset_strip eset + a golden re-pin 0x01c048f2373dbc2d), validator 47/47, dual-nulltest PASS, koegzisztencia R44 vs R45 MINDEN TÖRVÉNY ÁLL. CPU: a 12-énekes kórus-tick 28,60× realtime (a kapu ~0,7%-a). ŐSZINTE MEGJEGYZÉS: a kapu a nulla-indítási ablakban (~200 ms) a kórus belépő-szekciójaként hallatszik — az információ ekkor még tényleg nem volt a gyűrűben; a \"−24 félhangos hang\" szóhasználattal ellentétben a mért törés a Deep-Powerchord-os mély+magas EGYÜTÉSÉBEN ült (a tiszta −24-es pályák R43↔R44 bittel azonosak) — a javítás az ÖSSZES elfogadott hang indítását törli, a −24-et is." : di === 1 ? "A 43. kör WINDOWS x64 BUILDJE (R43-W): a PitchLab Harmonizer Windows x64 cross-buildje — a RÖGZÍTETT zig 0.13.0 eszközlánccal (clang/LLVM 18.1.6 + lld + mingw-w64, statikus libc++; VALÓDI PE32+ x86-64 DLL, Microsoft x64 ABI, 712 192 bájt) — a teljes R43 felülettel: a 55 paraméter (Chord Mode id 50 + Seed id 51 + Motion id 52 + Drift id 53 + Pan id 54), a v7 state blob (592 bájt; minden v1..v6 szesszió betölthető), az IPitchTelemetry vendor-interfész (IID D1A60F31-…), A 24 PRESETES PACK a bundle Contents/Resources/Presets mappájában ÉS standalone PresetPack mappában (mind a 24 bájt-azonos a Linux leszállítással), ÉS A WIN32 SZERKESZTŐ-RÉTEG ELŐSZÖR SZÁLLÍTOTT BINÁRISA (user32+gdi32 — az R33 óta authorolt RegisterClassExW/CreateWindowExW + DIB-renderer út; a képek a Linux iker X11 renderjei — a renderer közös). A GÉPIKÓD-REKORD (objdump, pe-x86-64): ymm=275 vfmadd=26 cpuid=3 xgetbv=1 — AZONOS számlálókkal az R32-W rekorddal és minden R35–R43 Linux-ikerrel: minden 256-bites utasítás a két ISA-kernel-TU-ból származik (207 simd_avx2 + 68 simd_fma; a chord/dynamics/low_end/stereo_width objektumok NULLA kötelező AVX2/FMA), a cpuid+xgetbv az R24-W explicit Windows-detektálási útja (a zig/windows-gnu nem szállít compiler-rt cpu_model-t); 119/123 kernel byte-szekvencia verbatim; az importok 12 Windows rendszer-DLL (kernel32 + ucrt api-setek + USER32 + GDI32 + ole32); az R43 processor FUID {204236E4-…} 3×-os, a telemetria-IID megtalálva; a moduleinfo.json BÁJT-AZONOS a Linux ikerével (a moduleinfotool host-hídon). AZ ELLENŐRZÉSI OSZTÁLY (a rögzített R24-W/R32-W módszer): az AZONOS források + definíciók Linux-ikerén a TELJES mátrix — core 163/163 Release ÉS 163/163 ASan/UBSan, wrapper 30/30, modul-integráció 19/19 (55 paraméter, 592 bájtos blob, bit-exakt process), Steinberg validator 47/47, ui 13/13 valódi X11-en, az R42-vs-R43 koegzisztencia-szonda MINDEN TÖRVÉNY ÁLL (default lockstep bit-azonos; motion/drift/pan törvények; v7/v6 state-lánc), a preset-regeneráció 24/24 bájt-azonos — plusz a Windows modul saját strukturális rekordja. ŐSZINTE MEGJEGYZÉS: cross-build (nem MSVC-native — de a források MSVC-kész maradtak), a PE-végrehajtás a sandboxban tiltott; a byte-azonos újraépítést nem állítjuk (PE időbélyegek, link-sorrend). A GDI32 import új az R32-W-hez képest — az editor; a Zig eszközlánc újra-beszerzése után a host-shims/attrib elvesztette a futásjogát (a poszt-build attrib +s lépés fulladt el — javítva, dokumentálva)." : di === 2 ? "A 43. kör buildje: a PitchLab Harmonizer Linux x64 natív build — A CHORD ARCHITECTURE II (a dinamikus réteg) három új törvényével. (1) A SHEPARD GLIDE (Chord Motion, id 52, [−1,+1], default 0): minden recept-hang egy 4-oktávos ablakon [0, +48] st siklik egy sátor-burkolóval (a széleken néma, a középen teljes); a rács 48·m·|m| st/s-mal mozog (az előjel az irány, a négyzetes törvény finom hangolást ad: 0,5 → 12 st/s, 0,25 → 3 st/s). A szélét átlépő hang NULLA burkolónál csavarodik át — a hallhatatlan Risset-átmenet —, így a chord ÖRÖKKÉ emelkedik vagy süllyed miközben az intervallumait 4 oktáv módra megtartja; az oktáv-rácsos preseteken (Powerchord Wall, Cathedrals) ez a klasszikus Shepard-tone illúzió. A mozgás a motor SAJÁT hangonkénti glide-ján (0,9995/minta) és gain-rampjain lovagol — kattanás-mentes konstrukció szerint (a core-teszt pin-eli a folytonosságot: a legrosszabb helyi outlier 1,12; egy kattanás 10×+ lenne). (2) A SEEDED DRIFT (Chord Drift, id 53, [0,1]): hangonkénti háromszög-LFO-k, ±50·drift centig, periódus 21–34 s — a periódusok és fázisok a CHORD SEED egész splitmix64 húzásai (ugyanaz a seed, ugyanaz a chord, ugyanaz a vándorlás; R-gomb = új felhő). (3) A PER-VOICE PAN (Chord Pan, id 54, [0,1]): a hangok egyenletesen az egész sztereó mezőre települnek (hang 1 bal szél, utolsó hang jobb szél — a 16-os chord-rács vagy a 8-as kézi rács) az equal-power-×2 törvényen: gainL²+gainR² = 2, így a panozott hang megtartja az energiáját (a közép EGYSÉG gain — a bit-semleges kapu; a kemény szélen √2 vs 0). Mindkét rétegben él (chord ÉS kézi), monóban ignorált; a törvény KÉT rögzített 129-elemű cos-táblán él (futásidőben egyetlen libm transzcendens sem — minden platformon bit-exakt), az ÚJ setVoiceGainChannel core API hordozza. A BLOKK-ÜTEMEZŐ: a wrapper process()-hívásonként alkalmazza a mozgó célokat a SAME egy-bit-exakt ratio-útvonalon és lépteti a fázist — ugyanaz (felület, blokk-sorozat) → BIT-AZONOS hang (a valódi modulon mérve: friss példány-pár 0 eltérő minta); minden réteget definiáló szerkesztés a ciklust a HOME pozícióra indítja újra. A DEFAULT 0/0/0: a dinamikus réteg NULLÁSZOR nyúl a motorhoz — a default hang BIT-AZONOS az R42-gyel (144 000/144 000 a valódi bundle-ökön). A PRESET PACK 18 → 24 program (hat dinamikus réteges: Risset Rise, Falling Cathedral, Ever-Rising Cloud, Drifting Cluster, Panoramic Wall, Shepard Bells — mind a 24 strukturálisan validálva: R43 CID + iker 592 bájtos v7 blobok). A state blob v6 → v7 (a v1..v6 szessziók betölthetők). A szerkesztő CHORD panelje második sort kapott (MOTION/DRIFT/PAN mezők; 784×624 → 784×656; a golden keret tudatosan re-pin-elve). Core 16.7.0 → 16.8.0 (egy API-hozzáadás, nulla viselkedésváltozás — mind a négy r15 referencia-hash érintetlen), identitás 1.5.0 → 1.6.0, FUID-körönként újramintálva (processor {204236E4-…}). Mátrix: core 163/163 Release ÉS ASan/UBSan (7 új r43 kapu), wrapper 30/30, modul 19/19, ui 13/13, validator 47/47, dual-nulltest PASS, koegzisztencia-szonda R42 vs R43 MINDEN TÖRVÉNY ÁLL; CPU: a TELJES dinamikus tick 2,3%-ba kerül (mono 16 hang + dyn 48 kHz-en 24,38× realtime). ŐSZINTE MEGJEGYZÉS: a Windows PE-ikret a CI építi (itt Zig nincs); a dinamikus réteg fázisa élő modulációs állapot (a bypass-slew törvénye) — a restorolt szesszió a ciklust a home pozícióban indítja." : di === 3 ? "A 42. kör buildje: a PitchLab Harmonizer Linux x64 natív build — A CHORD ARCHITECTURE I (statikus réteg) három új törvényével. (1) A 16 HANG: a wrapper a motort max_voices=16-ra preparálja (kEngineVoiceCapacity) — a kapacitás infrastruktúra, nem zenei állapot: chord-Off módban a feldolgozási előtag sosem lépi túl a kézi hangszámot, így a DEFAULT felület hangja BIT-AZONOS az R41-gyel (a koegzisztencia-szonda a valódi bundle-ökön 144 000/144 000 mintán mérte). (2) A CHORD RÉTEG: két új paraméter (id 50 Chord Mode: Off + 13 fix preset + Random; id 51 Chord Seed 0..4095) — a receptek a 16 voice-ot a KÖZVETLEN motor-API-n vezérlik, a presetek félhangjai túlléphetik a kézi ±24 st felületet (a 16. harmonikus +48 st = ratio 16, a 16. szubharmonikus −48; EGY bit-exakt ratio-útvonal a whole pluginon át). Az inharmonikus családok törvényszerű konstansokkal: Harmonic Series 12·log2(n) 1/n gain-nel; Subharmonic −12·log2(n) az 1/√n akusztikus elhalkulással (az R41-es mélység-doktrína); Bell Cloud a uniform-beam nyújtott-parciál törvény (2. parciál 2.78×, 3. 5.44× — a mért 2.76×/5.4× család); Natural Harmonic = a user eredeti 8-hangos +36 st táblája. AZ R GOMB: a seed léptetése (seed+1) mod 4096 és a mód Random-ra vált — minden megnyomás ÚJ, determinisztikus chord (splitmix64, tisztán egész döntések: struktúra × skála × oktáv-diszperzió × gain-profil; minden félhang egész-rácson [0, +47 st]-en belül — az anti-aliasing tartománytörvény), a host-automationnel is vezérelhető. (3) A PRESET PACK: 18 kézzel hangolt gyári program .vstpreset fájlként (a 13 chord preset teljes hangszerként + Random Cloud seed 1977 + 4 kombináció: Deep Powerchord, Wide Cathedrals, Subharmonic Bass Stack — a maximális mélységű R41-doktrína konfiguráció, Bell Shimmer), a bundle Resources/Presets mappájában ÉS a csomag PresetPack mappájában. A szerkesztő új CHORD panelt kapott (784×520 → 784×624: mód-ciklus, seed mező, az R gomb, az élő recept-hangszám kijelző; a golden keret tudatosan re-pin-elve). A KOEGZISZTENCIA-SZONDA (a csomagban a forrással + kimenettel) a R41-es ÉS R42-es bundle-t EGY FOLYAMATBAN tölti be: az append-törvény látható (52 vs 50 paraméter, egyetlen id sem számozód át), a default lockstep BIT-AZONOS, a 16-parciális Harmonic Series a valódi modulon megmérve (a 3520 Hz-es 16. parciális vonala = a +48 st széles-ratio törvény), az R-gomb seed-törvénye (seed 7 vs 8: 144 000/144 000 minta különbözik; ugyanaz a seed friss pár BIT-AZONOS), és a v6/v5 state-lánc (a régi kör blobja az új instance-be restorolva bit-azonosan hajtja a motort). Core 16.6.1 → 16.7.0, identitás 1.4.0 → 1.5.0, FUID-körönként újramintálva (processor {873F1EDC-…}). Mátrix: core 156/156 Release ÉS ASan/UBSan (6 új r42 kapu), wrapper 26/26, modul 19/19, ui 13/13, validator 47/47, dual-nulltest PASS; CPU: mono 16 hang 48 kHz-en 24.96× realtime, 96 kHz-en 12.36× (a Balanced build kényelmesen valósidejű). ŐSZINTE MEGJEGYZÉS: a Windows PE-ikert a CI építi (itt Zig nincs); a kézi voice-felület 8 hangon marad (a chord réteg már vezérli mind a 16-ot — a kézi bővítés rögzített R43+ döntési pont)." : di === 3 ? "A 41. kör buildje: a PitchLab Harmonizer Linux x64 natív build — AZ E3-PLAFON TÖRVÉNYÉVEL (core 16.6.1, identitás 1.4.0): a harmonikus bank többé SOSEM generál az E3-vonal (165 Hz) fölött — a parciálszám blokkonként floor(E3/f0), így mély hangon gazdagodik a réteg (E1: {82.5, 123.75, 165} Hz), E2 fölött pedig helyesen elmarad (onnan a mélyítést a SUB generátor végzi). A bank felüláteresztője 20 Hz-es infraszonikus őrré mozgott (a régi crossover-elhelyezés pont a mély parciálisokat szűrte ki), a recept az aktív számon normalizál — a mély oktáv-vonal a MÉRT 2.4-SZERESÉRE sűrűsödik (a korábban a középtartományba szórt energia most a mély regiszterben koncentrálódik) —, és a számváltás a sub-oktáv-kapcsoló dip-törvényén lovagol (kattanás-mentes). A KOEGZISZTENCIA-SZONDA (a csomagban a forrással + kimenettel) a R40-es ÉS a R41-es bundle-t EGY FOLYAMATBAN tölti be, 65 Hz-es basszuson, Harmonics bekapcsolva: az R41 rétegén a 195..390 Hz-es stack (a jelentett „5-6 harmonikus E3 felett”) ELTŰNT, csak a mély 130 Hz-es oktáv-vonal marad — az R40 rétegén a teljes stack MEGMÉRVE (a hiba a saját modulján dokumentálva); a DEFAULT felület hangja BIT-AZONOS a két kör közt (144 000/144 000 minta), a state blobok bájt-azonosak és kereszt-restorolhatók. A HASZNÁLAT: csomagold ki az R40 build mellé, rescan — mindkét kör külön pluginként megjelenik („…Balanced R40” / „…Balanced R41”), A/B-n hallható a javítás. ŐSZINTE MEGJEGYZÉS: a Windows PE-ikert a CI építi (itt Zig nincs); a Harmonics BE kapcsolt régi szessziók hangja VÁLTOZIK — ez maga a javítás." : di === 5 ? "A 40. kör buildje — az előző kör leszállítása: AZ ELSŐ KÖR-TAGOLT IDENTITÁSSAL: a bundle neve PitchLab_Lagrange6_Balanced_R40.vst3 (a régi build mellé csomagolva SEMMI SEM ÍRÓDIK FELÜL), a host plug-in listájában „PitchLab Harmonizer Lagrange6 Balanced R40” néven jelenik meg, és a processor class FUID is körönként determinisztikusan mintált ({2463B082-…}) — a host ugyanis a plugint a CLASS FUID alapján azonosítja, nem a mappa vagy a név alapján, ezért két kör CSAK különböző FUID-dal létezhet két külön pluginként. A KOEGZISZTENCIA-SZONDA a R38-as ÉS a R40-es bundle-t EGY FOLYAMATBAN tölti be: mindkét gyár a saját osztályával válaszol, a nevek pontosan a kör-taggel térnek el, a lockstep hang BIT-AZONOS (144 000/144 000 minta), a state blobok bájt-azonosok ('OVR1' v5, 552 bájt) és a régi kör szessziója az új körbe restorolva azonosan hajtja a motort. A DSP (16.6.0) és az 50-paraméteres felület változatlan; plugin-identitás 1.2.0 → 1.3.0." : di === 6 ? "A 38. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) Linux x64 natív build — a STABILIZÁLT LOW END SZAKASZZAL (16.6.0): a felhasználó által jelentett „furcsa középtartományos zaj” gyökérokát a VALÓDI motor-detektor adatfolyamán mérte és reprodukálta az r38 flicker-szonda (polifon basszuson a nyers becslés 66/76/139 Hz között villog; a 16.5.1 lineáris EMA-ja köztes hangokra átlagolta + FM-kenődést kent a vonalakra, a re-lock SNAP pedig az épp aktuális jelölthez ugrott). A javítás HÁROM törvény: (1) a HANGMAGASSÁG-STABILIZÁTOR — 7-elemű gördülő medián-gyűrű a nyers becslésekből, medián-alapú re-lock seed, 20 centes deadband 60 cent/s creep-pel (a statikus hiba konvergál), 2500 cent/s LOG-tartományú slew, cél-stabilitási fagyasztás (a váltakozó cél sosem mozgatja a generátort), és sávon-túli ugrásnál 30 ms megerősítés után azonnali adoptálás — a mért eredmény: S3-mix comb-koherencia 0.586 → 0.962, a fésű-f0 vándorlása 11.12 → 1.26 Hz; a 60/90 váltakozó flip a köztes 75 Hz helyett a TÉNYLEGES 60.0 Hz-en tart; (2) a RÉTEG AM-SIMÍTÓ — a generált rétegek a kulcs-burkoló 15 ms one-pole másolatán lovagolnak (a hiányzó-alaphang sávban az AM-áthallás −40.9 → −51.8 dB); (3) a SZÓLÓ TÖRVÉNY — „Low End Solo” paraméter (id 49: 0=ki, 1=csak sub, 2=csak harmonikusok, 3=mindkét réteg): a nyers jel a 5 ms kapu-ramp törvénnyel PONTOSAN nullára fade-el, a szólózott-réteg kapuja zár — a state blob v5 (a v1–v4 szessziók betölthetők, a szóló bit-semleges 0 default). A szerkesztő Low End paneljén SOLO-ciklus kapcsoló (a golden keret tudatosan re-pin-elve), a webes belehallgatás új „Rétegek” módot és stabilizált-f0 telemetriát kapott. A suite 143 → 147 case (négy r38 kapu), MINDEN régi pin-érték változatlan; a mátrix: core 147/147 Release ÉS ASan/UBSan, wrapper 22/22, modul 19/19, ui 13/13, validator 47/47. A csomagban: a Linux .vst3 bundle, README, az R38 riport, az ellenőrzési naplók, a szonda before/after kimenetei és forrása, és az új screenshotok. ŐSZINTE MEGJEGYZÉS: a Windows PE-iker ebben a környezetben nem újraépíthető (a Zig eszközlánc hiányzik) — a Linux bundle száll, a Windows-újraépítés elhalasztva (a riportban dokumentálva)." : di === 7 ? "A 37. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — a MEGERŐSÍTETT LOW END SZAKASZZAL (16.5.2): az R36 audit F7b megfigyelése javítássá lépett elő — a HOZZÁADOTT rétegek (sub + harmonikus bank) mostantól HIBRID auto-headroom törvényt hordoznak (a mintapontnyi egység-szükséglet, hiányának min-tartása mint sima cél le 10 ms / fel 300 ms, és egy mintapontos maradék-megfogó), így a szakasz kimenete SOHA nem lépi túl a 0 dBFS-t a rétegek miatt (mérve: a 16.5.1 2.9765 csúcsa → pontosan 1.000000) — miközben a pass-through-t SOHA nem érinti, és clip-mentes anyagon a gain PONTOSAN 1.0 marad (a szorzás kihagyódik — a kiszállított 16.5.1 források ellen 0/48000 eltérő minta, 4/4 konfiguráció). A szerkesztő Low End paneljén új STATUS sor: élő f0, konfidencia-referencia és a SUB/HARM tartomány-ablak indikátorok. A suite 141 → 143 case (r37_headroom_safety + r37_safety_transparent), MINDEN régi pin-érték változatlan; ui 12 → 13 (low_end_status), a golden keret tudatosan re-pin-elve. A csomagban: mindkét .vst3 bundle + PDB, README, az R37 riport, az ellenőrzési naplók, a cross-version szonda kimenete és forrása, és az új screenshotok." : di === 8 ? "A 36. kör buildje (az előző kör leszállítása — a mostani e buildet erősíti meg): a PitchLab Harmonizer mindkét platformon a JAVÍTOTT LOW END SZAKASZZAL (16.5.1): az audit mind az öt javításával (az ELŐRE forgó Goertzel-rotáció; a kapuk leülepedéséig halasztott újravetés; a nyers-mid Goertzel-history; a 25 ms hangmagasság-simítás re-lock SNAP-pal; ÉS a FLYWHEEL — a generátorok sosem állnak meg egy mintában). A bit-semleges default megmaradt — a négy r15 referencia-hash érintetlen; a suite 138 → 141 case (3 új r36 kapu). A csomagban: mindkét .vst3 bundle + PDB, README, a teljes R36 AUDIT riport, a naplók, a szonda-kimenetek és a screenshotok." : di === 9 ? "Az R35 build (a 35. kör leszállítása — az audit ELŐTTI build, összehasonlási alapként megőrizve): a lánvégén LOW END szakasz — SUB (hangmagasság-követett szub-oktáv szinusz) + HARMONIKUSOK (a hiányzó-alaphang bank) + LOW DUCK — az R31 telemetria meghajtásával, bit-semleges defaulttal, state blob v4-gyel és a LOW END paneles szerkesztővel (784×520). A 36. kör auditja és a 37. kör megerősítése e build generátorit javította. A csomagban: mindkét .vst3 bundle + PDB, README, az R35 riport ÉS a teljes kutatási rekord, a naplók és a screenshotok." : di === 10 ? "A 34. kör buildje (R34.1 — a voices-stepper hotfixszel): a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — az ÚJ LÁNC VÉGI SZTEREO WIDTH-SZAKASZSZAL: a \"Stereo Width\" paraméter (id 38, [0,1]) a DSP-lánc legvégén szabályozza a sztereó képet, teljesen monóra összehúzható, ÉS a hang energiáját korrekció-adaptívan megtartja (dual-mono: exakt egység; korrelálatlan: +3 dB; ellentétes fázis: őszinte +6 dB clamp). A default (width=1) BIT-SEMLEGES — az r15acc determinizmus-hash változatlan, a 115 régi core-teszt érintetlen. R34.1 HOTFIX: a jelentett voices-stepper hiba (a gyors azonos-pontos \"+\",\"+\" párt a dupla-kattintás-detektor resetként nyelte el — \"néha nem reagál, néha 1-re áll vissza\") gyökeresen javítva: a diszkrét vezérlők minden kattintásra lépnek/flipelnek, új azonos-pontos regressziós pinekkel pin-elve; a golden render hash változatlan. A csomagban: mindkét .vst3 bundle + PDB, README, az R34 riport (a §7 hotfix-addendummal) ÉS a teljes kutatási rekord (opcióterep A–F + a döntés + a korrekciós jegyzet), az R34.1 ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-képen a WIDTH csúszka 60%-on)." : di === 11 ? "A 33. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0, a rögzített R32 pipeline) — az új MINIMALISTA SZERKESZTŐVEL: fix 784×416 szoftveresen renderelt IPlugView, mind a 38 paraméter elérhető a kvantált rácson (dupla-kattintás = gyári alapérték), az R31 vendor-telemetria élő panelje (hangonkénti Hz / cent / konfidencia / glide-arány + dirty-bit LED-ek). Nincs VSTGUI és nincs font-stack: beágyazott 5×7 bitmap-font, core Xlib (Linux) / user32+gdi32 (Windows). A kör korona-vizsgálata az X11 PIXEL-IDENTITÁS: a szerveroldali ablak pixelei bit-azonosak a renderer pufferével valódi X-szerveren; a golden render pin (FNV-1a 0x0f80c7f43a8358ad) a layoutot, a fontot és a palettát rögzíti. A csomagban: mindkét .vst3 bundle + PDB, telepítő- és host-szerzői README, az R33 riport, a teljes ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-preset kép élő telemetriát mutat — nem mock-up, a renderer saját kimenete)." : di === 12 ? "A 32. kör Windows buildje — az előző kör leszállítása: a PitchLab Harmonizer Windows x64 PE32+ modulja az R31 telemetriával és a gépikód-ellenőrzött SIMD réteggel (ymm=275). Részletek az R32 riportban. a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 statikus audit leleteivel — m02-stílusú hangmagasság-telemetria (id 7..13: cent C4-től −65535 szeninellel, frekvenciaarány, Q23 n/(n+8), sqrt(frac·(1−2⁻²³)) grain-fázis, konfidencia, kapuzott ∓cent ikrek), hangonkénti blokk-sebességű poller atomic dirty-bit fanout-tal (bit = hang*8 + (id−7), 56 élő bit), vendor-interfész (IPitchTelemetry, IID D1A60F31-…) a queryInterface-n át — a 38 paraméteres automatizálási felület és a state blob byte-ra fagyva —, és a latencia-igazság értesítés (restartComponent(kLatencyChanged) pontosan a változáskor). A csomagban: a .vst3 bundle, telepítő- és host-szerzői README az interfész-specifikációval, az R31 riport és az ellenőrzési naplók." : di === 13 ? "A 31. kör demó buildje — az előző kör leszállítása: a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 audit leleteivel, az IPitchTelemetry vendor-interfésszel és a latencia-igazság értesítéssel. Részletek az R31 riportban. 16 dokumentum (forrás-összehasonlítás, kanonikus matematikai levezetés, ablak/lag/latencia tanulmány, variáns-taxonómia, decimáló szűrő tanulmány, confidence/voicing tanulmány, Step-6 valós idejű tanulmány, benchmark protokoll és eredmények, döntési rekord), a kanonikus YIN referencia implementáció (12/12 — FFT-gyorsítás ekvivalenciája 3.7e-9 relatív hibán belül bizonyítva), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix (a motor Decimated módja: 0.02 cent medián, 361 ns/minta síkban 44.1–192 kHz-ig), a független Pitch Control Layer (290/290 elfogadási teszt — lock/hold/outlier/oktáv/jitter/glissando/recovery), az R22 mérési harnes mind a nyolc §27 javítása (58 hamis 2000 Hz-es határcella eltávolítva, a verdiktumok 141/18/31/170 null eltéréssel reprodukálva), és a négy felhasználói tünet gyökérok-vizsgálata: a NaN/Inf propagáció reprodukálva ÉS javítva (rögzített motor-delta), a kattogás-mechanizmus megmérve (spacing-commit ugrások mozgás+jitter alatt — a default 8 ms crossfade véd), a dual-mono sztereó bit-exakt a natív ÉS a valódi VST3-modul szintjén (12/12), a build-különbségek 3.8–58× CPU-n mérve." : di === 14 ? "A 23. kör teljes kutatási csomagja: 16 dokumentum, a kanonikus YIN referencia (12/12), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix, a független Pitch Control Layer (290/290) és a négy felhasználói tünet gyökérok-vizsgálata. Részletek az R23 riportban." : di === 15 ? "A 22. kör leszállított bizonyítékarchívuma — az R23 kiinduló alapvonala (SHA-256 782e7ab8…, újraellenőrizve). Tartalmazza a Minimum Pitch jelútvonal teljes 8 szintű láncolatát, az egységesített spacing-kaput, a 360 cellás mátrixot és a 100/100 alapvonál-tesztcsomagot — minden, amire az R23 épült." : "A 21. kör bizonyítékarchívuma — a teljes R21 kutatási fa (633 fájl: natív forrás, dokumentumok, PoC-mérések és a háromvariáns Windows-kiadás validációs láncolata: Lagrange6 / ObsKernel6 / Lagrange6+ObsKernel6). A körök közti bináris-azonosság és visszamenőleges alapvonal-ellenőrzés céljából őrizzük meg."} </p> <div className="mt-3 flex flex-wrap gap-2"> <Badge variant="outline" className="max-w-full truncate font-mono text-[11px]"> {entry.fileName} </Badge> <Badge variant="outline" className="text-[11px]"> {formatBytes(entry.sizeBytes)} </Badge> <Badge variant="outline" className="h-auto max-w-full whitespace-normal text-left text-[11px] font-normal leading-relaxed"> {di === 0 ? "Linux x64 VST3 · PitchLab_Lagrange6_Balanced_R44.vst3 (a kör-tagolt identitás: semmi sem íródik felül) · core 171/171 Release + ASan/UBSan (8 új r44 kapu) · wrapper 31/31 (a korona: a processzor kórus-alkalmazása bit-azonos a kézzel vezetett törvénnyel) · a REGISZTER-ABLAK [−14,+16] st + a SZEKCIÓS DUPÁLÁS + a létszám a zeneé · preset pack 28 program (Sunday Choir, Chamber Choir, Antiphonal Choir, Cathedral Choir) · koegzisztencia-szonda R43 vs R44: MINDEN TÖRVÉNY ÁLL (a négy spektrális mód 0/144 000 bit-azonos) · a 12-énekes kórus-tick 28,79× realtime" : di === 1 ? "Windows x64 PE32+ VST3 + PDB · PitchLab_Lagrange6_Balanced_R43.vst3 (genuine MS x64 ABI, 712 192 bájt) · gépikód-ellenőrzött SIMD: ymm=275 vfmadd=26 cpuid=3 xgetbv=1 (AZONOS az R32-W rekorddal és minden Linux-ikerrel) · 24 presetes pack a bundle-ben + standalone · az R43 FUID {204236E4-…} + az IPitchTelemetry IID a binárisban · 12 Windows rendszer-DLL import (GDI32 = a Win32 editor-réteg) · a Linux iker teljes mátrixa zöld: 163/163 ×2, 30/30, 19/19, 47/47, 13/13, koegzisztencia MINDEN TÖRVÉNY ÁLL" : di === 2 ? "Linux x64 VST3 · PitchLab_Lagrange6_Balanced_R43.vst3 (a kör-tagolt identitás: semmi sem íródik felül) · core 163/163 Release + ASan/UBSan (7 új r43 kapu) · wrapper 30/30 · preset pack 24 program · koegzisztencia-szonda R42 vs R43: MINDEN TÖRVÉNY ÁLL · lockstep 144 000/144 000 bit-azonos · a dinamikus tick 2,3% CPU" : di === 3 ? "Linux x64 VST3 · A 16 HANG + AZ R GOMB + A 18 PRESETES PACK (CHORD ARCHITECTURE I) · core 156/156 Release + ASan/UBSan (6 új r42 kapu) · wrapper 26/26 · a 16-parciális Harmonic Series a valódi modulon megmérve · mono 16 hang 24,96× realtime 48 kHz-en" : di === 4 ? "Linux x64 VST3 · AZ E3-PLAFON TÖRVÉNYE (a harmonikus bank sosem az E3-vonal fölött) · core 147/147 Release + ASan/UBSan · koegzisztencia-szonda R40 vs R41: a 195–390 Hz-es stack ELTŰNT, a mély oktáv-vonal 2,4×-re sűrűsödik · default lockstep 144 000/144 000 bit-azonos" : di === 5 ? "Linux x64 VST3 · AZ ELSŐ KÖR-TAGOLT IDENTITÁS (processor FUID {2463B082-…}, a bundle PitchLab_Lagrange6_Balanced_R40.vst3) · state blob v5 (552 bájt) · koegzisztencia-szonda R38 vs R40 · lockstep BIT-AZONOS" : di === 6 ? "Linux x64 VST3 · a STABILIZÁLT low end (medián-gyűrű + AM-simító + SOLO) · core 147/147 Release + ASan/UBSan · S3 comb-koherencia 0.586 → 0.962 · AM-áthallás −40.9 → −51.8 dB · 60/90 flip a TÉNYLEGES 60.0 Hz-en" : di === 7 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 143/143 (+2 új r37 kapu, minden régi pin változatlan) · a HOT csúcs 2.9765 → pontosan 1.000000 · clip-mentes: 0/48000 eltérő minta a 16.5.1 ellen · ui 13/13 (+low_end_status) · STATUS sor a szerkesztőben" : di === 8 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 141/141 (+3 új r36 kapu) · a 2 kritikus + 3 mérsékelt javítás · 19.6× → 1.0× dip-lépés · fázis-törvény 0.024°-ra pin-elve" : di === 9 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 138/138 (+12 új r35 kapu) · ui 12/12 · modul 19/19 · 25.6× sub-tisztaság · 95× anti-IMD" : di === 10 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · core 126/126 · ui 11/11 (+same-spot pinek) · modul 18/18 · +0.013 dB energia · R34.1 hotfix" : di === 11 ? "Linux x64 + Windows x64 PE32+ VST3 + PDB · pixel-identitás bizonyíték · ui 11/11 · iker 115/115" : di === 12 ? "Windows x64 PE32+ VST3 + PDB · gépikód-ellenőrzött (ymm=275) · iker 115/115" : di === 13 ? "Linux x86-64 VST3 · validator 47/47 · modul 16/16" : di === 14 ? "93 fájl · 16 dokumentum · friss cmake-build 100/100" : di === 15 ? "638 fájl · R23-alapvonal" : "632 fájl · alapvonal"} </Badge> </div>
                  {di === 0 ? (
                    <div className="mt-4 grid gap-4 sm:grid-cols-2">
                      <figure className="min-w-0">
                        <a href="/r44_editor_demo.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r44_editor_demo.png"
                            alt="A PitchLab szerkesztő demo-preset állapotban (R44 build): a CHORD panelen a Cathedrals KÓRUS receptje — „12 voices - 7 tones” (az R44 recept-cenzus sora), MOTION/DRIFT/PAN élő értékekkel, a LOW END panelen SUB + HARMONICS bekapcsolva, élő telemetriával — a renderer valódi kimenete"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={656}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Demó-preset + ÉLŐ telemetria: a CHORD panelen a Cathedrals kórusa — az R44 recept-cenzus sora „12 voices - 7 tones” mutatja a szekciós duplázást (12 énekes 7 hangon); a MOTION/DRIFT/PAN mezők élő értékei — a renderer valódi kimenete
                        </figcaption>
                      </figure>
                      <figure className="min-w-0">
                        <a href="/r44_editor_default.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r44_editor_default.png"
                            alt="A PitchLab szerkesztő R44 gyári alapértékeken: a LOW END panel mindkét szekciója KI (bit-semleges default), a CHORD panel MODE/SEED/R sorai, a footer identitássora „R44 - FIXED 784x656” — pontosan ez a keret van pin-elve a golden render tesztben (FNV-1a 0x8cd815cdec01781e)"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={656}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Gyári alapérték felület (mindkét LOW END szekció KI = bit-semleges) — a tudatosan újra-pin-elt golden keret (FNV-1a 0x9574cf7dcb479c22)
                        </figcaption>
                      </figure>
                    </div>
                  ) : null}
                  {di === 2 ? (
                    <div className="mt-4 grid gap-4 sm:grid-cols-2">
                      <figure className="min-w-0">
                        <a href="/r43_editor_demo.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r43_editor_demo.png"
                            alt="A PitchLab szerkesztő demo-preset állapotban (R40 build): 4 aktív hang, élő telemetria, a LOW END panelen SUB és HARMONICS bekapcsolva — ÉS a fejléc jobb szélén a KÖR-TAGOLT variáns-címke: „PitchLab Harmonizer Lagrange6 Balanced R40” (a 40. kör látható változása) — a renderer valódi kimenete"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={656}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Demó-preset + ÉLŐ telemetria, a LOW END panelen SUB + HARMONICS bekapcsolva — a renderer valódi kimenete; a fejléc jobb szélén a kör-tagolt variáns-címke „… Balanced R40” (az R40 build saját renderelése — ez a keret van pin-elve a golden render tesztben)
                        </figcaption>
                      </figure>
                      <figure className="min-w-0">
                        <a href="/r43_editor_default.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r43_editor_default.png"
                            alt="A PitchLab szerkesztő R40 gyári alapértékeken: a LOW END panel mindkét szekciója KI (bit-semleges default), a fejléc variáns-címkéje „PitchLab Harmonizer Lagrange6 Balanced R40” — pontosan ez a keret van pin-elve a golden render tesztben (FNV-1a 0x9574cf7dcb479c22)"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={656}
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
