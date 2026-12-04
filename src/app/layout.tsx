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
  title: "PitchLab Research — Round 40: Versioned Names (the round-tagged plugin identity)",
  description:
    "Round 40 (the versioned-names round, on the r31-telemetry-demo branch): every delivery round is now part of the plugin's identity, stamped from ONE place — the display name carries the round tag ('PitchLab Harmonizer Lagrange6 Balanced R40'), the bundle is PitchLab_Lagrange6_Balanced_R40.vst3 (no round ever overwrites a previous one's folder), and the class FUIDs are MINTED PER ROUND (the deterministic sha256 law of the R21 mint via tools/mint_round_fuids.sh) — because hosts key a plugin by its CLASS FUID, never by its folder or display name, so two rounds can coexist as two separate plugins ONLY with distinct identities. Proven by the coexistence probe: the delivered R38 and R40 bundles loaded SIMULTANEOUSLY in one process — distinct FUIDs, names differing exactly by the tag, lockstep audio BIT-IDENTICAL (144000/144000 samples: the round changed the identity, not the sound), state blobs BYTE-IDENTICAL and cross-restorable. Wrapper suite 22 -> 23, UI golden re-pin; core 147/147 Release + ASan/UBSan, module 19/19, validator 47/47. Delivery: PitchLab_R40_VersionedNames_VST3.zip",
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
