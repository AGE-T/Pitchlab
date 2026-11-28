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
  title: "PitchLab Research — Round 35: The Low End Stage (sub + bass harmonics)",
  description:
    "Round 35 (the Low End stage, on the r31-telemetry-demo branch): the user-requested feature — a sub and a bass-harmonics generating DSP at the chain end (the LOVEND/R-Bass product class; research first, then the approved implementation). The approved decision: Option B (the pitch-tracked sub sine) + Option E (the pitch-tracked harmonic bank) in the Option-G arrangement, driven by the EXISTING R31 telemetry (the id-7 pitch law + the id-11 periodicity, gated at 0.80 with the R23 100 ms hold — zero new analysis on the golden path). The stage runs at the chain end BEFORE the R34 width stage (the layers are mono-centered and ride the exact mid path). 10 appended parameters (ids 39-48, the Low End unit): Sub Enable/Level/Octaves(1|2)/Range-Lo/Range-Hi, Harmonics Enable/Level/Shape, Low Duck, Low Crossover; state blob v4 (v3/v2/v1 restore bit-neutrally); the editor's new LOW END panel (784x520, the documented re-pin, golden 0xea44928190814605). BIT-NEUTRAL DEFAULT: both sections off + duck 0 — the four r15 reference hashes unchanged. Two implementation truths the gates forced: the LOW DUCK must be a PHASE-EXACT complementary one-pole pair (a naive 2nd-order subtraction rotates the band ~64 deg at 0.7*fc and leaves the fundamental untouched — 0.7% vs 68%), and the octave switch must let the sub's phase accumulator run through the gate dip. Verification: core 138/138 Release AND ASan/UBSan/LSan (126 pre-R35 + 12 new r35 gates), wrapper 22/22 (49-param surface, v4/v3/v2 back-compat), ui 12/12, module integration 19/19 (low_end_module: the sub octave 41.5 Hz through a real parameter queue), validator 47/47, Windows machine-code record identical to R32-W/R33-W/R34-W. Delivery: PitchLab_R35_LowEnd_VST3.zip (Linux + Windows bundles + PDB + README + reports + logs + the real-render screenshots)",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "Z.ai Code Scaffold",
    description: "AI-powered development with modern React stack",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "Z.ai Code Scaffold",
    description: "AI-powered development with modern React stack",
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
