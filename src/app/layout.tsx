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
  title: "PitchLab Research — Round 47: The Per-Voice Pan + the Centered Stage (the left-biased stereo image root-caused to the auto even-slot grid and fixed; one PAN control per voice on the UI)",
  description:
    "Round 47 (the per-voice-pan round, on the r31-telemetry-demo branch) — the user's left-bias report on the single PAN control and the per-voice pan request, answered and measured: (1) THE LEFT-BIASED STEREO IMAGE (\"HARMONIC SERIES + PAN 1: the sound sits left, even with one voice\") root-caused to the automatic even-slot grid the old PAN control scaled: voice 0 — the FUNDAMENTAL, the series' dominant partial — was anchored at HARD LEFT at every spread, and a single manual voice was hard left regardless of the active count; MEASURED: the Harmonic Series preset's energy-weighted stage centroid was -0.849 on a [-1,+1] stage (essentially mono-left; Natural Harmonic -0.896). THE FIXES: the CENTERED-FAN grid for the spectral family (the fundamental dead center, the partials unfolding in symmetric pairs — centroid now -0.02..-0.05 on every spectral recipe) + the manual layer's auto grid RETIRED (a single voice stands dead center until placed: bit-exact dual mono at full spread, gate-pinned). (2) THE PER-VOICE PAN (the user's request): eight new parameters (ids 55..62, appended — DAW automation compatible; kNumParams 55 -> 63), one [-1,+1] stage position per voice, default 0 = dead center (bit-neutral), a center-anchored L [bar] R row on the editor UI (double-click = dead center); in chord mode the knob offsets the recipe slot's position — nudge any preset voice without leaving the preset. (3) THE HONEST RENAME: \"Chord Pan\" -> \"Voice Spread\" (title-only; the control is the stage WIDTH scaler, not a balance). Equal-power-x2 pan law unchanged (gainL^2+gainR^2=2); blob v7 -> v8 with v7 sessions loading unchanged; every default-surface render bit-identical to R46. Core 16.12.0, plugin 1.10.0, R47 FUIDs (side-by-side A/B with every earlier round); matrix: core 173/173 Release + ASan/UBSan (the new r47_centered_fan_stage case), wrapper 31/31, module 19/19, UI 15/15 (the per_voice_pan interaction case), validator 47/47; zero per-sample cost added. Delivery: PitchLab_R47_PerVoicePan_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab Research — Round 47: The Per-Voice Pan",
    description:
    "Round 47 (the per-voice-pan round, on the r31-telemetry-demo branch) — the user's left-bias report on the single PAN control and the per-voice pan request, answered and measured: (1) THE LEFT-BIASED STEREO IMAGE (\"HARMONIC SERIES + PAN 1: the sound sits left, even with one voice\") root-caused to the automatic even-slot grid the old PAN control scaled: voice 0 — the FUNDAMENTAL, the series' dominant partial — was anchored at HARD LEFT at every spread, and a single manual voice was hard left regardless of the active count; MEASURED: the Harmonic Series preset's energy-weighted stage centroid was -0.849 on a [-1,+1] stage (essentially mono-left; Natural Harmonic -0.896). THE FIXES: the CENTERED-FAN grid for the spectral family (the fundamental dead center, the partials unfolding in symmetric pairs — centroid now -0.02..-0.05 on every spectral recipe) + the manual layer's auto grid RETIRED (a single voice stands dead center until placed: bit-exact dual mono at full spread, gate-pinned). (2) THE PER-VOICE PAN (the user's request): eight new parameters (ids 55..62, appended — DAW automation compatible; kNumParams 55 -> 63), one [-1,+1] stage position per voice, default 0 = dead center (bit-neutral), a center-anchored L [bar] R row on the editor UI (double-click = dead center); in chord mode the knob offsets the recipe slot's position — nudge any preset voice without leaving the preset. (3) THE HONEST RENAME: \"Chord Pan\" -> \"Voice Spread\" (title-only; the control is the stage WIDTH scaler, not a balance). Equal-power-x2 pan law unchanged (gainL^2+gainR^2=2); blob v7 -> v8 with v7 sessions loading unchanged; every default-surface render bit-identical to R46. Core 16.12.0, plugin 1.10.0, R47 FUIDs (side-by-side A/B with every earlier round); matrix: core 173/173 Release + ASan/UBSan (the new r47_centered_fan_stage case), wrapper 31/31, module 19/19, UI 15/15 (the per_voice_pan interaction case), validator 47/47; zero per-sample cost added. Delivery: PitchLab_R47_PerVoicePan_VST3.zip",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab Research — Round 47: The Per-Voice Pan",
    description:
    "Round 47 (the per-voice-pan round, on the r31-telemetry-demo branch) — the user's left-bias report on the single PAN control and the per-voice pan request, answered and measured: (1) THE LEFT-BIASED STEREO IMAGE (\"HARMONIC SERIES + PAN 1: the sound sits left, even with one voice\") root-caused to the automatic even-slot grid the old PAN control scaled: voice 0 — the FUNDAMENTAL, the series' dominant partial — was anchored at HARD LEFT at every spread, and a single manual voice was hard left regardless of the active count; MEASURED: the Harmonic Series preset's energy-weighted stage centroid was -0.849 on a [-1,+1] stage (essentially mono-left; Natural Harmonic -0.896). THE FIXES: the CENTERED-FAN grid for the spectral family (the fundamental dead center, the partials unfolding in symmetric pairs — centroid now -0.02..-0.05 on every spectral recipe) + the manual layer's auto grid RETIRED (a single voice stands dead center until placed: bit-exact dual mono at full spread, gate-pinned). (2) THE PER-VOICE PAN (the user's request): eight new parameters (ids 55..62, appended — DAW automation compatible; kNumParams 55 -> 63), one [-1,+1] stage position per voice, default 0 = dead center (bit-neutral), a center-anchored L [bar] R row on the editor UI (double-click = dead center); in chord mode the knob offsets the recipe slot's position — nudge any preset voice without leaving the preset. (3) THE HONEST RENAME: \"Chord Pan\" -> \"Voice Spread\" (title-only; the control is the stage WIDTH scaler, not a balance). Equal-power-x2 pan law unchanged (gainL^2+gainR^2=2); blob v7 -> v8 with v7 sessions loading unchanged; every default-surface render bit-identical to R46. Core 16.12.0, plugin 1.10.0, R47 FUIDs (side-by-side A/B with every earlier round); matrix: core 173/173 Release + ASan/UBSan (the new r47_centered_fan_stage case), wrapper 31/31, module 19/19, UI 15/15 (the per_voice_pan interaction case), validator 47/47; zero per-sample cost added. Delivery: PitchLab_R47_PerVoicePan_VST3.zip",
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
