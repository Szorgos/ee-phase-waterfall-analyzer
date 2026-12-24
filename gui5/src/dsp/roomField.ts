/**
 * Szobarajz: egyetlen hang nyomástere a szoba vízszintes metszetében, a hallgató fülmagasságában.
 *
 * Ugyanaz a modell, mint a görbéé (`roomModes.ts`, a nyílásokkal `roomOpening.ts`), csak egy hallgatói hely helyett a
 * metszet minden rácspontjára. A 0 dB is ugyanaz: egy hangfal 1 m-re, visszaverődés nélkül. Csak a megadott helyekkel
 * számol: jó vagy rossz helyet nem keres és nem jelöl.
 */
import { BASS_F_MIN, FAR_HZ, farTaper, SPEED_OF_SOUND, validateSize, type RoomPoint, type RoomSize } from "@/dsp/roomModes";
import { OpeningSolver, validateOpenings, type RoomOpening } from "@/dsp/roomOpening";

/** A térkép sávja (Hz). Fölötte a minta apró, és a bútor miatt a modell már nem mond semmit a valódi szobáról. */
export const FIELD_F_MIN = BASS_F_MIN;
export const FIELD_F_MAX = 200;

/** Két rácspont távolsága legfeljebb ennyi (m); a legnagyobb szobában a `MAX_NODES` miatt kb. 0,1 m. */
const NODE_STEP = 0.0625;
const MAX_NODES = 121;

export interface RoomFieldInput {
  room: RoomSize;
  /** A szóló hangfalak; mind ugyanazt a jelet adja. */
  speakers: readonly RoomPoint[];
  /** A metszet magassága (m). */
  z: number;
  openings: readonly RoomOpening[];
  t60: number;
  freq: number;
}

/** Komplex nyomás a rácspontokon; az érték helye `ix * ny + iy`, a szélső pontok a falakon vannak. */
export interface RoomField {
  freq: number;
  width: number;
  depth: number;
  nx: number;
  ny: number;
  re: Float32Array;
  im: Float32Array;
}

let lastSolver: { key: string; solver: OpeningSolver } | null = null;

/** A nyomástér, vagy `null`, ha a bemenetből nem számolható. */
export function computeRoomField(input: RoomFieldInput): RoomField | null {
  const { room, speakers, z, openings, t60, freq } = input;
  const inside = (v: number, max: number) => Number.isFinite(v) && v >= 0 && v <= max;
  if (validateSize(room, t60).length > 0 || validateOpenings(room, openings).length > 0) return null;
  if (!(freq >= FIELD_F_MIN && freq <= FIELD_F_MAX) || !inside(z, room.height) || speakers.length === 0) return null;
  if (!speakers.every((s) => inside(s.x, room.width) && inside(s.y, room.depth) && inside(s.z, room.height))) return null;

  const nodes = (size: number) => Math.min(MAX_NODES, Math.ceil(size / NODE_STEP) + 1);
  const nx = nodes(room.width);
  const ny = nodes(room.depth);
  const re = new Float64Array(nx * ny);
  const im = new Float64Array(nx * ny);
  addRigid(input, nx, ny, re, im);
  if (openings.length > 0) {
    const key = JSON.stringify([room, openings, t60, freq]);
    if (lastSolver?.key !== key) lastSolver = { key, solver: new OpeningSolver(room, openings, t60, Float64Array.of(freq)) };
    lastSolver.solver.addPlane(speakers, z, nx, ny, re, im);
  }
  return { freq, width: room.width, depth: room.depth, nx, ny, re: Float32Array.from(re), im: Float32Array.from(im) };
}

/** A merev falú szoba módusösszege; a magasság szerinti összeg egyszer készül el, a metszeten csak x és y marad. */
function addRigid({ room, speakers, z, t60, freq }: RoomFieldInput, nx: number, ny: number, re: Float64Array, im: Float64Array) {
  const { width: W, depth: D, height: H } = room;
  const c = SPEED_OF_SOUND;
  const w2 = (2 * Math.PI * freq) ** 2;
  const damp = 2 * ((3 * Math.LN10) / t60) * 2 * Math.PI * freq;
  const far2 = (2 * Math.PI * FAR_HZ) ** 2;
  const count = (size: number) => Math.floor((2 * FAR_HZ * size) / c) + 1;
  const mx = count(W);
  const my = count(D);
  const mz = count(H);
  const scale = (4 * Math.PI * c * c) / (W * D * H);
  const cosNodes = (modes: number, n: number) =>
    Float64Array.from({ length: modes * n }, (_, k) => Math.cos((Math.floor(k / n) * Math.PI * (k % n)) / (n - 1)));
  const cx = cosNodes(mx, nx);
  const cy = cosNodes(my, ny);
  const rowR = new Float64Array(ny);
  const rowI = new Float64Array(ny);
  for (let a = 0; a < mx; a++) {
    const wa = ((Math.PI * c * a) / W) ** 2;
    rowR.fill(0);
    rowI.fill(0);
    for (let b = 0; b < my; b++) {
      const wab = wa + ((Math.PI * c * b) / D) ** 2;
      if (wab >= far2) break;
      let sr = 0;
      let si = 0;
      for (let n = 0; n < mz; n++) {
        const wn2 = wab + ((Math.PI * c * n) / H) ** 2;
        if (wn2 >= far2) break;
        let s = 0;
        for (const p of speakers) {
          s += Math.cos((a * Math.PI * p.x) / W) * Math.cos((b * Math.PI * p.y) / D) * Math.cos((n * Math.PI * p.z) / H);
        }
        s *= (n ? 2 : 1) * Math.cos((n * Math.PI * z) / H) * farTaper(Math.sqrt(wn2) / (2 * Math.PI), FAR_HZ);
        const d = wn2 - w2;
        const inv = s / (d * d + damp * damp);
        sr += d * inv;
        si -= damp * inv;
      }
      const e = scale * (a ? 2 : 1) * (b ? 2 : 1);
      for (let j = 0; j < ny; j++) {
        const v = e * cy[b * ny + j]!;
        rowR[j]! += sr * v;
        rowI[j]! += si * v;
      }
    }
    for (let i = 0; i < nx; i++) {
      const v = cx[a * nx + i]!;
      for (let j = 0; j < ny; j++) {
        re[i * ny + j]! += rowR[j]! * v;
        im[i * ny + j]! += rowI[j]! * v;
      }
    }
  }
}

const toDb = (mag: number) => 20 * Math.log10(Math.max(mag, 1e-6));

/** A szint (dB) a metszet egy pontján, a komplex nyomás rácspontjai között egyenes vonalú becsléssel. */
export function fieldLevelAt(f: RoomField, x: number, y: number): number {
  const u = Math.min(Math.max(x / f.width, 0), 1) * (f.nx - 1);
  const v = Math.min(Math.max(y / f.depth, 0), 1) * (f.ny - 1);
  const i = Math.min(Math.floor(u), f.nx - 2);
  const j = Math.min(Math.floor(v), f.ny - 2);
  const at = (a: Float32Array) => {
    const k = i * f.ny + j;
    const lo = a[k]! + (a[k + 1]! - a[k]!) * (v - j);
    const hi = a[k + f.ny]! + (a[k + f.ny + 1]! - a[k + f.ny]!) * (v - j);
    return lo + (hi - lo) * (u - i);
  };
  return toDb(Math.hypot(at(f.re), at(f.im)));
}

export interface FieldStats {
  /** Szint rácspontonként (dB). */
  db: Float32Array;
  /** A metszet energiaátlagának szintje (dB) a hangfalak környezete nélkül: ehhez viszonyítunk szövegben. */
  mean: number;
  /** A hangos részek nyomása a hangfalak környezete nélkül (a többi pont 98%-a ez alatt van). */
  peak: number;
  /** Az a fázis (rad), amelyben az állókép a legtöbbet mutatja. */
  stillPhase: number;
}

/** Ennél közelebb egy hangfalhoz (m, felülnézetben) a hangfal saját, közvetlen hangja az erősebb, nem a szobáé. */
const SPEAKER_ZONE = 1;

export function fieldStats(f: RoomField, speakers: readonly Pick<RoomPoint, "x" | "y">[]): FieldStats {
  const n = f.re.length;
  const mag = new Float32Array(n);
  const rest = mag.map((_, k) => {
    const x = (Math.floor(k / f.ny) * f.width) / (f.nx - 1);
    const y = ((k % f.ny) * f.depth) / (f.ny - 1);
    return speakers.some((s) => Math.hypot(s.x - x, s.y - y) < SPEAKER_ZONE) ? 0 : 1;
  });
  let count = rest.reduce((s, v) => s + v, 0);
  // Egészen kicsi szobában szinte mindenhol közel a hangfal: ott az egész metszet számít.
  if (count < n / 4) {
    rest.fill(1);
    count = n;
  }
  let sum = 0;
  let cross = 0;
  let diff = 0;
  for (let k = 0; k < n; k++) {
    const a = f.re[k]!;
    const b = f.im[k]!;
    mag[k] = Math.hypot(a, b);
    if (!rest[k]) continue;
    sum += a * a + b * b;
    cross += a * b;
    diff += a * a - b * b;
  }
  const db = mag.map(toDb);
  const loud = mag.filter((_, k) => rest[k]).sort();
  return {
    db,
    mean: toDb(Math.sqrt(sum / count)),
    peak: Math.max(loud[Math.floor(0.98 * (count - 1))]!, 1e-6),
    // Σ(re·cos φ − im·sin φ)² legnagyobb értékének helye
    stillPhase: 0.5 * Math.atan2(-2 * cross, diff),
  };
}

export type FieldVerdict = "boost" | "average" | "quiet" | "null";

/** Hogyan szól a hely a metszet átlagához képest (`diff`: dB). */
export function fieldVerdict(diff: number): FieldVerdict {
  return diff >= 2.5 ? "boost" : diff > -3 ? "average" : diff > -10 ? "quiet" : "null";
}

/** Egy szintvonal szakasza rácsegységben: x1, y1, x2, y2. */
export type ContourSegment = [number, number, number, number];

/** Szintvonal a rácson; cellánként legfeljebb két szakasz. */
export function contourSegments(v: Float32Array, nx: number, ny: number, level: number): ContourSegment[] {
  const out: ContourSegment[] = [];
  for (let i = 0; i < nx - 1; i++) {
    for (let j = 0; j < ny - 1; j++) {
      const k = i * ny + j;
      // Körbejárás: (i,j) → (i+1,j) → (i+1,j+1) → (i,j+1)
      const a = v[k]! - level;
      const b = v[k + ny]! - level;
      const c = v[k + ny + 1]! - level;
      const d = v[k + 1]! - level;
      const p: Array<[number, number]> = [];
      if (a > 0 !== b > 0) p.push([i + a / (a - b), j]);
      if (b > 0 !== c > 0) p.push([i + 1, j + b / (b - c)]);
      if (c > 0 !== d > 0) p.push([i + 1 - c / (c - d), j + 1]);
      if (d > 0 !== a > 0) p.push([i, j + 1 - d / (d - a)]);
      if (p.length === 2) out.push([...p[0]!, ...p[1]!]);
      else if (p.length === 4) {
        // Nyereg: a cella közepe dönti el, melyik két sarok tartozik össze.
        const joined = a + b + c + d > 0 === a > 0;
        const [q, r, s, t] = p as [[number, number], [number, number], [number, number], [number, number]];
        if (joined) out.push([...q, ...r], [...s, ...t]);
        else out.push([...t, ...q], [...r, ...s]);
      }
    }
  }
  return out;
}

/** A görbe egy pontjára kattintva: ha 1/12 oktávon belül van csúcs vagy gödör, a legközelebbi, különben a kattintás helye. */
export function snapToExtremum(freqs: ArrayLike<number>, db: ArrayLike<number>, f: number): number {
  let best = f;
  let dist = 1 / 12;
  for (let i = 1; i < freqs.length - 1; i++) {
    if ((db[i]! - db[i - 1]!) * (db[i + 1]! - db[i]!) >= 0) continue;
    const d = Math.abs(Math.log2(freqs[i]! / f));
    if (d < dist) {
      dist = d;
      best = freqs[i]!;
    }
  }
  return best;
}
