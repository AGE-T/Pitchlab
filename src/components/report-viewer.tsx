"use client";

import { useEffect, useMemo, useState } from "react";
import { useTheme } from "next-themes";
import {
  Check,
  Copy,
  Download,
  FileArchive,
  Moon,
  Sun,
} from "lucide-react";
import { Badge } from "@/components/ui/badge";
import { Button } from "@/components/ui/button";
import { Card, CardContent } from "@/components/ui/card";
import { Separator } from "@/components/ui/separator";
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from "@/components/ui/table";
import { cn } from "@/lib/utils";
import type { DeliveryEntry, RoundDoc, RoundInfo } from "@/lib/rounds";
import { RoundArchive } from "@/components/round-archive";

// ---------------------------------------------------------------------------
// The page shell — R50 "the friendly web surface". Four in-page sections with
// a sticky anchor nav (scrollspy), a light/dark theme toggle, the current
// round's hero + at-a-glance, the delivery area (featured current build +
// the full history), the browser audition, the round archive, and a footer
// that sticks to the bottom of the viewport (min-h-screen + mt-auto).
// ---------------------------------------------------------------------------

const SECTIONS = [
  { id: "attekintes", label: "Áttekintés" },
  { id: "letoltesek", label: "Letöltések" },
  { id: "belehallgatas", label: "Belehallgatás" },
  { id: "archivum", label: "Archívum" },
] as const;

function formatBytes(bytes: number): string {
  if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  if (bytes >= 1024) return `${(bytes / 1024).toFixed(1)} kB`;
  return `${bytes} B`;
}

function shortSha(sha: string | null): string {
  if (!sha) return "—";
  return `${sha.slice(0, 8)}…${sha.slice(-8)}`;
}

function ThemeToggle() {
  const { resolvedTheme, setTheme } = useTheme();
  const isDark = resolvedTheme === "dark";
  return (
    <Button
      type="button"
      variant="ghost"
      size="icon"
      className="size-9 shrink-0"
      aria-label="Téma váltása (világos és sötét)"
      title="Téma váltása (világos és sötét)"
      onClick={() => setTheme(isDark ? "light" : "dark")}
    >
      <Sun className="size-4 hidden dark:inline" aria-hidden="true" />
      <Moon className="size-4 dark:hidden" aria-hidden="true" />
    </Button>
  );
}

function MetaChips({ delivery }: { delivery?: DeliveryEntry }) {
  if (!delivery) return null;
  return (
    <div className="flex flex-wrap items-center gap-2">
      {delivery.info.bundle ? (
        <Badge variant="outline" className="max-w-full truncate font-mono text-[11px]">
          {delivery.info.bundle}
        </Badge>
      ) : null}
      {delivery.info.platform ? (
        <Badge variant="outline" className="text-[11px]">
          {delivery.info.platform}
        </Badge>
      ) : null}
      <Badge variant="outline" className="text-[11px]">
        {formatBytes(delivery.sizeBytes)}
      </Badge>
      <Badge variant="outline" className="max-w-full truncate font-mono text-[11px]">
        {delivery.fileName}
      </Badge>
    </div>
  );
}

function ShaRow({
  delivery,
  copiedKey,
  onCopy,
  full = false,
}: {
  delivery: DeliveryEntry;
  copiedKey: string | null;
  onCopy: (d: DeliveryEntry) => void;
  full?: boolean;
}) {
  if (!delivery.sha256) return null;
  const copied = copiedKey === delivery.fileName;
  return (
    <div className="flex items-center justify-center gap-2">
      <p
        className={cn(
          "min-w-0 flex-1 break-all font-mono text-[11px] leading-relaxed text-muted-foreground",
          !full && "truncate",
        )}
      >
        <span className="sr-only">A csomag SHA-256 ellenőrző összege: </span>
        SHA-256: {full ? delivery.sha256 : shortSha(delivery.sha256)}
      </p>
      <Button
        type="button"
        variant="ghost"
        size="icon"
        className="size-8 shrink-0"
        onClick={() => onCopy(delivery)}
        aria-label={copied ? "SHA-256 a vágólapon" : "SHA-256 másolása a vágólapra"}
      >
        {copied ? (
          <Check className="size-3.5 text-emerald-600 dark:text-emerald-500" aria-hidden="true" />
        ) : (
          <Copy className="size-3.5" aria-hidden="true" />
        )}
      </Button>
      <a
        href={`${delivery.url}.sha256`}
        download
        className="shrink-0 whitespace-nowrap text-[11px] font-medium underline underline-offset-4 hover:text-foreground"
      >
        .sha256
      </a>
    </div>
  );
}

export function ReportViewer({
  rounds,
  deliveries,
  currentKey,
  audition,
}: {
  rounds: RoundDoc[];
  deliveries: DeliveryEntry[];
  currentKey: string;
  audition?: React.ReactNode;
}) {
  const currentRound =
    rounds.find((r) => r.key === currentKey) ?? rounds[0] ?? null;
  const currentDelivery =
    deliveries.find((d) => d.key === currentKey) ?? deliveries[0] ?? null;
  const history = useMemo(
    () => deliveries.filter((d) => d.fileName !== currentDelivery?.fileName),
    [deliveries, currentDelivery],
  );

  const [activeSection, setActiveSection] = useState<string>("attekintes");
  const [copiedKey, setCopiedKey] = useState<string | null>(null);

  const copySha = async (entry: DeliveryEntry) => {
    if (!entry.sha256) return;
    try {
      await navigator.clipboard.writeText(entry.sha256);
      setCopiedKey(entry.fileName);
      window.setTimeout(() => setCopiedKey(null), 2000);
    } catch {
      /* clipboard unavailable — the hash stays selectable */
    }
  };

  useEffect(() => {
    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          if (entry.isIntersecting) {
            setActiveSection(entry.target.id);
            break;
          }
        }
      },
      { rootMargin: "-35% 0px -60% 0px" },
    );
    for (const s of SECTIONS) {
      const el = document.getElementById(s.id);
      if (el) observer.observe(el);
    }
    return () => observer.disconnect();
  }, []);

  const glance = currentRound?.info.glance ?? [];

  return (
    <div className="flex min-h-screen flex-col bg-background text-foreground">
      <header className="sticky top-0 z-30 border-b bg-background/95 backdrop-blur supports-[backdrop-filter]:bg-background/80">
        <div className="mx-auto w-full max-w-6xl px-4 sm:px-6">
          <div className="flex items-center gap-3 py-3">
            <div className="min-w-0 flex-1">
              <h1 className="truncate text-base font-semibold tracking-tight sm:text-lg">
                PitchLab · Octavox Research
              </h1>
              <p className="truncate text-xs text-muted-foreground">
                {currentRound
                  ? `${currentRound.info.label} — ${currentRound.info.name}`
                  : "A kutatás és a leszállítás honlapja"}
              </p>
            </div>
            <Badge
              className="hidden shrink-0 bg-emerald-600 hover:bg-emerald-600 sm:inline-flex dark:bg-emerald-500 dark:hover:bg-emerald-500"
              variant="default"
            >
              {currentRound?.info.label ?? "—"} · KÉSZ
            </Badge>
            <ThemeToggle />
          </div>
          <nav aria-label="Oldalon belüli navigáció" className="-mx-1 overflow-x-auto pb-2">
            <ul className="flex min-h-11 items-center gap-1">
              {SECTIONS.map((s) => (
                <li key={s.id}>
                  <a
                    href={`#${s.id}`}
                    aria-current={activeSection === s.id ? "true" : undefined}
                    className={cn(
                      "inline-flex min-h-9 items-center rounded-md px-3 text-sm font-medium transition-colors",
                      activeSection === s.id
                        ? "bg-accent text-accent-foreground"
                        : "text-muted-foreground hover:bg-accent/60 hover:text-foreground",
                    )}
                  >
                    {s.label}
                  </a>
                </li>
              ))}
            </ul>
          </nav>
        </div>
      </header>

      <main className="mx-auto w-full max-w-6xl flex-1 px-4 py-6 sm:px-6 sm:py-10">
        {/* ================================================================
            1 — Áttekintés: hero + the current round at a glance
         ================================================================== */}
        <section id="attekintes" aria-label="Áttekintés" className="scroll-mt-32">
          <Card className="mb-6 border-emerald-600/30 dark:border-emerald-500/30">
            <CardContent className="p-6 sm:p-8">
              <p className="text-xs font-semibold uppercase tracking-wider text-emerald-700 dark:text-emerald-400">
                Az aktuális kör
              </p>
              <h2 className="mt-2 text-2xl font-bold tracking-tight sm:text-3xl">
                {currentRound ? `${currentRound.info.label} — ${currentRound.info.name}` : "PitchLab"}
              </h2>
              {currentRound ? (
                <p className="mt-3 max-w-3xl text-sm leading-relaxed text-muted-foreground sm:text-base">
                  {currentRound.info.tagline}
                </p>
              ) : null}

              <div className="mt-5 flex flex-wrap items-center gap-3">
                {currentDelivery ? (
                  <Button
                    asChild
                    size="lg"
                    className="h-11 bg-emerald-600 text-white shadow-xs hover:bg-emerald-700 dark:bg-emerald-500 dark:text-primary-foreground dark:hover:bg-emerald-600"
                  >
                    <a href={currentDelivery.url} download>
                      <Download aria-hidden="true" />
                      {currentRound?.info.label} build letöltése · ZIP
                    </a>
                  </Button>
                ) : null}
                <Button asChild size="lg" variant="outline" className="h-11">
                  <a href="#archivum">Ugrás a körök archívumára</a>
                </Button>
              </div>

              <p className="mt-4 text-xs leading-relaxed text-muted-foreground">
                A PitchLab a Lagrange6 harmonizer VST3 plugin — az Octavox
                reverse-engineering kutatásból (R21–R30) nőtt ki, és körről körre
                mérve, javítva, tesztelve épül. Minden kör saját teszt-matrixszal,
                coexistence-probizákkal és letölthető builddel zárul; a teljes
                R31–R49 leszállítási vonal CI-zöld a saját pushján.
              </p>
            </CardContent>
          </Card>

          {glance.length > 0 ? (
            <Card className="mb-6">
              <CardContent className="p-6 sm:p-8">
                <h3 className="text-base font-semibold tracking-tight">
                  {currentRound?.info.label} egy pillanat alatt
                </h3>
                <p className="mt-1 text-xs text-muted-foreground">
                  A kör mért tényei — a teljes történet a kör dokumentumában (lásd
                  az archívumban).
                </p>
                <dl className="mt-4 divide-y rounded-md border">
                  {glance.map((g, i) => (
                    <div
                      key={g.label}
                      className={cn(
                        "grid gap-1 p-4 sm:grid-cols-[220px_1fr] sm:gap-4",
                        i === 0 && "rounded-t-md",
                        i === glance.length - 1 && "rounded-b-md",
                      )}
                    >
                      <dt className="text-xs font-semibold uppercase tracking-wide text-muted-foreground sm:pt-0.5">
                        {g.label}
                      </dt>
                      <dd className="text-sm leading-relaxed">{g.value}</dd>
                    </div>
                  ))}
                </dl>
              </CardContent>
            </Card>
          ) : null}
        </section>

        {/* ================================================================
            2 — Letöltések: the featured current build + the full history
         ================================================================== */}
        <section id="letoltesek" aria-label="Letöltések" className="scroll-mt-32">
          <h2 className="mb-4 text-xl font-bold tracking-tight sm:text-2xl">
            Letöltések
          </h2>

          {currentDelivery ? (
            <Card className="mb-6 border-emerald-600/40 bg-emerald-600/[0.04] dark:border-emerald-500/40 dark:bg-emerald-500/[0.06]">
              <CardContent className="p-4 sm:p-6">
                <div className="flex flex-col gap-2">
                  <div className="flex flex-wrap items-center gap-2">
                    <FileArchive
                      className="size-5 shrink-0 text-emerald-600 dark:text-emerald-500"
                      aria-hidden="true"
                    />
                    <h3 className="text-base font-semibold tracking-tight">
                      {currentDelivery.info.label} — {currentDelivery.info.name}
                    </h3>
                    <Badge
                      variant="outline"
                      className="border-emerald-600/50 text-[11px] text-emerald-700 dark:text-emerald-400"
                    >
                      legfrissebb build
                    </Badge>
                  </div>
                  <p className="max-w-2xl text-sm leading-relaxed text-muted-foreground">
                    {currentDelivery.info.tagline}
                  </p>
                  <MetaChips delivery={currentDelivery} />
                </div>

                <figure className="mt-4 min-w-0">
                  <a
                    href="/r49_editor_demo.png"
                    target="_blank"
                    rel="noopener noreferrer"
                    className="block overflow-hidden rounded-md border"
                  >
                    <img
                      src="/r49_editor_demo.png"
                      alt="A PitchLab szerkesztő R49 buildje: a CHORD panelen a WANDER sor és az élő séta-cenzus, a fejlécen az „R49” kör-tagolt identitás"
                      className="block w-full bg-[#17191D]"
                      width={784}
                      height={776}
                      loading="lazy"
                    />
                  </a>
                  <figcaption className="mt-1.5 text-[11px] leading-relaxed text-muted-foreground">
                    A PitchLab szerkesztő R49 buildje — a CHORD panel WANDER sora
                    (784×776, a golden keret újra-pin-elve); a renderer valódi
                    kimenete.
                  </figcaption>
                </figure>

                <div className="mt-4 rounded-md border bg-background/60 p-3">
                  <ShaRow
                    delivery={currentDelivery}
                    copiedKey={copiedKey}
                    onCopy={copySha}
                    full
                  />
                </div>

                <div className="mt-4">
                  <Button
                    asChild
                    size="lg"
                    className="h-11 w-full bg-emerald-600 text-white shadow-xs hover:bg-emerald-700 sm:w-auto dark:bg-emerald-500 dark:text-primary-foreground dark:hover:bg-emerald-600"
                  >
                    <a href={currentDelivery.url} download>
                      <Download aria-hidden="true" />
                      Letöltés · ZIP · {formatBytes(currentDelivery.sizeBytes)}
                    </a>
                  </Button>
                </div>
              </CardContent>
            </Card>
          ) : null}

          <Card>
            <CardContent className="p-4 sm:p-6">
              <div className="flex flex-wrap items-baseline justify-between gap-2">
                <h3 className="text-base font-semibold tracking-tight">
                  Korábbi buildek
                </h3>
                <p className="text-xs text-muted-foreground">
                  {history.length} csomag — mindegyik a saját körének címkéjével
                </p>
              </div>

              {/* desktop table */}
              <div className="mt-4 hidden max-h-[28rem] overflow-y-auto rounded-md border md:block [&::-webkit-scrollbar]:w-2 [&::-webkit-scrollbar-thumb]:rounded-full [&::-webkit-scrollbar-thumb]:bg-muted-foreground/30">
                <Table>
                  <TableHeader className="sticky top-0 z-10 bg-muted/95 backdrop-blur">
                    <TableRow>
                      <TableHead className="w-[130px]">Kör</TableHead>
                      <TableHead>Mit hozott</TableHead>
                      <TableHead className="w-[90px] text-right">Méret</TableHead>
                      <TableHead className="w-[240px]">SHA-256</TableHead>
                      <TableHead className="w-[52px]" />
                    </TableRow>
                  </TableHeader>
                  <TableBody>
                    {history.map((d) => (
                      <TableRow key={d.fileName}>
                        <TableCell className="align-top">
                          <span className="font-semibold">{d.info.label}</span>
                          {d.info.bundle ? (
                            <p className="mt-0.5 max-w-[220px] truncate font-mono text-[10px] text-muted-foreground">
                              {d.info.bundle}
                            </p>
                          ) : null}
                        </TableCell>
                        <TableCell className="align-top">
                          <span className="font-medium">{d.info.name}</span>
                          <p className="mt-0.5 max-w-xl text-xs leading-relaxed text-muted-foreground">
                            {d.info.tagline}
                          </p>
                        </TableCell>
                        <TableCell className="text-right align-top font-mono text-xs">
                          {formatBytes(d.sizeBytes)}
                        </TableCell>
                        <TableCell className="align-top">
                          <ShaRow
                            delivery={d}
                            copiedKey={copiedKey}
                            onCopy={copySha}
                          />
                        </TableCell>
                        <TableCell className="align-top">
                          <Button
                            asChild
                            variant="ghost"
                            size="icon"
                            className="size-9"
                            aria-label={`${d.info.label} build letöltése`}
                          >
                            <a href={d.url} download>
                              <Download className="size-4" aria-hidden="true" />
                            </a>
                          </Button>
                        </TableCell>
                      </TableRow>
                    ))}
                  </TableBody>
                </Table>
              </div>

              {/* mobile list */}
              <ul className="mt-4 divide-y rounded-md border md:hidden">
                {history.map((d) => (
                  <li key={d.fileName} className="p-4">
                    <div className="flex items-start justify-between gap-3">
                      <div className="min-w-0">
                        <p className="text-sm font-semibold">
                          {d.info.label} — {d.info.name}
                        </p>
                        <p className="mt-1 text-xs leading-relaxed text-muted-foreground">
                          {d.info.tagline}
                        </p>
                        <p className="mt-2 font-mono text-[11px] text-muted-foreground">
                          {formatBytes(d.sizeBytes)}
                          {d.info.bundle ? ` · ${d.info.bundle}` : ""}
                        </p>
                      </div>
                      <Button
                        asChild
                        variant="outline"
                        size="icon"
                        className="size-11 shrink-0"
                        aria-label={`${d.info.label} build letöltése`}
                      >
                        <a href={d.url} download>
                          <Download className="size-4" aria-hidden="true" />
                        </a>
                      </Button>
                    </div>
                    <div className="mt-3">
                      <ShaRow delivery={d} copiedKey={copiedKey} onCopy={copySha} />
                    </div>
                  </li>
                ))}
              </ul>
            </CardContent>
          </Card>
        </section>

        {/* ================================================================
            3 — Belehallgatás: the browser audition surface
         ================================================================== */}
        <section id="belehallgatas" aria-label="Belehallgatás" className="scroll-mt-32">
          <div className="mb-4">
            <h2 className="text-xl font-bold tracking-tight sm:text-2xl">
              Belehallgatás
            </h2>
            <p className="mt-1 max-w-3xl text-sm leading-relaxed text-muted-foreground">
              A javított low-end DSP-lánc 1:1 törvénytükörként fut a böngészőben —
              hallgasd meg a SUB és a harmonikus generátort önálló effektként,
              tesztoroszcillátoron vagy saját hangfájlon, élő telemetriával.
            </p>
          </div>
          {audition}
        </section>

        <Separator className="my-8" />

        {/* ================================================================
            4 — Archívum: every round's findings, lazily rendered
         ================================================================== */}
        <section id="archivum" aria-label="Archívum" className="scroll-mt-32">
          <div className="mb-4">
            <h2 className="text-xl font-bold tracking-tight sm:text-2xl">
              A körök archívuma
            </h2>
            <p className="mt-1 max-w-3xl text-sm leading-relaxed text-muted-foreground">
              Minden kör teljes findings-dokumentuma — {rounds.length} kör, újtól
              a régiig. A dokumentumok csak kinyitáskor renderelődnek (az oldal
              első rajzolása csak az aktuális kört viszi).
            </p>
          </div>
          <RoundArchive
            rounds={rounds}
            currentKey={currentKey}
            deliveryByKey={new Map(deliveries.map((d) => [d.key, d]))}
          />
        </section>
      </main>

      <footer className="mt-auto border-t bg-muted/30">
        <div className="mx-auto w-full max-w-6xl space-y-1 px-4 py-6 text-xs text-muted-foreground sm:px-6">
          <p>
            PitchLab · Octavox Research — {currentRound?.info.num ?? 49} kör,
            mindegyik CI-zöld a saját pushján (a teljes R31–R49 leszállítási vonal
            az <code className="font-mono">r31-telemetry-demo</code> ágon).
          </p>
          {currentDelivery ? (
            <p>
              Jelenlegi leszállítás:{" "}
              <code className="font-mono">{currentDelivery.fileName}</code>
              {currentDelivery.sha256
                ? ` (sha256 ${shortSha(currentDelivery.sha256)})`
                : ""}
              . A / oldal a projekt egyetlen nyilvános felülete.
            </p>
          ) : null}
        </div>
      </footer>
    </div>
  );
}
