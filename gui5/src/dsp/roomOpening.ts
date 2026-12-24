/**
 * Szobarajz: nyílás a falon (például ajtó nélküli átjáró), ahol a hang kimegy, és nem jön vissza.
 *
 * A nyílás felülete illesztett impedanciájú fal: ∂p/∂n = −jk·p. A merev szoba megoldásához (p₀, `rigidResponse`) a
 * nyílás hatása így adódik hozzá, a merev szoba G Green-függvényével:
 *
 *   p(r) = p₀(r) − jk ∫_nyílás G(r, r')·p(r') dS'
 *
 * A nyílás nyomását néhány koszinusz-függvény összege írja le; az együtthatókra frekvenciánként egy kis egyenletrendszer
 * adódik. G a falra merőleges irányban zárt alakú, a fal síkjában módusösszeg. Az egyenletrendszer csak a szobától és a
 * nyílásoktól függ, ezért a hangfal és a hallgató mozgatásakor nem kell újraszámolni.
 *
 * A modell szerint a nyíláson túlról semmi nem verődik vissza. Egy valódi szomszéd helyiség a legmélyebb hangokból
 * visszaadhat valamennyit.
 */
import {
  DEFAULT_T60,
  rigidResponse,
  SPEED_OF_SOUND,
  SYMMETRY_TOLERANCE,
  toBassCurves,
  validateLayout,
  type BassCurves,
  type RoomIssue,
  type RoomLayout,
  type RoomPoint,
  type RoomSize,
} from "@/dsp/roomModes";

export type RoomWall = "left" | "right" | "front" | "back";

/** Padlótól induló, téglalap alakú nyílás. A `start` a bal és a jobb falon az elülső faltól, a másik kettőn a bal faltól mért. */
export interface RoomOpening {
  wall: RoomWall;
  start: number;
  width: number;
  height: number;
}

export const MAX_OPENINGS = 2;
export const OPENING_MIN = { width: 0.3, height: 0.3 } as const;

export type OpeningIssue = { code: "openingOutside"; index: number } | { code: "openingOverlap" };
export type RoomCurvesResult = { ok: true; curves: BassCurves } | { ok: false; issues: Array<RoomIssue | OpeningIssue> };

/** A fal hossza (m). */
export const wallLength = (room: RoomSize, wall: RoomWall) =>
  wall === "left" || wall === "right" ? room.depth : room.width;

export function validateOpenings(room: RoomSize, openings: readonly RoomOpening[]): OpeningIssue[] {
  const eps = 1e-9;
  const issues: OpeningIssue[] = [];
  openings.forEach((o, index) => {
    const ok =
      [o.start, o.width, o.height].every(Number.isFinite) &&
      o.start >= -eps &&
      o.width >= OPENING_MIN.width - eps &&
      o.start + o.width <= wallLength(room, o.wall) + eps &&
      o.height >= OPENING_MIN.height - eps &&
      o.height <= room.height + eps;
    if (!ok) issues.push({ code: "openingOutside", index });
  });
  const overlap = openings.some((a, i) =>
    openings.some(
      (b, j) => j > i && a.wall === b.wall && a.start < b.start + b.width - eps && b.start < a.start + a.width - eps
    )
  );
  if (overlap) issues.push({ code: "openingOverlap" });
  return issues;
}

/** Azok a nyílások, amelyeknek nincs tükörpárjuk a szoba hosszanti középvonalára: ezek miatt a két hangfal mélyhangja eltérhet. */
export function unmirroredOpenings(room: RoomSize, openings: readonly RoomOpening[]): RoomOpening[] {
  const mirror = (o: RoomOpening): RoomOpening =>
    o.wall === "left"
      ? { ...o, wall: "right" }
      : o.wall === "right"
        ? { ...o, wall: "left" }
        : { ...o, start: room.width - o.start - o.width };
  const same = (a: RoomOpening, b: RoomOpening) =>
    a.wall === b.wall &&
    Math.abs(a.start - b.start) <= SYMMETRY_TOLERANCE &&
    Math.abs(a.width - b.width) <= SYMMETRY_TOLERANCE &&
    Math.abs(a.height - b.height) <= SYMMETRY_TOLERANCE;
  return openings.filter((o) => !openings.some((p) => same(mirror(o), p)));
}

/** A fal síkjában eddig a hullámszámig összegzünk (1/m); ennél finomabb részlet a mélyben nem hat. */
const K_MAX = (2 * Math.PI * 1500) / SPEED_OF_SOUND;
/** Ennyivel több koszinusz-függvény, mint amennyi fél hullámhossz a nyílásra fér. */
const EXTRA_BASIS = 3;

/** ∫₀ʷ cos(β·u + φ) du */
function cosIntegral(beta: number, phi: number, w: number): number {
  const h = (beta * w) / 2;
  return w * (Math.abs(h) < 1e-9 ? 1 : Math.sin(h) / h) * Math.cos(h + phi);
}

/** B[n·count + q] = ∫ b_q(t)·cos(nπt/size) dt a [start, start+w] szakaszon; b_q ortonormált koszinusz-függvény. */
function overlaps(size: number, start: number, w: number, modes: number, count: number): Float64Array {
  const out = new Float64Array(modes * count);
  for (let n = 0; n < modes; n++) {
    const K = (n * Math.PI) / size;
    for (let q = 0; q < count; q++) {
      const a = (q * Math.PI) / w;
      const v = (cosIntegral(K - a, K * start, w) + cosIntegral(K + a, K * start, w)) / 2;
      out[n * count + q] = v * Math.sqrt((q === 0 ? 1 : 2) / w);
    }
  }
  return out;
}

/** Egy falpár közös adatai: a falra merőleges hossz és a fal síkjának módusai. */
interface WallAxis {
  normal: number;
  along: number;
  nAlong: number;
  nZ: number;
  kAlong2: Float64Array;
}

interface Patch {
  opening: RoomOpening;
  /** 0: bal–jobb fal (x irányú normális), 1: elülső–hátsó fal. */
  axis: 0 | 1;
  /** A normális irány végén áll (jobb vagy hátsó fal). */
  atEnd: boolean;
  /** A koszinusz-függvények legnagyobb száma vízszintesen és függőlegesen. */
  maxP: number;
  maxQ: number;
  bAlong: Float64Array;
  bZ: Float64Array;
}

/** Egy frekvencia egyenletrendszere. */
interface Factor {
  k: number;
  /** A csillapított hullámszám négyzetének képzetes része: 2δω/c². */
  damp: number;
  p: number[];
  q: number[];
  offset: number[];
  size: number;
  lu: Float64Array;
  pivot: Int32Array;
}

const eps2 = (n: number) => (n === 0 ? 1 : 2);

/** γ = √(kt² − k² + j·damp), pozitív valós résszel. */
function gammaOf(a: number, b: number, out: Float64Array) {
  const m = Math.hypot(a, b);
  const re = Math.sqrt((m + a) / 2);
  // Terjedő módusnál (a < 0) a valós rész kicsi: a másik alak pontosabb.
  if (a >= 0) {
    out[0] = re;
    out[1] = b / (2 * re);
  } else {
    const im = Math.sqrt((m - a) / 2);
    out[0] = b / (2 * im);
    out[1] = im;
  }
}

/** Komplex LU-felbontás részleges főelem-kiválasztással, helyben. `m`: soronként [re, im] párok. */
function luDecompose(m: Float64Array, n: number): Int32Array {
  const pivot = new Int32Array(n);
  for (let c = 0; c < n; c++) {
    let best = c;
    let bestMag = -1;
    for (let r = c; r < n; r++) {
      const i = 2 * (r * n + c);
      const mag = m[i]! * m[i]! + m[i + 1]! * m[i + 1]!;
      if (mag > bestMag) {
        bestMag = mag;
        best = r;
      }
    }
    pivot[c] = best;
    if (best !== c) {
      for (let j = 0; j < 2 * n; j++) {
        const t = m[2 * c * n + j]!;
        m[2 * c * n + j] = m[2 * best * n + j]!;
        m[2 * best * n + j] = t;
      }
    }
    const d = 2 * (c * n + c);
    const inv = 1 / bestMag;
    const ir = m[d]! * inv;
    const ii = -m[d + 1]! * inv;
    for (let r = c + 1; r < n; r++) {
      const i = 2 * (r * n + c);
      const fr = m[i]! * ir - m[i + 1]! * ii;
      const fi = m[i]! * ii + m[i + 1]! * ir;
      m[i] = fr;
      m[i + 1] = fi;
      if (fr === 0 && fi === 0) continue;
      for (let j = c + 1; j < n; j++) {
        const s = 2 * (c * n + j);
        const t = 2 * (r * n + j);
        m[t]! -= fr * m[s]! - fi * m[s + 1]!;
        m[t + 1]! -= fr * m[s + 1]! + fi * m[s]!;
      }
    }
  }
  return pivot;
}

function luSolve(m: Float64Array, pivot: Int32Array, n: number, x: Float64Array) {
  for (let c = 0; c < n; c++) {
    const p = pivot[c]!;
    if (p === c) continue;
    for (let j = 0; j < 2; j++) {
      const t = x[2 * c + j]!;
      x[2 * c + j] = x[2 * p + j]!;
      x[2 * p + j] = t;
    }
  }
  for (let r = 0; r < n; r++) {
    for (let j = 0; j < r; j++) {
      const i = 2 * (r * n + j);
      x[2 * r]! -= m[i]! * x[2 * j]! - m[i + 1]! * x[2 * j + 1]!;
      x[2 * r + 1]! -= m[i]! * x[2 * j + 1]! + m[i + 1]! * x[2 * j]!;
    }
  }
  for (let r = n - 1; r >= 0; r--) {
    for (let j = r + 1; j < n; j++) {
      const i = 2 * (r * n + j);
      x[2 * r]! -= m[i]! * x[2 * j]! - m[i + 1]! * x[2 * j + 1]!;
      x[2 * r + 1]! -= m[i]! * x[2 * j + 1]! + m[i + 1]! * x[2 * j]!;
    }
    const d = 2 * (r * n + r);
    const mag = m[d]! * m[d]! + m[d + 1]! * m[d + 1]!;
    const re = (x[2 * r]! * m[d]! + x[2 * r + 1]! * m[d + 1]!) / mag;
    x[2 * r + 1] = (x[2 * r + 1]! * m[d]! - x[2 * r]! * m[d + 1]!) / mag;
    x[2 * r] = re;
  }
}

/** A nyílások hatása egy adott szobában; a hangfalak és a hallgató helyétől független rész egyszer készül el. */
export class OpeningSolver {
  private readonly axes: readonly [WallAxis, WallAxis];
  private readonly patches: Patch[];
  private readonly factors: Factor[];
  private readonly points = new Map<string, Float64Array[]>();

  constructor(
    private readonly room: RoomSize,
    openings: readonly RoomOpening[],
    t60: number,
    freqs: Float64Array
  ) {
    const axis = (normal: number, along: number): WallAxis => {
      const nAlong = Math.floor((K_MAX * along) / Math.PI) + 1;
      return {
        normal,
        along,
        nAlong,
        nZ: Math.floor((K_MAX * room.height) / Math.PI) + 1,
        kAlong2: Float64Array.from({ length: nAlong }, (_, n) => ((n * Math.PI) / along) ** 2),
      };
    };
    this.axes = [axis(room.width, room.depth), axis(room.depth, room.width)];
    const fMax = freqs[freqs.length - 1]!;
    this.patches = openings.map((opening) => {
      const ax: 0 | 1 = opening.wall === "left" || opening.wall === "right" ? 0 : 1;
      const A = this.axes[ax];
      const maxP = basisCount(opening.width, fMax);
      const maxQ = basisCount(opening.height, fMax);
      return {
        opening,
        axis: ax,
        atEnd: opening.wall === "right" || opening.wall === "back",
        maxP,
        maxQ,
        bAlong: overlaps(A.along, opening.start, opening.width, A.nAlong, maxP),
        bZ: overlaps(room.height, 0, opening.height, A.nZ, maxQ),
      };
    });
    const delta = (3 * Math.LN10) / t60;
    this.factors = Array.from(freqs, (f) => this.factor(f, delta));
  }

  private kz2(nz: number) {
    return ((nz * Math.PI) / this.room.height) ** 2;
  }

  /** Az I + jk·M mátrix felbontva; M a nyílások egymásra hatása a merev szobán át. */
  private factor(f: number, delta: number): Factor {
    const omega = 2 * Math.PI * f;
    const k = omega / SPEED_OF_SOUND;
    const damp = (2 * delta * omega) / SPEED_OF_SOUND ** 2;
    const p = this.patches.map((x) => basisCount(x.opening.width, f));
    const q = this.patches.map((x) => basisCount(x.opening.height, f));
    const offset: number[] = [];
    let size = 0;
    this.patches.forEach((_, i) => {
      offset.push(size);
      size += p[i]! * q[i]!;
    });
    const fac: Factor = { k, damp, p, q, offset, size, lu: new Float64Array(2 * size * size), pivot: new Int32Array(0) };
    for (let a = 0; a < this.patches.length; a++) {
      for (let b = a; b < this.patches.length; b++) this.couple(fac, a, b);
    }
    // M → I + jk·M
    const m = fac.lu;
    for (let i = 0; i < size * size; i++) {
      const re = m[2 * i]!;
      m[2 * i] = -k * m[2 * i + 1]!;
      m[2 * i + 1] = k * re;
    }
    for (let i = 0; i < size; i++) m[2 * (i * size + i)]! += 1;
    fac.pivot = luDecompose(m, size);
    return fac;
  }

  private couple(fac: Factor, ia: number, ib: number) {
    const A = this.patches[ia]!;
    const B = this.patches[ib]!;
    const ax = this.axes[A.axis];
    const pa = fac.p[ia]!;
    const qa = fac.q[ia]!;
    const pb = fac.p[ib]!;
    const qb = fac.q[ib]!;
    const L = ax.normal;
    const sameAxis = A.axis === B.axis;
    // Azonos irányú falak: 0 vagy L távolság. Egymásra merőleges falak: B az A falától mért [d0, d0 + w] szakaszon fut.
    const w = B.opening.width;
    const d0 = A.atEnd ? L - B.opening.start - w : B.opening.start;
    const inner = new Float64Array(2 * pa * pb);
    const g = new Float64Array(2);
    const row = new Float64Array(2 * pb);
    const n = fac.size;
    for (let nz = 0; nz < ax.nZ; nz++) {
      const kz2 = this.kz2(nz);
      inner.fill(0);
      for (let na = 0; na < ax.nAlong; na++) {
        const kt2 = ax.kAlong2[na]! + kz2;
        if (kt2 > K_MAX * K_MAX) break;
        const norm = eps2(na) / ax.along;
        gammaOf(kt2 - fac.k * fac.k, fac.damp, g);
        const gr = g[0]!;
        const gi = g[1]!;
        // 1 / (γ·(1 − e^{−2γL}))
        const e2 = Math.exp(-2 * gr * L);
        const e2r = e2 * Math.cos(2 * gi * L);
        const e2i = -e2 * Math.sin(2 * gi * L);
        const dr = gr * (1 - e2r) + gi * e2i;
        const di = gi * (1 - e2r) - gr * e2i;
        const dm = dr * dr + di * di;
        const cr = (norm * dr) / dm;
        const ci = (-norm * di) / dm;
        if (sameAxis) {
          let hr: number;
          let hi: number;
          if (A.atEnd === B.atEnd) {
            hr = 1 + e2r;
            hi = e2i;
          } else {
            const e1 = 2 * Math.exp(-gr * L);
            hr = e1 * Math.cos(gi * L);
            hi = -e1 * Math.sin(gi * L);
          }
          const tr = cr * hr - ci * hi;
          const ti = cr * hi + ci * hr;
          for (let j = 0; j < pb; j++) {
            const v = B.bAlong[na * B.maxP + j]!;
            row[2 * j] = tr * v;
            row[2 * j + 1] = ti * v;
          }
        } else {
          // ∫ (e^{−γd} + e^{−γ(2L−d)})·b_j(d) dd zárt alakban; cos(nπ·fal/along) = 1 vagy (−1)^n
          const side = B.atEnd && na % 2 === 1 ? -1 : 1;
          const g2r = gr * gr - gi * gi;
          const g2i = 2 * gr * gi;
          const ew = Math.exp(-gr * w);
          const ewr = ew * Math.cos(gi * w);
          const ewi = -ew * Math.sin(gi * w);
          const e0 = Math.exp(-gr * d0);
          const e0r = e0 * Math.cos(gi * d0);
          const e0i = -e0 * Math.sin(gi * d0);
          const far = 2 * L - d0 - w;
          const ef = Math.exp(-gr * far);
          const efr = ef * Math.cos(gi * far);
          const efi = -ef * Math.sin(gi * far);
          for (let j = 0; j < pb; j++) {
            const al = (j * Math.PI) / w;
            const s = j % 2 === 1 ? -1 : 1;
            // γ·(1 − s·e^{−γw}) / (γ² + α²)
            const ur = 1 - s * ewr;
            const ui = -s * ewi;
            const nr = gr * ur - gi * ui;
            const ni = gr * ui + gi * ur;
            const qr = g2r + al * al;
            const qm = qr * qr + g2i * g2i;
            const fr = (nr * qr + ni * g2i) / qm;
            const fi = (ni * qr - nr * g2i) / qm;
            const xr = e0r + s * efr;
            const xi = e0i + s * efi;
            const yr = fr * xr - fi * xi;
            const yi = fr * xi + fi * xr;
            // Ha a távolság a jobb vagy a hátsó faltól nő, a b_j függvény tükröződik.
            const c = side * (A.atEnd ? s : 1) * Math.sqrt((j === 0 ? 1 : 2) / w);
            row[2 * j] = c * (cr * yr - ci * yi);
            row[2 * j + 1] = c * (cr * yi + ci * yr);
          }
        }
        for (let i = 0; i < pa; i++) {
          const v = A.bAlong[na * A.maxP + i]!;
          for (let j = 0; j < 2 * pb; j++) inner[2 * i * pb + j]! += v * row[j]!;
        }
      }
      const zNorm = eps2(nz) / this.room.height;
      for (let qi = 0; qi < qa; qi++) {
        const za = zNorm * A.bZ[nz * A.maxQ + qi]!;
        if (Math.abs(za) < 1e-12) continue;
        for (let qj = 0; qj < qb; qj++) {
          const z = za * B.bZ[nz * B.maxQ + qj]!;
          if (Math.abs(z) < 1e-12) continue;
          for (let i = 0; i < pa; i++) {
            const r = fac.offset[ia]! + qi * pa + i;
            for (let j = 0; j < pb; j++) {
              const s = fac.offset[ib]! + qj * pb + j;
              const vr = z * inner[2 * (i * pb + j)]!;
              const vi = z * inner[2 * (i * pb + j) + 1]!;
              fac.lu[2 * (r * n + s)]! += vr;
              fac.lu[2 * (r * n + s) + 1]! += vi;
              if (ia !== ib) {
                fac.lu[2 * (s * n + r)]! += vr;
                fac.lu[2 * (s * n + r) + 1]! += vi;
              }
            }
          }
        }
      }
    }
  }

  /** ∫_nyílás G(pont, r')·b(r') dS' minden függvényre, frekvenciánként. Az utolsó néhány pont megmarad (húzás). */
  private pointVectors(pt: RoomPoint): Float64Array[] {
    const key = `${pt.x}|${pt.y}|${pt.z}`;
    const hit = this.points.get(key);
    if (hit) return hit;
    const out = this.factors.map((fac) => new Float64Array(2 * fac.size));
    const g = new Float64Array(2);
    this.patches.forEach((P, ip) => {
      const ax = this.axes[P.axis];
      const L = ax.normal;
      const nPos = P.axis === 0 ? pt.x : pt.y;
      const tPos = P.axis === 0 ? pt.y : pt.x;
      const d = P.atEnd ? L - nPos : nPos;
      const cosA = Float64Array.from({ length: ax.nAlong }, (_, n) => (eps2(n) / ax.along) * Math.cos((n * Math.PI * tPos) / ax.along));
      const cosZ = Float64Array.from({ length: ax.nZ }, (_, n) => (eps2(n) / this.room.height) * Math.cos((n * Math.PI * pt.z) / this.room.height));
      this.factors.forEach((fac, fi) => {
        const pn = fac.p[ip]!;
        const qn = fac.q[ip]!;
        const off = fac.offset[ip]!;
        const v = out[fi]!;
        const inner = new Float64Array(2 * pn);
        for (let nz = 0; nz < ax.nZ; nz++) {
          const kz2 = this.kz2(nz);
          inner.fill(0);
          for (let na = 0; na < ax.nAlong; na++) {
            const kt2 = ax.kAlong2[na]! + kz2;
            if (kt2 > K_MAX * K_MAX) break;
            gammaOf(kt2 - fac.k * fac.k, fac.damp, g);
            const gr = g[0]!;
            const gi = g[1]!;
            // Az elhaló módus a nyílásig nem ér el: innen a sor maradéka elhanyagolható.
            if (gr * d > 14) break;
            const e2 = Math.exp(-2 * gr * L);
            const e2r = e2 * Math.cos(2 * gi * L);
            const e2i = -e2 * Math.sin(2 * gi * L);
            const dr = gr * (1 - e2r) + gi * e2i;
            const di = gi * (1 - e2r) - gr * e2i;
            const dm = dr * dr + di * di;
            const e1 = Math.exp(-gr * d);
            const far = 2 * L - d;
            const e3 = Math.exp(-gr * far);
            const hr = e1 * Math.cos(gi * d) + e3 * Math.cos(gi * far);
            const hi = -e1 * Math.sin(gi * d) - e3 * Math.sin(gi * far);
            const s = cosA[na]! / dm;
            const re = s * (hr * dr + hi * di);
            const im = s * (hi * dr - hr * di);
            for (let i = 0; i < pn; i++) {
              const b = P.bAlong[na * P.maxP + i]!;
              inner[2 * i]! += b * re;
              inner[2 * i + 1]! += b * im;
            }
          }
          for (let qi = 0; qi < qn; qi++) {
            const z = cosZ[nz]! * P.bZ[nz * P.maxQ + qi]!;
            if (Math.abs(z) < 1e-12) continue;
            const o = 2 * (off + qi * pn);
            for (let i = 0; i < 2 * pn; i++) v[o + i]! += z * inner[i]!;
          }
        }
      });
    });
    if (this.points.size >= 8) this.points.delete(this.points.keys().next().value!);
    this.points.set(key, out);
    return out;
  }

  /** A nyílás hatása a hallgatónál, egy hangfalra: ezt kell a merev szoba válaszához adni. */
  correction(speaker: RoomPoint, listener: RoomPoint): { re: Float64Array; im: Float64Array } {
    const gs = this.pointVectors(speaker);
    const gl = this.pointVectors(listener);
    const re = new Float64Array(this.factors.length);
    const im = new Float64Array(this.factors.length);
    this.factors.forEach((fac, i) => {
      const x = gs[i]!.slice();
      luSolve(fac.lu, fac.pivot, fac.size, x);
      const l = gl[i]!;
      let sr = 0;
      let si = 0;
      for (let j = 0; j < fac.size; j++) {
        sr += l[2 * j]! * x[2 * j]! - l[2 * j + 1]! * x[2 * j + 1]!;
        si += l[2 * j]! * x[2 * j + 1]! + l[2 * j + 1]! * x[2 * j]!;
      }
      // −4π·jk·s
      re[i] = 4 * Math.PI * fac.k * si;
      im[i] = -4 * Math.PI * fac.k * sr;
    });
    return { re, im };
  }

  /**
   * A nyílás hatása a `z` magasságú metszet rácspontjain, az első frekvencián, az együtt szóló hangfalakra: hozzáadódik
   * a merev szoba nyomásához. Pontonként ugyanaz, mint a `correction`, de a két irány külön összegezhető, így gyors.
   * A rács szélső pontjai a falakon vannak; egy pont helye `ix * ny + iy`.
   */
  addPlane(speakers: readonly RoomPoint[], z: number, nx: number, ny: number, re: Float64Array, im: Float64Array) {
    const fac = this.factors[0]!;
    const x = new Float64Array(2 * fac.size);
    for (const s of speakers) this.pointVectors(s)[0]!.forEach((v, i) => (x[i]! += v));
    luSolve(fac.lu, fac.pivot, fac.size, x);
    const g = new Float64Array(2);
    this.patches.forEach((P, ip) => {
      const ax = this.axes[P.axis];
      const L = ax.normal;
      const pn = fac.p[ip]!;
      const qn = fac.q[ip]!;
      const nN = P.axis === 0 ? nx : ny;
      const nT = P.axis === 0 ? ny : nx;
      // Módusonként a nyílás sugárzása: γ és a falra merőleges iránytól független szorzó
      const rows: Array<{ na: number; gr: number; gi: number; ar: number; ai: number }> = [];
      for (let nz = 0; nz < ax.nZ; nz++) {
        const kz2 = this.kz2(nz);
        const cz = (eps2(nz) / this.room.height) * Math.cos((nz * Math.PI * z) / this.room.height);
        for (let na = 0; na < ax.nAlong; na++) {
          const kt2 = ax.kAlong2[na]! + kz2;
          if (kt2 > K_MAX * K_MAX) break;
          let sr = 0;
          let si = 0;
          for (let q = 0; q < qn; q++) {
            const bz = P.bZ[nz * P.maxQ + q]!;
            for (let p = 0; p < pn; p++) {
              const b = bz * P.bAlong[na * P.maxP + p]!;
              const o = 2 * (fac.offset[ip]! + q * pn + p);
              sr += b * x[o]!;
              si += b * x[o + 1]!;
            }
          }
          gammaOf(kt2 - fac.k * fac.k, fac.damp, g);
          const gr = g[0]!;
          const gi = g[1]!;
          const e2 = Math.exp(-2 * gr * L);
          const e2r = e2 * Math.cos(2 * gi * L);
          const e2i = -e2 * Math.sin(2 * gi * L);
          const dr = gr * (1 - e2r) + gi * e2i;
          const di = gi * (1 - e2r) - gr * e2i;
          const c = (cz * eps2(na)) / ax.along / (dr * dr + di * di);
          rows.push({ na, gr, gi, ar: c * (sr * dr + si * di), ai: c * (si * dr - sr * di) });
        }
      }
      const cosT = Float64Array.from({ length: ax.nAlong * nT }, (_, k) => Math.cos((Math.floor(k / nT) * Math.PI * (k % nT)) / (nT - 1)));
      const tr = new Float64Array(ax.nAlong);
      const ti = new Float64Array(ax.nAlong);
      for (let i = 0; i < nN; i++) {
        const pos = (i * L) / (nN - 1);
        const d = P.atEnd ? L - pos : pos;
        const far = 2 * L - d;
        tr.fill(0);
        ti.fill(0);
        for (const r of rows) {
          if (r.gr * d > 14) continue;
          const e1 = Math.exp(-r.gr * d);
          const e3 = Math.exp(-r.gr * far);
          const hr = e1 * Math.cos(r.gi * d) + e3 * Math.cos(r.gi * far);
          const hi = -e1 * Math.sin(r.gi * d) - e3 * Math.sin(r.gi * far);
          tr[r.na]! += r.ar * hr - r.ai * hi;
          ti[r.na]! += r.ar * hi + r.ai * hr;
        }
        for (let j = 0; j < nT; j++) {
          let sr = 0;
          let si = 0;
          for (let na = 0; na < ax.nAlong; na++) {
            const c = cosT[na * nT + j]!;
            sr += tr[na]! * c;
            si += ti[na]! * c;
          }
          const o = P.axis === 0 ? i * ny + j : j * ny + i;
          // −4π·jk·s
          re[o]! += 4 * Math.PI * fac.k * si;
          im[o]! -= 4 * Math.PI * fac.k * sr;
        }
      }
    });
  }
}

function basisCount(length: number, f: number): number {
  return Math.ceil((2 * length * f) / SPEED_OF_SOUND) + EXTRA_BASIS;
}

/** Az utolsó teljes és az utolsó közelítő egyenletrendszer: húzás közben és elengedéskor se készüljön újra. */
const solvers = new Map<boolean, { key: string; solver: OpeningSolver }>();

/**
 * A számított mélyhang-görbe nyílásokkal. Nyílás nélkül pontosan a merev szoba görbéje (`computeBassCurves`).
 */
export function computeRoomCurves(
  layout: RoomLayout,
  openings: readonly RoomOpening[],
  t60: number = DEFAULT_T60,
  draft = false
): RoomCurvesResult {
  const issues: Array<RoomIssue | OpeningIssue> = validateLayout(layout, t60);
  if (!issues.some((i) => i.code === "size")) issues.push(...validateOpenings(layout.room, openings));
  if (issues.length > 0) return { ok: false, issues };

  const resp = rigidResponse(layout, t60, draft);
  if (openings.length > 0) {
    const key = JSON.stringify([layout.room, openings, t60]);
    let entry = solvers.get(draft);
    if (entry?.key !== key) {
      entry = { key, solver: new OpeningSolver(layout.room, openings, t60, resp.freqs) };
      solvers.set(draft, entry);
    }
    for (const side of ["left", "right"] as const) {
      const c = entry.solver.correction(layout[side], layout.listener);
      const p = resp[side];
      c.re.forEach((v, i) => {
        p.re[i]! += v;
        p.im[i]! += c.im[i]!;
      });
    }
  }
  return { ok: true, curves: toBassCurves(resp) };
}
