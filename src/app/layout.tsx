import type { Metadata } from "next";
import { Geist, Geist_Mono } from "next/font/google";
import "./globals.css";
import { Toaster } from "@/components/ui/toaster";
import { ThemeProvider } from "@/components/theme-provider";

const geistSans = Geist({
  variable: "--font-geist-sans",
  subsets: ["latin"],
});

const geistMono = Geist_Mono({
  variable: "--font-geist-mono",
  subsets: ["latin"],
});

export const metadata: Metadata = {
  title: "PitchLab · Octavox Research — 49. kör: A szakaszvándorló színpad",
  description:
    "A PitchLab Lagrange6 harmonizer VST3 plugin kutatási és leszállítói honlapja. A jelenlegi kör (R49): a kórus színpadképe lélegzik — minden regiszterszakasz lassan, egy testként helyet cserél; egyetlen Wander-gomb, alapértéken bit-semleges. Minden kör teljes teszt-matrixszal, coexistence-probizákkal és letölthető builddel zárul; a teljes R31–R49 leszállítási vonal CI-zöld a saját pushján.",
  keywords: [
    "PitchLab",
    "Octavox",
    "VST3",
    "harmonizer",
    "pitch shifting",
    "DSP",
    "reverse engineering",
    "choir",
    "stereo",
  ],
  authors: [{ name: "Z.ai Team" }],
  icons: {
    icon: "https://z-cdn.chatglm.cn/z-ai/static/logo.svg",
  },
  openGraph: {
    title: "PitchLab · Octavox Research — 49. kör: A szakaszvándorló színpad",
    description:
      "A PitchLab harmonizer VST3 plugin honlapja — az aktuális kör (R49) a szakaszvándorló színpad: a kórus térbeli légzése. Minden kör findings-dokumentuma, szerkesztő-képe és letölthető buildje egy felületen.",
    url: "https://chat.z.ai",
    siteName: "Z.ai",
    type: "website",
  },
  twitter: {
    card: "summary_large_image",
    title: "PitchLab · Octavox Research — 49. kör",
    description:
      "A PitchLab harmonizer VST3 plugin honlapja — az aktuális kör (R49) a szakaszvándorló színpad. Minden kör findings-dokumentuma és letölthető buildje egy felületen.",
  },
};

export default function RootLayout({
  children,
}: Readonly<{
  children: React.ReactNode;
}>) {
  return (
    <html lang="hu" suppressHydrationWarning>
      <body
        className={`${geistSans.variable} ${geistMono.variable} antialiased bg-background text-foreground`}
      >
        <ThemeProvider attribute="class" defaultTheme="system" enableSystem>
          {children}
          <Toaster />
        </ThemeProvider>
      </body>
    </html>
  );
}
