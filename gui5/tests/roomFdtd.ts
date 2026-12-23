/**
 * Független viszonyítási alap a szobarajz nyílás-számításához: háromdimenziós véges differenciás hullámszámítás
 * (7 pontos séma, a Courant-határon), az időben léptetve. Csak tesztekhez.
 *
 * A cellák közepén áll a nyomás; a merev fal a cellák szélén van. A nyílás cellalapjain a hullám kimegy
 * (∂p/∂n = −(1/c)·∂p/∂t). A 0 dB ugyanaz, mint a számításban: egy hangfal 1 m-re, szabad térben.
 */
import { SPEED_OF_SOUND, type RoomPoint, type RoomSize } from "@/dsp/roomModes";
import type { RoomOpening } from "@/dsp/roomOpening";

export interface FdtdResult {
  /** A válasz a kért frekvenciákon. */
  re: Float64Array;
  im: Float64Array;
  /** A szobában lévő hangenergia (önkényes egység), kb. 10 ms-onként. */
  energy: number[];
}

/** A méretek és a nyílások a rács egész többszörösei, a helyek cellaközepek legyenek; különben hibát dob. */
export function fdtd(
  room: RoomSize,
  openings: readonly RoomOpening[],
  source: RoomPoint,
  receivers: readonly RoomPoint[],
  t60: number,
  freqs: readonly number[],
  dx: number,
  seconds: number
): FdtdResult[] {
  const cells = (v: number) => {
    const n = Math.round(v / dx);
    if (Math.abs(n * dx - v) > 1e-6) throw new Error(`nem esik a rácsra: ${v}`);
    return n;
  };
  const NX = cells(room.width);
  const NY = cells(room.depth);
  const NZ = cells(room.height);
  const at = (p: RoomPoint) => (cells(p.x - dx / 2) * NY + cells(p.y - dx / 2)) * NZ + cells(p.z - dx / 2);

  const c = SPEED_OF_SOUND;
  const lambda = 1 / Math.sqrt(3);
  const dt = (lambda * dx) / c;
  const delta = (3 * Math.LN10) / t60;
  const size = NX * NY * NZ;
  // Hány nyílt lapja van a cellának
  const open = new Uint8Array(size);
  for (const o of openings) {
    const s0 = cells(o.start);
    const s1 = cells(o.start + o.width);
    const h = cells(o.height);
    for (let s = s0; s < s1; s++) {
      for (let z = 0; z < h; z++) {
        const x = o.wall === "left" ? 0 : o.wall === "right" ? NX - 1 : s;
        const y = o.wall === "front" ? 0 : o.wall === "back" ? NY - 1 : s;
        open[(x * NY + y) * NZ + z]!++;
      }
    }
  }
  const plus = Float64Array.from(open, (m) => 1 / (1 + delta * dt + (lambda / 2) * m));
  const minus = Float64Array.from(open, (m) => 1 - delta * dt - (lambda / 2) * m);

  let prev = new Float64Array(size);
  let cur = new Float64Array(size);
  let next = new Float64Array(size);
  const src = at(source);
  const rcv = receivers.map(at);
  const out: FdtdResult[] = receivers.map(() => ({
    re: new Float64Array(freqs.length),
    im: new Float64Array(freqs.length),
    energy: [],
  }));
  const steps = Math.round(seconds / dt);
  const every = Math.max(1, Math.round(0.01 / dt));
  const energy: number[] = [];
  const l2 = lambda * lambda;
  for (let n = 0; n < steps; n++) {
    let kin = 0;
    let pot = 0;
    const measure = n % every === 0;
    for (let x = 0; x < NX; x++) {
      for (let y = 0; y < NY; y++) {
        const base = (x * NY + y) * NZ;
        for (let z = 0; z < NZ; z++) {
          const i = base + z;
          const p = cur[i]!;
          let lap = 0;
          if (x > 0) lap += cur[i - NY * NZ]! - p;
          if (x < NX - 1) lap += cur[i + NY * NZ]! - p;
          if (y > 0) lap += cur[i - NZ]! - p;
          if (y < NY - 1) lap += cur[i + NZ]! - p;
          if (z > 0) lap += cur[i - 1]! - p;
          if (z < NZ - 1) lap += cur[i + 1]! - p;
          let v = 2 * p + l2 * lap - minus[i]! * prev[i]!;
          // 4π·c²·dt²·δ(r)·s; s = +1, majd −1: a zárt szobában így nem marad állandó nyomás, ami a spektrumot elrontaná
          if (n < 2 && i === src) v += ((n === 0 ? 1 : -1) * 4 * Math.PI * c * c * dt * dt) / dx ** 3;
          v *= plus[i]!;
          next[i] = v;
          if (measure) {
            // A séma saját, csillapítás nélkül állandó energiája
            kin += (v - p) ** 2;
            if (x > 0) pot += (cur[i]! - cur[i - NY * NZ]!) * (v - next[i - NY * NZ]!);
            if (y > 0) pot += (cur[i]! - cur[i - NZ]!) * (v - next[i - NZ]!);
            if (z > 0) pot += (cur[i]! - cur[i - 1]!) * (v - next[i - 1]!);
          }
        }
      }
    }
    if (measure && n > 2) energy.push(kin + l2 * pot);
    const t = (n + 1) * dt;
    rcv.forEach((r, ri) => {
      const v = next[r]!;
      freqs.forEach((f, k) => {
        out[ri]!.re[k]! += v * Math.cos(2 * Math.PI * f * t);
        out[ri]!.im[k]! -= v * Math.sin(2 * Math.PI * f * t);
      });
    });
    [prev, cur, next] = [cur, next, prev];
  }
  // Osztás a gerjesztés spektrumával: 1 − e^{−jωdt}
  for (const o of out) {
    o.energy = energy;
    freqs.forEach((f, k) => {
      const w = 2 * Math.PI * f * dt;
      const sr = 1 - Math.cos(w);
      const si = Math.sin(w);
      const m = sr * sr + si * si;
      const re = o.re[k]!;
      o.re[k] = (re * sr + o.im[k]! * si) / m;
      o.im[k] = (o.im[k]! * sr - re * si) / m;
    });
  }
  return out;
}
