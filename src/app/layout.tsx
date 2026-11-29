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
  title: "PitchLab Research — Round 37: Headroom Safety + the Status Row + the Audition Export",
  description:
    "Round 37 (the hardening round, on the r31-telemetry-demo branch): the R36 audit's two kept observations promoted to fixes. F7b: with shape=1 the bank's worst-case peak is ~2.2x the key-band envelope — on hot material the ADDED layers pushed the stage output past 0 dBFS (measured on the shipped 16.5.1: a settled peak of 2.9765 = +9.47 dBFS); fixed with a HYBRID auto-headroom law on the added layers only (the pass-through never touched): the instantaneous unity-need per sample, a min-hold of its deficit as the smooth target (down 10 ms / up 300 ms), and a sample-exact residual clamp — engagement happens exactly when the actual sum would exceed the ceiling, and on clip-free material the gain stays EXACTLY 1.0 (the multiply is skipped): proven bit-identical against the shipped 16.5.1 sources (0/48000 differing samples, 4/4 configurations). F7a: the new STATUS row in the plugin editor — live f0, the conf reference, and the SUB/HARM range-window indicators ('why does nothing happen' made visible). Plus the audition WAV record + export. The suite 141 -> 143 with every pre-R37 number unchanged (core 143/143 Release + ASan/UBSan, wrapper 22/22, ui 13/13, module 19/19, validator 47/47, both machine-code records). Delivery: PitchLab_R37_Headroom_VST3.zip",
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
