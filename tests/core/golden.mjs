// SPDX-License-Identifier: MPL-2.0
// Golden renders: splfm-core against the SPLFM Mini voice as it runs on splntr-microtools.com/lab
// (tests/core/ref/splfm-processor.js, run here in Node with a small AudioWorklet shim).
//
// Every scenario is played to the JS voice and, as the same command list, to two builds of the C core:
//   ref     SPLFM_REF: the browser's float tables and double state. Must match to float rounding (the port is exact).
//   device  what the FM-1 and the emulator run: 512-sample int16 tables, single-precision float, fastmath.
//           Must stay within the floor below; its SNR is printed so a change that costs quality shows.
// Math.random (the S&H LFO) is replaced by the core's xorshift32, reseeded per scenario, so both draw the same.
//
//   node tests/core/golden.mjs BUILD_DIR     (BUILD_DIR holds splfm_render_ref and splfm_render_dev: run_tests.sh)
import fs from "node:fs";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { DEFAULT_PATCH, ORDER, loadPresets } from "./gen_presets.mjs";

const here = path.dirname(fileURLToPath(import.meta.url));
const bin = path.resolve(process.argv[2] || path.join(here, "../../build/core-tests"));
const SR = 44100;
const BLOCK = 128;
const FLOOR_REF = 100; // dB: the exact port
const FLOOR_DEV = 50; // dB: the device's precision (int16 512-sample tables, float); see README.md

// ---- the JS voice, in Node -------------------------------------------------------------------------------
let Processor;
globalThis.sampleRate = SR;
globalThis.currentTime = 0;
globalThis.AudioWorkletProcessor = class { constructor() { this.port = {}; } };
globalThis.registerProcessor = (_n, cls) => { Processor = cls; };
new Function(fs.readFileSync(path.join(here, "ref/splfm-processor.js"), "utf8"))();

let rng = 0;
Math.random = () => {
  let x = rng;
  x ^= x << 13; x >>>= 0;
  x ^= x >>> 17;
  x ^= x << 5; x >>>= 0;
  rng = x;
  return (x >>> 8) / 16777216;
};

function renderJs(script) {
  rng = 0x2545f491;
  globalThis.currentTime = 0;
  const v = new Processor();
  const chunks = [];
  let block = 0;
  let at = -1;
  for (const line of script) {
    const [cmd, a, b] = line.split(" ");
    if (cmd === "p") v.onMessage({ t: "p", id: a, v: Number(a === undefined ? 0 : b) });
    else if (cmd === "at") at = Number(a);
    else if (cmd === "on" || cmd === "off") {
      const m = cmd === "on" ? { t: "on", n: Number(a), vel: b === undefined ? 1 : Number(b) } : { t: "off", n: Number(a) };
      if (at >= 0) {
        globalThis.currentTime = (block * BLOCK) / SR - 1e-9; // posted just before the block starts
        m.at = (block * BLOCK + at) / SR;
        at = -1;
      }
      v.onMessage(m);
    } else if (cmd === "all") v.onMessage({ t: "all" });
    else if (cmd === "bend") v.onMessage({ t: "bend", st: Number(a) });
    else if (cmd === "run") {
      for (let i = 0; i < Number(a); i++, block++) {
        const out = new Float32Array(BLOCK);
        globalThis.currentTime = (block * BLOCK) / SR;
        v.process([], [[out]]);
        chunks.push(out);
      }
    }
  }
  const all = new Float32Array(chunks.length * BLOCK);
  chunks.forEach((c, i) => all.set(c, i * BLOCK));
  return all;
}

function renderC(exe, script) {
  const buf = execFileSync(path.join(bin, exe), ["voice", String(SR)], { input: script.join("\n") + "\n", maxBuffer: 1 << 28 });
  return new Float32Array(buf.buffer, buf.byteOffset, buf.length / 4);
}

function snr(ref, got) {
  if (ref.length !== got.length) return -Infinity;
  let sig = 0, err = 0;
  for (let i = 0; i < ref.length; i++) {
    if (!Number.isFinite(got[i])) return -Infinity;
    sig += ref[i] * ref[i];
    err += (ref[i] - got[i]) ** 2;
  }
  if (sig === 0) return err === 0 ? Infinity : -Infinity;
  return err === 0 ? Infinity : 10 * Math.log10(sig / err);
}

// ---- the scenarios ---------------------------------------------------------------------------------------
const patchLines = (p) => ORDER.map((id) => `p ${id} ${p[id]}`);
const scenarios = [];
for (const { name, patch } of loadPresets()) {
  // a phrase: low, mid and high notes (all three mip levels), a held legato step, a release tail
  scenarios.push({
    name,
    script: [
      ...patchLines(patch),
      "on 36 0.9", "run 120", "off 36", "run 40",
      "on 60 0.7", "run 60", "on 64 0.7", "run 60", "off 64", "run 30", "off 60", "run 60",
      "on 84 1", "run 80", "bend 1.5", "run 30", "bend 0", "off 84", "run 250",
    ],
  });
}
scenarios.push({
  name: "timed notes (sample-accurate)",
  script: [...patchLines(loadPresets()[2].patch), "at 37", "on 60 1", "run 20", "at 101", "off 60", "run 10", "at 5", "on 67 0.5", "run 40", "all", "run 100"],
});
scenarios.push({
  name: "retrig off (legato glide)",
  script: [...patchLines({ ...DEFAULT_PATCH, retrig: 0 }), "on 48 1", "run 40", "on 55 1", "run 40", "off 55", "run 40", "off 48", "run 80"],
});
scenarios.push({
  name: "every LFO shape and dest",
  script: [0, 1, 2, 3].flatMap((shape) => [0, 1, 2, 3].flatMap((dest) => [
    ...patchLines({ ...DEFAULT_PATCH, lfoShape: shape, lfoDest: dest, lfoRate: 9, lfoAmount: 0.7 }), "on 57 0.8", "run 50",
  ])).concat(["all", "run 120"]),
});
scenarios.push({
  name: "parameter sweeps while playing (smoothing)",
  script: ["on 45 1", ...Array.from({ length: 40 }, (_, i) => [`p cutoff ${200 + i * 400}`, `p wtPos ${(i % 10) / 9}`, `p fmAmount ${(i % 7) / 6}`, "run 4"]).flat(), "all", "run 100"],
});

// ---- run -------------------------------------------------------------------------------------------------
let fail = 0;
const rows = [];
for (const sc of scenarios) {
  const js = renderJs(sc.script);
  const ref = snr(js, renderC("splfm_render_ref", sc.script));
  const dev = snr(js, renderC("splfm_render_dev", sc.script));
  const ok = ref >= FLOOR_REF && dev >= FLOOR_DEV;
  if (!ok) fail++;
  rows.push(`${ok ? "ok  " : "FAIL"} ${sc.name.padEnd(42)} ref ${fmt(ref)}   device ${fmt(dev)}`);
}
function fmt(db) { return (db === Infinity ? "exact" : `${db.toFixed(1)} dB`).padStart(9); }
console.log(rows.join("\n"));
console.log(`golden: ${scenarios.length - fail}/${scenarios.length} (floors: ref ${FLOOR_REF} dB, device ${FLOOR_DEV} dB)`);
process.exit(fail ? 1 : 0);
