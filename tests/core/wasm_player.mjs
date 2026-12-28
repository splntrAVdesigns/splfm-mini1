// SPDX-License-Identifier: MPL-2.0
// The Lab's WebAssembly build plays the FM-1's player (the sequencer, the arp, one clock) sample for sample as the
// native core does (tests/core/player_render.c: the same scenarios), at 44.1 and 48 kHz; and its parameter ids.
// "fx": the same at 44.1 kHz with the FX up, through fx() (the Lab's stereo chain) against splfm_fx + the limiter.
//   node tests/core/wasm_player.mjs WASM PLAYER_RENDER
import fs from "node:fs";
import { execFileSync } from "node:child_process";

const [wasmPath, native] = process.argv.slice(2);
const mod = new WebAssembly.Module(fs.readFileSync(wasmPath));
let fails = 0;
const BLOCK = 128;

function ids(w) {
  const out = [];
  const mem = new Uint8Array(w.memory.buffer);
  for (let i = 0; ; i++) {
    const p = w.param_id(i);
    if (!p) break;
    let e = p;
    while (mem[e]) e++;
    out.push(new TextDecoder().decode(mem.subarray(p, e)));
  }
  return out;
}

for (const mode of [44100, 48000, "fx"]) {
  const fx = mode === "fx", sr = fx ? 44100 : mode;
  const w = new WebAssembly.Instance(mod, {}).exports;
  const index = Object.fromEntries(ids(w).map((id, i) => [id, i]));
  if (ids(w).length !== w.nparams() || index.wtPos !== 0 || index.feedback !== 23 || !("bpm" in index) || !("swing" in index)) {
    console.log(`FAIL param ids: ${ids(w).length} of ${w.nparams()}`);
    fails++;
  }
  const want = new Float32Array(new Uint8Array(execFileSync(native, fx ? ["fx"] : sr === 48000 ? ["48"] : [], { maxBuffer: 1 << 26 })).buffer);
  const got = new Float32Array(want.length);
  let at = 0, steps = 0;
  for (let c = 0; c < 8; c++) {
    if (w.init(sr) !== 0) throw new Error("init");
    // the same as player_render.c
    w.preset(c % 10);
    for (let i = 0; i < 16; i++) w.seq_step(i, (i * 3 + c) % 4 ? 48 + ((i * 5 + c) % 19) : -1, i % 4 === 0 ? 1 : 0);
    w.seq_len(16 - c);
    w.set(index.bpm, 100 + 9 * c);
    w.set(index.swing, (c % 3) * 0.25);
    w.set(index.arpMode, c % 4);
    w.set(index.arpRate, c % 6);
    if (fx) {
      w.set(index.chorusMix, Math.fround(0.15) * (c % 5));
      w.set(index.reverbMix, Math.fround(0.12) * ((c + 2) % 6));
      w.set(index.reverbSize, Math.fround(Math.fround(0.2) + Math.fround(Math.fround(0.1) * c)));
      w.set(index.ott, Math.fround(Math.fround(0.14) * c));
      w.set(index.mix, 0.4);
      w.set(index.drive, Math.fround(Math.fround(0.1) * c));
      w.set(index.delaySync, (c % 3) * 4);
    }
    if (c !== 1) w.seq_run(1);
    if (c & 1) {
      w.arp(c === 5 ? 2 : 1);
      w.key(60, 0.8, 1), w.key(63, 0.7, 1), w.key(67, 0.9, 1);
    }
    const out = new Float32Array(w.memory.buffer, w.out(), BLOCK);
    let shown = -1;
    for (let b = 0; b < 400; b++) {
      if (b === 200 && c & 1) w.key(60, 0, 0), w.key(63, 0, 0), w.key(67, 0, 0);
      if (b === 330) w.seq_run(0);
      w.play(BLOCK);
      if (fx) {
        new Float32Array(w.memory.buffer, w.blk(), BLOCK).set(out);
        w.fx(BLOCK);
        got.set(new Float32Array(w.memory.buffer, w.outl(), BLOCK), at);
        got.set(new Float32Array(w.memory.buffer, w.outr(), BLOCK), at + BLOCK);
        at += 2 * BLOCK;
      } else {
        got.set(out, at);
        at += BLOCK;
      }
      if (w.seq_shown() !== shown) (shown = w.seq_shown()), steps++;
    }
  }
  let diff = -1;
  for (let i = 0; i < want.length; i++) if (Object.is(want[i], got[i]) === false && want[i] !== got[i]) { diff = i; break; }
  if (diff >= 0 || want.length !== (fx ? 2 : 1) * 8 * 400 * BLOCK) {
    console.log(`FAIL ${mode}: the WebAssembly player differs from the native core at sample ${diff} (block ${Math.floor(diff / BLOCK) % 400} of scenario ${Math.floor(diff / BLOCK / 400)})`);
    fails++;
  } else console.log(`ok   ${fx ? "44100 Hz + FX" : sr + " Hz"}: the WebAssembly player = the native core, ${want.length} samples, ${steps} playhead moves`);
}
process.exit(fails ? 1 : 0);
