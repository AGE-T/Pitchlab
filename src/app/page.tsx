// R50 (current round): THE FRIENDLY WEB SURFACE — the page's UI/UX refactor,
// on the user's call ("Igen, menjünk a felülettel, annak refaktorálása, ui/ux
// kezelése legyen friendly."). WHAT WAS WRONG (measured on the R49 page):
// (1) the delivery cards' copy was bound to ARRAY POSITION, not round
// identity — the list grew 19→22 entries over the rounds, so every card sat
// two rounds stale: the R49 zip wore an R47-era 3.1 kB heading, an R45-era
// 29.5 kB description paragraph, R44-era editor screenshots and an
// "R44.vst3" bundle badge (and the ternary chain even carried a dead di===3
// branch — the R41 text could never render). THE FIX: the copy is now
// derived from the round KEY (src/lib/rounds.ts, the single registry); an
// unmapped zip falls back to a neutral label instead of inheriting another
// round's story — this class of rot is now structurally impossible.
// (2) the page rendered ALL 31 documents (321 kB of markdown) in ONE
// ReactMarkdown tree — a 1.2–2.4 s render on every load. THE FIX: the
// archive renders per-round sections LAZILY (mount on expand; only the
// current round is open by default), so the first paint carries one 7 kB
// doc. (3) the five META rows were ALL-CAPS text walls; the current round
// now has a real at-a-glance card (human typography, the same facts), and
// every round carries a one-sentence tagline. (4) no in-page navigation and
// no TOC below lg; the page now has a sticky anchor nav + scrollspy, a
// round-grouped TOC sidebar, and a mobile jump-select. (5) the audition
// panel still introduced itself as "R36"; the footer still said "23. körös
// megállapítások" — both refreshed to the R49 line state. Also new: a
// light/dark theme toggle (next-themes; the design carried dark: variants
// since R36). The round's images: the featured card shows the honest R49
// editor screenshot (octavox-work/r49/pkg/r49_editor.png → public/
// r49_editor_demo.png), never a previous round's. No plugin source, workflow
// or BUNDLE change this round — the delivery line stays R49; the web only.

import fs from "node:fs";
import path from "node:path";
import { ReportViewer } from "../components/report-viewer";
import { LowEndAudition } from "../components/lowend-audition";
import {
  CURRENT_ROUND_KEY,
  ROUND_META,
  type DeliveryEntry,
  type RoundDoc,
} from "@/lib/rounds";

// ---------------------------------------------------------------------------
// The document registry — one row per round that has findings on disk.
// Each doc is a list of candidate paths (pkg copy first, project-root copy
// as fallback — both exist in the delivery line). The order below is the
// archive order (newest first).
// ---------------------------------------------------------------------------
const DOC_REGISTRY: { key: string; docs: string[][] }[] = [
  {
    key: "r49",
    docs: [
      ["/home/z/my-project/octavox-work/r49/pkg/PITCHLAB_ROUND49_FINDINGS.md", "PITCHLAB_ROUND49_FINDINGS.md"],
    ],
  },
  {
    key: "r48",
    docs: [
      ["/home/z/my-project/octavox-work/r48/pkg/PITCHLAB_ROUND48_FINDINGS.md", "PITCHLAB_ROUND48_FINDINGS.md"],
    ],
  },
  {
    key: "r47",
    docs: [
      ["/home/z/my-project/octavox-work/r47/pkg/PITCHLAB_ROUND47_FINDINGS.md", "PITCHLAB_ROUND47_FINDINGS.md"],
    ],
  },
  {
    key: "r46",
    docs: [
      ["/home/z/my-project/octavox-work/r46/PITCHLAB_ROUND46_FINDINGS.md", "PITCHLAB_ROUND46_FINDINGS.md"],
    ],
  },
  {
    key: "r45",
    docs: [["/home/z/my-project/OCTAVOX_R45_COLD_START_GATE.md", "OCTAVOX_R45_COLD_START_GATE.md"]],
  },
  {
    key: "r44",
    docs: [["/home/z/my-project/OCTAVOX_R44_CHOIR_VOICING.md", "OCTAVOX_R44_CHOIR_VOICING.md"]],
  },
  {
    key: "r43",
    docs: [["/home/z/my-project/OCTAVOX_R43_CHORD_DYNAMICS.md", "OCTAVOX_R43_CHORD_DYNAMICS.md"]],
  },
  {
    key: "r43w",
    docs: [
      ["/home/z/my-project/octavox-work/r43/OCTAVOX_R43_WINDOWS_BUILD.md", "OCTAVOX_R43_WINDOWS_BUILD.md"],
    ],
  },
  {
    key: "r42",
    docs: [["/home/z/my-project/OCTAVOX_R42_CHORD_ARCHITECTURE.md", "OCTAVOX_R42_CHORD_ARCHITECTURE.md"]],
  },
  {
    key: "r41",
    docs: [["/home/z/my-project/OCTAVOX_R41_DEEP_HARMONICS.md", "OCTAVOX_R41_DEEP_HARMONICS.md"]],
  },
  {
    key: "r40",
    docs: [["/home/z/my-project/OCTAVOX_R40_VERSIONED_NAMES.md", "OCTAVOX_R40_VERSIONED_NAMES.md"]],
  },
  {
    key: "r38",
    docs: [["/home/z/my-project/OCTAVOX_R38_REAL_MATERIAL.md", "OCTAVOX_R38_REAL_MATERIAL.md"]],
  },
  {
    key: "r37",
    docs: [["/home/z/my-project/OCTAVOX_R37_HEADROOM_SAFETY.md", "OCTAVOX_R37_HEADROOM_SAFETY.md"]],
  },
  {
    key: "r36",
    docs: [["/home/z/my-project/OCTAVOX_R36_AUDIT.md", "OCTAVOX_R36_AUDIT.md"]],
  },
  {
    key: "r35",
    docs: [
      ["/home/z/my-project/OCTAVOX_R35_SUB_BASS.md", "OCTAVOX_R35_SUB_BASS.md"],
      ["/home/z/my-project/OCTAVOX_R35_SUB_BASS_RESEARCH.md", "OCTAVOX_R35_SUB_BASS_RESEARCH.md"],
    ],
  },
  {
    key: "r34",
    docs: [
      ["/home/z/my-project/OCTAVOX_R34_STEREO_WIDTH.md", "OCTAVOX_R34_STEREO_WIDTH.md"],
      ["/home/z/my-project/OCTAVOX_R34_STEREO_WIDTH_RESEARCH.md", "OCTAVOX_R34_STEREO_WIDTH_RESEARCH.md"],
    ],
  },
  {
    key: "r33",
    docs: [["/home/z/my-project/OCTAVOX_R33_MINIMAL_UI.md", "OCTAVOX_R33_MINIMAL_UI.md"]],
  },
  {
    key: "r32",
    docs: [["/home/z/my-project/OCTAVOX_R32_WINDOWS_BUILD.md", "OCTAVOX_R32_WINDOWS_BUILD.md"]],
  },
  {
    key: "r31",
    docs: [["/home/z/my-project/OCTAVOX_R31_TELEMETRY_DEMO.md", "OCTAVOX_R31_TELEMETRY_DEMO.md"]],
  },
  {
    key: "r30",
    docs: [["/home/z/my-project/OCTAVOX_R30_FINAL_UNK_CLOSURE.md", "OCTAVOX_R30_FINAL_UNK_CLOSURE.md"]],
  },
  {
    key: "r29",
    docs: [["/home/z/my-project/OCTAVOX_R29_HOST_SURFACE_CLOSURE.md", "OCTAVOX_R29_HOST_SURFACE_CLOSURE.md"]],
  },
  {
    key: "r28",
    docs: [["/home/z/my-project/OCTAVOX_R28_EVENT_QUERY_CLOSURE.md", "OCTAVOX_R28_EVENT_QUERY_CLOSURE.md"]],
  },
  {
    key: "r27",
    docs: [["/home/z/my-project/OCTAVOX_R27_RESIDUAL_UNK_CLOSURE.md", "OCTAVOX_R27_RESIDUAL_UNK_CLOSURE.md"]],
  },
  {
    key: "r26",
    docs: [
      ["/home/z/my-project/OCTAVOX_R26_COMPLETE_STATIC_AUDIT.md", "OCTAVOX_R26_COMPLETE_STATIC_AUDIT.md"],
      ["/home/z/my-project/OCTAVOX_ORIGINAL_DSP_CHAIN.md", "OCTAVOX_ORIGINAL_DSP_CHAIN.md"],
    ],
  },
  {
    key: "r24",
    docs: [
      ["/home/z/my-project/PITCHLAB_ROUND24_FINDINGS.md", "PITCHLAB_ROUND24_FINDINGS.md"],
      [
        "/home/z/my-project/octavox-work/r24/source/PITCHLAB_R24_SIMD_BENCHMARK_RESULTS.md",
        "PITCHLAB_R24_SIMD_BENCHMARK_RESULTS.md",
      ],
    ],
  },
  {
    key: "r23",
    docs: [
      ["/home/z/my-project/octavox-work/r23/docs/PITCHLAB_R23_YIN_RESEARCH.md", "PITCHLAB_R23_YIN_RESEARCH.md"],
      ["/home/z/my-project/octavox-work/r23/docs/PITCHLAB_R23_DECISION_RECORD.md", "PITCHLAB_R23_DECISION_RECORD.md"],
    ],
  },
];

// The delivery registry — the published zips, newest first. The FIRST entry
// is the current round's featured card; the rest render as the history list.
// The label/copy comes from ROUND_META[key] — never from the position.
const ZIP_REGISTRY: { key: string; file: string }[] = [
  { key: "r49", file: "PitchLab_R49_SectionWandering_VST3.zip" },
  { key: "r48", file: "PitchLab_R48_MorphingLayer_VST3.zip" },
  { key: "r47", file: "PitchLab_R47_PerVoicePan_VST3.zip" },
  { key: "r46", file: "PitchLab_R46_StereoLink_VST3.zip" },
  { key: "r45", file: "PitchLab_R45_ColdStartGate_VST3.zip" },
  { key: "r44", file: "PitchLab_R44_ChoirVoicing_VST3.zip" },
  { key: "r43w", file: "PitchLab_R43_ChordDynamics_Windows_x64.zip" },
  { key: "r43", file: "PitchLab_R43_ChordDynamics_VST3.zip" },
  { key: "r42", file: "PitchLab_R42_ChordArchitecture_VST3.zip" },
  { key: "r41", file: "PitchLab_R41_DeepHarmonics_VST3.zip" },
  { key: "r40", file: "PitchLab_R40_VersionedNames_VST3.zip" },
  { key: "r38", file: "PitchLab_R38_RealMaterial_VST3.zip" },
  { key: "r37", file: "PitchLab_R37_Headroom_VST3.zip" },
  { key: "r36", file: "PitchLab_R36_Audit_VST3.zip" },
  { key: "r35", file: "PitchLab_R35_LowEnd_VST3.zip" },
  { key: "r34", file: "PitchLab_R34_Stereo_Width_VST3.zip" },
  { key: "r33", file: "PitchLab_R33_Minimal_UI_VST3.zip" },
  { key: "r32", file: "PitchLab_R32_Telemetry_Demo_Windows_x64.zip" },
  { key: "r31", file: "PitchLab_R31_Telemetry_Demo_VST3.zip" },
  { key: "r23", file: "Octavox_RE_evidence_round23.zip" },
  { key: "r22", file: "Octavox_RE_evidence_round22.zip" },
  { key: "r21", file: "Octavox_RE_evidence_round21.zip" },
];

function firstExisting(candidates: string[]): string | null {
  for (const c of candidates) {
    const p = c.startsWith("/") ? c : path.join(process.cwd(), c);
    try {
      return fs.readFileSync(p, "utf8");
    } catch {
      // try the next candidate
    }
  }
  return null;
}

/** Drop the doc's own H1 — it duplicates the round header it sits under. */
function stripFirstH1(md: string): string {
  return md.replace(/^#\s+[^\n]*\n+/, "").trim();
}

function readRoundDocs(): RoundDoc[] {
  const rounds: RoundDoc[] = [];
  for (const entry of DOC_REGISTRY) {
    const info = ROUND_META[entry.key];
    if (!info) continue; // a registry row without metadata never renders
    const found = entry.docs
      .map((candidates) => firstExisting(candidates))
      .filter((d): d is string => d !== null);
    if (found.length === 0) continue; // no docs on disk — skip the round
    rounds.push({
      key: entry.key,
      info,
      markdown: found.map(stripFirstH1).join("\n\n---\n\n"),
    });
  }
  return rounds;
}

function readDeliveries(): DeliveryEntry[] {
  const entries: DeliveryEntry[] = [];
  for (const { key, file } of ZIP_REGISTRY) {
    const zipPath = path.join(process.cwd(), "public", file);
    try {
      const sizeBytes = fs.statSync(zipPath).size;
      let sha256: string | null = null;
      try {
        const sidecar = fs.readFileSync(`${zipPath}.sha256`, "utf8");
        const match = /^[0-9a-f]{64}/i.exec(sidecar.trim());
        sha256 = match ? match[0].toLowerCase() : null;
      } catch {
        sha256 = null;
      }
      entries.push({
        key,
        info:
          ROUND_META[key] ?? {
            num: 0,
            label: file,
            name: "Közzétett csomag",
            tagline: "",
          },
        fileName: file,
        url: `/${file}`,
        sizeBytes,
        sha256,
      });
    } catch {
      // this delivery is not published
    }
  }
  return entries;
}

export default function Home() {
  const rounds = readRoundDocs();
  const deliveries = readDeliveries();

  return (
    <ReportViewer
      rounds={rounds}
      deliveries={deliveries}
      currentKey={CURRENT_ROUND_KEY}
      audition={<LowEndAudition key="audition" />}
    />
  );
}
