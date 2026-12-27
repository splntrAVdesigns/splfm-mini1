/* SPLFM Mini — mono wavetable-FM voice (AudioWorkletProcessor).
 *
 * Signal path (per sample):
 *   LFO ─┬─▶ pitch / WT position / FM index / cutoff
 *   modulator (sine, ratio × f, self-feedback) ──PM──▶ wavetable carrier
 *   carrier × amp ADSR × velocity × level ──▶ TPT state-variable low-pass ──▶ out (mono)
 *
 * Wavetables are generated in code (no audio assets): 32 frames morphing
 * sine → triangle → saw, additive-synthesised in 3 band-limited mip levels.
 * Drive + ping-pong delay live after this node as native Web Audio nodes
 * (see src/lib/lab/splfm/engine.ts).
 *
 * Messages (port): {t:"p",id,v} param · {t:"on",n,vel} · {t:"off",n} · {t:"all"} · {t:"bend",st}
 */

const FRAMES = 32;
const SIZE = 1024;
const MIPS = [48, 12, 3]; // harmonic counts, chosen by note frequency

function buildTables() {
  // Integer harmonics of a SIZE-sample cycle land exactly on table indices,
  // so one sine lookup replaces ~6M Math.sin calls (keeps worklet start fast).
  const SIN = new Float32Array(SIZE);
  for (let i = 0; i < SIZE; i++) SIN[i] = Math.sin((2 * Math.PI * i) / SIZE);
  const mips = [];
  for (const H of MIPS) {
    const frames = [];
    for (let f = 0; f < FRAMES; f++) {
      const m = f / (FRAMES - 1);
      const t = m < 0.5 ? m * 2 : (m - 0.5) * 2;
      const coef = new Float32Array(H + 1);
      for (let h = 1; h <= H; h++) {
        const sine = h === 1 ? 1 : 0;
        const tri = h % 2 ? (((h - 1) / 2) % 2 ? -1 : 1) * (8 / (Math.PI * Math.PI * h * h)) : 0;
        const saw = (h % 2 ? 1 : -1) * (2 / (Math.PI * h));
        coef[h] = m < 0.5 ? sine * (1 - t) + tri * t : tri * (1 - t) + saw * t;
      }
      const table = new Float32Array(SIZE + 1);
      let peak = 0;
      for (let i = 0; i < SIZE; i++) {
        let s = 0;
        for (let h = 1; h <= H; h++) if (coef[h] !== 0) s += coef[h] * SIN[(i * h) % SIZE];
        table[i] = s;
        if (Math.abs(s) > peak) peak = Math.abs(s);
      }
      const norm = peak > 0 ? 1 / peak : 1;
      for (let i = 0; i < SIZE; i++) table[i] *= norm;
      table[SIZE] = table[0]; // guard sample for interpolation
      frames.push(table);
    }
    mips.push(frames);
  }
  return mips;
}

const RATIOS = [0.5, 1, 1.5, 2, 3, 4, 5, 6, 7, 8];
const LFO_DEST = ["wt", "pitch", "fm", "cutoff"];
const LFO_SHAPE = ["sine", "tri", "square", "sh"];

// Continuous params get a one-pole smoother per block to avoid zipper noise.
const SMOOTHED = ["wtPos", "fine", "level", "fmAmount", "fmFeedback", "opEnv", "lfoAmount", "cutoff", "res"];

class SplfmProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.tables = buildTables();
    this.p = {
      wtPos: 0.49, semi: 0, fine: 0, level: 0.8, octave: -1, retrig: 1,
      ratio: 3, fmAmount: 0.35, fmFeedback: 0.12, opEnv: 0.6,
      attack: 0.005, decay: 0.8, sustain: 0.45, release: 0.22,
      lfoRate: 2, lfoAmount: 0.2, lfoDest: 0, lfoShape: 0,
      cutoff: 4200, res: 0.2,
    };
    this.s = {}; // smoothed copies
    for (const k of SMOOTHED) this.s[k] = this.p[k];

    this.stack = []; // held notes, last = sounding (last-note priority)
    this.note = 60;
    this.vel = 1;
    this.bend = 0;
    this.freq = 261.6;
    this.phase = 0;
    this.modPhase = 0;
    this.modPrev = 0;
    this.stage = 0; // 0 idle · 1 attack · 2 decay/sustain · 3 release
    this.env = 0;
    this.modEnv = 0;
    this.lfoPhase = 0;
    this.sh = 0;
    this.ic1 = 0;
    this.ic2 = 0;
    // Timed note events (Sprint 4): {t:"on"|"off", at: AudioContext seconds}.
    // Kept sorted; process() splits the block at each event's exact sample.
    this.queue = [];

    this.port.onmessage = (e) => this.onMessage(e.data);
  }

  onMessage(m) {
    if (m && (m.t === "on" || m.t === "off") && Number.isFinite(m.at) && typeof currentTime === "number" && m.at > currentTime) {
      if (this.queue.length >= 512) return; // runaway guard
      let i = this.queue.length;
      while (i > 0 && this.queue[i - 1].at > m.at) i--;
      this.queue.splice(i, 0, m);
      return;
    }
    this.apply(m);
  }

  apply(m) {
    switch (m.t) {
      case "p":
        // Never let a non-finite value into the voice state.
        if (m.id in this.p && Number.isFinite(m.v)) this.p[m.id] = m.v;
        break;
      case "on": {
        const i = this.stack.indexOf(m.n);
        if (i >= 0) this.stack.splice(i, 1);
        this.stack.push(m.n);
        if (!Number.isFinite(m.n)) break;
        const vel = Number.isFinite(m.vel) ? Math.max(0, Math.min(1, m.vel)) : 1;
        this.trigger(m.n, vel, this.stage === 0 || this.stage === 3 || this.p.retrig >= 0.5);
        break;
      }
      case "off": {
        const i = this.stack.indexOf(m.n);
        if (i >= 0) this.stack.splice(i, 1);
        if (this.stack.length === 0) {
          if (this.stage !== 0) this.stage = 3;
        } else if (m.n === this.note) {
          // Fall back to the previously held note (legato, no retrigger).
          this.trigger(this.stack[this.stack.length - 1], this.vel, false);
        }
        break;
      }
      case "all":
        this.queue.length = 0;
        this.stack.length = 0;
        if (this.stage !== 0) this.stage = 3;
        break;
      case "bend":
        this.bend = Number.isFinite(m.st) ? m.st : 0;
        break;
    }
  }

  trigger(n, vel, retrigger) {
    this.note = n;
    this.vel = vel;
    if (retrigger) {
      this.stage = 1; // attack rises from the current level — no click
      this.modEnv = 1;
      if (this.env < 0.0001) {
        this.phase = 0;
        this.modPhase = 0;
      }
    }
  }

  lfo(shape) {
    const ph = this.lfoPhase;
    switch (shape) {
      case 1: return ph < 0.5 ? ph * 4 - 1 : 3 - ph * 4;
      case 2: return ph < 0.5 ? 1 : -1;
      case 3: return this.sh;
      default: return Math.sin(2 * Math.PI * ph);
    }
  }

  process(_inputs, outputs) {
    const out = outputs[0][0];
    if (!out) return true;
    const p = this.p;
    const s = this.s;

    for (const k of SMOOTHED) {
      const d = p[k] - s[k];
      // Snap when close: a geometric tail toward 0 decays into denormals
      // (~1e-70), which is what fed the wrap bug below.
      s[k] = Math.abs(d) < 1e-9 ? p[k] : s[k] + d * 0.35;
    }

    // Sample-accurate timed events: render up to each event, apply it, go on.
    const n = out.length;
    if (this.queue.length && typeof currentTime === "number") {
      const t0 = currentTime;
      let pos = 0;
      while (this.queue.length) {
        const off = Math.max(0, Math.round((this.queue[0].at - t0) * sampleRate));
        if (off >= n) break;
        if (off > pos) {
          this.render(out.subarray(pos, off));
          pos = off;
        }
        this.apply(this.queue.shift());
      }
      if (pos < n) this.render(out.subarray(pos));
    } else {
      this.render(out);
    }
    return true;
  }

  // Renders one span of samples with the current voice state.
  render(out) {
    const n = out.length;
    const sr = sampleRate;
    const p = this.p;
    const s = this.s;

    if (this.stage === 0 && this.env < 1e-5) {
      out.fill(0);
      // keep the LFO running so it stays in phase between notes
      this.lfoPhase = (this.lfoPhase + (p.lfoRate * n) / sr) % 1;
      return true;
    }

    const dest = p.lfoDest | 0;
    const shape = p.lfoShape | 0;
    const ratio = RATIOS[Math.max(0, Math.min(RATIOS.length - 1, Math.round(p.ratio)))];
    const attackInc = 1 / Math.max(1, p.attack * sr);
    const decayCoef = Math.exp(-4 / Math.max(1, p.decay * sr));
    const relCoef = Math.exp(-4 / Math.max(1, p.release * sr));
    const modDecayCoef = Math.exp(-4 / Math.max(1, p.decay * 0.6 * sr));
    const lfoInc = p.lfoRate / sr;
    const tables = this.tables;

    // Block-rate pitch (LFO pitch depth: ±1 semitone at full amount × 2)
    const lfoNow = this.lfo(shape) * s.lfoAmount;
    const semis = this.note - 69 + p.semi + p.octave * 12 + s.fine / 100 + this.bend + (dest === 1 ? lfoNow * 2 : 0);
    const target = 440 * Math.pow(2, semis / 12);
    this.freq += (target - this.freq) * 0.5;
    const f = this.freq;
    const inc = f / sr;
    const modInc = (f * ratio) / sr;
    const mip = f < 220 ? 0 : f < 900 ? 1 : 2;
    const frames = tables[mip];

    // Filter coefficient once per block (TPT SVF, Zavalishin)
    let fc = s.cutoff * (dest === 3 ? Math.pow(2, lfoNow * 2.5) : 1);
    fc = Math.max(30, Math.min(sr * 0.45, fc));
    const g = Math.tan((Math.PI * fc) / sr);
    const k = 2 - 1.9 * s.res;
    const a1 = 1 / (1 + g * (g + k));
    const a2 = g * a1;
    const a3 = g * a2;

    let wt = s.wtPos + (dest === 0 ? lfoNow * 0.5 : 0);
    wt = Math.max(0, Math.min(1, wt)) * (FRAMES - 1);
    const fi = Math.min(FRAMES - 2, Math.floor(wt));
    const ff = wt - fi;
    const tA = frames[fi];
    const tB = frames[fi + 1];
    const index = (s.fmAmount + (dest === 2 ? lfoNow * 0.5 : 0)) * 3.2;
    const fb = s.fmFeedback * 1.2;
    const gain = s.level * this.vel * 0.55;

    for (let i = 0; i < n; i++) {
      // Envelopes
      if (this.stage === 1) {
        this.env += attackInc;
        if (this.env >= 1) {
          this.env = 1;
          this.stage = 2;
        }
      } else if (this.stage === 2) {
        this.env = p.sustain + (this.env - p.sustain) * decayCoef;
      } else if (this.stage === 3) {
        this.env *= relCoef;
        if (this.env < 1e-5) {
          this.env = 0;
          this.stage = 0;
        }
      }
      this.modEnv *= this.stage === 3 ? relCoef : modDecayCoef;

      // Modulator (sine with self-feedback)
      const mod = Math.sin(2 * Math.PI * this.modPhase + fb * this.modPrev);
      this.modPrev = mod;
      const idx = index * (1 - s.opEnv + s.opEnv * this.modEnv);

      // Carrier: phase-modulated wavetable read, frame + sample interpolation
      // ROOT CAUSE FIX (Sprint 3e): for a tiny negative ph (e.g. -6e-70 right
      // after a retrigger with FM feedback 0), ph - floor(ph) rounds to exactly
      // 1.0, so j = SIZE and tA[j + 1] read past the table → NaN, which then
      // lived forever in the filter state. Clamp the index into the table.
      let ph = this.phase + mod * idx * 0.16;
      ph -= Math.floor(ph);
      const pos = ph * SIZE;
      let j = pos | 0;
      if (j >= SIZE) j = SIZE - 1;
      const fr = pos - j;
      const va = tA[j] + (tA[j + 1] - tA[j]) * fr;
      const vb = tB[j] + (tB[j + 1] - tB[j]) * fr;
      const x = (va + (vb - va) * ff) * this.env * gain;

      // Low-pass SVF
      const v3 = x - this.ic2;
      const v1 = a1 * this.ic1 + a2 * v3;
      const v2 = this.ic2 + a2 * this.ic1 + a3 * v3;
      this.ic1 = 2 * v1 - this.ic1;
      this.ic2 = 2 * v2 - this.ic2;
      out[i] = v2;

      this.phase += inc;
      if (this.phase >= 1) this.phase -= 1;
      this.modPhase += modInc;
      if (this.modPhase >= 1) this.modPhase -= 1;
      this.lfoPhase += lfoInc;
      if (this.lfoPhase >= 1) {
        this.lfoPhase -= 1;
        this.sh = Math.random() * 2 - 1;
      }
    }
    // Safety net: a non-finite value must never latch the voice silent. If
    // one ever appears, zero this block and reset the recursive state.
    if (!Number.isFinite(this.ic1) || !Number.isFinite(this.ic2) || !Number.isFinite(this.modPrev) || !Number.isFinite(this.freq)) {
      this.ic1 = 0;
      this.ic2 = 0;
      this.modPrev = 0;
      this.freq = 440 * Math.pow(2, (this.note - 69) / 12);
      out.fill(0);
    }
    return true;
  }
}

registerProcessor("splfm-mini", SplfmProcessor);
