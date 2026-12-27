import { DEFAULT_PATCH, PARAMS, type ParamId, type Patch } from "./params";

/** Factory presets — partial overrides of the Init patch. */
export const PRESETS: { name: string; patch: Patch }[] = [
  { name: "Init", patch: { ...DEFAULT_PATCH } },
  {
    name: "Sub Bass",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.05, octave: -1, ratio: 1, fmAmount: 0.15, fmFeedback: 0.05, opEnv: 0.8,
      attack: 0.003, decay: 0.35, sustain: 0.7, release: 0.12,
      lfoAmount: 0, cutoff: 900, res: 0.15, drive: 0.35, mix: 0.05, delayTime: 1, feedback: 0,
    },
  },
  {
    name: "Glass Pluck",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.2, octave: 0, ratio: 4, fmAmount: 0.55, fmFeedback: 0.1, opEnv: 1,
      attack: 0.002, decay: 0.45, sustain: 0, release: 0.5,
      lfoAmount: 0.05, cutoff: 9000, res: 0.1, drive: 0.1, mix: 0.4, delayTime: 2, feedback: 2,
    },
  },
  {
    name: "Wobble",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.85, octave: -1, ratio: 3, fmAmount: 0.3, fmFeedback: 0.3, opEnv: 0.3,
      attack: 0.005, decay: 1, sustain: 0.8, release: 0.2,
      lfoRate: 4, lfoAmount: 0.8, lfoDest: 3, lfoShape: 0,
      cutoff: 700, res: 0.55, drive: 0.55, mix: 0.15, delayTime: 1, feedback: 1,
    },
  },
  {
    name: "Air Pad",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.4, octave: 0, ratio: 1, fmAmount: 0.12, fmFeedback: 0, opEnv: 0.2,
      attack: 0.9, decay: 2, sustain: 0.75, release: 2.2,
      lfoRate: 0.25, lfoAmount: 0.35, lfoDest: 0, lfoShape: 1,
      cutoff: 3200, res: 0.25, drive: 0.05, mix: 0.5, delayTime: 3, feedback: 2,
    },
  },
  // ── v1.1 additions (Sprint 3c) — sit outside the original five ─────────────
  {
    name: "Acid Line",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.95, octave: -1, ratio: 1, fmAmount: 0.05, fmFeedback: 0, opEnv: 0.5,
      attack: 0.002, decay: 0.25, sustain: 0.15, release: 0.1,
      lfoAmount: 0, cutoff: 600, res: 0.75, drive: 0.6, mix: 0.2, delayTime: 1, feedback: 1,
    },
  },
  {
    name: "FM Bell",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0, octave: 0, ratio: 7, fmAmount: 0.6, fmFeedback: 0, opEnv: 1,
      attack: 0.002, decay: 1.6, sustain: 0, release: 1.2,
      lfoRate: 5, lfoAmount: 0.04, lfoDest: 1, lfoShape: 0,
      cutoff: 12000, res: 0.05, drive: 0, mix: 0.35, delayTime: 3, feedback: 1,
    },
  },
  {
    name: "Hollow Lead",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.35, octave: 0, ratio: 2, fmAmount: 0.25, fmFeedback: 0.15, opEnv: 0.2,
      attack: 0.02, decay: 0.6, sustain: 0.8, release: 0.3,
      lfoRate: 5.5, lfoAmount: 0.12, lfoDest: 1, lfoShape: 0,
      cutoff: 5000, res: 0.3, drive: 0.25, mix: 0.3, delayTime: 2, feedback: 1,
    },
  },
  {
    name: "Reese Growl",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.9, octave: -2, ratio: 1, fmAmount: 0.45, fmFeedback: 0.6, opEnv: 0.1,
      attack: 0.01, decay: 1, sustain: 0.9, release: 0.25,
      lfoRate: 0.35, lfoAmount: 0.4, lfoDest: 2, lfoShape: 1,
      cutoff: 1400, res: 0.35, drive: 0.7, mix: 0.05, delayTime: 1, feedback: 0,
    },
  },
  {
    name: "Shimmer",
    patch: {
      ...DEFAULT_PATCH,
      wtPos: 0.6, octave: 1, ratio: 5, fmAmount: 0.2, fmFeedback: 0.05, opEnv: 0.4,
      attack: 0.6, decay: 2.5, sustain: 0.6, release: 3,
      lfoRate: 6, lfoAmount: 0.3, lfoDest: 0, lfoShape: 3,
      cutoff: 9000, res: 0.2, drive: 0, mix: 0.6, delayTime: 0, feedback: 3,
    },
  },
];

const rnd = (a: number, b: number) => a + Math.random() * (b - a);
const rndExp = (a: number, b: number) => a * Math.pow(b / a, Math.random());
const rndInt = (a: number, b: number) => Math.floor(rnd(a, b + 1));

/** Randomize inside musical bounds — always playable, never silent or harsh. */
export function randomPatch(): Patch {
  return {
    ...DEFAULT_PATCH,
    wtPos: rnd(0, 1),
    semi: 0,
    fine: Math.round(rnd(-8, 8)),
    level: rnd(0.7, 0.9),
    octave: rndInt(-1, 0),
    retrig: 1,
    ratio: rndInt(0, 6),
    fmAmount: rnd(0, 0.7),
    fmFeedback: rnd(0, 0.4),
    opEnv: rnd(0, 1),
    attack: rndExp(0.001, 0.4),
    decay: rndExp(0.08, 2),
    sustain: rnd(0, 0.9),
    release: rndExp(0.05, 1.5),
    lfoRate: rndExp(0.1, 8),
    lfoAmount: rnd(0, 0.6),
    lfoDest: rndInt(0, 3),
    lfoShape: rndInt(0, 3),
    cutoff: rndExp(500, 10000),
    res: rnd(0, 0.6),
    drive: rnd(0, 0.6),
    mix: rnd(0, 0.5),
    delayTime: rndInt(0, 3),
    feedback: rndInt(0, 2),
  };
}

// ── Share-a-patch (URL `?patch=`) ──────────────────────────────────────────
// Format: "1." + base64url of the values in a fixed param order. Versioned so
// the order can change later without breaking old links.
const ORDER = Object.keys(PARAMS) as ParamId[];

export function encodePatch(p: Patch): string {
  const csv = ORDER.map((id) => +p[id].toFixed(4)).join(",");
  const b64 = btoa(csv).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  return `1.${b64}`;
}

export function decodePatch(s: string): Patch | null {
  try {
    if (!s.startsWith("1.")) return null;
    const b64 = s.slice(2).replace(/-/g, "+").replace(/_/g, "/");
    const vals = atob(b64).split(",").map(Number);
    if (vals.length !== ORDER.length || vals.some((v) => !Number.isFinite(v))) return null;
    const out = { ...DEFAULT_PATCH };
    ORDER.forEach((id, i) => {
      const d = PARAMS[id];
      out[id] = Math.max(d.min, Math.min(d.max, vals[i])); // never trust URL input
    });
    return out;
  } catch {
    return null;
  }
}
