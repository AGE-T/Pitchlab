import type { Metadata } from "next";
import { Geist, Geist_Mono } from "next/font/google";
import "./globals.css";
import { Toaster } from "@/components/ui/toaster";

const geistSans = Geist({
  variable: "--font-geist-sans",
  subsets: ["latin"],
});

const geistMono = Geist_Mono({
  variable: "--font-geist-mono",
  subsets: ["latin"],
});

export const metadata: Metadata = {
  title: "PitchLab Research — Round 49: The Section-Wandering Stage (the choir's spatial breath — each register section slowly trading its place on the stage; seeded independent LFOs, bit-neutral at 0, the cross-round morph-at-wander-0 law)",
  description:
    "Round 49 (the section-wandering round, on the r31-telemetry-demo branch) — the recorded fourth stage of the Chord Architecture, shipped on the user's go-ahead: the choir's SPATIAL BREATH. A second pure recipe-space transform applied AFTER the morph (chord::wanderRecipe): only pan[] and the doublers' delayMs[] move, on THREE INDEPENDENT seeded splitmix64 stream families — the SECTION BLOCK WALK (each register section trades its place across the stage as ONE body, +-0.40, one shared LFO per section, 25..44 s), the WITHIN-SECTION SHUFFLE (+-0.15, 31..52 s) and the DOUBLER TRAIL WALK (+-12 ms clamped INTO [8, 40] ms — never combs into the leader, never detaches into an echo); the leaders and the spectral family stay exact in time. One CHORD WANDER parameter (id 66, [0,1], default 0 = bit-neutral); blob v9 -> v10 (every v1..v9 blob restores, the wander slot inert); the edit is layer-defining (the cycle restarts home, like the drift). THE CROSS-ROUND MORPH-AT-WANDER-0 LAW (the coexistence probe's crown, 0/144000 across two different modules): the morph's endpoint law SURVIVES the wander layer's insertion. THE ROUND'S OWN TWO CAUGHT REGRESSIONS (the honest decode audit): the R48 morph presets shipped with their morph edits silently dropped (the setter lacked the R48 ids — FIXED here, decode-verified) and the R48 coexistence probe's [6] was vacuous (its surface never reached the audio mirror — the R49 probe drives the surface through the host queue and the chain law holds on the restore path, 0/144000). The UI's CHORD panel gains the WANDER row (the WANDER field + the live walk census), 784x776; two new presets (Wandering Choir, Processional Morph — the pack 32). Matrix: core 177/177 Release + ASan/UBSan, wrapper 36/36 (the walked application bit-identical to the hand-driven core over two blocks), module 19/19, UI 17/17, validator 47/47, nulltest PASS; machine-code R48-identical SIMD counts; the 12-singer choir+dyn 27.91x realtime; the coexistence probe on the real R48+R49 bundles: ALL LAWS HOLD. Core 16.14.0, plugin 1.12.0, R49 FUIDs. Delivery: PitchLab_R49_SectionWandering_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab Research — Round 49: The Section-Wandering Stage",
    description:
    "Round 49 (the section-wandering round, on the r31-telemetry-demo branch) — the recorded fourth stage of the Chord Architecture, shipped on the user's go-ahead: the choir's SPATIAL BREATH. A second pure recipe-space transform applied AFTER the morph (chord::wanderRecipe): only pan[] and the doublers' delayMs[] move, on THREE INDEPENDENT seeded splitmix64 stream families — the SECTION BLOCK WALK (each register section trades its place across the stage as ONE body, +-0.40, one shared LFO per section, 25..44 s), the WITHIN-SECTION SHUFFLE (+-0.15, 31..52 s) and the DOUBLER TRAIL WALK (+-12 ms clamped INTO [8, 40] ms — never combs into the leader, never detaches into an echo); the leaders and the spectral family stay exact in time. One CHORD WANDER parameter (id 66, [0,1], default 0 = bit-neutral); blob v9 -> v10 (every v1..v9 blob restores, the wander slot inert); the edit is layer-defining (the cycle restarts home, like the drift). THE CROSS-ROUND MORPH-AT-WANDER-0 LAW (the coexistence probe's crown, 0/144000 across two different modules): the morph's endpoint law SURVIVES the wander layer's insertion. THE ROUND'S OWN TWO CAUGHT REGRESSIONS (the honest decode audit): the R48 morph presets shipped with their morph edits silently dropped (the setter lacked the R48 ids — FIXED here, decode-verified) and the R48 coexistence probe's [6] was vacuous (its surface never reached the audio mirror — the R49 probe drives the surface through the host queue and the chain law holds on the restore path, 0/144000). The UI's CHORD panel gains the WANDER row (the WANDER field + the live walk census), 784x776; two new presets (Wandering Choir, Processional Morph — the pack 32). Matrix: core 177/177 Release + ASan/UBSan, wrapper 36/36 (the walked application bit-identical to the hand-driven core over two blocks), module 19/19, UI 17/17, validator 47/47, nulltest PASS; machine-code R48-identical SIMD counts; the 12-singer choir+dyn 27.91x realtime; the coexistence probe on the real R48+R49 bundles: ALL LAWS HOLD. Core 16.14.0, plugin 1.12.0, R49 FUIDs. Delivery: PitchLab_R49_SectionWandering_VST3.zip",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab Research — Round 49: The Section-Wandering Stage",
    description:
    "Round 49 (the section-wandering round, on the r31-telemetry-demo branch) — the recorded fourth stage of the Chord Architecture, shipped on the user's go-ahead: the choir's SPATIAL BREATH. A second pure recipe-space transform applied AFTER the morph (chord::wanderRecipe): only pan[] and the doublers' delayMs[] move, on THREE INDEPENDENT seeded splitmix64 stream families — the SECTION BLOCK WALK (each register section trades its place across the stage as ONE body, +-0.40, one shared LFO per section, 25..44 s), the WITHIN-SECTION SHUFFLE (+-0.15, 31..52 s) and the DOUBLER TRAIL WALK (+-12 ms clamped INTO [8, 40] ms — never combs into the leader, never detaches into an echo); the leaders and the spectral family stay exact in time. One CHORD WANDER parameter (id 66, [0,1], default 0 = bit-neutral); blob v9 -> v10 (every v1..v9 blob restores, the wander slot inert); the edit is layer-defining (the cycle restarts home, like the drift). THE CROSS-ROUND MORPH-AT-WANDER-0 LAW (the coexistence probe's crown, 0/144000 across two different modules): the morph's endpoint law SURVIVES the wander layer's insertion. THE ROUND'S OWN TWO CAUGHT REGRESSIONS (the honest decode audit): the R48 morph presets shipped with their morph edits silently dropped (the setter lacked the R48 ids — FIXED here, decode-verified) and the R48 coexistence probe's [6] was vacuous (its surface never reached the audio mirror — the R49 probe drives the surface through the host queue and the chain law holds on the restore path, 0/144000). The UI's CHORD panel gains the WANDER row (the WANDER field + the live walk census), 784x776; two new presets (Wandering Choir, Processional Morph — the pack 32). Matrix: core 177/177 Release + ASan/UBSan, wrapper 36/36 (the walked application bit-identical to the hand-driven core over two blocks), module 19/19, UI 17/17, validator 47/47, nulltest PASS; machine-code R48-identical SIMD counts; the 12-singer choir+dyn 27.91x realtime; the coexistence probe on the real R48+R49 bundles: ALL LAWS HOLD. Core 16.14.0, plugin 1.12.0, R49 FUIDs. Delivery: PitchLab_R49_SectionWandering_VST3.zip",
    },
};

export default function RootLayout({
  children,
}: Readonly<{
  children: React.ReactNode;
}>) {
  return (
    <html lang="en" suppressHydrationWarning>
      <body
        className={`${geistSans.variable} ${geistMono.variable} antialiased bg-background text-foreground`}
      >
        {children}
        <Toaster />
      </body>
    </html>
  );
}
