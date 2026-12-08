"use client";

import { useCallback, useEffect, useMemo, useState } from "react";
import ReactMarkdown, { type Components } from "react-markdown";
import remarkGfm from "remark-gfm";
import {
  ChevronDown,
  ChevronRight,
  Download,
  ListOrdered,
  ListX,
} from "lucide-react";
import { Badge } from "@/components/ui/badge";
import { Button } from "@/components/ui/button";
import { Card, CardContent } from "@/components/ui/card";
import { Collapsible, CollapsibleContent, CollapsibleTrigger } from "@/components/ui/collapsible";
import { ScrollArea } from "@/components/ui/scroll-area";
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from "@/components/ui/select";
import { cn } from "@/lib/utils";
import type { DeliveryEntry, RoundDoc } from "@/lib/rounds";

// ---------------------------------------------------------------------------
// The round archive — R50. Every round's findings live in its own
// collapsible section; a section's markdown renders ONLY after it is first
// opened (the first paint carries a single 7 kB doc instead of the whole
// 321 kB corpus). The TOC sidebar (lg+) tracks the section in view and lists
// the active round's H2s; below lg a jump-select takes its place.
// ---------------------------------------------------------------------------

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

/** The H2 titles of a round's markdown (for the TOC subsection list). */
function h2Titles(markdown: string): string[] {
  const out: string[] = [];
  for (const line of markdown.split("\n")) {
    const m = /^##\s+(.+)$/.exec(line.trim());
    if (m) out.push(m[1].replace(/[*`]/g, "").trim());
  }
  return out;
}

function formatBytes(bytes: number): string {
  if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  if (bytes >= 1024) return `${(bytes / 1024).toFixed(1)} kB`;
  return `${bytes} B`;
}

/** Round-scoped heading ids keep anchors unique across 26 sections. */
function markdownComponents(roundKey: string): Components {
  return {
    h1: ({ children }) => (
      <h2
        id={`${roundKey}-${slugify(childText(children))}`}
        className="mb-3 mt-8 scroll-mt-32 text-lg font-semibold tracking-tight sm:text-xl"
      >
        {children}
      </h2>
    ),
    h2: ({ children }) => (
      <h3
        id={`${roundKey}-${slugify(childText(children))}`}
        className="mb-2 mt-6 scroll-mt-32 text-base font-semibold"
      >
        {children}
      </h3>
    ),
    h3: ({ children }) => (
      <h4
        id={`${roundKey}-${slugify(childText(children))}`}
        className="mb-2 mt-4 scroll-mt-32 text-sm font-semibold"
      >
        {children}
      </h4>
    ),
    table: ({ children }) => (
      <div className="my-4 max-w-full overflow-x-auto rounded-md border">
        <table className="w-full border-collapse text-left text-xs sm:text-sm">{children}</table>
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
        return <code className="block font-mono text-xs leading-relaxed">{children}</code>;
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
      <a href={href} className="font-medium underline underline-offset-4 hover:text-foreground">
        {children}
      </a>
    ),
    hr: () => <hr className="my-8 border-t" />,
    ul: ({ children }) => <ul className="my-3 list-disc space-y-1 pl-6">{children}</ul>,
    ol: ({ children }) => <ol className="my-3 list-decimal space-y-1 pl-6">{children}</ol>,
    p: ({ children }) => <p className="my-3 leading-relaxed">{children}</p>,
    strong: ({ children }) => <strong className="font-semibold">{children}</strong>,
  };
}

export function RoundArchive({
  rounds,
  currentKey,
  deliveryByKey,
}: {
  rounds: RoundDoc[];
  currentKey: string;
  deliveryByKey?: ReadonlyMap<string, DeliveryEntry>;
}) {
  const [expanded, setExpanded] = useState<ReadonlySet<string>>(
    () => new Set([currentKey]),
  );
  /** rounds whose markdown has mounted at least once (stay mounted) */
  const [mounted, setMounted] = useState<ReadonlySet<string>>(
    () => new Set([currentKey]),
  );
  const [activeKey, setActiveKey] = useState<string>(currentKey);

  const open = useCallback((key: string) => {
    setExpanded((prev) => (prev.has(key) ? prev : new Set(prev).add(key)));
    setMounted((prev) => (prev.has(key) ? prev : new Set(prev).add(key)));
  }, []);

  const toggle = useCallback(
    (key: string) => {
      setExpanded((prev) => {
        const next = new Set(prev);
        if (next.has(key)) next.delete(key);
        else next.add(key);
        return next;
      });
      setMounted((prev) => (prev.has(key) ? prev : new Set(prev).add(key)));
    },
    [],
  );

  const allOpen = expanded.size >= rounds.length;
  const expandAll = () => {
    setExpanded(new Set(rounds.map((r) => r.key)));
    setMounted(new Set(rounds.map((r) => r.key)));
  };
  const collapseAll = () => setExpanded(new Set());

  /** jump: open the round, then scroll to its heading once mounted */
  const jumpToRound = useCallback(
    (key: string) => {
      open(key);
      window.requestAnimationFrame(() => {
        window.requestAnimationFrame(() => {
          document.getElementById(`arch-${key}`)?.scrollIntoView({ behavior: "smooth" });
        });
      });
    },
    [open],
  );
  const jumpToHeading = useCallback(
    (key: string, headingId: string) => {
      open(key);
      window.requestAnimationFrame(() => {
        window.requestAnimationFrame(() => {
          document
            .getElementById(`${key}-${headingId}`)
            ?.scrollIntoView({ behavior: "smooth" });
        });
      });
    },
    [open],
  );

  // scrollspy on the round sections (they exist regardless of expansion)
  useEffect(() => {
    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          if (entry.isIntersecting) {
            const key = entry.target.id.replace(/^arch-/, "");
            if (key) setActiveKey(key);
            break;
          }
        }
      },
      { rootMargin: "-15% 0px -75% 0px" },
    );
    for (const r of rounds) {
      const el = document.getElementById(`arch-${r.key}`);
      if (el) observer.observe(el);
    }
    return () => observer.disconnect();
  }, [rounds]);

  const activeRound = rounds.find((r) => r.key === activeKey) ?? null;
  const activeH2s = useMemo(
    () => (activeRound ? h2Titles(activeRound.markdown) : []),
    [activeRound],
  );

  return (
    <div className="flex gap-8">
      {/* TOC sidebar — lg and up */}
      <aside className="hidden w-64 shrink-0 lg:block" aria-label="Archívum tartalomjegyzék">
        <div className="sticky top-40">
          <p className="mb-2 text-xs font-semibold uppercase tracking-wider text-muted-foreground">
            Körök
          </p>
          <ScrollArea className="h-[70vh] pr-3 [&_[data-radix-scroll-area-viewport]>div]:block!">
            <nav className="space-y-1 text-sm">
              {rounds.map((r) => {
                const isActive = r.key === activeKey;
                const isOpen = expanded.has(r.key);
                return (
                  <div key={r.key}>
                    <a
                      href={`#arch-${r.key}`}
                      onClick={(e) => {
                        e.preventDefault();
                        jumpToRound(r.key);
                      }}
                      className={cn(
                        "block rounded-md px-2 py-1.5 transition-colors hover:bg-accent hover:text-accent-foreground",
                        isActive
                          ? "bg-accent font-medium text-accent-foreground"
                          : "text-muted-foreground",
                      )}
                    >
                      <span className="font-mono text-xs">{r.info.label}</span>
                      <span className="mx-1.5 text-muted-foreground/60" aria-hidden="true">
                        ·
                      </span>
                      <span className="text-[13px]">{r.info.name}</span>
                    </a>
                    {isActive && activeH2s.length > 0 ? (
                      <div className={cn("mt-1 space-y-0.5", !isOpen && "opacity-60")}>
                        {activeH2s.slice(0, 24).map((t, i) => (
                          <a
                            key={`${t}-${i}`}
                            href={`#${r.key}-${slugify(t)}`}
                            onClick={(e) => {
                              e.preventDefault();
                              jumpToHeading(r.key, slugify(t));
                            }}
                            className="block truncate rounded-md py-1 pl-6 pr-2 text-[13px] text-muted-foreground transition-colors hover:bg-accent/60 hover:text-foreground"
                          >
                            {t}
                          </a>
                        ))}
                      </div>
                    ) : null}
                  </div>
                );
              })}
            </nav>
          </ScrollArea>
        </div>
      </aside>

      <div className="min-w-0 flex-1 space-y-4">
        {/* controls */}
        <div className="flex flex-wrap items-center gap-2">
          <div className="lg:hidden">
            <Select onValueChange={(v) => jumpToRound(v)}>
              <SelectTrigger
                id="archive-jump"
                className="h-11 w-56"
                aria-label="Ugrás a körhöz"
              >
                <SelectValue placeholder="Ugrás a körhöz…" />
              </SelectTrigger>
              <SelectContent>
                {rounds.map((r) => (
                  <SelectItem key={r.key} value={r.key}>
                    {r.info.label} — {r.info.name}
                  </SelectItem>
                ))}
              </SelectContent>
            </Select>
          </div>
          <div className="grow" />
          <Button
            type="button"
            variant="outline"
            size="sm"
            className="h-11 gap-2"
            onClick={allOpen ? collapseAll : expandAll}
            aria-live="polite"
          >
            {allOpen ? (
              <>
                <ListX className="size-4" aria-hidden="true" />
                Mind becsuk
              </>
            ) : (
              <>
                <ListOrdered className="size-4" aria-hidden="true" />
                Mind kinyit
              </>
            )}
          </Button>
        </div>

        {/* the round sections */}
        {rounds.map((r) => {
          const isOpen = expanded.has(r.key);
          const isMounted = mounted.has(r.key);
          const delivery = deliveryByKey?.get(r.key);
          return (
            <Collapsible
              key={r.key}
              open={isOpen}
              onOpenChange={() => toggle(r.key)}
            >
              <Card
                id={`arch-${r.key}`}
                className={cn(
                  "scroll-mt-32 overflow-hidden",
                  r.key === currentKey && "border-emerald-600/40 dark:border-emerald-500/40",
                )}
              >
                <CollapsibleTrigger asChild>
                  <button
                    type="button"
                    className="flex w-full items-start gap-3 p-4 text-left transition-colors hover:bg-muted/40 sm:p-5"
                    aria-expanded={isOpen}
                  >
                    {isOpen ? (
                      <ChevronDown className="mt-1 size-4 shrink-0 text-muted-foreground" aria-hidden="true" />
                    ) : (
                      <ChevronRight className="mt-1 size-4 shrink-0 text-muted-foreground" aria-hidden="true" />
                    )}
                    <span className="min-w-0 flex-1">
                      <span className="flex flex-wrap items-baseline gap-x-2 gap-y-1">
                        <span className="font-mono text-sm font-semibold">{r.info.label}</span>
                        <span className="text-base font-semibold tracking-tight">
                          {r.info.name}
                        </span>
                        {r.key === currentKey ? (
                          <Badge
                            variant="outline"
                            className="border-emerald-600/50 text-[10px] text-emerald-700 dark:text-emerald-400"
                          >
                            aktuális
                          </Badge>
                        ) : null}
                      </span>
                      <span className="mt-1 block text-xs leading-relaxed text-muted-foreground sm:text-sm">
                        {r.info.tagline}
                      </span>
                    </span>
                    {delivery ? (
                      <span className="hidden shrink-0 items-center gap-1.5 sm:inline-flex">
                        <Badge variant="outline" className="text-[11px]">
                          ZIP · {formatBytes(delivery.sizeBytes)}
                        </Badge>
                      </span>
                    ) : null}
                  </button>
                </CollapsibleTrigger>
                <CollapsibleContent>
                  <CardContent className="border-t pt-5 sm:p-6">
                    {isMounted ? (
                      <article className="max-w-none break-words text-sm leading-relaxed sm:text-[0.95rem]">
                        <ReactMarkdown
                          remarkPlugins={[remarkGfm]}
                          components={markdownComponents(r.key)}
                        >
                          {r.markdown}
                        </ReactMarkdown>
                      </article>
                    ) : null}
                    {delivery ? (
                      <p className="mt-4 border-t pt-4 text-xs text-muted-foreground">
                        A kör leszállított buildje:{" "}
                        <a
                          href={delivery.url}
                          download
                          className="inline-flex items-center gap-1 font-medium underline underline-offset-4 hover:text-foreground"
                        >
                          <Download className="size-3.5" aria-hidden="true" />
                          {delivery.fileName}
                        </a>{" "}
                        ({formatBytes(delivery.sizeBytes)})
                      </p>
                    ) : null}
                  </CardContent>
                </CollapsibleContent>
              </Card>
            </Collapsible>
          );
        })}
      </div>
    </div>
  );
}
