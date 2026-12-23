/**
 * Convolver IR bináris keretek (AEIR / AEIS), tartalom-hash, WAV/IRS dekóder és példa IR generátorok.
 * Forrás: _eszkozok/ui5/ws-protokoll.md (3. pont) és gui_integrated_system.html L15820–L16060.
 */

import type { IrMetadata } from "@/ws/protocol";

export const CONV_MAX_FRAMES = 262144;

export interface DecodedIr {
  name: string;
  sr: number;
  channels: Float32Array[]; // 1, 2 vagy 4 csatorna (4: true stereo, sorrend LL, LR, RL, RR)
  frames: number;
}

/** A konvolver által elfogadott csatornaszám: 1 (mono), 2 (sztereó) vagy 4 (true stereo: LL, LR, RL, RR). */
export function isSupportedIrChannelCount(n: number): boolean {
  return n === 1 || n === 2 || n === 4;
}

/**
 * Nem támogatott csatornaszámú IR (3, 5 vagy több). Ilyenkor nem tudható, melyik csatorna melyik szűrő, ezért
 * rossz hang helyett elutasítjuk; a felület a tényleges csatornaszámot írja ki (cv.multiChannel).
 */
export class IrChannelCountError extends Error {
  readonly channels: number;
  constructor(channels: number) {
    super(`unsupported IR channel count: ${channels}`);
    this.name = "IrChannelCountError";
    this.channels = channels;
  }
}

/** Determinisztikus 16 hex karakteres tartalom-azonosító (2×32-bit FNV/Murmur hash) */
export function computeIrContentId(sr: number, channels: readonly Float32Array[]): string {
  let h1 = 0x811c9dc5;
  let h2 = 0x9e3779b9;
  const mix = (v: number) => {
    h1 ^= v;
    h1 = Math.imul(h1, 0x01000193);
    h2 ^= v;
    h2 = Math.imul(h2, 0x85ebca6b);
    h2 = (h2 << 13) | (h2 >>> 19);
  };
  mix(sr | 0);
  mix(channels.length | 0);
  for (const ch of channels) {
    mix(ch.length | 0);
    const u32 = new Uint32Array(ch.buffer, ch.byteOffset, ch.length);
    for (let i = 0; i < u32.length; i++) {
      mix(u32[i]!);
    }
  }
  const s1 = (h1 >>> 0).toString(16).padStart(8, "0");
  const s2 = (h2 >>> 0).toString(16).padStart(8, "0");
  return s1 + s2;
}

/** AEIR bináris üzenet összeállítása (Little-Endian) */
export function buildAeirFrame(ir: DecodedIr): Uint8Array {
  const chCount = ir.channels.length === 4 ? 4 : Math.min(2, Math.max(1, ir.channels.length));
  const frames = Math.min(CONV_MAX_FRAMES, ir.frames);
  const nameBytes = new TextEncoder().encode(ir.name.slice(0, 1000));
  const headerLen = 24 + nameBytes.length;
  const pcmBytes = frames * chCount * 4;
  const out = new Uint8Array(headerLen + pcmBytes);
  const dv = new DataView(out.buffer);

  out[0] = 0x41; // 'A'
  out[1] = 0x45; // 'E'
  out[2] = 0x49; // 'I'
  out[3] = 0x52; // 'R'
  dv.setUint32(4, 1, true);
  dv.setUint32(8, ir.sr, true);
  dv.setUint32(12, chCount, true);
  dv.setUint32(16, frames, true);
  dv.setUint32(20, nameBytes.length, true);
  out.set(nameBytes, 24);

  let off = headerLen;
  for (let i = 0; i < frames; i++) {
    for (let c = 0; c < chCount; c++) {
      const sample = ir.channels[c]?.[i] ?? 0;
      dv.setFloat32(off, sample, true);
      off += 4;
    }
  }
  return out;
}

/**
 * AEIR keret beolvasása (a `buildAeirFrame` tükre; a motor → felület irányban a mért IR letöltéséhez, R0).
 * 1–2 csatornát ad vissza; hibás vagy csonka keretnél null.
 */
export function parseAeirFrame(buf: ArrayBuffer): DecodedIr | null {
  if (buf.byteLength < 24) return null;
  const dv = new DataView(buf);
  const magic = String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3));
  if (magic !== "AEIR" || dv.getUint32(4, true) !== 1) return null;
  const sr = dv.getUint32(8, true);
  const ch = dv.getUint32(12, true);
  const frames = dv.getUint32(16, true);
  const nameLen = dv.getUint32(20, true);
  if (sr < 8000 || sr > 768000 || ch < 1 || ch > 8 || frames === 0 || nameLen > 1024) return null;
  const dataOff = 24 + nameLen;
  if (buf.byteLength < dataOff + frames * ch * 4) return null;
  const name = new TextDecoder().decode(new Uint8Array(buf, 24, nameLen));
  const outCh = ch >= 2 ? 2 : 1;
  const channels = Array.from({ length: outCh }, () => new Float32Array(frames));
  let off = dataOff;
  for (let i = 0; i < frames; i++) {
    for (let c = 0; c < ch; c++) {
      if (c < outCh) channels[c]![i] = dv.getFloat32(off, true);
      off += 4;
    }
  }
  return { name, sr, channels, frames };
}

/** 32 bites lebegőpontos WAV (IEEE float, 1–2 csatorna) a felület letöltéséhez; a `decodeWavBuffer` bitre azonosan olvassa vissza. */
export function encodeFloatWav(ir: DecodedIr): Uint8Array {
  const ch = Math.min(2, Math.max(1, ir.channels.length));
  const frames = ir.frames;
  const dataBytes = frames * ch * 4;
  const out = new Uint8Array(44 + dataBytes);
  const dv = new DataView(out.buffer);
  const tag = (off: number, s: string) => {
    for (let i = 0; i < 4; i++) out[off + i] = s.charCodeAt(i);
  };
  tag(0, "RIFF");
  dv.setUint32(4, 36 + dataBytes, true);
  tag(8, "WAVE");
  tag(12, "fmt ");
  dv.setUint32(16, 16, true);
  dv.setUint16(20, 3, true);
  dv.setUint16(22, ch, true);
  dv.setUint32(24, ir.sr, true);
  dv.setUint32(28, ir.sr * ch * 4, true);
  dv.setUint16(32, ch * 4, true);
  dv.setUint16(34, 32, true);
  tag(36, "data");
  dv.setUint32(40, dataBytes, true);
  let off = 44;
  for (let i = 0; i < frames; i++) {
    for (let c = 0; c < ch; c++) {
      dv.setFloat32(off, ir.channels[c]?.[i] ?? 0, true);
      off += 4;
    }
  }
  return out;
}

/** AEIS (IR tárolása a motor IR-tárában) bináris keret */
export function buildAeisFrame(id: string, ir: DecodedIr): Uint8Array {
  const aeir = buildAeirFrame(ir);
  const idBytes = new TextEncoder().encode(id.slice(0, 32));
  const out = new Uint8Array(12 + idBytes.length + aeir.length);
  const dv = new DataView(out.buffer);

  out[0] = 0x41; // 'A'
  out[1] = 0x45; // 'E'
  out[2] = 0x49; // 'I'
  out[3] = 0x53; // 'S'
  dv.setUint32(4, 1, true);
  dv.setUint32(8, idBytes.length, true);
  out.set(idBytes, 12);
  out.set(aeir, 12 + idBytes.length);
  return out;
}

/** Minimális, offline WAV/IRS RIFF PCM/IEEE-float dekóder (WebAudio fallbackkel kiegészíthető) */
export function decodeWavBuffer(buf: ArrayBuffer, filename: string): DecodedIr | null {
  if (buf.byteLength < 44) return null;
  const dv = new DataView(buf);
  const tag = (off: number) =>
    String.fromCharCode(dv.getUint8(off), dv.getUint8(off + 1), dv.getUint8(off + 2), dv.getUint8(off + 3));
  if (tag(0) !== "RIFF" || tag(8) !== "WAVE") return null;

  let fmt = 0;
  let numCh = 0;
  let sr = 0;
  let bits = 0;
  let dataOff = -1;
  let dataLen = 0;

  let off = 12;
  while (off + 8 <= buf.byteLength) {
    const id = tag(off);
    const sz = dv.getUint32(off + 4, true);
    if (id === "fmt " && off + 8 + 16 <= buf.byteLength) {
      fmt = dv.getUint16(off + 8, true);
      numCh = dv.getUint16(off + 10, true);
      sr = dv.getUint32(off + 12, true);
      bits = dv.getUint16(off + 22, true);
      if (fmt === 0xfffe && sz >= 40 && off + 8 + 26 <= buf.byteLength) {
        fmt = dv.getUint16(off + 8 + 24, true);
      }
    } else if (id === "data") {
      dataOff = off + 8;
      dataLen = Math.min(sz, buf.byteLength - dataOff);
      break;
    }
    off += 8 + sz + (sz & 1);
  }

  if (dataOff < 0 || numCh < 1 || sr < 8000 || sr > 768000) return null;
  const bytesPerSample = bits / 8;
  if (!Number.isInteger(bytesPerSample) || bytesPerSample < 2 || bytesPerSample > 4) return null;
  const totalFrames = Math.min(CONV_MAX_FRAMES, Math.floor(dataLen / (numCh * bytesPerSample)));
  if (totalFrames <= 0) return null;

  // Csak 1, 2 vagy 4 (true stereo) csatorna: a 3 és az 5+ csatornás fájl nem csonkolható csendben két csatornára
  if (!isSupportedIrChannelCount(numCh)) throw new IrChannelCountError(numCh);
  const outChCount = numCh;
  const channels = Array.from({ length: outChCount }, () => new Float32Array(totalFrames));
  let pos = dataOff;

  for (let i = 0; i < totalFrames; i++) {
    for (let c = 0; c < numCh; c++) {
      let s = 0;
      if (fmt === 3 && bits === 32) {
        s = dv.getFloat32(pos, true);
      } else if (fmt === 1 && bits === 16) {
        s = dv.getInt16(pos, true) / 32768;
      } else if (fmt === 1 && bits === 24) {
        const b0 = dv.getUint8(pos);
        const b1 = dv.getUint8(pos + 1);
        const b2 = dv.getInt8(pos + 2);
        s = ((b2 << 16) | (b1 << 8) | b0) / 8388608;
      } else if (fmt === 1 && bits === 32) {
        s = dv.getInt32(pos, true) / 2147483648;
      } else {
        return null;
      }
      if (c < outChCount) channels[c]![i] = s;
      pos += bytesPerSample;
    }
  }

  return { name: filename, sr, channels, frames: totalFrames };
}

/** Determinisztikus példa IR generátor (szoba 48k / fejhallgató HRIR) – azonos a 4.0-val */
export function generateSampleIr(kind: "room" | "headphone"): DecodedIr {
  const sr = 48000;
  let seed = 12345;
  const rnd = () => {
    seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff;
    return (seed / 0x7fffffff) * 2 - 1;
  };

  if (kind === "room") {
    const n = 28800;
    const L = new Float32Array(n);
    const R = new Float32Array(n);
    L[0] = 1.0;
    R[0] = 1.0;
    const early: Array<[number, number, number]> = [
      [0.0043, 0.45, 0.4],
      [0.0071, 0.32, 0.36],
      [0.011, 0.25, 0.28],
      [0.0157, 0.18, 0.21],
    ];
    for (const [t, a, b] of early) {
      const iL = Math.round(t * sr);
      const iR = Math.round((t + 0.0007) * sr);
      if (iL < n) L[iL] = (L[iL] ?? 0) + a;
      if (iR < n) R[iR] = (R[iR] ?? 0) + b;
    }
    let lpL = 0;
    let lpR = 0;
    const start = Math.round(0.012 * sr);
    for (let i = start; i < n; i++) {
      const t = i / sr;
      const env = 0.12 * Math.exp((-6.9 * t) / 0.45);
      const k = Math.min(0.95, 0.35 + t * 1.2);
      lpL = k * lpL + (1 - k) * rnd();
      lpR = k * lpR + (1 - k) * rnd();
      L[i] = (L[i] ?? 0) + env * lpL * 3;
      R[i] = (R[i] ?? 0) + env * lpR * 3;
    }
    return { name: "pelda_szoba_48k.wav", sr, channels: [L, R], frames: n };
  }

  const n = 1024;
  const L = new Float32Array(n);
  const R = new Float32Array(n);
  const taps = [0.62, 0.24, 0.09, 0.03];
  for (let i = 0; i < taps.length; i++) {
    L[i] = taps[i]!;
    R[i] = taps[i]!;
  }
  const addTap = (arr: Float32Array, sec: number, amp: number) => {
    const idx = Math.round(sec * sr);
    if (idx < n) arr[idx] = (arr[idx] ?? 0) + amp;
  };
  addTap(L, 0.0021, 0.08);
  addTap(R, 0.0024, 0.08);
  addTap(L, 0.0034, 0.04);
  addTap(R, 0.0031, 0.04);
  return { name: "pelda_fejhallgato_48k.wav", sr, channels: [L, R], frames: n };
}

/** A motor burkológörbe-előnézete (`ir_data.hpp`: `IrData::preview`, -60..0 dB → 0..1) ugyanazzal a számítással. */
export function irPreview(ir: DecodedIr, maxPoints = 400): number[] {
  const n = Math.min(CONV_MAX_FRAMES, ir.frames);
  const points = Math.min(maxPoints, n);
  const absAt = (i: number) => {
    let m = 0;
    for (const ch of ir.channels) {
      const v = Math.abs(ch[i] ?? 0);
      if (v > m && Number.isFinite(v)) m = v; // a motor a hibás (NaN/Inf) mintát nullázza
    }
    return m;
  };
  let peak = 1e-9;
  for (let i = 0; i < n; i++) peak = Math.max(peak, absAt(i));
  const out: number[] = [];
  for (let p = 0; p < points; p++) {
    const a = Math.floor((p * n) / points);
    const b = Math.min(n, Math.max(a + 1, Math.floor(((p + 1) * n) / points)));
    let m = 0;
    for (let i = a; i < b; i++) m = Math.max(m, absAt(i));
    const db = 20 * Math.log10(Math.max(m / peak, 1e-6));
    out.push(Math.min(1, Math.max(0, (db + 60) / 60)));
  }
  return out;
}

/** A motorban betöltött IR (a state `ir` mezője) ugyanaz-e, mint a felületen meglévő adat. */
export function irMatchesEngine(ir: DecodedIr, meta: IrMetadata): boolean {
  if (
    meta.name !== ir.name.slice(0, 1000) ||
    meta.sr !== ir.sr ||
    meta.channels !== ir.channels.length ||
    meta.frames !== Math.min(CONV_MAX_FRAMES, ir.frames)
  )
    return false;
  if (!meta.preview) return true;
  // Azonos nevű és hosszú, de más tartalmú fájl (pl. újra exportált, vagy másik kliens töltötte be): a burkoló dönt.
  // A motor három tizedesre kerekítve küldi.
  const own = irPreview(ir, 400);
  return own.length === meta.preview.length && own.every((v, i) => Math.abs(v - meta.preview![i]!) < 0.002);
}
