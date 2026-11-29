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
  title: "PitchLab Research — Round 36: The Low-End Audit + Audition (sub + harmonics)",
  description:
    "Round 36 (the audit round, on the r31-telemetry-demo branch): the user reported a problem with the R35 sub + bass-harmonics generators and asked for a thorough audit plus an audition feature to listen to them as standalone effects. The audit found TWO critical user-audible defects (the Goertzel re-seed phase was REFLECTED — Pi - Phi instead of Phi, so the harmonic bank started at an essentially random phase per note onset; and both generated layers HARD-STOPPED in one sample when the tracker's confidence hold expired, bypassing the gate ramp — a pop on every note change/transient) plus three moderate ones — all five fixed in octavox-native 16.5.1 and pinned by three new r36 regression gates (the suite 138 -> 141; the bit-neutral default and the four r15 reference hashes unchanged; wrapper 22/22, ui 12/12, module 19/19, validator 47/47; both machine-code records identical to the R35 twins). Part B: the AUDITION — a browser-native 1:1 mirror of the fixed stage (AudioWorklet) with SOLO modes to hear each generator as a standalone effect, a test oscillator or any uploaded audio file, the full 10-parameter Low End surface, live telemetry and a spectrum display. Delivery: PitchLab_R36_Audit_VST3.zip",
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
