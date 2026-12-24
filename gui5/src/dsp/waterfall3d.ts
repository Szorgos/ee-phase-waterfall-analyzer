// A mért vízesés 3D nézetének számítása: felület a motor `csd` válaszából, kamera, illesztés, kijelölés, feliratok helye.
// DOM- és three.js-mentes. Tér: x = frekvencia (log), z = idő (hátul a legkorábbi szelet), y = szint a küszöbtől fölfelé.

import type { AnalysisCsdResult, AnalysisResonancesResult } from "@/ws/protocol";

export type Range2 = readonly [number, number];
export type Vec3 = [number, number, number];

/** A felület alapterülete; a magassága (`fitHeight`) a kép arányához igazodik. */
export const BOX_W = 10;
export const BOX_D = 5.5;
export const BOX_H_MIN = 3;
export const BOX_H_MAX = 5.4;

/** Alaptartomány: a küszöb alatti rész nem rajzolódik ki, ettől átlátható a kép. */
export const WATERFALL_LEVEL: Range2 = [-45, 0];
export const WATERFALL_TIME_MS = 300;
/** Ennyi idő állítható be legfeljebb (ms). */
export const WATERFALL_TIME_MAX_MS = 1000;
/** A küszöb alatt is ennyi dB-ig megmarad a magasság: a felület így pontosan a küszöbnél metszi a padlót, nem fogazottan. */
const BELOW_DB = 15;
/** Ennyi oszlopra finomítjuk a frekvenciát (a motor 240 pontot ad). */
const COLUMNS = 480;

// ---------------------------------------------------------------- felület

export interface WaterfallWindow {
  x: Range2;
  /** Szint (dB): a küszöb és a tető. */
  y: Range2;
  t: Range2;
}

export interface WaterfallModel {
  win: WaterfallWindow;
  /** Szeletek (idő) és oszlopok (frekvencia) száma. */
  ns: number;
  nc: number;
  /** A szeletek ideje (ms) és sorszáma a motor válaszában. */
  t: number[];
  source: number[];
  /** Magasság a tartomány arányában: 0 = a küszöb, 1 = a tető; a küszöb alatt negatív. `[szelet * nc + oszlop]` */
  h: Float32Array;
  /** Szeletenként a legnagyobb magasság (a képbe illesztéshez). */
  top: number[];
}

/** Egy támpont: a válasz hányadik pontja, és melyik frekvencián mért érték az. */
export interface Anchor {
  i: number;
  f: number;
}

/**
 * A válasz pontjai közül a valódi támpontok. A motor a pont sávjába eső FFT-rekeszek átlagát adja, a mély hangoknál viszont, ahol
 * nem esik oda rekesz, a legközelebbiét (`include/room/ir_views.hpp`, computeCsd): ott több szomszédos pont ugyanazt. Ezek közül csak egy marad, a rekesz
 * valódi frekvenciáján; lépcsők helyett így a mért értékeket összekötő görbe látszik.
 */
export function anchorsOf(f: readonly number[], sr: number, windowMs: number): Anchor[] {
  const span = Math.ceil((0.001 + windowMs / 1000) * sr) + 2;
  const bin = sr / 2 ** Math.ceil(Math.log2(2 * span));
  const half = 2 ** (0.5 / ((f.length - 1) / Math.log2(f[f.length - 1]! / f[0]!)));
  const out: Anchor[] = [];
  let last = -1;
  f.forEach((hz, i) => {
    const k0 = Math.ceil(hz / half / bin);
    const k1 = Math.floor((hz * half) / bin);
    if (!(bin > 0) || k1 > k0) {
      out.push({ i, f: hz }); // több rekesz átlaga: a pont saját frekvenciáján érvényes
      last = -1;
      return;
    }
    const k = k0 === k1 ? k0 : Math.round(hz / bin);
    const prev = out[out.length - 1];
    if (k !== last || !prev) out.push({ i, f: Math.max(bin, k * bin) });
    else if (Math.abs(Math.log(hz / prev.f)) < Math.abs(Math.log(f[prev.i]! / prev.f))) prev.i = i;
    last = k;
  });
  // A rekesz frekvenciája kicsit a szomszéd pont mögé is eshet: szigorúan növekvő sor kell
  return out.filter((a, q) => q === 0 || a.f > out[q - 1]!.f * (1 + 1e-6));
}

/** Monoton harmadfokú (Fritsch–Carlson) interpoláció: sima, de sehol nem lő túl a két szomszédos mért értéken. */
function pchip(xs: readonly number[], ys: readonly number[], at: readonly number[], out: Float32Array, offset: number): void {
  const n = xs.length;
  const d = new Float64Array(Math.max(1, n - 1));
  const m = new Float64Array(n);
  for (let i = 0; i < n - 1; i++) d[i] = (ys[i + 1]! - ys[i]!) / (xs[i + 1]! - xs[i]!);
  if (n > 1) {
    m[0] = d[0]!;
    m[n - 1] = d[n - 2]!;
    for (let i = 1; i < n - 1; i++) {
      const a = d[i - 1]!;
      const b = d[i]!;
      if (a * b > 0) {
        const wa = 2 * (xs[i + 1]! - xs[i]!) + (xs[i]! - xs[i - 1]!);
        const wb = xs[i + 1]! - xs[i]! + 2 * (xs[i]! - xs[i - 1]!);
        m[i] = (wa + wb) / (wa / a + wb / b);
      }
    }
  }
  let k = 0;
  at.forEach((x, i) => {
    while (k < n - 2 && x > xs[k + 1]!) k++;
    if (n < 2 || x <= xs[0]!) out[offset + i] = ys[0]!;
    else if (x >= xs[n - 1]!) out[offset + i] = ys[n - 1]!;
    else {
      const w = xs[k + 1]! - xs[k]!;
      const u = (x - xs[k]!) / w;
      const u2 = u * u;
      const u3 = u2 * u;
      out[offset + i] = (2 * u3 - 3 * u2 + 1) * ys[k]! + (u3 - 2 * u2 + u) * w * m[k]! + (3 * u2 - 2 * u3) * ys[k + 1]! + (u3 - u2) * w * m[k + 1]!;
    }
  });
}

/** Van-e mit rajzolni: legalább két szelet és két frekvencia, egyező méretekkel. */
export function csdOk(r: AnalysisCsdResult | null | undefined): r is AnalysisCsdResult {
  return !!r && r.t_ms.length > 1 && r.f.length > 1 && r.db.length === r.t_ms.length && r.db.every((row) => row.length === r.f.length);
}

/**
 * A felület a beállított tartományra. A szeletek a motor valódi időpontjai; a frekvencia finomabb rácsra kerül. Ahol nincs adat
 * (a tartomány túlnyúlik a válaszon), ott a küszöb alatt van, tehát nem rajzolódik ki.
 */
export function buildModel(r: AnalysisCsdResult, win: WaterfallWindow, columns = COLUMNS): WaterfallModel {
  const [lo, hi] = win.y;
  const span = hi - lo;
  const logs = r.f.map((f) => Math.log(f));
  const x0 = Math.log(win.x[0]);
  const x1 = Math.log(win.x[1]);
  const at = Array.from({ length: columns }, (_, i) => x0 + ((x1 - x0) * i) / (columns - 1));
  const eps = 1e-6 * Math.max(1, win.t[1]);
  const source = r.t_ms.map((_, k) => k).filter((k) => r.t_ms[k]! >= win.t[0] - eps && r.t_ms[k]! <= win.t[1] + eps);
  const ns = source.length;
  const h = new Float32Array(ns * columns);
  const step = logs[1]! - logs[0]!;
  const anchors = anchorsOf(r.f, r.sr, r.window_ms);
  const xs = anchors.map((a) => Math.log(a.f));
  const top: number[] = [];
  source.forEach((k, s) => {
    const row = r.db[k]!;
    const ys = anchors.map(({ i }) => {
      const v = row[i];
      return typeof v === "number" && Number.isFinite(v) ? Math.max(lo - BELOW_DB, Math.min(hi, v)) : lo - BELOW_DB;
    });
    pchip(xs, ys, at, h, s * columns);
    let max = 0;
    for (let i = 0; i < columns; i++) {
      const outside = at[i]! < logs[0]! - step || at[i]! > logs[logs.length - 1]! + step;
      const v = outside ? -BELOW_DB / span : (h[s * columns + i]! - lo) / span;
      h[s * columns + i] = v;
      if (v > max) max = v;
    }
    top.push(max);
  });
  return { win, ns, nc: columns, t: source.map((k) => r.t_ms[k]!), source, h, top };
}

/** A frekvencia helye 0 és 1 között a beállított tartományban. */
export function freqU(m: WaterfallModel, hz: number): number {
  return Math.log(hz / m.win.x[0]) / Math.log(m.win.x[1] / m.win.x[0]);
}
/** Az idő helye: 0 = hátul (a tartomány eleje), 1 = elöl. */
export function timeU(m: WaterfallModel, ms: number): number {
  return (ms - m.win.t[0]) / (m.win.t[1] - m.win.t[0]);
}

/** Magasság egy tetszőleges helyen (`u` frekvencia, `v` idő; 0–1): a rajzolt felület értéke. */
export function heightAt(m: WaterfallModel, u: number, v: number): number {
  if (m.ns < 1 || u < 0 || u > 1) return -1;
  const x = u * (m.nc - 1);
  const i = Math.min(m.nc - 2, Math.floor(x));
  const fx = x - i;
  const row = (s: number) => m.h[s * m.nc + i]! * (1 - fx) + m.h[s * m.nc + i + 1]! * fx;
  const span = m.win.t[1] - m.win.t[0];
  const tv = m.win.t[0] + v * span;
  if (tv < m.t[0]! - 1e-6 * span || tv > m.t[m.ns - 1]! + 1e-6 * span) return -1;
  let k = 0;
  while (k < m.ns - 2 && m.t[k + 1]! < tv) k++;
  if (m.ns < 2) return row(0);
  const w = clamp((tv - m.t[k]!) / (m.t[k + 1]! - m.t[k]!), 0, 1);
  return row(k) * (1 - w) + row(k + 1) * w;
}

/** Meddig ér egy frekvencia gerince: az utolsó szelet, ahol még a küszöb fölött van; −1: egyik sem. */
export function ridgeEnd(m: WaterfallModel, hz: number): number {
  const u = freqU(m, hz);
  if (u < 0 || u > 1) return -1;
  for (let s = m.ns - 1; s >= 0; s--) if (heightAt(m, u, timeU(m, m.t[s]!)) > 0) return s;
  return -1;
}

/** Egy megnevezett gerinc: a szoba egy zengése vagy egy állandó zaj. */
export interface WaterfallRidge {
  hz: number;
  noise: boolean;
  /** 60 dB-es lecsengés (s); `null`: bizonytalan, nem írunk számot. */
  t60: number | null;
}

const MODES_MAX = 3;
const NOISES_MAX = 2;
/** Bizonytalan zengés csak akkor kap feliratot, ha legalább ennyivel (dB) kiemelkedik (mint a spektrogramon). */
const UNSURE_MIN_DB = 6;

/** A két-három leghosszabb zengés (előbb a megbízhatók, a leghosszabbtól) és a legerősebb biztos állandó zajok. */
export function ridgesOf(r: AnalysisResonancesResult | null, x: Range2): WaterfallRidge[] {
  if (!r) return [];
  const inside = (hz: number) => hz >= x[0] && hz <= x[1];
  const modes = r.items.filter((i) => inside(i.hz) && (i.reliable || (i.level_db >= UNSURE_MIN_DB && !i.flags.includes("near_noise"))));
  modes.sort((a, b) => Number(b.reliable) - Number(a.reliable) || (a.reliable ? (b.t60_s ?? 0) - (a.t60_s ?? 0) : b.level_db - a.level_db));
  const noises = r.noises.filter((n) => inside(n.hz) && !n.uncertain);
  return [
    ...modes.slice(0, MODES_MAX).map((i) => ({ hz: i.hz, noise: false, t60: i.reliable && typeof i.t60_s === "number" ? i.t60_s : null })),
    ...noises.slice(0, NOISES_MAX).map((n) => ({ hz: n.hz, noise: true, t60: null })),
  ];
}

// ---------------------------------------------------------------- kamera

export interface WaterfallCamera {
  /** Vízszintes és függőleges forgatás (fok). */
  az: number;
  el: number;
  zoom: number;
  /** Eltolás a kép síkjában (a tér egységében). */
  px: number;
  py: number;
}

export const CAMERA_LIMITS = { az: [-60, 60], el: [5, 75], zoom: [0.6, 5], pan: 6 } as const;
export const CAMERA_HOME: WaterfallCamera = { az: 10, el: 22, zoom: 1, px: 0, py: 0 };
export type WaterfallPreset = "front" | "side" | "top";
export const CAMERA_PRESETS: Readonly<Record<WaterfallPreset, { az: number; el: number }>> = {
  front: { az: 10, el: 22 },
  side: { az: -58, el: 16 },
  top: { az: 0, el: 75 },
};
/** Függőleges látószög (fok): kicsi, hogy a távlat enyhe legyen. */
export const FOV = 24;

const clamp = (v: number, lo: number, hi: number) => Math.max(lo, Math.min(hi, v));

/** A nézőpont a megengedett határok közé; hibás érték helyett az alap. */
export function clampCamera(c: Partial<WaterfallCamera> | null | undefined): WaterfallCamera {
  const num = (k: keyof WaterfallCamera) => (typeof c?.[k] === "number" && Number.isFinite(c[k]) ? c[k]! : CAMERA_HOME[k]);
  return {
    az: clamp(num("az"), ...CAMERA_LIMITS.az),
    el: clamp(num("el"), ...CAMERA_LIMITS.el),
    zoom: clamp(num("zoom"), ...CAMERA_LIMITS.zoom),
    px: clamp(num("px"), -CAMERA_LIMITS.pan, CAMERA_LIMITS.pan),
    py: clamp(num("py"), -CAMERA_LIMITS.pan, CAMERA_LIMITS.pan),
  };
}

export function sameCamera(a: WaterfallCamera, b: WaterfallCamera): boolean {
  return Math.abs(a.az - b.az) < 0.5 && Math.abs(a.el - b.el) < 0.5 && Math.abs(a.zoom - b.zoom) < 0.01 && Math.abs(a.px - b.px) < 0.02 && Math.abs(a.py - b.py) < 0.02;
}

/** Melyik gyorsgomb nézete ez (a közelítéstől és az eltolástól függetlenül). */
export function presetOf(c: WaterfallCamera): WaterfallPreset | null {
  return (Object.keys(CAMERA_PRESETS) as WaterfallPreset[]).find((k) => Math.abs(CAMERA_PRESETS[k].az - c.az) < 0.5 && Math.abs(CAMERA_PRESETS[k].el - c.el) < 0.5) ?? null;
}

/** A kép képpontban, és a feliratoknak hagyott margó. */
export interface Viewport {
  w: number;
  h: number;
  m: { l: number; r: number; t: number; b: number };
}

/** Ennél a szögnél vált oldalt a szint és az idő felirata, és vele a túloldali fal rácsa. */
const SIDE_FLIP_AZ = -4;
export const labelsOnRight = (az: number) => az >= SIDE_FLIP_AZ;

/**
 * A szint és az idő felirata a nézőhöz közelebbi oldalon áll, ott nagyobb a margó. A váltás körül (−8° … 0°) mindkét oldalon megvan
 * a hely: a kép forgatás közben nem ugrik, csak enyhén összehúzódik.
 */
export function viewportOf(w: number, h: number, az: number): Viewport {
  const ease = (u: number) => {
    const c = clamp(u, 0, 1);
    return c * c * (3 - 2 * c);
  };
  return { w, h, m: { l: 26 + 36 * ease(-az / 4), r: 26 + 36 * (1 - ease((-az - 4) / 4)), t: 20, b: 30 } };
}

/** Az elhelyezett kamera: hely, a három irány, és a nézett pont távolsága. */
export interface Placed {
  vp: Viewport;
  /** Vízszintes forgatás (fok). */
  az: number;
  pos: Vec3;
  right: Vec3;
  up: Vec3;
  /** Előre (a kép felé). */
  fwd: Vec3;
  target: Vec3;
  dist: number;
  /** Képpont / egységnyi tangens. */
  scale: number;
}

const dot = (a: Vec3, b: Vec3) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const mix3 = (a: number, ra: Vec3, b: number, rb: Vec3, c: number, rc: Vec3): Vec3 => [
  a * ra[0] + b * rb[0] + c * rc[0],
  a * ra[1] + b * rb[1] + c * rc[1],
  a * ra[2] + b * rb[2] + c * rc[2],
];

function basis(az: number, el: number): { right: Vec3; up: Vec3; fwd: Vec3 } {
  const a = (az * Math.PI) / 180;
  const e = (el * Math.PI) / 180;
  return {
    right: [Math.cos(a), 0, -Math.sin(a)],
    up: [-Math.sin(a) * Math.sin(e), Math.cos(e), -Math.cos(a) * Math.sin(e)],
    fwd: [-Math.sin(a) * Math.cos(e), -Math.sin(e), -Math.cos(a) * Math.cos(e)],
  };
}

/** Amit mindenképp látni kell: a padló sarkai, a hátsó fal teteje és a felület teteje (elöl csak addig, ameddig ér). */
export function framePoints(m: Pick<WaterfallModel, "top" | "ns">, boxH: number): Vec3[] {
  const out: Vec3[] = [];
  for (const x of [0, BOX_W]) {
    out.push([x, 0, 0], [x, 0, BOX_D], [x, boxH, 0]);
    for (let q = 1; q <= 6; q++) {
      const s = Math.min(m.ns - 1, Math.round((q / 6) * (m.ns - 1)));
      if (s > 0) out.push([x, boxH * m.top[s]!, (BOX_D * q) / 6]);
    }
  }
  return out;
}

/**
 * A kamera helye: az a legközelebbi pont, ahonnan minden pont a margókon belül látszik, a szabad helyen középen. Zárt képlet: adott
 * irányból nézve a margók a kamera helyére egyenlőtlenségek, ezért forgatás közben sem ugrik.
 */
export function placeCamera(cam: WaterfallCamera, points: readonly Vec3[], vp: Viewport): Placed {
  const { right, up, fwd } = basis(cam.az, cam.el);
  const scale = vp.h / (2 * Math.tan((FOV * Math.PI) / 360));
  const L = (vp.m.l - vp.w / 2) / scale;
  const R = (vp.w / 2 - vp.m.r) / scale;
  const B = (vp.m.b - vp.h / 2) / scale;
  const T = (vp.h / 2 - vp.m.t) / scale;
  let l = Infinity;
  let r = -Infinity;
  let b = Infinity;
  let t = -Infinity;
  for (const p of points) {
    const x = dot(p, right);
    const y = dot(p, up);
    const z = dot(p, fwd);
    l = Math.min(l, x - L * z);
    r = Math.max(r, x - R * z);
    b = Math.min(b, y - B * z);
    t = Math.max(t, y - T * z);
  }
  const depth = Math.min((l - r) / Math.max(1e-3, R - L), (b - t) / Math.max(1e-3, T - B));
  const x = (l + L * depth + r + R * depth) / 2;
  const y = (b + B * depth + t + T * depth) / 2;
  const mid = dot([BOX_W / 2, 0, BOX_D / 2], fwd);
  const dist = (mid - depth) / cam.zoom;
  const target = mix3(x + cam.px, right, y + cam.py, up, mid, fwd);
  return { vp, az: cam.az, right, up, fwd, target, dist, scale, pos: [target[0] - fwd[0] * dist, target[1] - fwd[1] * dist, target[2] - fwd[2] * dist] };
}

/** A tér egy pontja a képen: vízszintes és függőleges képpont, és a mélység. */
export function project(c: Placed, p: Vec3): [number, number, number] {
  const d: Vec3 = [p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]];
  const z = dot(d, c.fwd);
  const k = c.scale / Math.max(1e-6, z);
  return [c.vp.w / 2 + dot(d, c.right) * k, c.vp.h / 2 - dot(d, c.up) * k, z];
}

/**
 * A felület magassága a kép arányához: alapnézetben az a legnagyobb, amelynél még a szélesség szab határt, így a kép kitölti a
 * helyét. Csak a kép méretétől függ, forgatás közben nem változik.
 */
export function fitHeight(w: number, h: number, m: Pick<WaterfallModel, "top" | "ns">): number {
  const vp = viewportOf(w, h, CAMERA_HOME.az);
  const dist = (boxH: number) => placeCamera(CAMERA_HOME, framePoints(m, boxH), vp).dist;
  const wide = dist(BOX_H_MIN);
  let lo = BOX_H_MIN;
  let hi = BOX_H_MAX;
  if (dist(hi) <= wide * 1.02) return hi;
  for (let i = 0; i < 18; i++) {
    const mid = (lo + hi) / 2;
    if (dist(mid) <= wide * 1.02) lo = mid;
    else hi = mid;
  }
  return lo;
}

/** Közelítés a mutató felé: a mutató alatti pont (a nézett síkban) a helyén marad. `dx`, `dy`: képpont a kép közepétől. */
export function zoomAt(cam: WaterfallCamera, placed: Placed, factor: number, dx: number, dy: number): WaterfallCamera {
  const zoom = clamp(cam.zoom * factor, ...CAMERA_LIMITS.zoom);
  const unit = placed.dist / placed.scale;
  const keep = unit * (1 - cam.zoom / zoom);
  return clampCamera({ ...cam, zoom, px: cam.px + dx * keep, py: cam.py - dy * keep });
}

/** Az eltolás egysége: ennyit mozdul a nézett pont egy képpontra. */
export const panUnit = (placed: Placed) => placed.dist / placed.scale;

// ---------------------------------------------------------------- kijelölés

/** A mutató alatti hely a felületen (`u` frekvencia, `v` idő; 0–1), vagy `null`, ha ott nincs felület. */
export function pick(m: WaterfallModel, c: Placed, boxH: number, px: number, py: number): { u: number; v: number } | null {
  const sx = (px - c.vp.w / 2) / c.scale;
  const sy = (c.vp.h / 2 - py) / c.scale;
  const d = mix3(sx, c.right, sy, c.up, 1, c.fwd);
  // A sugár szakasza a dobozban
  let a = 0;
  let b = Infinity;
  for (const [i, lo, hi] of [
    [0, 0, BOX_W],
    [1, 0, boxH],
    [2, 0, BOX_D],
  ] as const) {
    if (Math.abs(d[i]) < 1e-9) {
      if (c.pos[i] < lo || c.pos[i] > hi) return null;
      continue;
    }
    const p = (lo - c.pos[i]) / d[i];
    const q = (hi - c.pos[i]) / d[i];
    a = Math.max(a, Math.min(p, q));
    b = Math.min(b, Math.max(p, q));
  }
  if (!(b > a)) return null;
  const at = (s: number) => {
    const u = clamp((c.pos[0] + d[0] * s) / BOX_W, 0, 1);
    const v = clamp((c.pos[2] + d[2] * s) / BOX_D, 0, 1);
    return { u, v, over: c.pos[1] + d[1] * s - boxH * heightAt(m, u, v) };
  };
  const STEPS = 400;
  let prev = a;
  for (let i = 0; i <= STEPS; i++) {
    const s = a + ((b - a) * i) / STEPS;
    if (at(s).over <= 0) {
      let lo = prev;
      let hi = s;
      for (let k = 0; k < 14; k++) {
        const mid = (lo + hi) / 2;
        if (at(mid).over <= 0) hi = mid;
        else lo = mid;
      }
      const { u, v } = at(hi);
      return { u, v };
    }
    prev = s;
  }
  return null;
}

// ---------------------------------------------------------------- szeletek sűrűsége

/** Az élek ritkítási szintje: 0 = mindig látszik, 1–3 = csak ha elég hely van (minden 4., 2., illetve minden szelet). Elölről számol. */
export function lineLevel(s: number, ns: number): 0 | 1 | 2 | 3 {
  const j = ns - 1 - s;
  return j % 8 === 0 ? 0 : j % 4 === 0 ? 1 : j % 2 === 0 ? 2 : 3;
}

/** Két szomszédos szelet távolsága a képen (képpont), a padló közepén. */
export function slicePitch(m: Pick<WaterfallModel, "ns">, c: Placed): number {
  const [ax, ay] = project(c, [BOX_W / 2, 0, 0]);
  const [bx, by] = project(c, [BOX_W / 2, 0, BOX_D]);
  return Math.hypot(bx - ax, by - ay) / Math.max(1, m.ns - 1);
}

/** A négy szint átlátszósága: a ritkítás átúszik, nem ugrik, ezért forgatáskor és közelítéskor nem villan. */
export function levelAlphas(pitch: number, minPx: number): [number, number, number, number] {
  const on = (stride: number) => {
    const u = clamp((pitch * stride - minPx * 0.85) / (minPx * 0.3), 0, 1);
    return u * u * (3 - 2 * u);
  };
  return [1, on(4), on(2), on(1)];
}

// ---------------------------------------------------------------- feliratok

export interface WaterfallLabel {
  text: string;
  x: number;
  y: number;
  align: "left" | "center" | "right";
  strong: boolean;
  /** A megnevezett pont (gerinc vége, kurzor). */
  dot?: [number, number];
}

export const FREQ_MARKS = [10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] as const;

/** Kerek osztások a tartományban; legfeljebb kb. `target` darab, a két vége akkor is látszik, ha nem kerek. */
export function axisSteps(lo: number, hi: number, target: number): number[] {
  const raw = (hi - lo) / target;
  const mag = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 5, 10].map((k) => k * mag).find((s) => s >= raw)!;
  const out: number[] = [];
  for (let v = Math.ceil(lo / step - 1e-9) * step; v <= hi + 1e-9 * step; v += step) out.push(Math.abs(v) < 1e-9 ? 0 : v);
  return out;
}

/** Frekvenciaosztások: a szokásos értékek, szűk tartományban sűrűbben. */
export function freqMarks(x: Range2): number[] {
  const std = FREQ_MARKS.filter((f) => f >= x[0] * 0.999 && f <= x[1] * 1.001);
  return std.length >= 3 ? std : axisSteps(x[0], x[1], 5);
}

export function freqMarkText(f: number, first: boolean, last: boolean): string {
  const v = f >= 1000 ? `${Math.round(f / 100) / 10}${last ? " kHz" : "k"}` : `${Math.round(f * 10) / 10}${first || last ? " Hz" : ""}`;
  return v;
}

/** A szint és az idő osztásai: a szint a tetőtől lefelé, a küszöb maga nem kap feliratot (ott már az idő tengelye fut). */
export const levelMarks = (y: Range2) => axisSteps(y[0], y[1], 5).filter((v) => v > y[0] + (y[1] - y[0]) * 0.06);
export const timeMarks = (t: Range2) => {
  const span = t[1] - t[0];
  const step = [10, 20, 30, 60, 100, 150, 200, 250].find((s) => span / s <= 5.01) ?? span / 5;
  const out: number[] = [];
  for (let v = Math.ceil(t[0] / step - 1e-9) * step; v <= t[1] + 1e-6; v += step) out.push(v);
  return out;
};

export interface LabelInput {
  model: WaterfallModel;
  placed: Placed;
  boxH: number;
  ridges: ReadonlyArray<WaterfallRidge & { text: string }>;
  /** A frekvenciasávok neve (a hátsó fal fölé kerül, ha kifér). */
  bands?: ReadonlyArray<{ lo: number; hi: number; text: string }>;
  /** A kurzor helye és szövege; ha van, a gerincek felirata elmarad. */
  cursor: { u: number; v: number; h: number; text: string } | null;
  measure: (text: string, strong: boolean) => number;
}

/**
 * A felület oldalfala a feliratok felőli szélen, szeletenként: a képernyőn egy függőleges szakasz a padlótól a felület
 * magasságáig (`top` < `bottom`, képpont). A távlat miatt a teteje kijjebb állhat, mint az alja. Ahol a szél a küszöb alatt
 * van, ott nincs fal.
 */
export interface FlankColumn {
  v: number;
  top: number;
  bottom: number;
  xTop: number;
  xBottom: number;
}
/** Az oszlop vízszintes helye a képernyő `y` magasságában (a két végén túl a vége). */
export function flankX(c: FlankColumn, y: number): number {
  const span = c.bottom - c.top;
  const k = span > 1e-9 ? clamp((y - c.top) / span, 0, 1) : 1;
  return c.xTop + (c.xBottom - c.xTop) * k;
}
export function flankColumns(m: WaterfallModel, placed: Placed, boxH: number, right: boolean): FlankColumn[] {
  const out: FlankColumn[] = [];
  const col = right ? m.nc - 1 : 0;
  for (let s = 0; s < m.ns; s++) {
    const hgt = m.h[s * m.nc + col]!;
    if (!(hgt > 0)) continue;
    const v = timeU(m, m.t[s]!);
    if (v < 0 || v > 1) continue;
    const x = right ? BOX_W : 0;
    const a = project(placed, [x, 0, BOX_D * v]);
    const b = project(placed, [x, boxH * Math.min(1, hgt), BOX_D * v]);
    const up = b[1] <= a[1];
    out.push({ v, top: up ? b[1] : a[1], bottom: up ? a[1] : b[1], xTop: up ? b[0] : a[0], xBottom: up ? a[0] : b[0] });
  }
  return out;
}

/**
 * A feliratok helye. Előbb a tengelyek vége, utána a köztük lévők; ami másra csúszna vagy kilógna, kimarad. A gerincek felirata
 * nem maradhat ki: az addig megy fölfelé, amíg szabad helyet nem talál.
 */
export function layoutLabels(i: LabelInput): WaterfallLabel[] {
  const { model: m, placed, boxH, measure } = i;
  const { w, h } = placed.vp;
  const H = 13;
  const out: WaterfallLabel[] = [];
  const taken: Array<[number, number, number]> = [];
  const box = (x: number, tw: number, align: WaterfallLabel["align"]) => (align === "left" ? x : align === "right" ? x - tw : x - tw / 2);
  const free = (l: number, y: number, tw: number, gap: number) => !taken.some((b) => l < b[0] + b[2] + gap && l + tw + gap > b[0] && Math.abs(y - b[1]) < H);
  const axis = (text: string, x: number, y: number, align: WaterfallLabel["align"]) => {
    const tw = measure(text, false);
    const l = box(x, tw, align);
    if (l < 1 || l + tw > w - 1 || y < 7 || y > h - 6 || !free(l, y, tw, 6)) return false;
    taken.push([l, y, tw]);
    out.push({ text, x, y, align, strong: false });
    return true;
  };

  // A szint és az idő felirata a nézőhöz közelebbi oldalfalon; az idő a padló élére merőlegesen kijjebb
  const right = labelsOnRight(placed.az);
  const xs = right ? BOX_W : 0;
  const side: WaterfallLabel["align"] = right ? "left" : "right";
  const out1 = right ? 1 : -1;
  const [ex0, ey0] = project(placed, [xs, 0, 0]);
  const [ex1, ey1] = project(placed, [xs, 0, BOX_D]);
  const len = Math.max(1, Math.hypot(ex1 - ex0, ey1 - ey0));
  // Kifelé és lefelé mutató merőleges
  const nx = Math.abs(ey1 - ey0) / len;
  const ny = Math.abs(ex1 - ex0) / len;
  type Mark = { rank: number; run: () => void };
  const marks: Mark[] = [];
  // A felület oldalfala (a tartomány szélén mért szint) a közelebbi szeleteknél a feliratok sorába érhet: a felirat kijjebb áll
  const flank = flankColumns(m, placed, boxH, right);
  /** A felirat belső széle (`x`), ha a `afterV`-nél közelebbi oszlopok egyike sem érhet hozzá: addig megy kifelé, amíg szabad. */
  const dodge = (x: number, y: number, tw: number, afterV: number) => {
    let at = x;
    for (let pass = 0; pass < flank.length; pass++) {
      let far = -Infinity;
      for (const c of flank) {
        if (c.v <= afterV || y < c.top - H / 2 || y > c.bottom + H / 2) continue;
        // az oszlop a felirat sorának két szélén: a kijjebb eső számít
        const cx = Math.max(out1 * flankX(c, y - H / 2), out1 * flankX(c, y + H / 2));
        if (cx > out1 * at - 7 && cx < out1 * at + tw + 7) far = Math.max(far, cx);
      }
      if (far === -Infinity) break;
      at = out1 * (far + 7);
    }
    return at;
  };
  const times = timeMarks(m.win.t);
  times.forEach((ms, k) => {
    const v = timeU(m, ms);
    const p = project(placed, [xs, 0, BOX_D * v]);
    const text = `${Math.round(ms)}${k === 0 || k === times.length - 1 ? " ms" : ""}`;
    // Csak a felirat előtt (a nézőhöz közelebb) álló oszlopok számítanak: a saját szelete a padló élénél kezdődik
    const x0 = p[0] + out1 * (4 + 7 * nx);
    const y = p[1] + 6 * ny;
    const x = dodge(x0, y, measure(text, false), v + 1e-6);
    // Ha kijjebb már nem fér a képre, marad a padló élénél (a körvonala így is olvashatóvá teszi)
    marks.push({ rank: k === times.length - 1 ? 0 : k === 0 ? 2 : 4, run: () => axis(text, x, y, side) || (x !== x0 && axis(text, x0, y, side)) });
  });
  const levels = levelMarks(m.win.y).map((db, k, all) => {
    const p = project(placed, [xs, boxH * ((db - m.win.y[0]) / (m.win.y[1] - m.win.y[0])), 0]);
    const last = k === all.length - 1;
    const text = `${Math.round(db * 10) / 10}`.replace("-", "−") + (last ? " dB" : "");
    return { p, last, first: k === 0, text, tw: measure(text, false) };
  });
  // A szintek egy oszlopban maradnak: mind annyival áll kijjebb, amennyi a leginkább takartnak kell (amíg kifér a képre)
  const room = Math.min(...levels.map((l) => (right ? w - 2 - l.tw - (l.p[0] + 8) : l.p[0] - 8 - l.tw - 2)));
  let need = 0;
  for (let pass = 0; pass < 8; pass++) {
    const next = Math.max(0, ...levels.map((l) => out1 * (dodge(l.p[0] + out1 * (8 + need), l.p[1], l.tw, -1) - (l.p[0] + out1 * 8))));
    if (next <= need + 1e-6) break;
    need = next;
  }
  const shift = clamp(need, 0, Math.max(0, room));
  for (const l of levels) marks.push({ rank: l.last ? 0 : l.first ? 3 : 5, run: () => axis(l.text, l.p[0] + out1 * (8 + shift), l.p[1], side) });
  const freqs = freqMarks(m.win.x);
  freqs.forEach((f, k) => {
    const p = project(placed, [BOX_W * freqU(m, f), 0, BOX_D]);
    const first = k === 0;
    const last = k === freqs.length - 1;
    marks.push({ rank: first || last ? 1 : 4, run: () => axis(freqMarkText(f, first, last), p[0], p[1] + 17, "center") });
  });
  for (const b of i.bands ?? []) {
    const p0 = project(placed, [BOX_W * freqU(m, b.lo), boxH, 0]);
    const p1 = project(placed, [BOX_W * freqU(m, b.hi), boxH, 0]);
    if (Math.abs(p1[0] - p0[0]) < measure(b.text, false) + 8) continue;
    marks.push({ rank: 6, run: () => axis(b.text, (p0[0] + p1[0]) / 2, (p0[1] + p1[1]) / 2 - 9, "center") });
  }
  marks.sort((a, b) => a.rank - b.rank).forEach((k) => k.run());

  const strongBoxes: Array<[number, number, number]> = [];
  const named = (text: string, x: number, y: number) => {
    const tw = measure(text, true);
    const flip = x + 10 + tw > w - 4;
    const align: WaterfallLabel["align"] = flip ? "right" : "left";
    const lx = x + (flip ? -10 : 10);
    const l = box(lx, tw, align);
    const start = Math.max(10, y - 13);
    // Fölfelé, amíg minden mellett elfér; ha így nem megy, a tengely halk számai adnak helyet, a megnevezett hangok nem
    const spots = Array.from({ length: Math.floor((h - 20) / 3) }, (_, q) => (q * 3 <= start - 10 ? start - q * 3 : start + (q - Math.floor((start - 10) / 3)) * 3)).filter((v) => v >= 10 && v <= h - 8);
    const clear = (v: number, boxes: ReadonlyArray<readonly [number, number, number]>) => !boxes.some((b) => l < b[0] + b[2] + 5 && l + tw + 5 > b[0] && Math.abs(v - b[1]) < H);
    const ly = spots.slice(0, 15).find((v) => clear(v, taken)) ?? spots.find((v) => clear(v, strongBoxes)) ?? start;
    for (let q = out.length - 1; q >= 0; q--) {
      const o = out[q]!;
      if (o.strong) continue;
      const ow = measure(o.text, false);
      if (!clear(ly, [[box(o.x, ow, o.align), o.y, ow]])) out.splice(q, 1);
    }
    taken.push([l, ly, tw]);
    strongBoxes.push([l, ly, tw]);
    out.push({ text, x: lx, y: ly, align, strong: true, dot: [x, y] });
  };
  if (i.cursor) {
    const p = project(placed, [BOX_W * i.cursor.u, boxH * Math.max(0, i.cursor.h), BOX_D * i.cursor.v]);
    named(i.cursor.text, p[0], p[1]);
    return out;
  }
  // Jobbról balra: a bal oldali kerül följebb, így nem fut rá a szomszéd gerincére
  [...i.ridges]
    .sort((a, b) => b.hz - a.hz)
    .forEach((r) => {
      const s = ridgeEnd(m, r.hz);
      if (s < 0) return;
      const u = freqU(m, r.hz);
      const v = timeU(m, m.t[s]!);
      const p = project(placed, [BOX_W * u, boxH * Math.max(0, heightAt(m, u, v)), BOX_D * v]);
      if (p[0] < 0 || p[0] > w || p[1] < 0 || p[1] > h) return;
      named(r.text, p[0], p[1]);
    });
  return out;
}
