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
  title: "PitchLab Research — Round 46: The Stereo Link + the Equal-Power Voice Law (the moving Haas stereo image and the drastic loudness drop, root-caused by a measured audit and fixed at the engine)",
  description:
    "Round 46 (the stereo-link round, on the r31-telemetry-demo branch) — the user's audit request + two bug reports answered, measured, and fixed: (1) THE MOVING HAAS-LIKE STEREO IMAGE FROM MONO/DUAL-MONO MATERIAL root-caused to the per-channel pitch detectors (a 1-LSB inter-channel input difference was amplified 25x RMS / 400x peak into a continuously wandering inter-channel delay — the borderline detector decisions diverge, the spacing commits walk apart, the dual-tap crossfades run at different phases in L vs R); THE FIX: the STEREO LINK — every mirror engine's detector analyzes the reference channel (setDetectionSource), the control law stays bit-identical across engines; bit-neutral on true dual-mono; the amplifier collapses to ~1x. The mature-project audit (signalsmith-stretch, SoundTouch) confirms the shared-control law. (2) THE DRASTIC LOUDNESS DROP WITH MORE VOICES root-caused to the 1/nActive normalisation (the decorrelated voice stacks carried 1/n power: the 8-voice spread chord -9.1 dB, the 12-singer choir -13.7 dB below the solo) plus the static comb of exactly-pitched doubling (the section at 0.47x the solo — the R44 law inverted); THE FIXES: the EQUAL-POWER VOICE LAW (1/sqrt(nActive): the 8-voice chord -0.1 dB, the choir -2.9 dB; every single-voice render bit-identical) + the DOUBLER MICRO-DETUNE (the ensemble scatter on the 8..40 ms trailers; leaders and the spectral family stay exact). Core 16.11.0, identity 1.9.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan, wrapper 31/31, module 19/19, UI 14/14, validator 47/47; CPU: mono 27.45x / stereo 13.79x realtime. Delivery: PitchLab_R46_StereoLink_VST3.zip",
  keywords: ["Octavox", "Eventide", "reverse engineering", "REA", "Ghidra", "DSP", "pitch shifting", "minimum pitch"],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab Research — Round 46: The Stereo Link",
    description: "Round 46 (the stereo-link round, on the r31-telemetry-demo branch) — the user's audit request + two bug reports answered, measured, and fixed: (1) THE MOVING HAAS-LIKE STEREO IMAGE FROM MONO/DUAL-MONO MATERIAL root-caused to the per-channel pitch detectors (a 1-LSB inter-channel input difference was amplified 25x RMS / 400x peak into a continuously wandering inter-channel delay — the borderline detector decisions diverge, the spacing commits walk apart, the dual-tap crossfades run at different phases in L vs R); THE FIX: the STEREO LINK — every mirror engine's detector analyzes the reference channel (setDetectionSource), the control law stays bit-identical across engines; bit-neutral on true dual-mono; the amplifier collapses to ~1x. The mature-project audit (signalsmith-stretch, SoundTouch) confirms the shared-control law. (2) THE DRASTIC LOUDNESS DROP WITH MORE VOICES root-caused to the 1/nActive normalisation (the decorrelated voice stacks carried 1/n power: the 8-voice spread chord -9.1 dB, the 12-singer choir -13.7 dB below the solo) plus the static comb of exactly-pitched doubling (the section at 0.47x the solo — the R44 law inverted); THE FIXES: the EQUAL-POWER VOICE LAW (1/sqrt(nActive): the 8-voice chord -0.1 dB, the choir -2.9 dB; every single-voice render bit-identical) + the DOUBLER MICRO-DETUNE (the ensemble scatter on the 8..40 ms trailers; leaders and the spectral family stay exact). Core 16.11.0, identity 1.9.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan, wrapper 31/31, module 19/19, UI 14/14, validator 47/47; CPU: mono 27.45x / stereo 13.79x realtime. Delivery: PitchLab_R46_StereoLink_VST3.zip",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab Research — Round 46: The Stereo Link",
    description: "Round 46 (the stereo-link round, on the r31-telemetry-demo branch) — the user's audit request + two bug reports answered, measured, and fixed: (1) THE MOVING HAAS-LIKE STEREO IMAGE FROM MONO/DUAL-MONO MATERIAL root-caused to the per-channel pitch detectors (a 1-LSB inter-channel input difference was amplified 25x RMS / 400x peak into a continuously wandering inter-channel delay — the borderline detector decisions diverge, the spacing commits walk apart, the dual-tap crossfades run at different phases in L vs R); THE FIX: the STEREO LINK — every mirror engine's detector analyzes the reference channel (setDetectionSource), the control law stays bit-identical across engines; bit-neutral on true dual-mono; the amplifier collapses to ~1x. The mature-project audit (signalsmith-stretch, SoundTouch) confirms the shared-control law. (2) THE DRASTIC LOUDNESS DROP WITH MORE VOICES root-caused to the 1/nActive normalisation (the decorrelated voice stacks carried 1/n power: the 8-voice spread chord -9.1 dB, the 12-singer choir -13.7 dB below the solo) plus the static comb of exactly-pitched doubling (the section at 0.47x the solo — the R44 law inverted); THE FIXES: the EQUAL-POWER VOICE LAW (1/sqrt(nActive): the 8-voice chord -0.1 dB, the choir -2.9 dB; every single-voice render bit-identical) + the DOUBLER MICRO-DETUNE (the ensemble scatter on the 8..40 ms trailers; leaders and the spectral family stay exact). Core 16.11.0, identity 1.9.0, blob v7 unchanged; matrix: core 172/172 Release + ASan/UBSan, wrapper 31/31, module 19/19, UI 14/14, validator 47/47; CPU: mono 27.45x / stereo 13.79x realtime. Delivery: PitchLab_R46_StereoLink_VST3.zip",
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
