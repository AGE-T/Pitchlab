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
  title: "PitchLab Research — Round 44: The Choir Voicing (the register window, the sectional doubling, the singers' time/pan offsets)",
  description:
    "Round 41 (the deep-harmonics round, on the r31-telemetry-demo branch), delivered on the user's bug report ('a harmonikus generátór 5-6 harmonikust generál E3 feletti zónában; egy mély hangot kellene generálnia'): the R35 harmonic bank generated five partials unconditionally and never computed where they land — a 70 Hz note put its stack at 140..420 Hz (four of five above E3), and the bank's high-pass sat AT the crossover, filtering out exactly the deep partials. THE LAW: nothing the bank generates may land above the E3 line (kDeepCeilingHz = 165.0 Hz) — the partial count is floor(E3/f0) per block (E1 -> {82.5, 123.75, 165}; A1 -> {110, 165}; B1..E2 -> the single deep octave line; above E2 the bank stays closed — the mid-range buzz is impossible BY CONSTRUCTION), the HP2 moves to a 20 Hz infrasonic guard, the recipe re-normalizes over the active count (the deep line measures 2.4x louder), and count changes ride a click-free dip. The research the request asked for: MaxxBass/RBass (psychoacoustic — what we had), LoAir/Lowender (subharmonic — the SUB section), saturation school (order-limited deep harmonics — the chosen discipline). Proven by the R41 coexistence probe on the real shipped R40 + R41 bundles: R41's layer is the deep 130 Hz line with every above-E3 probe below 2% of it; R40's layer carries the full 195..390 Hz stack (the reported bug, measured on the shipped module); default-surface audio BIT-IDENTICAL (144000/144000). Core 16.6.1, identity 1.4.0; core suite 150/150 Release + ASan/UBSan, wrapper 23/23, module 19/19, UI 13/13, validator 47/47. Delivery: PitchLab_R41_DeepHarmonics_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "Z.ai Code Scaffold",
    description: "Round 44 (the choir-voicing round, on the r31-telemetry-demo branch) — the chord system re-voiced as a CHOIR on the user's own laws: the REGISTER WINDOW [-14,+16] st (deep/middle/high SATB sections around the input, never the full +-24 scale, never the upward ladder), the SECTIONAL DOUBLING (a section leader at 0 ms near center + doublers trailing 8..40 ms on the stage sides — the user's example verbatim: 3 singers on one pitch, one at 0, one at 30 ms left, one at 16 ms right; core-pinned as 1440+-8 samples of real audio delay), nActive as the music's own count (the presets 10..14 singers, the generator 7..16 with 0.5% full-16), the recipe's own stage positions through the position pan law (the spectral grid reproduces the R43 field bit-exactly), and the CENTERED Shepard window (the choir's mass stays loud around the input: the -3 st voice keeps 0.875 env where the R43 window would have folded it to 0.125). NO host parameter changed (55 params, blob v7 — the choir is the recipe's law); the 4 spectral modes BIT-IDENTICAL to R43 (probe-measured 0/144000); the round's deepest finding: the engine's setVoiceBaseDelay is NOT idempotent at an unchanged value — the wrapper now change-gates the chord delay pushes. Preset pack 24 -> 28 (Sunday Choir, Chamber Choir, Antiphonal Choir, Cathedral Choir); core 16.8.0 -> 16.9.0, identity 1.6.0 -> 1.7.0. Matrix: core 171/171 Release + ASan/UBSan (8 new r44 gates), wrapper 31/31 (the crown: the processor's choir application bit-identical to the hand-driven law), module 19/19, UI 13/13, validator 47/47, dual-nulltest PASS, coexistence probe R43 vs R44 ALL LAWS HOLD; CPU: the 12-singer choir tick 28.79x realtime. Delivery: PitchLab_R44_ChoirVoicing_VST3.zip (the Windows twin built by CI on the push)",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "Z.ai Code Scaffold",
    description: "Round 44 (the choir-voicing round, on the r31-telemetry-demo branch) — the chord system re-voiced as a CHOIR on the user's own laws: the REGISTER WINDOW [-14,+16] st (deep/middle/high SATB sections around the input, never the full +-24 scale, never the upward ladder), the SECTIONAL DOUBLING (a section leader at 0 ms near center + doublers trailing 8..40 ms on the stage sides — the user's example verbatim: 3 singers on one pitch, one at 0, one at 30 ms left, one at 16 ms right; core-pinned as 1440+-8 samples of real audio delay), nActive as the music's own count (the presets 10..14 singers, the generator 7..16 with 0.5% full-16), the recipe's own stage positions through the position pan law (the spectral grid reproduces the R43 field bit-exactly), and the CENTERED Shepard window (the choir's mass stays loud around the input: the -3 st voice keeps 0.875 env where the R43 window would have folded it to 0.125). NO host parameter changed (55 params, blob v7 — the choir is the recipe's law); the 4 spectral modes BIT-IDENTICAL to R43 (probe-measured 0/144000); the round's deepest finding: the engine's setVoiceBaseDelay is NOT idempotent at an unchanged value — the wrapper now change-gates the chord delay pushes. Preset pack 24 -> 28 (Sunday Choir, Chamber Choir, Antiphonal Choir, Cathedral Choir); core 16.8.0 -> 16.9.0, identity 1.6.0 -> 1.7.0. Matrix: core 171/171 Release + ASan/UBSan (8 new r44 gates), wrapper 31/31 (the crown: the processor's choir application bit-identical to the hand-driven law), module 19/19, UI 13/13, validator 47/47, dual-nulltest PASS, coexistence probe R43 vs R44 ALL LAWS HOLD; CPU: the 12-singer choir tick 28.79x realtime. Delivery: PitchLab_R44_ChoirVoicing_VST3.zip (the Windows twin built by CI on the push)",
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
