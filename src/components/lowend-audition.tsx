"use client";

// ============================================================================
// LOW-END AUDITION -- the belehallgato (R36 Part B)
// ============================================================================
// The user's request: "Sub es a harmonikus generátor dsp-khez kellene egy
// belehallgatás funkció, hogy kipróbálhatóak, hallgathatóak legyenek önálló
// effektként." This component runs the FIXED stage (the R36-audited
// LowEndStage laws, mirrored 1:1 in /worklets/lowend-aw.js) in the browser:
//
//   * SOLO modes: hear ONLY the sub or ONLY the harmonics generator as a
//     standalone effect (plus the full chain and the dry bypass A/B),
//   * an internal test source (sine/triangle/saw/square, 30-400 Hz, with a
//     stepped bass-line pattern) or any uploaded audio file,
//   * the full 10-parameter Low End surface + a live telemetry panel
//     (detected f0, confidence, sub frequency, gate states, output peak --
//     the audit's F7 observation made visible),
//   * a spectrum + waveform display and an output safety limiter.
//
// Sub content is NOT reproducible on laptop speakers -- the headphone notice
// is part of the contract.
// ============================================================================

import * as React from "react";
import { Badge } from "@/components/ui/badge";
import { Button } from "@/components/ui/button";
import { Card, CardContent, CardHeader, CardTitle } from "@/components/ui/card";
import { Label } from "@/components/ui/label";
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from "@/components/ui/select";
import { Separator } from "@/components/ui/separator";
import { Slider } from "@/components/ui/slider";
import { Switch } from "@/components/ui/switch";
import { Tabs, TabsList, TabsTrigger } from "@/components/ui/tabs";
import { AlertTriangle, Headphones, Play, Square, Upload } from "lucide-react";

type Mode = "full" | "sub" | "harm" | "dry";
type Wave = "sine" | "triangle" | "saw" | "square";

type Params = {
  subOn: boolean;
  subLevelDb: number;
  subOctaves: number;
  subRangeLoHz: number;
  subRangeHiHz: number;
  harmOn: boolean;
  harmLevelDb: number;
  harmShape: number;
  lowDuck: number;
  crossoverHz: number;
  mode: Mode;
  src: "osc" | "file";
  srcWave: Wave;
  srcFreq: number;
  srcPattern: boolean;
  srcLevel: number;
};

type Telemetry = {
  f0: number;
  conf: number;
  tracked: boolean;
  subHz: number;
  subGate: number;
  harmGate: number;
  env: number;
  peak: number;
  clips: number;
  sr: number;
};

const DEFAULT_PARAMS: Params = {
  subOn: true,
  subLevelDb: 0,
  subOctaves: 1,
  subRangeLoHz: 20,
  subRangeHiHz: 60,
  harmOn: true,
  harmLevelDb: 0,
  harmShape: 0,
  lowDuck: 0.35,
  crossoverHz: 100,
  mode: "full",
  src: "osc",
  srcWave: "saw",
  srcFreq: 82.41,
  srcPattern: true,
  srcLevel: 0.5,
};

function fmtDb(v: number) {
  return `${v > 0 ? "+" : ""}${v.toFixed(1)} dB`;
}
function fmtHz(v: number) {
  return v > 0 ? `${v.toFixed(1)} Hz` : "—";
}
function peakDb(p: number) {
  return p > 1e-6 ? `${(20 * Math.log10(p)).toFixed(1)} dBFS` : "−∞";
}

export function LowEndAudition() {
  const [params, setParams] = React.useState<Params>(DEFAULT_PARAMS);
  const [playing, setPlaying] = React.useState(false);
  const [status, setStatus] = React.useState<"idle" | "loading" | "ready" | "error">("idle");
  const [errorMsg, setErrorMsg] = React.useState<string | null>(null);
  const [telem, setTelem] = React.useState<Telemetry | null>(null);
  const [fileName, setFileName] = React.useState<string | null>(null);

  const ctxRef = React.useRef<AudioContext | null>(null);
  const nodeRef = React.useRef<AudioWorkletNode | null>(null);
  const analyserRef = React.useRef<AnalyserNode | null>(null);
  const srcNodeRef = React.useRef<AudioBufferSourceNode | null>(null);
  const bufferRef = React.useRef<AudioBuffer | null>(null);
  const paramsRef = React.useRef<Params>(params);
  const telemRef = React.useRef<Telemetry | null>(null);
  const canvasRef = React.useRef<HTMLCanvasElement | null>(null);
  const rafRef = React.useRef<number>(0);

  React.useEffect(() => {
    paramsRef.current = params;
  }, [params]);

  // push parameter changes to the worklet
  React.useEffect(() => {
    const node = nodeRef.current;
    if (node && status === "ready") {
      node.port.postMessage({ type: "params", params });
    }
  }, [params, status]);

  // telemetry: copy ref -> state at ~10 Hz (avoids render storms)
  React.useEffect(() => {
    const t = window.setInterval(() => {
      setTelem(telemRef.current);
    }, 100);
    return () => window.clearInterval(t);
  }, []);

  const ensureAudio = async () => {
    if (status === "ready") return;
    setStatus("loading");
    setErrorMsg(null);
    try {
      // NOTE: do NOT await resume() here -- a suspended context still
      // accepts addModule + graph construction, and awaiting resume() can
      // hang under a strict autoplay policy (the UI would stay "loading"
      // forever). resume() happens fire-and-forget in startPlayback,
      // inside the real user gesture.
      const ctx = new AudioContext();
      await ctx.audioWorklet.addModule("/worklets/lowend-aw.js");
      const node = new AudioWorkletNode(ctx, "lowend-audition", {
        numberOfInputs: 1,
        numberOfOutputs: 1,
        outputChannelCount: [2],
      });
      node.port.onmessage = (e) => {
        if (e.data && e.data.type === "telemetry") {
          telemRef.current = e.data as Telemetry;
        }
      };
      const analyser = ctx.createAnalyser();
      analyser.fftSize = 4096;
      analyser.smoothingTimeConstant = 0.75;
      node.connect(analyser);
      analyser.connect(ctx.destination);
      node.port.postMessage({ type: "params", params: paramsRef.current });
      ctxRef.current = ctx;
      nodeRef.current = node;
      analyserRef.current = analyser;
      setStatus("ready");
    } catch (err) {
      setStatus("error");
      setErrorMsg(
        err instanceof Error
          ? `A AudioWorklet nem indult el: ${err.message}`
          : "Ismeretlen hiba a hangmotor indításánál."
      );
    }
  };

  const stopSource = () => {
    if (srcNodeRef.current) {
      try {
        srcNodeRef.current.stop();
      } catch {
        /* already stopped */
      }
      srcNodeRef.current.disconnect();
      srcNodeRef.current = null;
    }
  };

  const startPlayback = async () => {
    await ensureAudio();
    const ctx = ctxRef.current;
    const node = nodeRef.current;
    if (!ctx || !node || status === "error") return;
    if (paramsRef.current.src === "file" && bufferRef.current) {
      stopSource();
      const src = ctx.createBufferSource();
      src.buffer = bufferRef.current;
      src.loop = true;
      src.connect(node);
      src.start();
      srcNodeRef.current = src;
    }
    if (ctx.state === "suspended") {
      void ctx.resume().catch(() => {
        /* stays suspended until the next gesture; the UI already shows playing */
      });
    }
    setPlaying(true);
  };

  const stopPlayback = () => {
    stopSource();
    const ctx = ctxRef.current;
    if (ctx) void ctx.suspend();
    setPlaying(false);
  };

  React.useEffect(() => {
    return () => {
      stopSource();
      if (nodeRef.current) nodeRef.current.disconnect();
      if (analyserRef.current) analyserRef.current.disconnect();
      if (ctxRef.current) void ctxRef.current.close();
      cancelAnimationFrame(rafRef.current);
    };
  }, []);

  const onFile = async (file: File) => {
    setErrorMsg(null);
    try {
      await ensureAudio();
      const ctx = ctxRef.current;
      if (!ctx) return;
      const buf = await file.arrayBuffer();
      const audio = await ctx.decodeAudioData(buf);
      bufferRef.current = audio;
      setFileName(file.name);
      setParams((p) => ({ ...p, src: "file" }));
    } catch (err) {
      setErrorMsg(
        err instanceof Error
          ? `A hangfájl dekódolása nem sikerült: ${err.message}`
          : "A hangfájl dekódolása nem sikerült."
      );
    }
  };

  // ---- the visualiser (spectrum + waveform) -------------------------------
  React.useEffect(() => {
    if (!playing) return;
    const canvas = canvasRef.current;
    const analyser = analyserRef.current;
    if (!canvas || !analyser) return;
    const ctx2d = canvas.getContext("2d");
    if (!ctx2d) return;
    const spec = new Uint8Array(analyser.frequencyBinCount);
    const wave = new Float32Array(analyser.fftSize);
    const draw = () => {
      rafRef.current = requestAnimationFrame(draw);
      const w = canvas.width, h = canvas.height;
      analyser.getByteFrequencyData(spec);
      analyser.getFloatTimeDomainData(wave);
      ctx2d.clearRect(0, 0, w, h);
      // background
      ctx2d.fillStyle = "#101216";
      ctx2d.fillRect(0, 0, w, h);
      const sr = ctxRef.current?.sampleRate ?? 48000;
      // log-frequency grid: 31, 63, 125, 250, 500, 1000, 2000, 4000 Hz
      const fLo = 25, fHi = 5000;
      const xOf = (f: number) =>
        (Math.log2(f / fLo) / Math.log2(fHi / fLo)) * w;
      ctx2d.strokeStyle = "rgba(255,255,255,0.08)";
      ctx2d.fillStyle = "rgba(255,255,255,0.35)";
      ctx2d.font = "10px ui-monospace, monospace";
      ctx2d.lineWidth = 1;
      for (const f of [31, 63, 125, 250, 500, 1000, 2000, 4000]) {
        const x = xOf(f);
        ctx2d.beginPath();
        ctx2d.moveTo(x, 0);
        ctx2d.lineTo(x, h - 12);
        ctx2d.stroke();
        ctx2d.fillText(f >= 1000 ? `${f / 1000}k` : `${f}`, x + 2, h - 3);
      }
      // the sub-range window [20,60] Hz highlighted
      const x1 = xOf(20), x2 = xOf(60);
      ctx2d.fillStyle = "rgba(16,185,129,0.10)";
      ctx2d.fillRect(x1, 0, x2 - x1, h - 12);
      // spectrum (log-x)
      const bins = spec.length; // fftSize/2
      const binHz = sr / 2 / bins;
      ctx2d.beginPath();
      ctx2d.moveTo(0, h - 12);
      for (let x = 0; x < w; x++) {
        const f = fLo * Math.pow(fHi / fLo, x / w);
        const b = Math.min(bins - 1, Math.round(f / binHz));
        // take the max over the bins covered by this pixel
        const bEnd = Math.min(
          bins - 1,
          Math.round((fLo * Math.pow(fHi / fLo, (x + 1) / w)) / binHz)
        );
        let v = 0;
        for (let k = b; k <= Math.max(b, bEnd); k++) v = Math.max(v, spec[k]);
        const y = (h - 12) * (1 - v / 255);
        ctx2d.lineTo(x, y);
      }
      ctx2d.lineTo(w, h - 12);
      ctx2d.closePath();
      const grad = ctx2d.createLinearGradient(0, 0, 0, h);
      grad.addColorStop(0, "rgba(16,185,129,0.55)");
      grad.addColorStop(1, "rgba(16,185,129,0.05)");
      ctx2d.fillStyle = grad;
      ctx2d.fill();
      // waveform overlay (thin, center)
      ctx2d.strokeStyle = "rgba(148,163,184,0.7)";
      ctx2d.beginPath();
      const nW = wave.length;
      for (let i = 0; i < nW; i++) {
        const x = (i / nW) * w;
        const y = (h - 12) / 2 - wave[i] * (h - 12) * 0.35;
        if (i === 0) ctx2d.moveTo(x, y);
        else ctx2d.lineTo(x, y);
      }
      ctx2d.stroke();
    };
    draw();
    return () => cancelAnimationFrame(rafRef.current);
  }, [playing]);

  const up = (patch: Partial<Params>) => setParams((p) => ({ ...p, ...patch }));

  const gateBadge = (open: boolean, label: string) => (
    <Badge
      variant="outline"
      className={`text-[11px] ${
        open
          ? "border-emerald-600/50 bg-emerald-600/10 text-emerald-700 dark:text-emerald-400"
          : "text-muted-foreground"
      }`}
    >
      {label}: {open ? "NYITVA" : "zárva"}
    </Badge>
  );

  return (
    <Card className="mb-6 border-emerald-600/30">
      <CardHeader className="pb-3">
        <div className="flex flex-wrap items-center justify-between gap-2">
          <div className="min-w-0">
            <CardTitle className="text-base sm:text-lg">
              R36 · Belehallgatás — a SUB és a HARMONIKUS generátor önálló effektként
            </CardTitle>
            <p className="mt-1 text-xs leading-relaxed text-muted-foreground sm:text-sm">
              A JAVÍTOTT DSP-lánc (16.5.1 — az R36 audit öt javításával) a böngészőben fut,
              1:1 törvénytükörként. A némító módokkal a két generátor ÖNÁLLÓ effektként
              hallgatható; a telemetria mutatja, mit csinál a tracker és a kapuk.
            </p>
          </div>
          <div className="flex items-center gap-2">
            <Button
              onClick={playing ? stopPlayback : startPlayback}
              disabled={status === "loading"}
              className="min-h-11 min-w-11 gap-2"
              aria-label={playing ? "Leállítás" : "Lejátszás indítása"}
            >
              {playing ? (
                <Square className="size-4" aria-hidden="true" />
              ) : (
                <Play className="size-4" aria-hidden="true" />
              )}
              {playing ? "Stop" : "Play"}
            </Button>
          </div>
        </div>
        <div className="mt-2 flex flex-wrap items-center gap-2">
          <Badge
            variant="outline"
            className={`text-[11px] ${
              status === "ready"
                ? "border-emerald-600/50 text-emerald-700 dark:text-emerald-400"
                : status === "error"
                  ? "border-red-600/50 text-red-600 dark:text-red-400"
                  : "text-muted-foreground"
            }`}
          >
            hangmotor: {status === "ready" ? "kész" : status === "loading" ? "betöltés…" : status === "error" ? "hiba" : "tétlen"}
          </Badge>
          {gateBadge(!!telem?.tracked, "tracker")}
          {gateBadge((telem?.subGate ?? 0) > 0.5, "SUB kapu")}
          {gateBadge((telem?.harmGate ?? 0) > 0.5, "HARM kapu")}
          {telem && telem.clips > 0 && (
            <Badge variant="outline" className="border-amber-600/50 text-[11px] text-amber-600 dark:text-amber-400">
              limiter: {telem.clips}× érintve
            </Badge>
          )}
        </div>
      </CardHeader>
      <CardContent className="space-y-4">
        <div className="flex items-start gap-2 rounded-md border border-amber-600/30 bg-amber-500/[0.07] p-3 text-xs leading-relaxed text-amber-800 dark:text-amber-300">
          <Headphones className="mt-0.5 size-4 shrink-0" aria-hidden="true" />
          <p>
            <strong>Fülhallgató vagy szubwoofer szükséges.</strong> A SUB tartalom (20–60 Hz)
            laptop- és asztali hangfalakon nem szólal meg — a spektrumkép mutatja, ott van-e
            egyáltalán az energiája. A kimeneti limiter a túlforró beállításokat védi.
          </p>
        </div>

        {errorMsg && (
          <div className="flex items-start gap-2 rounded-md border border-red-600/30 bg-red-500/[0.07] p-3 text-xs text-red-700 dark:text-red-400" role="alert">
            <AlertTriangle className="mt-0.5 size-4 shrink-0" aria-hidden="true" />
            <p>{errorMsg}</p>
          </div>
        )}

        {/* ---- mode + source --------------------------------------------- */}
        <div className="grid gap-4 md:grid-cols-2">
          <div className="space-y-2">
            <Label className="text-xs text-muted-foreground">
              Hallgatási mód — az „önálló effektként" választó
            </Label>
            <Tabs
              value={params.mode}
              onValueChange={(v) => up({ mode: v as Mode })}
            >
              <TabsList className="grid h-auto w-full grid-cols-2 sm:grid-cols-4">
                <TabsTrigger value="full" className="min-h-9 text-xs">Teljes lánc</TabsTrigger>
                <TabsTrigger value="sub" className="min-h-9 text-xs">Csak SUB</TabsTrigger>
                <TabsTrigger value="harm" className="min-h-9 text-xs">Csak harmonikusok</TabsTrigger>
                <TabsTrigger value="dry" className="min-h-9 text-xs">Nyers (A/B)</TabsTrigger>
              </TabsList>
            </Tabs>
            <p className="text-[11px] leading-relaxed text-muted-foreground">
              A <strong>Csak SUB</strong> és a <strong>Csak harmonikusok</strong> kizárja a
              nyers jelet: pontosan a generátor hangját hallod. A <strong>Nyers</strong> az
              előtte/utána összehasonlítás.
            </p>
          </div>

          <div className="space-y-2">
            <Label className="text-xs text-muted-foreground">Forrás</Label>
            <Tabs
              value={params.src}
              onValueChange={(v) => up({ src: v as "osc" | "file" })}
            >
              <TabsList className="grid h-auto w-full grid-cols-2">
                <TabsTrigger value="osc" className="min-h-9 text-xs">Teszt-oszcillátor</TabsTrigger>
                <TabsTrigger
                  value="file"
                  className="min-h-9 text-xs"
                  disabled={!fileName}
                >
                  Hangfájl{fileName ? `: ${fileName.slice(0, 18)}` : ""}
                </TabsTrigger>
              </TabsList>
            </Tabs>
            <div className="flex flex-wrap items-center gap-2">
              <label className="inline-flex min-h-11 cursor-pointer items-center gap-2 rounded-md border border-dashed px-3 py-2 text-xs text-muted-foreground hover:bg-accent">
                <Upload className="size-4" aria-hidden="true" />
                Hangfájl feltöltése (loop)
                <input
                  type="file"
                  accept="audio/*"
                  className="sr-only"
                  onChange={(e) => {
                    const f = e.target.files?.[0];
                    if (f) void onFile(f);
                  }}
                />
              </label>
              {fileName && (
                <Badge variant="outline" className="max-w-full truncate text-[11px]">
                  {fileName}
                </Badge>
              )}
            </div>
          </div>
        </div>

        {params.src === "osc" && (
          <div className="grid gap-4 md:grid-cols-3">
            <div className="space-y-2">
              <Label htmlFor="aud-wave" className="text-xs text-muted-foreground">Hullámforma</Label>
              <Select value={params.srcWave} onValueChange={(v) => up({ srcWave: v as Wave })}>
                <SelectTrigger id="aud-wave" className="min-h-11">
                  <SelectValue />
                </SelectTrigger>
                <SelectContent>
                  <SelectItem value="sine">Szinusz</SelectItem>
                  <SelectItem value="triangle">Háromszög</SelectItem>
                  <SelectItem value="saw">Fűrészfog (basszus)</SelectItem>
                  <SelectItem value="square">Négyszög</SelectItem>
                </SelectContent>
              </Select>
            </div>
            <div className="space-y-2">
              <div className="flex items-center justify-between">
                <Label htmlFor="aud-freq" className="text-xs text-muted-foreground">
                  Alapfrekvencia
                </Label>
                <span className="font-mono text-xs">{params.srcFreq.toFixed(1)} Hz</span>
              </div>
              <Slider
                id="aud-freq"
                min={30}
                max={400}
                step={0.1}
                value={[params.srcFreq]}
                onValueChange={([v]) => up({ srcFreq: v })}
              />
              <p className="text-[11px] text-muted-foreground">
                A tracker doménje 60–1200 Hz; a SUB ablaka (alapértelmezés) 40–120 Hz-es
                bemenetre nyit.
              </p>
            </div>
            <div className="space-y-2">
              <div className="flex items-center justify-between">
                <Label htmlFor="aud-pattern" className="text-xs text-muted-foreground">
                  Basszus-vonal minta (E2–A2)
                </Label>
                <Switch
                  id="aud-pattern"
                  checked={params.srcPattern}
                  onCheckedChange={(v) => up({ srcPattern: v })}
                />
              </div>
              <div className="flex items-center justify-between">
                <Label htmlFor="aud-level" className="text-xs text-muted-foreground">
                  Forrásszint
                </Label>
                <span className="font-mono text-xs">{(params.srcLevel * 100).toFixed(0)}%</span>
              </div>
              <Slider
                id="aud-level"
                min={0.05}
                max={0.9}
                step={0.01}
                value={[params.srcLevel]}
                onValueChange={([v]) => up({ srcLevel: v })}
              />
            </div>
          </div>
        )}

        <Separator />

        {/* ---- the Low End parameters ------------------------------------- */}
        <div className="grid gap-x-6 gap-y-4 md:grid-cols-2">
          <div className="space-y-3">
            <div className="flex items-center justify-between">
              <div className="flex items-center gap-2">
                <Switch
                  id="aud-subon"
                  checked={params.subOn}
                  onCheckedChange={(v) => up({ subOn: v })}
                  aria-label="SUB szekció be"
                />
                <Label htmlFor="aud-subon" className="text-sm font-medium">SUB szekció</Label>
              </div>
              <Badge variant="outline" className="text-[11px]">
                {params.subOctaves === 2 ? "f0/4 (2 oktáv)" : "f0/2 (1 oktáv)"}
              </Badge>
            </div>
            <div className="flex items-center justify-between">
              <Label htmlFor="aud-suboct" className="text-xs text-muted-foreground">Oktáv</Label>
              <Tabs
                value={String(params.subOctaves)}
                onValueChange={(v) => up({ subOctaves: Number(v) })}
              >
                <TabsList>
                  <TabsTrigger value="1" className="min-h-9 px-3 text-xs">−1 okt</TabsTrigger>
                  <TabsTrigger value="2" className="min-h-9 px-3 text-xs">−2 okt</TabsTrigger>
                </TabsList>
              </Tabs>
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-sublvl" className="text-xs text-muted-foreground">SUB szint</Label>
                <span className="font-mono text-xs">{fmtDb(params.subLevelDb)}</span>
              </div>
              <Slider
                id="aud-sublvl"
                min={-24}
                max={12}
                step={0.5}
                value={[params.subLevelDb]}
                onValueChange={([v]) => up({ subLevelDb: v })}
              />
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-subrng" className="text-xs text-muted-foreground">
                  SUB tartomány-kapu
                </Label>
                <span className="font-mono text-xs">
                  {params.subRangeLoHz.toFixed(0)}–{params.subRangeHiHz.toFixed(0)} Hz
                </span>
              </div>
              <Slider
                id="aud-subrng"
                min={10}
                max={120}
                step={1}
                value={[params.subRangeLoHz, params.subRangeHiHz]}
                onValueChange={([lo, hi]) =>
                  up({ subRangeLoHz: Math.min(lo, hi - 1), subRangeHiHz: Math.max(hi, lo + 1) })
                }
              />
            </div>
          </div>

          <div className="space-y-3">
            <div className="flex items-center justify-between">
              <div className="flex items-center gap-2">
                <Switch
                  id="aud-harmon"
                  checked={params.harmOn}
                  onCheckedChange={(v) => up({ harmOn: v })}
                  aria-label="Harmonikus szekció be"
                />
                <Label htmlFor="aud-harmon" className="text-sm font-medium">
                  Harmonikus szekció (n = 2..6)
                </Label>
              </div>
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-hlvl" className="text-xs text-muted-foreground">Harmonikus szint</Label>
                <span className="font-mono text-xs">{fmtDb(params.harmLevelDb)}</span>
              </div>
              <Slider
                id="aud-hlvl"
                min={-24}
                max={12}
                step={0.5}
                value={[params.harmLevelDb]}
                onValueChange={([v]) => up({ harmLevelDb: v })}
              />
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-hshape" className="text-xs text-muted-foreground">
                  Alak (1/n fűrész ≈ 0 … equal ≈ 1)
                </Label>
                <span className="font-mono text-xs">{params.harmShape.toFixed(2)}</span>
              </div>
              <Slider
                id="aud-hshape"
                min={0}
                max={1}
                step={0.01}
                value={[params.harmShape]}
                onValueChange={([v]) => up({ harmShape: v })}
              />
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-duck" className="text-xs text-muted-foreground">
                  Low Duck (a nyers mélysáv keresztármenete)
                </Label>
                <span className="font-mono text-xs">{(params.lowDuck * 100).toFixed(0)}%</span>
              </div>
              <Slider
                id="aud-duck"
                min={0}
                max={1}
                step={0.01}
                value={[params.lowDuck]}
                onValueChange={([v]) => up({ lowDuck: v })}
              />
            </div>
            <div>
              <div className="mb-1 flex items-center justify-between">
                <Label htmlFor="aud-xover" className="text-xs text-muted-foreground">Keresztezés</Label>
                <span className="font-mono text-xs">{params.crossoverHz.toFixed(0)} Hz</span>
              </div>
              <Slider
                id="aud-xover"
                min={40}
                max={400}
                step={5}
                value={[params.crossoverHz]}
                onValueChange={([v]) => up({ crossoverHz: v })}
              />
              <p className="mt-1 text-[11px] leading-relaxed text-muted-foreground">
                A harmonikus generátor csak f0 ≤ keresztezés bemenetre fut (az R-Bass
                sávhatar-semantika) — a HARM kapu jelzi, hogy nyitva van-e.
              </p>
            </div>
          </div>
        </div>

        <Separator />

        {/* ---- the visualiser + telemetry --------------------------------- */}
        <div className="grid gap-4 lg:grid-cols-[1fr_240px]">
          <div className="overflow-hidden rounded-md border bg-[#101216]">
            <canvas
              ref={canvasRef}
              width={880}
              height={220}
              className="block w-full"
              role="img"
              aria-label={
                playing
                  ? "A belehallgatás kimenetének élő spektruma és hullámforma (logaritmikus frekvenciatengely, 25 Hz – 5 kHz)"
                  : "A spektrumkép a lejátszás indítása után él"
              }
            />
          </div>
          <div className="space-y-2 rounded-md border p-3">
            <p className="text-xs font-semibold tracking-wide text-muted-foreground">
              ÉLŐ TELEMETRIA
            </p>
            <dl className="space-y-1.5 font-mono text-xs">
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">detektált f0</dt>
                <dd>{fmtHz(telem?.f0 ?? 0)}</dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">konfidencia</dt>
                <dd>
                  {(telem?.conf ?? 0).toFixed(2)}
                  <span className="text-muted-foreground"> / 0.80</span>
                </dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">SUB frekvencia</dt>
                <dd>{fmtHz(telem?.subHz ?? 0)}</dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">SUB kapu</dt>
                <dd>{((telem?.subGate ?? 0) * 100).toFixed(0)}%</dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">HARM kapu</dt>
                <dd>{((telem?.harmGate ?? 0) * 100).toFixed(0)}%</dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">kulcs-burkoló</dt>
                <dd>{(telem?.env ?? 0).toFixed(3)}</dd>
              </div>
              <div className="flex items-baseline justify-between gap-2">
                <dt className="text-muted-foreground">kimeneti csúcs</dt>
                <dd
                  className={
                    (telem?.peak ?? 0) > 0.99
                      ? "text-amber-600 dark:text-amber-400"
                      : ""
                  }
                >
                  {peakDb(telem?.peak ?? 0)}
                </dd>
              </div>
            </dl>
            <p className="text-[11px] leading-relaxed text-muted-foreground">
              Ez a panel az audit F7 megállapítását láthatóvá teszi: ha a konfidencia a
              0.80 alatt van vagy az f0 a kapuablakon kívül, a szekciók helyesen
              hallgatnak el — nem hiba, a törvény.
            </p>
          </div>
        </div>
      </CardContent>
    </Card>
  );
}
