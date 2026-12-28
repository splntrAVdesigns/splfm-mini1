// SPDX-License-Identifier: MPL-2.0
// The factory library (app/library/bank*.json): every sound's ids, values and name are valid, and each renders
// cleanly through the core (the WebAssembly build: what the FM-1 and the Lab play, FX and limiter included):
// finite, not silent, not slammed into the limiter, and within a few dB of the bank's other sounds.
//   node tests/library/check.mjs WASM CORE_PARAMS_JSON [--table]   (tools/build_wasm.sh writes both; --table: the measures)
import fs from "node:fs";
import path from "node:path";

const [wasmPath, paramsPath, ...flags] = process.argv.slice(2);
const table = flags.includes("--table");
const dir = path.join(path.dirname(new URL(import.meta.url).pathname), "../../app/library");
const mod = new WebAssembly.Module(fs.readFileSync(wasmPath));
const BLOCK = 128, SR = 44100;
const GLOBALS = new Set(["bpm", "swing", "arpMode", "arpRate", "arpOct", "arpGate", "midiCh", "scale", "root", "sync"]);
let fails = 0;
const fail = (m) => (console.log(`FAIL ${m}`), fails++);

function ids(w) {
  const out = [], mem = new Uint8Array(w.memory.buffer);
  for (let i = 0; ; i++) {
    const p = w.param_id(i);
    if (!p) break;
    let e = p;
    while (mem[e]) e++;
    out.push(new TextDecoder().decode(mem.subarray(p, e)));
  }
  return out;
}

// The phrase each sound plays (keys as on the FM-1, MIDI notes): a held note, then a short line with overlaps
// (legato and glide), then a release tail. Seconds.
const PHRASE = [
  [0.0, 48, 0.9, 1.2], [1.4, 48, 0.8, 0.2], [1.6, 51, 0.7, 0.2], [1.8, 55, 0.9, 0.35], [2.1, 53, 0.8, 0.25],
  [2.4, 43, 1.0, 0.6],
];
const LEN = 3.6;
// and a held chord (a pad's or a stab's use): each measure is the larger of the two takes
const CHORD = [[0.0, 48, 0.85, 2.4], [0.0, 52, 0.8, 2.4], [0.0, 55, 0.8, 2.4]];

// A SEQ/ARP sound (its "seq": the pattern block in words, README.md): its tempo, swing and arp settings, its pattern;
// a SEQ one plays its pattern (no keys), an ARP one arps a held chord in its key (CHORD's shape on its root)
function seqSetup(w, index, q) {
  w.set(index.bpm, q.bpm);
  w.set(index.swing, (q.swing ?? 0) / 100);
  w.set(index.arpMode, q.arpMode ?? 0);
  w.set(index.arpRate, q.arpRate ?? 3);
  w.set(index.arpOct, q.arpOct ?? 1);
  w.set(index.arpGate, (q.arpGate ?? 80) / 100);
  for (let i = 0; i < 16; i++) w.seq_step(i, q.notes[i] ?? -1, (q.acc ?? "")[i] === "x" ? 1 : 0);
  w.seq_len(q.len ?? 16);
  if (q.arp) w.arp(q.arp);
  else w.seq_run(1);
}
const SCALE_STEPS = [[0, 2, 3, 5, 7, 8, 10, 12], [0, 3, 5, 7, 10, 12, 15, 17], [0, 2, 4, 5, 7, 9, 11, 12], [0, 2, 3, 5, 7, 9, 10, 12], [0, 1, 3, 5, 7, 8, 10, 12], [0, 1, 2, 3, 4, 5, 6, 7]];
function seqPhrase(q) {   // an ARP sound: its key's chord (degrees 1, 3, 5) held from the start; a SEQ sound: none
  if (!q.arp) return [];
  const lo = Math.min(...q.notes.filter((n) => n >= 0)), base = lo - ((lo - q.root + 120) % 12), sc = SCALE_STEPS[q.scale];
  return [0, 2, 4].map((d, i) => [0, base + sc[d], 0.85 - 0.05 * i, 2.4]);
}

function render(w, index, p, phrase = PHRASE, seq = null) {
  if (w.init(SR) !== 0) throw new Error("init");
  for (const [id, v] of Object.entries(p)) w.set(index[id], v);
  if (seq) seqSetup(w, index, seq);
  const ev = [];
  for (const [t, n, vel, d] of phrase) ev.push([t, n, vel, 1], [t + d, n, 0, 0]);
  ev.sort((a, b) => a[0] - b[0] || a[3] - b[3]);
  const blocks = Math.ceil((LEN * SR) / BLOCK);
  const out = new Float32Array(w.memory.buffer, w.out(), BLOCK);
  const blk = new Float32Array(w.memory.buffer, w.blk(), BLOCK);
  const L = new Float32Array(w.memory.buffer, w.outl(), BLOCK), R = new Float32Array(w.memory.buffer, w.outr(), BLOCK);
  // loudness: the loudest ~100 ms (a sliding window of 32 blocks' mean square: momentary loudness, unweighted)
  const W = 32, win = [];
  let k = 0, peak = 0, pre = 0, sq = 0, wsum = 0, loud = 0, finite = true, hot = 0, active = 0;
  for (let b = 0; b < blocks; b++) {
    const t = (b * BLOCK) / SR;
    while (k < ev.length && ev[k][0] <= t) {
      const [, note, vel, down] = ev[k++];
      w.key(note, vel, down);
    }
    w.play(BLOCK);
    blk.set(out);
    for (let i = 0; i < BLOCK; i++) pre = Math.max(pre, Math.abs(out[i]));
    w.fx(BLOCK);
    let bpk = 0;
    sq = 0;
    for (let i = 0; i < BLOCK; i++) {
      const a = L[i], c = R[i];
      if (!Number.isFinite(a) || !Number.isFinite(c)) finite = false;
      const m = Math.max(Math.abs(a), Math.abs(c));
      bpk = Math.max(bpk, m);
      sq += (a * a + c * c) / (2 * BLOCK);
    }
    win.push(sq), (wsum += sq);
    if (win.length > W) wsum -= win.shift();
    if (win.length === W) loud = Math.max(loud, wsum / W);
    peak = Math.max(peak, bpk);
    if (bpk > 0.97) hot++;
    if (t < 2.7 && bpk > 1e-3) active++;
  }
  return { peak, pre, rms: Math.sqrt(loud), finite, hot, blocks, active };
}

const db = (x) => (x > 0 ? 20 * Math.log10(x) : -Infinity);
const files = fs.readdirSync(dir).filter((f) => /^bank\d\.json$/.test(f)).sort();
if (!files.length) fail("no app/library/bank*.json");
const seen = new Set();
for (const f of files) {
  const bank = JSON.parse(fs.readFileSync(path.join(dir, f), "utf8"));
  const w = new WebAssembly.Instance(mod, {}).exports;
  const list = ids(w), index = Object.fromEntries(list.map((id, i) => [id, i]));
  const cp = JSON.parse(fs.readFileSync(paramsPath, "utf8"));
  const range = Object.fromEntries(cp.map((d) => [d.id, d]));
  if (`bank${bank.bank}.json` !== f) fail(`${f}: "bank" is ${bank.bank}`);
  if (!Array.isArray(bank.presets) || bank.presets.length !== 16) fail(`${f}: ${bank.presets?.length} sounds, not 16`);
  const rows = [];
  for (const [i, pr] of (bank.presets ?? []).entries()) {
    const tag = `${f} #${i + 1} ${pr.name}`;
    if (typeof pr.name !== "string" || !/^[\x20-\x7e]{1,15}$/.test(pr.name) || pr.name !== pr.name.trim()) fail(`${tag}: the name`);
    if (seen.has(pr.name)) fail(`${tag}: the name is taken`);
    seen.add(pr.name);
    for (const [id, v] of Object.entries(pr.p ?? {})) {
      const d = range[id];
      if (!(id in index) || !d) fail(`${tag}: no parameter "${id}"`);
      else if (GLOBALS.has(id)) fail(`${tag}: "${id}" is a global setting, not a sound's (a SEQ/ARP sound: its "seq")`);
      else if (typeof v !== "number" || !(Math.fround(v) >= Math.fround(d.min) && Math.fround(v) <= Math.fround(d.max))) fail(`${tag}: ${id} ${v} outside ${d.min}..${d.max}`);
      else if (d.step && !Number.isInteger(v)) fail(`${tag}: ${id} ${v} must be whole`);
    }
    const q = pr.seq;
    if (q) {   // the pattern block: the FM-1's ranges (app/docs/SYSEX.md)
      const okN = Array.isArray(q.notes) && q.notes.length === 16 && q.notes.every((n) => Number.isInteger(n) && n >= -1 && n <= 127);
      const rng = (v, lo, hi, d) => v === undefined ? d !== undefined : Number.isInteger(v) && v >= lo && v <= hi;
      if (!okN || !q.notes.some((n) => n >= 0)) fail(`${tag}: seq.notes: 16 notes, -1 a rest, some not`);
      if (!rng(q.bpm, 40, 240) || !rng(q.swing, 0, 50, 0) || !rng(q.arp, 0, 2, 0) || !rng(q.len, 1, 16, 16) || !rng(q.arpMode, 0, 3, 0) ||
          !rng(q.arpRate, 0, 5, 3) || !rng(q.arpOct, 1, 4, 1) || !rng(q.arpGate, 5, 100, 80) || !rng(q.scale, 0, 5) || !rng(q.root, 0, 11))
        fail(`${tag}: seq: a value out of range`);
      if (q.acc !== undefined && !/^[x.]{16}$/.test(q.acc)) fail(`${tag}: seq.acc: 16 of x or .`);
      if (okN) {  // the Lab lays the pattern on its 8 pads: every note in the key's 8 (some octave)
        const sc = SCALE_STEPS[q.scale] ?? [];
        const fits = [...Array(10).keys()].some((k) => q.notes.every((n) => n < 0 || sc.map((x) => k * 12 + q.root + x).includes(n)));
        if (!fits) fail(`${tag}: seq.notes don't fit the Lab's 8 pads in its key (scale ${q.scale}, root ${q.root})`);
      }
    }
    const a = q ? render(w, index, pr.p ?? {}, seqPhrase(q), q) : render(w, index, pr.p ?? {});
    const c = q ? a : render(w, index, pr.p ?? {}, CHORD);
    const r = { peak: Math.max(a.peak, c.peak), pre: Math.max(a.pre, c.pre), rms: Math.max(a.rms, c.rms), finite: a.finite && c.finite,
      hot: Math.max(a.hot, c.hot), blocks: a.blocks };
    if (!r.finite) fail(`${tag}: not finite`);
    if (r.peak < 0.05) fail(`${tag}: nearly silent (peak ${db(r.peak).toFixed(1)} dB)`);
    if (r.hot > r.blocks * 0.25) fail(`${tag}: on the limiter in ${r.hot} of ${r.blocks} blocks`);
    rows.push({ tag, name: pr.name, ...r });
  }
  const rmsDb = rows.map((r) => db(r.rms)), mid = [...rmsDb].sort((a, b) => a - b)[rmsDb.length >> 1];
  for (const [j, r] of rows.entries()) if (Math.abs(rmsDb[j] - mid) > 6) fail(`${r.tag}: ${(rmsDb[j] - mid).toFixed(1)} dB from the bank's middle loudness`);
  if (table) {
    console.log(`${f}: ${bank.title}   (dB: peak out, voice before FX, loudest 100 ms RMS; blocks on the limiter)`);
    for (const [j, r] of rows.entries())
      console.log(`  ${String(j + 1).padStart(2)} ${r.name.padEnd(15)} pk ${db(r.peak).toFixed(1).padStart(6)}  voice ${db(r.pre).toFixed(1).padStart(6)}  rms ${rmsDb[j].toFixed(1).padStart(6)}  (${(rmsDb[j] - mid >= 0 ? "+" : "") + (rmsDb[j] - mid).toFixed(1)})  hot ${r.hot}`);
  }
  if (!fails) console.log(`ok   ${f} (${bank.title}): ${rows.length} sounds valid and clean, within 6 dB of each other`);
}
process.exit(fails ? 1 : 0);
