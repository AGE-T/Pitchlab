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
  title: "PitchLab Research — Round 38: Real-Material Harmonics Fix + the Solo Law",
  description:
    "Round 38 (the real-material round, on the r31-telemetry-demo branch): the user-reported 'strange mid-range noise' from the harmonics generator MEASURED and reproduced on the real engine-detector stream (the r38 flicker probe: on a polyphonic bass the raw estimate flickers 66/76/139 Hz block-to-block and the 16.5.1 linear EMA + single-sample re-lock snap consumed it as in-between pitches + FM smear — the layer only 58.6-73.0% harmonic-comb coherent). Fixed with the PITCH STABILIZER (a rolling median ring + the robust median re-lock seed + a deadband with a creep + a log-domain slew + a target-stability freeze + a beyond-band confirm-then-snap: S3 comb 0.586 -> 0.962, the comb f0 std 11.12 -> 1.26 Hz), the LAYER AM SMOOTHER (-40.9 -> -51.8 dB at the missing fundamental) and the SOLO LAW (Low End Solo parameter id 49: off/sub/harm/layers — the dry fades to exactly zero; state blob v5). Suite 143 -> 147, every pre-R38 number unchanged (core 147/147 Release + ASan/UBSan, wrapper 22/22, ui 13/13, module 19/19, validator 47/47). Delivery: PitchLab_R38_RealMaterial_VST3.zip",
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
