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
  title: "PitchLab Research — Round 43: Chord Dynamics (the Shepard glide, the seeded drift, the per-voice pan)",
  description:
    "Round 41 (the deep-harmonics round, on the r31-telemetry-demo branch), delivered on the user's bug report ('a harmonikus generátór 5-6 harmonikust generál E3 feletti zónában; egy mély hangot kellene generálnia'): the R35 harmonic bank generated five partials unconditionally and never computed where they land — a 70 Hz note put its stack at 140..420 Hz (four of five above E3), and the bank's high-pass sat AT the crossover, filtering out exactly the deep partials. THE LAW: nothing the bank generates may land above the E3 line (kDeepCeilingHz = 165.0 Hz) — the partial count is floor(E3/f0) per block (E1 -> {82.5, 123.75, 165}; A1 -> {110, 165}; B1..E2 -> the single deep octave line; above E2 the bank stays closed — the mid-range buzz is impossible BY CONSTRUCTION), the HP2 moves to a 20 Hz infrasonic guard, the recipe re-normalizes over the active count (the deep line measures 2.4x louder), and count changes ride a click-free dip. The research the request asked for: MaxxBass/RBass (psychoacoustic — what we had), LoAir/Lowender (subharmonic — the SUB section), saturation school (order-limited deep harmonics — the chosen discipline). Proven by the R41 coexistence probe on the real shipped R40 + R41 bundles: R41's layer is the deep 130 Hz line with every above-E3 probe below 2% of it; R40's layer carries the full 195..390 Hz stack (the reported bug, measured on the shipped module); default-surface audio BIT-IDENTICAL (144000/144000). Core 16.6.1, identity 1.4.0; core suite 150/150 Release + ASan/UBSan, wrapper 23/23, module 19/19, UI 13/13, validator 47/47. Delivery: PitchLab_R41_DeepHarmonics_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "Z.ai Code Scaffold",
    description: "Round 43 (the chord-dynamics round, on the r31-telemetry-demo branch), the accepted Chord Architecture plan's second stage (R42 = static, R43 = THIS, R44 = morphing): the SHEPARD GLIDE (Chord Motion, id 52, [-1,+1], default 0 = off — every recipe voice rides a 4-octave window [0,+48] st with a tent envelope; the lattice glides at 48*m*|m| st/s; a voice crossing an edge wraps at ZERO envelope, the inaudible Risset crossing, so the chord keeps its intervals mod 4 octaves forever), the SEEDED DRIFT (Chord Drift, id 53 — per-voice triangle LFOs, periods 21..34 s, drawn from the CHORD SEED by splitmix64: the seed that fixes the recipe fixes its drift), and the PER-VOICE PAN (Chord Pan, id 54 — the equal-power-x2 law on two pinned 129-entry cos tables, carried by the new setVoiceGainChannel core API; both layers; mono-ignored). All three laws are pure pinned-constant arithmetic — bit-exact everywhere; the wrapper's block tick rides the motor's own glide + gain ramps (click-free by construction, worst local-outlier 1.12) and is DETERMINISTIC (same schedule, bit-identical — measured on the real module). Defaults 0/0/0 = the dynamic layer touches the engine ZERO times: the default audio is BIT-IDENTICAL to R42 (144000/144000 on the real bundles). Surface ids 52/53/54, blob v6 -> v7 (every older blob restores); preset pack 18 -> 24 (Risset Rise, Ever-Rising Cloud, Panoramic Wall...); core 16.7.0 -> 16.8.0, identity 1.5.0 -> 1.6.0. Matrix: core 163/163 Release + ASan/UBSan, wrapper 30/30, module 19/19, UI 13/13, validator 47/47, dual-nulltest PASS, coexistence probe ALL LAWS HOLD; CPU: the full dynamic tick costs 2.3% (24.38x realtime). Delivery: PitchLab_R43_ChordDynamics_VST3.zip + the fresh WINDOWS x64 build PitchLab_R43_ChordDynamics_Windows_x64.zip (the user's request; the full R43 surface cross-built with the recorded zig 0.13.0 deviation — the Win32 editor layer's first shipped binary, machine-code verified ymm=275 vfmadd=26 cpuid=3 xgetbv=1, the 24-preset pack, the Linux-twin full matrix green)",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "Z.ai Code Scaffold",
    description: "Round 43 (the chord-dynamics round, on the r31-telemetry-demo branch), the accepted Chord Architecture plan's second stage (R42 = static, R43 = THIS, R44 = morphing): the SHEPARD GLIDE (Chord Motion, id 52, [-1,+1], default 0 = off — every recipe voice rides a 4-octave window [0,+48] st with a tent envelope; the lattice glides at 48*m*|m| st/s; a voice crossing an edge wraps at ZERO envelope, the inaudible Risset crossing, so the chord keeps its intervals mod 4 octaves forever), the SEEDED DRIFT (Chord Drift, id 53 — per-voice triangle LFOs, periods 21..34 s, drawn from the CHORD SEED by splitmix64: the seed that fixes the recipe fixes its drift), and the PER-VOICE PAN (Chord Pan, id 54 — the equal-power-x2 law on two pinned 129-entry cos tables, carried by the new setVoiceGainChannel core API; both layers; mono-ignored). All three laws are pure pinned-constant arithmetic — bit-exact everywhere; the wrapper's block tick rides the motor's own glide + gain ramps (click-free by construction, worst local-outlier 1.12) and is DETERMINISTIC (same schedule, bit-identical — measured on the real module). Defaults 0/0/0 = the dynamic layer touches the engine ZERO times: the default audio is BIT-IDENTICAL to R42 (144000/144000 on the real bundles). Surface ids 52/53/54, blob v6 -> v7 (every older blob restores); preset pack 18 -> 24 (Risset Rise, Ever-Rising Cloud, Panoramic Wall...); core 16.7.0 -> 16.8.0, identity 1.5.0 -> 1.6.0. Matrix: core 163/163 Release + ASan/UBSan, wrapper 30/30, module 19/19, UI 13/13, validator 47/47, dual-nulltest PASS, coexistence probe ALL LAWS HOLD; CPU: the full dynamic tick costs 2.3% (24.38x realtime). Delivery: PitchLab_R43_ChordDynamics_VST3.zip + the fresh WINDOWS x64 build PitchLab_R43_ChordDynamics_Windows_x64.zip (the user's request; the full R43 surface cross-built with the recorded zig 0.13.0 deviation — the Win32 editor layer's first shipped binary, machine-code verified ymm=275 vfmadd=26 cpuid=3 xgetbv=1, the 24-preset pack, the Linux-twin full matrix green)",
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
