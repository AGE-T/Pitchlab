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
  { label: "Kör", value: "Round 35 · A LÁNC VÉGI LOW END SZAKASZ — sub + basszus-harmonikusok (a felhasználó kérésére: \"a láncba kellene egy sub, és egy bass harmonikusokat generáló dsp\" — LOVEND/R-Bass termékosztály; először kutatás, majd a jóváhagyott implementáció) · a jóváhagyott döntés: B opció (hangmagasság-követett szub-szinusz) + E opció (hangmagasság-követett harmonikus bank) a G elrendezésben, a MÁR MEGLÉVŐ R31 telemetria meghajtásával (az id-7 hangtörvény + az id-11 periodicitás, 0.80 kapu + a R23 100 ms hold — nulla új analízis a fő úton)" },
  { label: "A SUB szekció", value: "hangmagasság-követett szub-oktáv szinusz: phi += 2π·(f0/2^oktáv)/fs (1 vagy 2 oktávval a követett basszushang alatt), a kulcssáv-burkolón lovagol (LP2 a crossoveren, 5 ms támadás / 100 ms lecsengés), kapuzva a konfidencián (periodicitás ≥ 0.80, 100 ms hold) ÉS a tartományon (20..60 Hz állítható) · mono-centrált, a R34 width-szakasz ELŐTT besúrva (a mid-út exakt — a sub bármilyen width-nél középen marad) · oktávváltás ~10 ms kapu-dipen át, a fázis-akkumulátor fut tovább" },
  { label: "A HARMONIKUSOK szekció", value: "a hiányzó-alaphang bank: Σ gₙ·sin(n·θ), n = 2..6, gₙ = lerp(1/n, 1, shape) RMS-normalizálva, a crossover felett 2. rendű Butterworth HP-n · HARMONIKUS-CSAK sor a követett f0-n (az anti-IMD garancia, amit a waveshaping család nem adhat) · Goertzel fázis-újravetés kapu-újranyitáskor (konstruktív a valódi harmonikusokkal a hangindításoknál) · Low Duck: a \"kis hangfal\" keresztátmenet — a VALÓDI mély sáv jön le, ahogy a harmonikus réteg felmegy" },
  { label: "A két kapu, amit a tesztek kikényszerítettek", value: "(1) a LOW DUCK-nak FÁZISEXAKT komplementer egypólusú párosnak kell lennie (LP1+HP1 ≡ x mintapontosan; egy naiv 2. rendű kivonás ~64°-rotálja a sávot 0.7·fc-nél és a kvázi-változatlanul hagyja az alaphangot — mérve 0.7% vs 68% csökkentés) · (2) az oktávváltásnak futnia kell hagynia a sub fázis-akkumulátorát a kapu-dipen át (a nyitott kapunál való fázis-visszaállítás = egymintás kattanás, 0.27 az 0.007 steady lejtőnél — a kapu elkapta)" },
  { label: "Paraméterek és állapot", value: "10 új paraméter (id 39..48, a \"Low End\" egység): Sub Enable / Level (dB) / Octaves (1|2) / Range-Lo / Range-Hi, Harmonics Enable / Level / Shape, Low Duck, Low Crossover — minden korábbi id VÁLTOZATLAN · state blob v4 (544 bájt; v3/v2/v1 szessziók bit-semleges defaultokkal töltenek vissza) · a szerkesztő LOW END panelt kapott (C/D sorok) — a nézet 784×416 → 784×520 (dokumentált újra-pin; a golden keret 0xea44928190814605) · a default BIT-SEMLEGES: mindkét szekció KI + duck 0" },
  { label: "Ellenőrzés", value: "core 138/138 Release ÉS ASan/UBSan/LSan (126 régi case VÁLTOZATLAN — a négy r15 referencia-hash érintetlen — + 12 új r35 kapu) · wrapper 22/22 (49-paraméteres felület, state v4/v3/v2 back-compat) · ui 12/12 (low_end_controls: mind a 10 vezérlő) · modul-integráció 19/19 (a low_end_module eset a SZÁLLÍTOTT .so-n: a szub-oktáv 41.5 Hz mérve valódi paraméter-queue-n át, mono-centrum, bypass-kapu bit-exact) · validator 47/47 · Windows gépikód-rekord AZONOS az R32-W/R33-W/R34-W rekorddal (ymm=275 vfmadd=26 cpuid=3 xgetbv=1)" },
  { label: "Mérőszámok", value: "sub-tisztaság: egyetlen vonal f0/2-nél, 25.6× dominancia · harmonikus sor: 1/n (0.261/0.191/0.146/0.117/0.097), a nem-harmonikus maradék 95×-re lejjebb · hiányzó alaphang (duck 100%): az alaphang 32%-ra, a kimenet periodikus marad f0-n (autokorreláció 0.9999 — residue pitch) · onset-késés 62.5 ms (a dokumentált 250 ms határon belül) · determinizmus: szkriptelt automatizálás két futtatásban BIT-azonos · RT: 0 allokáció" },
];

export function ReportViewer({
  markdown,
  delivery,
}: {
  markdown: string;
  delivery?: Delivery[] | null;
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
                Octavox Research — 35. kör
              </h1>
              <p className="line-clamp-2 text-xs text-muted-foreground sm:text-sm sm:line-clamp-none">
                A lánc végének LOW END szakasza: sub-oktáv generátor + basszus-harmonikus bank a PitchLab DSP-lánc végén, a R34 width-szakasz ELŐTT (a generált rétegek mono-centráltak és a width-szakasz exakt mid-útján lovagolnak) · a meghajtás a MÁR MEGLÉVŐ R23 tracker (R31 telemetria: f0 + periodicitás) — nulla új analízis a fő úton · a SUB egy tiszta, tartomány-kapuzott szub-oktáv szinusz (1|2 oktáv), a HARMONIKUSOK a hiányzó-alaphang pszichoakusztikai bank (n=2..6, 1/n..equal alak, anti-IMD garanciával), a LOW DUCK a \"kis hangfal\" keresztátmenet fázisexakt komplementer egypólusú párossal · a default BIT-SEMLEGES — mindkét szekció KI, a négy r15 referencia-hash változatlan · a tesztek két implementációs igazságot kényszerítettek ki (a fázis-exakt duck; a futó fázis az oktávváltásnál) — dokumentálva · state blob v4 (a régi szessziók kompatibilisek) · a szerkesztő LOW END panelt kapott (784×520) · Eventide Octavox RE statikus reverzibilis projektEventide Octavox RE statikus reverzibilis projekt</p>
            </div>
            <Badge
              className="bg-emerald-600 hover:bg-emerald-600 dark:bg-emerald-500 dark:hover:bg-emerald-500"
              variant="default"
            >
              ROUND 35 · KÉSZ
            </Badge>
          </div>
          <div
            className="mt-3 flex gap-2 overflow-x-auto pb-0.5 sm:flex-wrap sm:overflow-visible sm:pb-0 [scrollbar-width:none] [&::-webkit-scrollbar]:hidden"
            aria-label="Kör összefoglaló adatok"
          >
            {META.map((m) => (
              <Badge
                key={m.label}
                variant="outline"
                className="h-auto shrink-0 whitespace-nowrap text-left text-[11px] font-normal leading-relaxed sm:max-w-full sm:whitespace-normal"
              >
                <span className="text-muted-foreground">{m.label}:</span>&nbsp;{m.value}
              </Badge>
            ))}
          </div>
        </div>
      </header>

      <main className="mx-auto w-full max-w-6xl flex-1 px-4 py-6 sm:px-6 sm:py-10">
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
                      {di === 0 ? "R35 low end szakasz (sub + basszus-harmonikusok) — letöltés (az aktuális kör buildje: Linux + Windows)" : di === 1 ? "R34.1 sztereo szélesség + voices-stepper hotfix — letöltés (az előző kör buildje)" : di === 2 ? "R33 minimalista szerkesztő — letöltés" : di === 3 ? "R32 Windows x64 demó — letöltés" : di === 4 ? "R31 Linux demó VST3 — letöltés" : di === 5 ? "R23 eredménycsomag — letöltés (az utolsó archivált kör)" : di === 6 ? "R22-baseline archívum — letöltés" : "Helyreállított R21-alapvonal — letöltés"}
                    </h2>
                  </div>
                  <p className="mt-1.5 max-w-2xl text-xs leading-relaxed text-muted-foreground sm:text-sm">
                    {di === 0
                      ? "A 35. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — az ÚJ LÁNC VÉGI LOW END SZAKASZZAL: SUB (hangmagasság-követett szub-oktáv szinusz, 1|2 oktáv, tartomány-kapu, a kulcssáv-burkolón lovagolva) + HARMONIKUSOK (a hiányzó-alaphang bank: n=2..6, 1/n-től equal alakig, anti-IMD garanciával) + LOW DUCK (a \"kis hangfal\" keresztátmenet, fázisexakt komplementer egypólusú párossal). A meghajtás a MÁR MEGLÉVŐ R23 tracker (R31 telemetria) — nulla új analízis a fő úton. A default BIT-SEMLEGES — mindkét szekció KI, a négy r15 referencia-hash változatlan, a 126 régi core-teszt érintetlen. 10 új paraméter (id 39..48), state blob v4 (a régi szessziók kompatibilisek), a szerkesztő új LOW END panellel (784×520). A csomagban: mindkét .vst3 bundle + PDB, README, az R35 riport ÉS a teljes kutatási rekord (opcióterep A–H + a döntés), az ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-képen a SUB és a HARMONICS bekapcsolva, LOW DUCK 45%)."
                      : di === 1
                      ? "A 34. kör buildje (R34.1 — a voices-stepper hotfixszel): a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0) — az ÚJ LÁNC VÉGI SZTEREO WIDTH-SZAKASZSZAL: a \"Stereo Width\" paraméter (id 38, [0,1]) a DSP-lánc legvégén szabályozza a sztereó képet, teljesen monóra összehúzható, ÉS a hang energiáját korrekció-adaptívan megtartja (dual-mono: exakt egység; korrelálatlan: +3 dB; ellentétes fázis: őszinte +6 dB clamp). A default (width=1) BIT-SEMLEGES — az r15acc determinizmus-hash változatlan, a 115 régi core-teszt érintetlen. R34.1 HOTFIX: a jelentett voices-stepper hiba (a gyors azonos-pontos \"+\",\"+\" párt a dupla-kattintás-detektor resetként nyelte el — \"néha nem reagál, néha 1-re áll vissza\") gyökeresen javítva: a diszkrét vezérlők minden kattintásra lépnek/flipelnek, új azonos-pontos regressziós pinekkel pin-elve; a golden render hash változatlan. A csomagban: mindkét .vst3 bundle + PDB, README, az R34 riport (a §7 hotfix-addendummal) ÉS a teljes kutatási rekord (opcióterep A–F + a döntés + a korrekciós jegyzet), az R34.1 ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-képen a WIDTH csúszka 60%-on)."
                      : di === 2
                      ? "A 33. kör buildje: a PitchLab Harmonizer (Lagrange6 Balanced) mindkét platformon — Linux x64 natív build ÉS Windows x64 cross-build (Zig 0.13.0, a rögzített R32 pipeline) — az új MINIMALISTA SZERKESZTŐVEL: fix 784×416 szoftveresen renderelt IPlugView, mind a 38 paraméter elérhető a kvantált rácson (dupla-kattintás = gyári alapérték), az R31 vendor-telemetria élő panelje (hangonkénti Hz / cent / konfidencia / glide-arány + dirty-bit LED-ek). Nincs VSTGUI és nincs font-stack: beágyazott 5×7 bitmap-font, core Xlib (Linux) / user32+gdi32 (Windows). A kör korona-vizsgálata az X11 PIXEL-IDENTITÁS: a szerveroldali ablak pixelei bit-azonosak a renderer pufferével valódi X-szerveren; a golden render pin (FNV-1a 0x0f80c7f43a8358ad) a layoutot, a fontot és a palettát rögzíti. A csomagban: mindkét .vst3 bundle + PDB, telepítő- és host-szerzői README, az R33 riport, a teljes ellenőrzési naplók és a KÉT VALÓDI RENDER screenshot (a demo-preset kép élő telemetriát mutat — nem mock-up, a renderer saját kimenete)."
                      : di === 3
                      ? "A 32. kör Windows buildje — az előző kör leszállítása: a PitchLab Harmonizer Windows x64 PE32+ modulja az R31 telemetriával és a gépikód-ellenőrzött SIMD réteggel (ymm=275). Részletek az R32 riportban. a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 statikus audit leleteivel — m02-stílusú hangmagasság-telemetria (id 7..13: cent C4-től −65535 szeninellel, frekvenciaarány, Q23 n/(n+8), sqrt(frac·(1−2⁻²³)) grain-fázis, konfidencia, kapuzott ∓cent ikrek), hangonkénti blokk-sebességű poller atomic dirty-bit fanout-tal (bit = hang*8 + (id−7), 56 élő bit), vendor-interfész (IPitchTelemetry, IID D1A60F31-…) a queryInterface-n át — a 38 paraméteres automatizálási felület és a state blob byte-ra fagyva —, és a latencia-igazság értesítés (restartComponent(kLatencyChanged) pontosan a változáskor). A csomagban: a .vst3 bundle, telepítő- és host-szerzői README az interfész-specifikációval, az R31 riport és az ellenőrzési naplók."
                      : di === 4
                      ? "A 31. kör demó buildje — az előző kör leszállítása: a PitchLab Harmonizer (Lagrange6 Balanced, Linux x86-64) az R26–R30 audit leleteivel, az IPitchTelemetry vendor-interfésszel és a latencia-igazság értesítéssel. Részletek az R31 riportban. 16 dokumentum (forrás-összehasonlítás, kanonikus matematikai levezetés, ablak/lag/latencia tanulmány, variáns-taxonómia, decimáló szűrő tanulmány, confidence/voicing tanulmány, Step-6 valós idejű tanulmány, benchmark protokoll és eredmények, döntési rekord), a kanonikus YIN referencia implementáció (12/12 — FFT-gyorsítás ekvivalenciája 3.7e-9 relatív hibán belül bizonyítva), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix (a motor Decimated módja: 0.02 cent medián, 361 ns/minta síkban 44.1–192 kHz-ig), a független Pitch Control Layer (290/290 elfogadási teszt — lock/hold/outlier/oktáv/jitter/glissando/recovery), az R22 mérési harnes mind a nyolc §27 javítása (58 hamis 2000 Hz-es határcella eltávolítva, a verdiktumok 141/18/31/170 null eltéréssel reprodukálva), és a négy felhasználói tünet gyökérok-vizsgálata: a NaN/Inf propagáció reprodukálva ÉS javítva (rögzített motor-delta), a kattogás-mechanizmus megmérve (spacing-commit ugrások mozgás+jitter alatt — a default 8 ms crossfade véd), a dual-mono sztereó bit-exakt a natív ÉS a valódi VST3-modul szintjén (12/12), a build-különbségek 3.8–58× CPU-n mérve."
                      : di === 5
                      ? "A 23. kör teljes kutatási csomagja: 16 dokumentum, a kanonikus YIN referencia (12/12), a 15 jel × 4 mintavételi frekvencia × 7 variáns detektor-mátrix, a független Pitch Control Layer (290/290) és a négy felhasználói tünet gyökérok-vizsgálata. Részletek az R23 riportban."
                      : di === 6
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
                      {di === 0 ? "36 fájl · Linux x64 + Windows x64 PE32+ VST3 + PDB · core 138/138 (+12 új r35 kapu) · ui 12/12 · modul 19/19 · 25.6× sub-tisztaság · 95× anti-IMD" : di === 1 ? "37 fájl · Linux x64 + Windows x64 PE32+ VST3 + PDB · core 126/126 · ui 11/11 (+same-spot pinek) · modul 18/18 · +0.013 dB energia · R34.1 hotfix" : di === 2 ? "20 fájl · Linux x64 + Windows x64 PE32+ VST3 + PDB · pixel-identitás bizonyíték · ui 11/11 · iker 115/115" : di === 3 ? "18 fájl · Windows x64 PE32+ VST3 + PDB · gépikód-ellenőrzött (ymm=275) · iker 115/115" : di === 4 ? "13 fájl · Linux x86-64 VST3 · validator 47/47 · modul 16/16" : di === 5 ? "93 fájl · 16 dokumentum · friss cmake-build 100/100" : di === 6 ? "638 fájl · R23-alapvonal" : "632 fájl · alapvonal"}
                    </Badge>
                  </div>
                  {di === 0 ? (
                    <div className="mt-4 grid gap-4 sm:grid-cols-2">
                      <figure className="min-w-0">
                        <a href="/r35_editor_demo.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r35_editor_demo.png"
                            alt="A PitchLab szerkesztő R35 demo-preset állapotban: 4 aktív hang, V3 némítva, élő telemetria, az ÚJ LOW END panelen a SUB és a HARMONICS bekapcsolva (LOW DUCK 45%) — a renderer valódi kimenete"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={520}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Demó-preset + ÉLŐ telemetria, a LOW END panelen SUB + HARMONICS bekapcsolva (LOW DUCK 45%) — a renderer valódi kimenete, nem mock-up
                        </figcaption>
                      </figure>
                      <figure className="min-w-0">
                        <a href="/r35_editor_default.png" target="_blank" rel="noopener noreferrer" className="block overflow-hidden rounded-md border">
                          <img
                            src="/r35_editor_default.png"
                            alt="A PitchLab szerkesztő R35 gyári alapértékeken: a LOW END panel mindkét szekciója KI (bit-semleges default), a többi vezérlő a gyári értékeken — pontosan ez a keret van pin-elve a golden render tesztben"
                            className="block w-full bg-[#17191D]"
                            width={784}
                            height={520}
                          />
                        </a>
                        <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                          Gyári alapérték felület (mindkét LOW END szekció KI = bit-semleges) — a tudatosan újra-pin-elt golden keret (FNV-1a 0xea44928190814605)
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
