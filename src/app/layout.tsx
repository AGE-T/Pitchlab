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
  title: "PitchLab Research — Round 48: The Morphing Layer (the recipe morph — the choir continuously reshaping toward any target recipe; equal-power crossfade, bit-exact endpoints, the cross-round endpoint law)",
  description:
    "Round 48 (the morphing-layer round, on the r31-telemetry-demo branch) — the recorded third stage of the Chord Architecture, shipped on the user's go-ahead: the continuous RECIPE MORPH. The live chord (the A side) crossfades toward any target recipe (the B side, the new MORPH TARGET parameter) on the continuous MORPH knob [0,1]: every voice glides to its seat in the target (the motor's own 15 ms ratio glide), the singer lateness and stage positions travel linearly, and the gain profiles crossfade at EQUAL POWER (wA=sqrt(1-t), wB=sqrt(t): the linear crossfade's -3 dB mid-dip rejected) with the COUNT COMPENSATION (compX=sqrt(nMax/nX): the endpoint's per-voice amplitude exactly survives the union count — the uncompensated law's -6.02 dB edge dip measured and rejected). THE ENDPOINT LAWS ARE BIT-EXACT: morph 0 = the live recipe; a FULL morph IS the target — probe-proven ACROSS ROUNDS (R48 at amount 1 == R47 running the plain target, 0/144000); the identity morph changes nothing. Three appended parameters (ids 63..65; kNumParams 66; blob v8 -> v9, every v1..v8 blob restores); the UI's CHORD panel gains the MORPH row (the target cycler + T-SEED + AMOUNT + the live morph census), 784x744; two new presets (Choir Morph, Spectral Morph — the pack 30). Matrix: core 175/175 Release + ASan/UBSan, wrapper 34/34 (the morph apply-law bit-identical to the hand-driven core), module 19/19, UI 16/16, validator 47/47; machine-code R47-identical SIMD counts; the coexistence probe on the real R47+R48 bundles: ALL LAWS HOLD (34 checks). Core 16.13.0, plugin 1.11.0, R48 FUIDs. Delivery: PitchLab_R48_MorphingLayer_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab Research — Round 48: The Morphing Layer",
    description:
    "Round 48 (the morphing-layer round, on the r31-telemetry-demo branch) — the recorded third stage of the Chord Architecture, shipped on the user's go-ahead: the continuous RECIPE MORPH. The live chord (the A side) crossfades toward any target recipe (the B side, the new MORPH TARGET parameter) on the continuous MORPH knob [0,1]: every voice glides to its seat in the target (the motor's own 15 ms ratio glide), the singer lateness and stage positions travel linearly, and the gain profiles crossfade at EQUAL POWER (wA=sqrt(1-t), wB=sqrt(t): the linear crossfade's -3 dB mid-dip rejected) with the COUNT COMPENSATION (compX=sqrt(nMax/nX): the endpoint's per-voice amplitude exactly survives the union count — the uncompensated law's -6.02 dB edge dip measured and rejected). THE ENDPOINT LAWS ARE BIT-EXACT: morph 0 = the live recipe; a FULL morph IS the target — probe-proven ACROSS ROUNDS (R48 at amount 1 == R47 running the plain target, 0/144000); the identity morph changes nothing. Three appended parameters (ids 63..65; kNumParams 66; blob v8 -> v9, every v1..v8 blob restores); the UI's CHORD panel gains the MORPH row (the target cycler + T-SEED + AMOUNT + the live morph census), 784x744; two new presets (Choir Morph, Spectral Morph — the pack 30). Matrix: core 175/175 Release + ASan/UBSan, wrapper 34/34 (the morph apply-law bit-identical to the hand-driven core), module 19/19, UI 16/16, validator 47/47; machine-code R47-identical SIMD counts; the coexistence probe on the real R47+R48 bundles: ALL LAWS HOLD (34 checks). Core 16.13.0, plugin 1.11.0, R48 FUIDs. Delivery: PitchLab_R48_MorphingLayer_VST3.zip",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab Research — Round 48: The Morphing Layer",
    description:
    "Round 48 (the morphing-layer round, on the r31-telemetry-demo branch) — the recorded third stage of the Chord Architecture, shipped on the user's go-ahead: the continuous RECIPE MORPH. The live chord (the A side) crossfades toward any target recipe (the B side, the new MORPH TARGET parameter) on the continuous MORPH knob [0,1]: every voice glides to its seat in the target (the motor's own 15 ms ratio glide), the singer lateness and stage positions travel linearly, and the gain profiles crossfade at EQUAL POWER (wA=sqrt(1-t), wB=sqrt(t): the linear crossfade's -3 dB mid-dip rejected) with the COUNT COMPENSATION (compX=sqrt(nMax/nX): the endpoint's per-voice amplitude exactly survives the union count — the uncompensated law's -6.02 dB edge dip measured and rejected). THE ENDPOINT LAWS ARE BIT-EXACT: morph 0 = the live recipe; a FULL morph IS the target — probe-proven ACROSS ROUNDS (R48 at amount 1 == R47 running the plain target, 0/144000); the identity morph changes nothing. Three appended parameters (ids 63..65; kNumParams 66; blob v8 -> v9, every v1..v8 blob restores); the UI's CHORD panel gains the MORPH row (the target cycler + T-SEED + AMOUNT + the live morph census), 784x744; two new presets (Choir Morph, Spectral Morph — the pack 30). Matrix: core 175/175 Release + ASan/UBSan, wrapper 34/34 (the morph apply-law bit-identical to the hand-driven core), module 19/19, UI 16/16, validator 47/47; machine-code R47-identical SIMD counts; the coexistence probe on the real R47+R48 bundles: ALL LAWS HOLD (34 checks). Core 16.13.0, plugin 1.11.0, R48 FUIDs. Delivery: PitchLab_R48_MorphingLayer_VST3.zip",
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
