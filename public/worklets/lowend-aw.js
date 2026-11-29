// ============================================================================
// LOW-END AUDITION WORKLET -- the browser-native mirror of the FIXED
// PitchLab LowEndStage (octavox-native 16.5.1, the R36 audit round).
// ============================================================================
// This is an AUDITION tool: it mirrors the laws of
// octavox-work/r26/source/src/low_end.cpp 1:1 so what you hear is an honest
// preview of the plugin's behavior (not an approximation):
//
//   * the R31-style CMNDF pitch tracker (raw estimate + periodicity
//     confidence 1 - cmndf_min, the id-7/id-11 laws),
//   * the confidence gate 0.80 with the 100 ms hold (the R23 laws),
//   * the key-band envelope (attack 5 ms / release 100 ms, Euler poles),
//   * the sub oscillator (f0/2 or f0/4, freely running wrapped phase),
//   * the harmonic bank (n = 2..6, g_n = lerp(1/n, 1, shape),
//     RMS-normalised, HP2 at the crossover),
//   * the phase-exact complementary one-pole duck pair,
//   * the 5 ms linear gate slews, the 20..60 Hz sub range gate,
//     the 30 ms key-silence hold,
//   * ALL FIVE R36 audit fixes: the FORWARD-rotation Goertzel re-seed, the
//     re-seed deferral until the gates settle, the raw-mid Goertzel
//     history, the 25 ms block-rate pitch smoothing with the re-lock snap,
//     and the flywheel (the oscillators never stall -- the gate owns the
//     amplitude, never the phase advance).
//
// Modes (the "listen as a standalone effect" request):
//   'full'  the chain: ducked dry + sub + harmonics
//   'sub'   ONLY the sub layer (a standalone sub-octave effect)
//   'harm'  ONLY the harmonics layer (a standalone psychoacoustic-bass effect)
//   'dry'   the untouched input (the A/B bypass reference)
//
// The internal source (osc) generates sine/triangle/saw/square at a chosen
// pitch with an optional bass-line pattern; the file source processes any
// decoded audio through the same chain.
// ============================================================================

const TWO_PI = 6.283185307179586;

// -- the mirrored constants (low_end.hpp) ----------------------------------
const kConfidenceGate = 0.80;   // the R23 periodicity_gate default
const kConfHoldSec = 0.100;     // the R23 hold_seconds default
const kAttackSec = 0.005;       // key-envelope attack (one-pole tau)
const kReleaseSec = 0.100;      // key-envelope release (one-pole tau)
const kRampSec = 0.005;         // full-scale gate slew
const kEnvFloor = 1.0e-7;       // key-silence floor
const kEnvHoldSec = 0.030;      // key silence that closes the gates
const kMaxHarmonic = 6;         // n = 2..6
const kKeyHistory = 4096;       // the Goertzel ring
const kSmoothSec = 0.025;       // R36: block-rate pitch smoothing tau
const kButterQ = 0.7071067811865476;

// the detector domain (the engine's Config defaults): [60, 1200] Hz
const kF0Min = 60.0;
const kF0Max = 1200.0;

// the internal-source bass-line pattern (all inside the detectable window)
const kPatternNotes = [82.41, 82.41, 98.0, 110.0, 73.42, 98.0];
const kPatternStepSec = 0.62;
const kPatternGlideSec = 0.04;
const kPatternFadeSec = 0.008;

function dbToLin(db) {
  return Math.pow(10.0, db / 20.0);
}

// RBJ Butterworth biquad (transposed direct form II), coefficients on the
// control path only -- exactly the C++ Biquad.
class Biquad {
  constructor() {
    this.b0 = 1; this.b1 = 0; this.b2 = 0; this.a1 = 0; this.a2 = 0;
    this.z1 = 0; this.z2 = 0;
  }
  setLP2(fc, fs) {
    if (!(fc > 0) || !(fs > 0)) fc = 100;
    if (fc > 0.45 * fs) fc = 0.45 * fs;
    const w0 = TWO_PI * fc / fs, cs = Math.cos(w0), sn = Math.sin(w0);
    const alpha = sn * kButterQ, a0 = 1 + alpha, k = (1 - cs) / a0;
    this.b0 = 0.5 * k; this.b1 = k; this.b2 = 0.5 * k;
    this.a1 = -2 * cs / a0; this.a2 = (1 - alpha) / a0;
  }
  setHP2(fc, fs) {
    if (!(fc > 0) || !(fs > 0)) fc = 100;
    if (fc > 0.45 * fs) fc = 0.45 * fs;
    const w0 = TWO_PI * fc / fs, cs = Math.cos(w0), sn = Math.sin(w0);
    const alpha = sn * kButterQ, a0 = 1 + alpha, k = (1 + cs) / a0;
    this.b0 = 0.5 * k; this.b1 = -k; this.b2 = 0.5 * k;
    this.a1 = -2 * cs / a0; this.a2 = (1 - alpha) / a0;
  }
  tick(x) {
    const y = this.b0 * x + this.z1;
    this.z1 = this.b1 * x - this.a1 * y + this.z2;
    this.z2 = this.b2 * x - this.a2 * y;
    return y;
  }
  clear() { this.z1 = 0; this.z2 = 0; }
}

class LowEndAuditionProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    const fs = sampleRate;
    this.fs = fs;

    // -- parameters (mirrors LowEndParams + audition controls) ------------
    this.p = {
      subOn: true, subLevelDb: 0, subOctaves: 1,
      subRangeLoHz: 20, subRangeHiHz: 60,
      harmOn: true, harmLevelDb: 0, harmShape: 0,
      lowDuck: 0.35, crossoverHz: 100,
      mode: 'full',                       // 'full' | 'sub' | 'harm' | 'dry'
      src: 'osc',                         // 'osc' | 'file'
      srcWave: 'saw',                     // sine | triangle | saw | square
      srcFreq: 82.41, srcPattern: true, srcLevel: 0.5,
    };

    // -- control-path derived constants ------------------------------------
    this.subGain = 1; this.harmGain = 1;
    this.harmN = new Float64Array(kMaxHarmonic + 1);
    this.keyLP = new Biquad();
    this.harmHP = new Biquad();
    this.duckAlpha = 0;
    this.attEma = 1 / (kAttackSec * fs);
    this.relEma = 1 / (kReleaseSec * fs);
    if (this.attEma > 1) this.attEma = 1;
    if (this.relEma > 1) this.relEma = 1;
    this.rampStep = 1 / (kRampSec * fs);
    this.rampSamples = Math.max(1, Math.round(kRampSec * fs));
    this.invRate = 1 / fs;

    // -- per-sample stage state (mirrors the class fields) -----------------
    this.env = 0;
    this.silenceSecs = 1;         // cold: already silent
    this.subGate = 0; this.harmGate = 0;
    this.subPhase = 0; this.theta = 0;
    this.duckEff = 0; this.subDip = 0;
    this.subHzDiag = 0; this.harmHzDiag = 0;
    this.smoothHz = 0;            // R36 fix 4
    this.subStepHold = 0; this.harmStepHold = 0;  // R36 fix 5
    this.sourceHz = 0; this.sourceConf = 0;
    this.confHold = 0; this.wasTrack = false; this.reseedPending = false;
    this.keyHist = new Float64Array(kKeyHistory);
    this.keyPos = 0;
    this.duckState = [[0, 0], [0, 0]];

    // -- detector state (R31-style CMNDF, decimated x2) --------------------
    this.decPrev = 0;
    this.decPhase = 0;
    this.fsA = fs / 2;
    this.detRing = new Float64Array(2048);
    this.detPos = 0;
    this.detCount = 0;
    this.detHop = 512;                    // at fsA (~21 ms)
    this.estHz = 0;                       // lastEstimateHz (the raw law)
    this.cmndfMin = 1;

    // -- internal source state ----------------------------------------------
    this.oscPhase = 0;
    this.patTimer = 0; this.patNote = 0;
    this.patFrom = kPatternNotes[0]; this.patTo = kPatternNotes[0];
    this.noteEnv = 0;

    // -- telemetry -----------------------------------------------------------
    this.peak = 0; this.clips = 0;
    this.telemBlocks = 0;

    this.updateCoefficients();
    this.port.onmessage = (e) => {
      if (e.data && e.data.type === 'params') {
        const q = Object.assign({}, this.p, e.data.params);
        // clamps (the core's defensive law)
        q.subLevelDb = Math.min(12, Math.max(-24, isFinite(q.subLevelDb) ? q.subLevelDb : 0));
        q.harmLevelDb = Math.min(12, Math.max(-24, isFinite(q.harmLevelDb) ? q.harmLevelDb : 0));
        q.subOctaves = q.subOctaves === 2 ? 2 : 1;
        q.subRangeLoHz = Math.min(500, Math.max(1, isFinite(q.subRangeLoHz) ? q.subRangeLoHz : 20));
        q.subRangeHiHz = Math.min(1000, Math.max(1, isFinite(q.subRangeHiHz) ? q.subRangeHiHz : 60));
        if (q.subRangeHiHz < q.subRangeLoHz) { const t = q.subRangeHiHz; q.subRangeHiHz = q.subRangeLoHz; q.subRangeLoHz = t; }
        q.harmShape = Math.min(1, Math.max(0, isFinite(q.harmShape) ? q.harmShape : 0));
        q.lowDuck = Math.min(1, Math.max(0, isFinite(q.lowDuck) ? q.lowDuck : 0));
        q.crossoverHz = Math.min(1000, Math.max(10, isFinite(q.crossoverHz) ? q.crossoverHz : 100));
        // the octave-switch dip (the R35 law)
        if (q.subOctaves !== this.p.subOctaves) this.subDip = 2 * this.rampSamples;
        const xoverMoved = q.crossoverHz !== this.p.crossoverHz;
        this.p = q;
        if (xoverMoved) this.updateCoefficients();
        this.subGain = dbToLin(this.p.subLevelDb);
        this.harmGain = dbToLin(this.p.harmLevelDb);
        // the harmonic recipe: g_n = lerp(1/n, 1, shape), RMS-normalised
        let acc = 0;
        const g = new Float64Array(kMaxHarmonic + 1);
        for (let n = 2; n <= kMaxHarmonic; n++) {
          g[n] = (1 - this.p.harmShape) / n + this.p.harmShape;
          acc += g[n] * g[n];
        }
        const nrm = acc > 0 ? 1 / Math.sqrt(acc) : 0;
        for (let n = 2; n <= kMaxHarmonic; n++) this.harmN[n] = g[n] * nrm;
      }
    };
  }

  updateCoefficients() {
    const fc = Math.min(1000, Math.max(10, isFinite(this.p.crossoverHz) ? this.p.crossoverHz : 100));
    this.keyLP.setLP2(fc, this.fs);
    this.harmHP.setHP2(fc, this.fs);
    let a = 1 - Math.exp(-TWO_PI * fc / this.fs);
    if (!(a > 0)) a = 0;
    if (a > 1) a = 1;
    this.duckAlpha = a;
  }

  // -- the detector: CMNDF over the decimated ring, absolute minimum ------
  runDetector() {
    const fsA = this.fsA;
    const W = 1024;
    const tauMin = Math.max(2, Math.floor(fsA / kF0Max));
    const tauMax = Math.min(800, Math.ceil(fsA / kF0Min));
    const ring = this.detRing, R = ring.length;
    const end = this.detPos;            // newest sample index (exclusive)
    let bestTau = 0, bestCm = 1;
    let running = 0;
    const scanned = tauMax - tauMin + 1;
    for (let tau = tauMin; tau <= tauMax; tau++) {
      let s = 0;
      for (let i = 0; i < W; i++) {
        const a = ring[(end - W - tau + i + 2 * R) % R];
        const b = ring[(end - W + i + 2 * R) % R];
        const df = a - b;
        s += df * df;
      }
      running += s; // sum_{j<=tau} d(j) over the scanned range
      if (running > 0) {
        const cm = s * (tau - tauMin + 1) / running;
        if (cm < bestCm) { bestCm = cm; bestTau = tau; }
      }
      if (bestTau > 0 && bestCm < 0.02) break; // deep dip: cannot be beaten
    }
    if (bestTau > 0) {
      this.estHz = fsA / bestTau;      // the raw law: keeps the last value
      this.cmndfMin = bestCm;
    } else {
      this.cmndfMin = 1;
    }
  }

  // -- the Goertzel phase estimate (R36 fix 1: FORWARD rotation;
  //    R36 fix 3: the history stores the RAW mid) ---------------------------
  keyPhaseEstimate(f0) {
    if (!(f0 > 0) || !(this.fs > 0)) return 0;
    let period = Math.round(this.fs / f0);
    if (period < 2) period = 2;
    if (period > kKeyHistory) period = kKeyHistory;
    const w = TWO_PI * f0 / this.fs;
    let cs = 1, sn = 0;
    const dcs = Math.cos(w), dsn = Math.sin(w);
    let re = 0, im = 0;
    let idx = this.keyPos;
    for (let j = 0; j < period; j++) {
      if (idx === 0) idx = kKeyHistory;
      idx--;
      const s = this.keyHist[idx];
      re += s * cs;
      im += -s * sn;
      // R36 AUDIT FIX 1: rotate FORWARD (the previous form returned Pi - Phi)
      const ncs = cs * dcs - sn * dsn;
      const nsn = sn * dcs + cs * dsn;
      cs = ncs; sn = nsn;
    }
    return Math.atan2(re, im);
  }

  softClip(x) {
    const a = Math.abs(x);
    if (a <= 0.99) return x;
    this.clips++;
    const over = a - 0.99;
    const c = 0.99 + 0.009 * Math.tanh(over / 0.009);
    return x < 0 ? -c : c;
  }

  sourceTick() {
    // the internal test source (mono): waveform x note envelope x glide
    const p = this.p;
    let target = p.srcFreq;
    if (p.srcPattern) {
      this.patTimer += 1 / this.fs;
      if (this.patTimer >= kPatternStepSec) {
        this.patTimer -= kPatternStepSec;
        this.patFrom = kPatternNotes[this.patNote % kPatternNotes.length];
        this.patNote++;
        this.patTo = kPatternNotes[this.patNote % kPatternNotes.length];
      }
      const g = Math.min(1, this.patTimer / kPatternGlideSec);
      target = this.patFrom + (this.patTo - this.patFrom) * g;
      // the note fade: in over the first fade, out over the last
      const t = this.patTimer, T = kPatternStepSec, f = kPatternFadeSec;
      this.noteEnv = t < f ? t / f : t > T - f ? (T - t) / f : 1;
    } else {
      this.noteEnv = 1;
    }
    this.oscPhase += target / this.fs;
    if (this.oscPhase >= 1) this.oscPhase -= 1;
    const ph = this.oscPhase;
    let v = 0;
    switch (p.srcWave) {
      case 'sine': v = Math.sin(TWO_PI * ph); break;
      case 'triangle': v = 4 * Math.abs(ph - 0.5) - 1; break;
      case 'square': v = ph < 0.5 ? 1 : -1; break;
      default: v = 2 * ph - 1; break; // saw
    }
    return p.srcLevel * this.noteEnv * v;
  }

  process(inputs, outputs) {
    const out = outputs[0];
    const n = out[0].length; // 128
    const fs = this.fs;
    const p = this.p;
    const useInput = p.src === 'file';
    const inCh0 = useInput && inputs[0] && inputs[0][0] ? inputs[0][0] : null;
    const inCh1 = useInput && inputs[0] && inputs[0][1] ? inputs[0][1] : inCh0;

    // ---- the block-rate source (the id-7/id-11 laws, read at block start)
    this.sourceHz = this.estHz;                 // the raw estimate law
    this.sourceConf = Math.min(1, Math.max(0, 1 - this.cmndfMin));

    // ---- the block-rate gate logic (mirrors the C++ process() head) ------
    const confOk = this.sourceConf >= kConfidenceGate;
    if (confOk) this.confHold = kConfHoldSec;
    else {
      this.confHold -= n * this.invRate;
      if (this.confHold < 0) this.confHold = 0;
    }
    const track = this.sourceHz > 0 && this.confHold > 0 &&
                  this.silenceSecs < kEnvHoldSec;
    // R36 fix 4: block-rate smoothing with the re-lock snap
    if (track) {
      if (!this.wasTrack) {
        this.smoothHz = this.sourceHz;          // snap (fresh note)
      } else {
        let a = n * this.invRate / kSmoothSec;
        if (a > 1) a = 1;
        this.smoothHz += a * (this.sourceHz - this.smoothHz);
      }
    }
    if (track && !this.wasTrack) this.reseedPending = true;
    this.wasTrack = track;
    const f0 = track ? this.smoothHz : 0;
    const div = p.subOctaves === 2 ? 4 : 2;
    const subF = track && f0 > 0 ? f0 / div : 0;
    const subRange = subF >= p.subRangeLoHz && subF <= p.subRangeHiHz;
    const subOpen = p.subOn && track && subRange && this.subDip === 0;
    const harmRange = track && f0 > 0 && f0 <= p.crossoverHz;
    const harmOpen = p.harmOn && harmRange;
    this.subHzDiag = subOpen ? subF : 0;
    this.harmHzDiag = harmOpen ? f0 : 0;

    const subStep = subF > 0 ? TWO_PI * subF / fs : 0;
    const harmStep = track && f0 > 0 ? TWO_PI * f0 / fs : 0;
    // R36 fix 5: the flywheel
    if (subStep > 0) this.subStepHold = subStep;
    if (harmStep > 0) this.harmStepHold = harmStep;
    const subStepRun = subStep > 0 ? subStep : this.subStepHold;
    const harmStepRun = harmStep > 0 ? harmStep : this.harmStepHold;

    // R36 fix 2: the re-seed defers until both gates have settled at 0
    let doReseed = this.reseedPending;
    if (doReseed && (this.subGate > 0 || this.harmGate > 0)) {
      doReseed = false;      // keep pending; retry next block
    } else {
      this.reseedPending = false;
    }

    const subRun = p.subOn;
    const harmRun = p.harmOn;
    const duckTarget = p.lowDuck;
    const subTarget = subOpen ? 1 : 0;
    const harmTarget = harmOpen ? 1 : 0;
    const mode = p.mode;

    for (let i = 0; i < n; i++) {
      // ---- input ---------------------------------------------------------
      let x0, x1;
      if (useInput && inCh0) {
        x0 = inCh0[i];
        x1 = inCh1 ? inCh1[i] : x0;
      } else {
        x0 = this.sourceTick();
        x1 = x0;
      }
      const mid = 0.5 * (x0 + x1);

      // ---- the detector ring (decimate x2: ONE average sample per PAIR,
      //      so the ring really runs at fsA = fs/2 -- the lag math depends
      //      on it; writing per-sample would halve every estimate) -----
      if (++this.decPhase >= 2) {
        this.decPhase = 0;
        this.detRing[this.detPos] = 0.5 * (mid + this.decPrev);
        this.detPos = (this.detPos + 1) % this.detRing.length;
        if (++this.detCount >= this.detHop) {
          this.detCount = 0;
          this.runDetector();
        }
      }
      this.decPrev = mid;

      // ---- key band + the RAW history (R36 fix 3) ------------------------
      const key = this.keyLP.tick(mid);
      this.keyHist[this.keyPos] = mid;
      this.keyPos = this.keyPos + 1 === kKeyHistory ? 0 : this.keyPos + 1;

      // ---- the deferred re-seed (R36 fixes 1+2) --------------------------
      if (doReseed) {
        doReseed = false;
        if (f0 > 0) {
          this.theta = this.keyPhaseEstimate(f0) - harmStepRun;
          if (this.theta < 0) this.theta += TWO_PI;
        }
        this.subPhase = 0;
      }

      // ---- the key-envelope follower --------------------------------------
      const a = Math.abs(key);
      if (a > this.env) this.env += this.attEma * (a - this.env);
      else this.env += this.relEma * (a - this.env);
      if (this.env < kEnvFloor) {
        this.silenceSecs += this.invRate;
        if (this.silenceSecs > 1) this.silenceSecs = 1;
      } else {
        this.silenceSecs = 0;
      }

      // ---- gate slews ------------------------------------------------------
      if (this.subGate < subTarget) this.subGate = Math.min(subTarget, this.subGate + this.rampStep);
      else if (this.subGate > subTarget) this.subGate = Math.max(subTarget, this.subGate - this.rampStep);
      if (this.harmGate < harmTarget) this.harmGate = Math.min(harmTarget, this.harmGate + this.rampStep);
      else if (this.harmGate > harmTarget) this.harmGate = Math.max(harmTarget, this.harmGate - this.rampStep);
      if (this.subDip > 0) this.subDip--;

      // ---- the generated layers (mono-centered; R36 fix 5: flywheel) ------
      let addSub = 0, addHarm = 0;
      if (subRun && subStepRun > 0) {
        this.subPhase += subStepRun;
        if (this.subPhase >= TWO_PI) this.subPhase -= TWO_PI;
        if (this.subGate > 0)
          addSub = this.subGain * this.env * this.subGate * Math.sin(this.subPhase);
      }
      if (harmRun && harmStepRun > 0) {
        this.theta += harmStepRun;
        if (this.theta >= TWO_PI) this.theta -= TWO_PI;
        let bank = 0;
        if (this.harmGate > 0) {
          for (let k = 2; k <= kMaxHarmonic; k++)
            bank += this.harmN[k] * Math.sin(k * this.theta);
        }
        bank = this.harmHP.tick(bank);
        addHarm = this.harmGain * this.env * this.harmGate * bank;
      }

      // ---- the low duck (phase-exact complementary one-pole pair) ---------
      this.duckEff = duckTarget * this.harmGate;
      let dry0 = x0, dry1 = x1;
      if (harmRun && mode === 'full') {
        let la = this.duckState[0][0];
        let lb = this.duckState[0][1];
        la += this.duckAlpha * (x0 - la);
        const y1 = x0 - this.duckEff * la;
        lb += this.duckAlpha * (y1 - lb);
        dry0 = y1 - this.duckEff * lb;
        this.duckState[0][0] = la; this.duckState[0][1] = lb;
        let ra = this.duckState[1][0];
        let rb = this.duckState[1][1];
        ra += this.duckAlpha * (x1 - ra);
        const z1 = x1 - this.duckEff * ra;
        rb += this.duckAlpha * (z1 - rb);
        dry1 = z1 - this.duckEff * rb;
        this.duckState[1][0] = ra; this.duckState[1][1] = rb;
      }

      // ---- the mode matrix -------------------------------------------------
      let yL, yR;
      switch (mode) {
        case 'sub': yL = addSub; yR = addSub; break;   // standalone SUB effect
        case 'harm': yL = addHarm; yR = addHarm; break; // standalone harmonics
        case 'dry': yL = x0; yR = x1; break;           // the bypass reference
        default: yL = dry0 + addSub + addHarm; yR = dry1 + addSub + addHarm; break;
      }
      yL = this.softClip(yL);
      yR = this.softClip(yR);
      const pL = Math.abs(yL), pR = Math.abs(yR);
      if (pL > this.peak) this.peak = pL;
      if (pR > this.peak) this.peak = pR;
      out[0][i] = yL;
      if (out[1]) out[1][i] = yR;
    }

    // ---- telemetry (~every 32 ms) ------------------------------------------
    if (++this.telemBlocks >= 12) {
      this.telemBlocks = 0;
      this.port.postMessage({
        type: 'telemetry',
        f0: this.sourceHz,
        conf: this.sourceConf,
        tracked: track,
        subHz: this.subHzDiag,
        subGate: this.subGate,
        harmGate: this.harmGate,
        env: this.env,
        peak: this.peak,
        clips: this.clips,
        sr: this.fs,
      });
      this.peak *= 0.5; // quasi-peak decay
    }
    return true;
  }
}

registerProcessor('lowend-audition', LowEndAuditionProcessor);
