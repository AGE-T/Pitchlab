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
  title: "PitchLab Research — Round 45: The Cold-Start Gate (the transport-start crackle fixed at the engine, preset handling in the editor)",
  description:
    "Round 45 (the cold-start-gate round, on the r31-telemetry-demo branch) — the user's two reports answered: (1) the transport-start CRACKLE root-caused by an A/B probe on the REAL R43/R44 bundles to a LATENT engine defect present since R15 (an engaged voice's dual taps sweep the not-yet-pushed zero region of the ring during the first ~200 ms — 17-19 measured spikes per transport start); THE FIX: Config::cold_start_gate — a per-sample output factor holding an engaged voice silent until its taps can read valid history, then ramping it in; parked unity voices exempt (the default surface bit-identical); past the window every render is BIT-IDENTICAL to the ungated law; measured: the crackle 19 -> 2. (2) 'Preset kezelést sehol nem látom' — the new PRESET STRIP in the editor ([<] NAME [>]) stepping the 28 factory programs from ONE shared table (octavox_presets.h — the .vstpreset pack and the UI can never drift), the live name resolving from the whole parameter surface. The round's own ASan pass also caught and fixed the BellCloud recipe's out-of-bounds read. Core 16.10.0, identity 1.8.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan, wrapper 31/31, module 19/19, UI 14/14, validator 47/47, dual-nulltest PASS, coexistence R44 vs R45 ALL LAWS HOLD. Delivery: PitchLab_R45_ColdStartGate_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab Research — Round 45: The Cold-Start Gate",
    description: "Round 45 (the cold-start-gate round, on the r31-telemetry-demo branch) — the user's two reports answered: (1) the transport-start CRACKLE ('Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit okozza, valamit eltörtünk a feldolgozásban.') root-caused by an A/B probe on the REAL R43/R44 bundles to a LATENT engine defect present since R15: an engaged voice's dual taps read the ring up to base+2S deep, and during the first ~200 ms of a stream they sweep the not-yet-pushed zero region — the voice pops in/out (the +12 st singer: silent to 40 ms, a blip, a 14 ms gap, then an UNRAMPED 0.06-amplitude restart at 88 ms; 17-19 measured spikes per transport start, block-size independent; the R42/R43 ladders carried the same defect below audibility at 1/n gains — R44's loud choir high section made it audible). THE FIX: Config::cold_start_gate (default on) — a per-sample output factor (0 = held, 1 = open; x*1.0 bit-neutral) that holds an engaged voice silent until its taps can read valid history, then ramps it in; parked unity voices are exempt (the default surface is bit-identical, 0/144000 on the real bundles); past the cold-start window every render is BIT-IDENTICAL to the ungated law; measured on the shipped modules: the crackle 19 -> 2, the four spectral modes bit-identical past the window. (2) 'Preset kezelést sehol nem látom' — the new PRESET STRIP in the editor (784x656 -> 784x688): [<] NAME [>] stepping the 28 factory programs from ONE shared table (octavox_presets.h — the .vstpreset pack and the UI can never drift), the live name resolving from the whole parameter surface (a host preset load names itself; any hand edit drops to Custom). The round's own ASan pass also caught and fixed the BellCloud recipe's out-of-bounds read (the inactive slots carry the identity semitone 0). Core 16.10.0, identity 1.8.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan (the new r45_cold_start_gate case), wrapper 31/31, module 19/19, UI 14/14, validator 47/47, dual-nulltest PASS, coexistence R44 vs R45 ALL LAWS HOLD; CPU: the choir tick 28.60x realtime. Delivery: PitchLab_R45_ColdStartGate_VST3.zip",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab Research — Round 45: The Cold-Start Gate",
    description: "Round 45 (the cold-start-gate round, on the r31-telemetry-demo branch) — the user's two reports answered: (1) the transport-start CRACKLE ('Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit okozza, valamit eltörtünk a feldolgozásban.') root-caused by an A/B probe on the REAL R43/R44 bundles to a LATENT engine defect present since R15: an engaged voice's dual taps read the ring up to base+2S deep, and during the first ~200 ms of a stream they sweep the not-yet-pushed zero region — the voice pops in/out (the +12 st singer: silent to 40 ms, a blip, a 14 ms gap, then an UNRAMPED 0.06-amplitude restart at 88 ms; 17-19 measured spikes per transport start, block-size independent; the R42/R43 ladders carried the same defect below audibility at 1/n gains — R44's loud choir high section made it audible). THE FIX: Config::cold_start_gate (default on) — a per-sample output factor (0 = held, 1 = open; x*1.0 bit-neutral) that holds an engaged voice silent until its taps can read valid history, then ramps it in; parked unity voices are exempt (the default surface is bit-identical, 0/144000 on the real bundles); past the cold-start window every render is BIT-IDENTICAL to the ungated law; measured on the shipped modules: the crackle 19 -> 2, the four spectral modes bit-identical past the window. (2) 'Preset kezelést sehol nem látom' — the new PRESET STRIP in the editor (784x656 -> 784x688): [<] NAME [>] stepping the 28 factory programs from ONE shared table (octavox_presets.h — the .vstpreset pack and the UI can never drift), the live name resolving from the whole parameter surface (a host preset load names itself; any hand edit drops to Custom). The round's own ASan pass also caught and fixed the BellCloud recipe's out-of-bounds read (the inactive slots carry the identity semitone 0). Core 16.10.0, identity 1.8.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan (the new r45_cold_start_gate case), wrapper 31/31, module 19/19, UI 14/14, validator 47/47, dual-nulltest PASS, coexistence R44 vs R45 ALL LAWS HOLD; CPU: the choir tick 28.60x realtime. Delivery: PitchLab_R45_ColdStartGate_VST3.zip",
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
