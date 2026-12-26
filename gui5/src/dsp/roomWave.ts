/**
 * Szobarajz: mélyhang tetszőleges alakú szobában, időben léptetett hullámszámítással.
 *
 *   ∂²p/∂t² + 2δ·∂p/∂t = c²·∇²p + c²·q(t)·δ(r − forrás),   merev falak,   δ = 6,91 / T60
 *
 * A teret téglatest cellák töltik ki. A fal és a ferde mennyezet által elvágott cella a valódi térfogatával és a nyitott
 * lapjainak valódi arányával számol, ezért a ferde sík nem lépcső. A rács az alaprajz befoglaló méretéhez igazodik,
 * így téglalap alakú szobánál a falak pontosan a cellák határán vannak.
 *
 * - Ugyanaz a modell és ugyanaz a 0 dB, mint a `roomModes.ts`-ben (egy hangfal 1 m-re, visszaverődés nélkül).
 * - A hang útja oda és vissza ugyanaz: a hallgató helyéről indítva egyetlen futás adja a bal és a jobb hangfal görbéjét.
 * - Csak a megadott helyekkel számol. Helyet nem keres és nem javasol.
 */
import { BASS_F_MAX, DEFAULT_T60, SPEED_OF_SOUND, type RoomPoint, type RoomResponse } from "@/dsp/roomModes";
import { ceilingOf, insidePlan, planOutline, shapeBounds, type RoomCorner, type RoomShape } from "@/dsp/roomShape";
import { speedRatio } from "@/dsp/roomTemperature";

/** Elvágott celláknál ennyi részre osztjuk a cellát laponként a térfogat és a nyitott lapok méréséhez. */
const SUB = 6;

export interface WaveGrid {
  nx: number;
  ny: number;
  nz: number;
  /** A cellák mérete és a rács kezdőpontja (m). */
  dx: number;
  dy: number;
  dz: number;
  x0: number;
  y0: number;
  /** Időlépés (s): a stabilitás határa. */
  dt: number;
  /** Cellánként hat csatolás: x−, x+, y−, y+, z−, z+ (0 = zárt lap). */
  coef: Float32Array;
  /** A cella levegőjének térfogata (m³); 0 = fal. */
  volume: Float32Array;
  /** Cellánként a nyílások miatti veszteség egy lépésben (0 = nincs nyílás). */
  loss: Float32Array;
  airCells: number;
}

/** A rács egy oldala: a leghosszabb cellaél nem haladja meg a `step`-et. */
export function buildWaveGrid(shape: RoomShape, step: number): WaveGrid {
  const outline = planOutline(shape);
  const b = shapeBounds(outline);
  const count = (size: number) => Math.max(2, Math.ceil(size / step - 1e-9));
  const nx = count(b.x1 - b.x0);
  const ny = count(b.y1 - b.y0);
  const nz = count(shape.height);
  const dx = (b.x1 - b.x0) / nx;
  const dy = (b.y1 - b.y0) / ny;
  const dz = shape.height / nz;
  const dt = 1 / (SPEED_OF_SOUND * Math.sqrt(1 / (dx * dx) + 1 / (dy * dy) + 1 / (dz * dz)));
  const k = [dx, dy, dz].map((d) => ((SPEED_OF_SOUND * dt) / d) ** 2) as [number, number, number];
  const ceiling = ceilingOf(shape);
  const inside = (x: number, y: number) => insidePlan(outline, x, y);

  // Oszloponként a mennyezet magassága a mintapontokban (−1: az alaprajzon kívül)
  const heights = (points: ReadonlyArray<readonly [number, number]>) =>
    points.map(([x, y]) => (inside(x, y) ? ceiling(x, y) : -1));
  const share = (h: readonly number[], z0: number, z1: number) => {
    let s = 0;
    for (const v of h) if (v > z0) s += Math.min(1, (v - z0) / (z1 - z0));
    return s / h.length;
  };
  const sub = Array.from({ length: SUB }, (_, i) => (i + 0.5) / SUB);
  const eps = 1e-6;

  const column: number[][] = [];
  for (let j = 0; j < ny; j++) {
    for (let i = 0; i < nx; i++) {
      column.push(heights(sub.flatMap((v) => sub.map((u) => [b.x0 + (i + u) * dx, b.y0 + (j + v) * dy] as const))));
    }
  }
  // Függőleges lapok: csak ott nyitott, ahol mindkét oldala a szobán belül van
  const faceX: number[][] = [];
  for (let j = 0; j < ny; j++) {
    for (let i = 0; i <= nx; i++) {
      const x = b.x0 + i * dx;
      faceX.push(
        sub.map((v) => {
          const y = b.y0 + (j + v) * dy;
          if (!inside(x - eps, y) || !inside(x + eps, y)) return -1;
          return Math.min(ceiling(x - eps, y), ceiling(x + eps, y));
        })
      );
    }
  }
  const faceY: number[][] = [];
  for (let j = 0; j <= ny; j++) {
    for (let i = 0; i < nx; i++) {
      const y = b.y0 + j * dy;
      faceY.push(
        sub.map((u) => {
          const x = b.x0 + (i + u) * dx;
          if (!inside(x, y - eps) || !inside(x, y + eps)) return -1;
          return Math.min(ceiling(x, y - eps), ceiling(x, y + eps));
        })
      );
    }
  }

  const cells = nx * ny * nz;
  const coef = new Float32Array(cells * 6);
  const volume = new Float32Array(cells);
  let airCells = 0;
  for (let kz = 0; kz < nz; kz++) {
    const z0 = kz * dz;
    const z1 = z0 + dz;
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        const col = column[j * nx + i]!;
        const fill = share(col, z0, z1);
        if (fill <= 0) continue;
        const open = (z: number) => col.reduce((s, h) => s + (h > z + eps ? 1 : 0), 0) / col.length;
        const a = [
          k[0] * share(faceX[j * (nx + 1) + i]!, z0, z1),
          k[0] * share(faceX[j * (nx + 1) + i + 1]!, z0, z1),
          k[1] * share(faceY[j * nx + i]!, z0, z1),
          k[1] * share(faceY[(j + 1) * nx + i]!, z0, z1),
          kz > 0 ? k[2] * open(z0) : 0,
          kz < nz - 1 ? k[2] * open(z1) : 0,
        ];
        const sum = a.reduce((s, v) => s + v, 0);
        if (sum <= 1e-9) continue; // elszigetelt morzsa a sarokban
        // Nagyon kicsi cella a megengedettnél gyorsabban lengene: a térfogata legalább ekkora
        const f = Math.max(fill, sum / 2);
        const c = (kz * ny + j) * nx + i;
        for (let q = 0; q < 6; q++) coef[c * 6 + q] = a[q]! / f;
        volume[c] = f * dx * dy * dz;
        airCells++;
      }
    }
  }
  // A mintavétel szélén egy lap nyitottnak látszhat egy falba eső cella felé is: ott zárt
  const off = [-1, 1, -nx, nx, -nx * ny, nx * ny];
  for (let c = 0; c < cells; c++) {
    for (let q = 0; q < 6; q++) {
      if (coef[c * 6 + q]! > 0 && !(volume[c + off[q]!]! > 0)) coef[c * 6 + q] = 0;
    }
  }
  const grid: WaveGrid = { nx, ny, nz, dx, dy, dz, x0: b.x0, y0: b.y0, dt, coef, volume, loss: new Float32Array(cells), airCells };
  openWalls(shape, grid, outline);
  return grid;
}

/**
 * Az átjárók: a felületük illesztett impedanciájú (∂p/∂n = −jk·p), a hang kimegy, és nem jön vissza, ugyanúgy, mint a
 * téglalap szobánál (`roomOpening.ts`). A nyílás apró darabjai ahhoz a cellához tartoznak, amelyik előttük van:
 * veszteség = c·dt·A / 2V. Az ablak zárt felületnek számít.
 */
function openWalls(shape: RoomShape, g: WaveGrid, outline: readonly RoomCorner[]): void {
  const small = Math.min(g.dx, g.dy, g.dz) / 4;
  const c = shape.corners;
  for (const o of shape.openings ?? []) {
    if (o.window) continue;
    const a = c[o.wall]!;
    const b = c[(o.wall + 1) % c.length]!;
    const len = Math.hypot(b.x - a.x, b.y - a.y);
    const ux = (b.x - a.x) / len;
    const uy = (b.y - a.y) / len;
    const mid = o.start + o.width / 2;
    const s = insidePlan(outline, a.x + ux * mid - uy * 1e-3, a.y + uy * mid + ux * 1e-3) ? 1 : -1;
    const nu = Math.ceil(o.width / small);
    const nv = Math.ceil(o.height / small);
    const area = (o.width * o.height) / (nu * nv);
    for (let j = 0; j < nv; j++) {
      const k = Math.min(g.nz - 1, Math.floor((o.sill + ((j + 0.5) * o.height) / nv) / g.dz));
      for (let i = 0; i < nu; i++) {
        const u = o.start + ((i + 0.5) * o.width) / nu;
        // Befelé lépve az első levegős cella
        for (let q = 0; q < 12; q++) {
          const x = a.x + ux * u - uy * s * small * (q + 0.5);
          const y = a.y + uy * u + ux * s * small * (q + 0.5);
          const ix = Math.floor((x - g.x0) / g.dx);
          const iy = Math.floor((y - g.y0) / g.dy);
          if (ix < 0 || iy < 0 || ix >= g.nx || iy >= g.ny) continue;
          const cell = (k * g.ny + iy) * g.nx + ix;
          if (!(g.volume[cell]! > 0)) continue;
          g.loss[cell]! += (SPEED_OF_SOUND * g.dt * area) / (2 * g.volume[cell]!);
          break;
        }
      }
    }
  }
}

/** Rácsméret (m): `fMax`-on legalább `perWave` cella hullámhosszonként. */
export const waveStep = (fMax: number, perWave = 12): number => SPEED_OF_SOUND / fMax / perWave;

export interface CellWeight {
  cell: number;
  weight: number;
}

/** Egy pont a nyolc környező cella közé osztva; falba eső cella nélkül, 1-re kiegészítve. */
export function pointWeights(g: WaveGrid, p: RoomPoint): CellWeight[] {
  const axis = (v: number, d: number, n: number): Array<[number, number]> => {
    const t = Math.max(0, Math.min(n - 1, v / d - 0.5));
    const i = Math.min(n - 2, Math.floor(t));
    return [
      [i, 1 - (t - i)],
      [i + 1, t - i],
    ];
  };
  const out: CellWeight[] = [];
  for (const [i, wx] of axis(p.x - g.x0, g.dx, g.nx)) {
    for (const [j, wy] of axis(p.y - g.y0, g.dy, g.ny)) {
      for (const [k, wz] of axis(p.z, g.dz, g.nz)) {
        const cell = (k * g.ny + j) * g.nx + i;
        const weight = wx * wy * wz;
        if (weight > 1e-9 && g.volume[cell]! > 0) out.push({ cell, weight });
      }
    }
  }
  const sum = out.reduce((s, w) => s + w.weight, 0);
  return out.map((w) => ({ cell: w.cell, weight: w.weight / sum }));
}

export interface WaveRun {
  grid: WaveGrid;
  t60: number;
  steps: number;
  /** A forrás jele lépésenként (egy Gauss-görbe deriváltja: egyenáram nélkül, a mélyhangban erős). */
  signal: Float32Array;
}

/** A futás hossza és a forrás jele. A hang a végére kb. 54 dB-t csökken, a levágás így nem látszik. */
export function planRun(grid: WaveGrid, t60: number, fMax: number): WaveRun {
  const sigma = 0.27 / fMax;
  const t0 = 5 * sigma;
  const steps = Math.ceil((t0 * 2 + 0.9 * t60) / grid.dt);
  const signal = new Float32Array(steps);
  for (let n = 0; n < steps; n++) {
    const u = (n * grid.dt - t0) / sigma;
    signal[n] = u * Math.exp(-0.5 * u * u);
  }
  return { grid, t60, steps, signal };
}

/** A léptetés csillapító szorzói. */
export function damping(run: WaveRun): { a: number; b: number } {
  const d = ((3 * Math.LN10) / run.t60) * run.grid.dt;
  return { a: 1 / (1 + d), b: 1 - d };
}

/** Lépésenkénti bemenet egy cellába: c²·dt²·q / V, a pont súlyával. */
export const sourceGain = (g: WaveGrid, w: CellWeight): number => (w.weight * (SPEED_OF_SOUND * g.dt) ** 2) / g.volume[w.cell]!;

/** A processzoros léptetés. Eredmény: mintavételi pontonként a nyomás minden lépésben. */
export function runWaveCpu(run: WaveRun, source: readonly CellWeight[], probes: ReadonlyArray<readonly CellWeight[]>): Float32Array[] {
  const g = run.grid;
  const { nx, ny } = g;
  const cells = g.volume.length;
  // Csak a levegős cellák, egymás után: a szomszéd sorszáma és a csatolása
  const index = new Int32Array(cells).fill(-1);
  const list = new Int32Array(g.airCells);
  for (let c = 0, q = 0; c < cells; c++) {
    if (g.volume[c]! > 0) {
      index[c] = q;
      list[q++] = c;
    }
  }
  const n = list.length;
  const near = new Int32Array(n * 6);
  const coef = new Float32Array(n * 6);
  const self = new Float32Array(n);
  const off = [-1, 1, -nx, nx, -nx * ny, nx * ny];
  for (let q = 0; q < n; q++) {
    const c = list[q]!;
    let sum = 0;
    for (let f = 0; f < 6; f++) {
      const k = g.coef[c * 6 + f]!;
      const o = k > 0 ? index[c + off[f]!]! : -1;
      near[q * 6 + f] = o < 0 ? q : o;
      coef[q * 6 + f] = o < 0 ? 0 : k;
      sum += o < 0 ? 0 : k;
    }
    self[q] = 2 - sum;
  }
  const src = source.map((w) => ({ q: index[w.cell]!, gain: sourceGain(g, w) }));
  const mic = probes.map((p) => p.map((w) => ({ q: index[w.cell]!, weight: w.weight })));
  const out = probes.map(() => new Float32Array(run.steps));
  const { a, b } = damping(run);
  // Ahol nyílás van, ott a cella saját vesztesége is hozzáadódik
  const gain = Float32Array.from(list, (c) => 1 / (1 / a + g.loss[c]!));
  const keep = Float32Array.from(list, (c) => b - g.loss[c]!);
  let now = new Float32Array(n);
  let old = new Float32Array(n);
  for (let s = 0; s < run.steps; s++) {
    for (let q = 0, e = 0; q < n; q++, e += 6) {
      old[q] =
        gain[q]! *
        (self[q]! * now[q]! +
          coef[e]! * now[near[e]!]! +
          coef[e + 1]! * now[near[e + 1]!]! +
          coef[e + 2]! * now[near[e + 2]!]! +
          coef[e + 3]! * now[near[e + 3]!]! +
          coef[e + 4]! * now[near[e + 4]!]! +
          coef[e + 5]! * now[near[e + 5]!]! -
          keep[q]! * old[q]!);
    }
    const x = run.signal[s]!;
    for (const w of src) old[w.q] = old[w.q]! + gain[w.q]! * w.gain * x;
    const t = now;
    now = old;
    old = t;
    for (let m = 0; m < mic.length; m++) {
      let v = 0;
      for (const w of mic[m]!) v += w.weight * now[w.q]!;
      out[m]![s] = v;
    }
  }
  return out;
}

/** Komplex átvitel a megadott frekvenciákon; 1 = egy hangfal 1 m-re, szabad térben. */
export function transferAt(run: WaveRun, trace: Float32Array, freqs: ArrayLike<number>): { re: Float64Array; im: Float64Array } {
  const re = new Float64Array(freqs.length);
  const im = new Float64Array(freqs.length);
  const dt = run.grid.dt;
  for (let i = 0; i < freqs.length; i++) {
    const w = 2 * Math.PI * freqs[i]! * dt;
    // A minta az n+1. időponthoz tartozik, a forrás az n.-hez
    const c1 = Math.cos(w);
    const s1 = Math.sin(w);
    let c = 1;
    let s = 0;
    let pr = 0;
    let pi = 0;
    let qr = 0;
    let qi = 0;
    for (let n = 0; n < trace.length; n++) {
      const x = run.signal[n]!;
      qr += x * c;
      qi -= x * s;
      const cn = c * c1 - s * s1;
      s = s * c1 + c * s1;
      c = cn;
      const p = trace[n]!;
      pr += p * c;
      pi -= p * s;
    }
    const m = (4 * Math.PI) / (qr * qr + qi * qi);
    re[i] = (pr * qr + pi * qi) * m;
    im[i] = (pi * qr - pr * qi) * m;
  }
  return { re, im };
}

export interface ShapeLayout {
  shape: RoomShape;
  left: RoomPoint;
  right: RoomPoint;
  listener: RoomPoint;
}

/** A hullámot léptető egység: processzor vagy videokártya. */
export type WaveBackend = (
  run: WaveRun,
  source: readonly CellWeight[],
  probes: ReadonlyArray<readonly CellWeight[]>
) => Float32Array[] | Promise<Float32Array[]>;

/** A bal és a jobb hangfal válasza a hallgatónál, a megadott frekvenciákon. A bemenetet előtte ellenőrizni kell. */
export async function solveShape(
  layout: ShapeLayout,
  freqs: Float64Array,
  opts: { t60?: number; step?: number; backend?: WaveBackend } = {}
): Promise<RoomResponse> {
  const t60 = opts.t60 ?? DEFAULT_T60;
  const grid = buildWaveGrid(layout.shape, opts.step ?? waveStep(BASS_F_MAX));
  const run = planRun(grid, t60, BASS_F_MAX);
  const at = (p: RoomPoint) => pointWeights(grid, p);
  const [l, r] = await (opts.backend ?? runWaveCpu)(run, at(layout.listener), [at(layout.left), at(layout.right)]);
  return { freqs, left: transferAt(run, l!, freqs), right: transferAt(run, r!, freqs) };
}

/**
 * Ugyanaz más hőmérsékleten. Ha a hang r-szer gyorsabb, a szoba f frekvencián pontosan úgy viselkedik, mint az
 * alapsebességnél f / r-en, r-szer hosszabb lecsengéssel; ezért elég a frekvenciákat átszámítani.
 */
export async function solveAt(layout: ShapeLayout, freqs: Float64Array, celsius: number, opts: { t60?: number; step?: number; backend?: WaveBackend } = {}): Promise<RoomResponse> {
  const r = speedRatio(celsius);
  const res = await solveShape(layout, freqs.map((f) => f / r), { ...opts, t60: (opts.t60 ?? DEFAULT_T60) * r });
  return { ...res, freqs };
}
