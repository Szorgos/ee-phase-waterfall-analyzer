/**
 * Szobarajz: téglalap alakú, üres szoba módusai és a számított mélyhang-görbe (20–300 Hz).
 *
 * Tankönyvi módusösszeg (merev falú téglatest, pontszerű hangforrás, egyetlen lecsengési idő):
 *
 *   p(ω) ∝ (4πc² / V) · Σ Λ·ψ(hallgató)·ψ(hangfal) / (ω_n² − ω² + 2jδω),   δ = 6,91 / T60
 *   ψ = cos(nx·π·x/W) · cos(ny·π·y/D) · cos(nz·π·z/H),   Λ = 1, 2, 4 vagy 8 (nem nulla sorszámonként ×2)
 *
 * - A 0 dB ugyanennek a hangfalnak a szintje 1 m-re, visszaverődés nélkül. A hangfal saját átvitele nincs benne.
 * - A függvények csak a megadott helyekkel számolnak. Helyet nem keresnek és nem javasolnak.
 * - A modellben nincs bútor, nyitott ajtó, ferde fal és engedő fal, ezért a görbe felirata mindig „Számított, nem mért”.
 */

/** Hangsebesség kb. 20 °C-on (m/s). */
export const SPEED_OF_SOUND = 343;
export const BASS_F_MIN = 20;
export const BASS_F_MAX = 300;
/** Feltételezett lecsengési idő a mélyben (s). Nem mért érték: ez dönti el, milyen élesek a csúcsok és a gödrök. */
export const DEFAULT_T60 = 0.5;

/** Elfogadott tartományok (m, illetve s). */
export const ROOM_LIMITS = {
  width: { min: 1.5, max: 12 },
  depth: { min: 1.5, max: 12 },
  height: { min: 1.8, max: 5 },
  t60: { min: 0.1, max: 3 },
} as const;
/** Ennél közelebb a hangfalhoz a pontforrás-modellnek nincs értelme (m). */
export const MIN_LISTENER_DISTANCE = 0.5;
/** Eddig az eltérésig számít szimmetrikusnak az elrendezés (m). */
export const SYMMETRY_TOLERANCE = 0.03;

export interface RoomSize {
  /** Szélesség: bal faltól jobb falig (x). */
  width: number;
  /** Mélység: a hangfalak mögötti faltól a hátsó falig (y). */
  depth: number;
  /** Magasság (z). */
  height: number;
}

/** Hely a szobában, méterben: x a bal faltól, y az elülső faltól, z a padlótól. */
export interface RoomPoint {
  x: number;
  y: number;
  z: number;
}

export interface RoomLayout {
  room: RoomSize;
  left: RoomPoint;
  right: RoomPoint;
  listener: RoomPoint;
}

export type RoomPlace = "left" | "right" | "listener";

export type RoomIssue =
  | { code: "size"; field: keyof RoomSize; min: number; max: number }
  | { code: "t60"; min: number; max: number }
  | { code: "outside"; place: RoomPlace; axis: keyof RoomPoint; max: number }
  | { code: "tooClose"; place: "left" | "right"; min: number };

export type RoomModeKind = "axial" | "tangential" | "oblique";

export interface RoomMode {
  nx: number;
  ny: number;
  nz: number;
  freq: number;
  kind: RoomModeKind;
}

export interface BassCurves {
  /** Logaritmikus rács, 20–300 Hz. */
  freqs: Float64Array;
  /** Szint a hallgatónál, ha csak a bal, csak a jobb, illetve mindkét hangfal ugyanazt a jelet adja (dB). */
  left: Float64Array;
  right: Float64Array;
  both: Float64Array;
}

/** Komplex válasz a hallgatónál, hangfalanként; 1 = egy hangfal 1 m-re, szabad térben. */
export interface RoomResponse {
  freqs: Float64Array;
  left: { re: Float64Array; im: Float64Array };
  right: { re: Float64Array; im: Float64Array };
}

export type BassResult = { ok: true; curves: BassCurves } | { ok: false; issues: RoomIssue[] };

const inRange = (v: number, r: { min: number; max: number }) => Number.isFinite(v) && v >= r.min && v <= r.max;

const SIZE_FIELDS = ["width", "depth", "height"] as const;
const AXES = [
  ["x", "width"],
  ["y", "depth"],
  ["z", "height"],
] as const;

function sizeIssues(room: RoomSize): RoomIssue[] {
  return SIZE_FIELDS.filter((field) => !inRange(room[field], ROOM_LIMITS[field])).map((field) => ({
    code: "size",
    field,
    min: ROOM_LIMITS[field].min,
    max: ROOM_LIMITS[field].max,
  }));
}

/** A szoba méretének és a lecsengési időnek a hibái. */
export function validateSize(room: RoomSize, t60: number): RoomIssue[] {
  const issues = sizeIssues(room);
  if (!inRange(t60, ROOM_LIMITS.t60)) issues.push({ code: "t60", ...ROOM_LIMITS.t60 });
  return issues;
}

/** A bemenet hibái; üres lista = számolható. Hibás méretnél a helyeket nem vizsgálja, mert nincs mihez mérni. */
export function validateLayout(layout: RoomLayout, t60: number = DEFAULT_T60): RoomIssue[] {
  const issues = validateSize(layout.room, t60);
  if (issues.some((i) => i.code === "size")) return issues;

  for (const place of ["left", "right", "listener"] as const) {
    for (const [axis, field] of AXES) {
      const max = layout.room[field];
      if (!inRange(layout[place][axis], { min: 0, max })) issues.push({ code: "outside", place, axis, max });
    }
  }
  if (issues.some((i) => i.code === "outside")) return issues;

  const l = layout.listener;
  for (const place of ["left", "right"] as const) {
    const s = layout[place];
    if (Math.hypot(s.x - l.x, s.y - l.y, s.z - l.z) < MIN_LISTENER_DISTANCE) {
      issues.push({ code: "tooClose", place, min: MIN_LISTENER_DISTANCE });
    }
  }
  return issues;
}

/** A szobán kívülre húzott (vagy a szoba kicsinyítésekor kint maradt) hely visszahúzása a falig. */
export function clampToRoom(room: RoomSize, p: RoomPoint): RoomPoint {
  const clamp = (v: number, max: number) => Math.min(Math.max(v, 0), max);
  return { x: clamp(p.x, room.width), y: clamp(p.y, room.depth), z: clamp(p.z, room.height) };
}

/** A szoba módusai `maxHz`-ig, frekvencia szerint. Értelmetlen méretnél üres. */
export function roomModes(room: RoomSize, maxHz: number = BASS_F_MAX): RoomMode[] {
  if (sizeIssues(room).length > 0 || !Number.isFinite(maxHz)) return [];
  const modes: RoomMode[] = [];
  const top = (2 * maxHz) / SPEED_OF_SOUND;
  for (let nx = 0; nx / room.width <= top; nx++) {
    for (let ny = 0; Math.hypot(nx / room.width, ny / room.depth) <= top; ny++) {
      for (let nz = 0; ; nz++) {
        const freq = (SPEED_OF_SOUND / 2) * Math.hypot(nx / room.width, ny / room.depth, nz / room.height);
        if (freq > maxHz) break;
        const order = Number(nx > 0) + Number(ny > 0) + Number(nz > 0);
        if (order === 0) continue;
        modes.push({ nx, ny, nz, freq, kind: order === 1 ? "axial" : order === 2 ? "tangential" : "oblique" });
      }
    }
  }
  return modes.sort((a, b) => a.freq - b.freq);
}

export interface SymmetryResult {
  /** A két hangfal a szoba hosszanti középvonalára tükrös, és a hallgató a középvonalon van. */
  symmetric: boolean;
  /**
   * Az eltérések (m); 0 = pontosan tükrös.
   * `sides`: a jobb hangfal faltávolsága mínusz a balé; `depth` és `height`: jobb mínusz bal;
   * `listener`: a hallgató távolsága a középvonaltól, jobbra pozitív.
   */
  offsets: { sides: number; depth: number; height: number; listener: number };
}

export function layoutSymmetry(layout: RoomLayout, tolerance: number = SYMMETRY_TOLERANCE): SymmetryResult {
  const { room, left, right, listener } = layout;
  const offsets = {
    sides: room.width - right.x - left.x,
    depth: right.y - left.y,
    height: right.z - left.z,
    listener: listener.x - room.width / 2,
  };
  return { symmetric: Object.values(offsets).every((d) => Math.abs(d) <= tolerance), offsets };
}

/** 1/100 oktávos rács: 300 Hz-en kb. 2 Hz a lépés, fele egy módus szélességének 0,5 s-os lecsengésnél. */
const GRID_POINTS = 391;
const GRID = Float64Array.from(
  { length: GRID_POINTS },
  (_, i) => BASS_F_MIN * (BASS_F_MAX / BASS_F_MIN) ** (i / (GRID_POINTS - 1))
);

/** Eddig a módusok frekvenciánként, csillapítással számolódnak (Hz). */
const NEAR_HZ = 1.5 * BASS_F_MAX;
/**
 * A távolabbi módusok hatása a sávban sima, ezért ω² hatványsorával, frekvenciánkénti ciklus nélkül adódnak össze
 * (a csillapításuk itt elhanyagolható). A felső felükben a súlyuk fokozatosan nullára csökken, hogy a sor levágása
 * ne hullámozzon.
 */
export const FAR_HZ = 1500;
const FAR_TERMS = 8;
const DRAFT_FAR_HZ = 900;
const DRAFT_GRID_STEP = 4;

/** A távoli módusok súlya: `farHz` felétől fokozatosan nullára csökken. */
export function farTaper(f: number, farHz: number): number {
  const from = farHz / 2;
  return f > from ? Math.cos(((Math.PI / 2) * (f - from)) / (farHz - from)) ** 2 : 1;
}

/** cos(n·π·u) az n = 0…count−1 sorszámokra. */
function cosines(u: number, count: number): Float64Array {
  return Float64Array.from({ length: count }, (_, n) => Math.cos(n * Math.PI * u));
}

/**
 * A számított mélyhang-görbe a megadott hangfal- és hallgatóhelyre. Hibás bemenetnél a hibák listája jön vissza.
 * Állapot nélküli, húzás közben képkockánként hívható. A `draft` nagy szobához, húzás közbenre való:
 * ritkább rács (a szélső pontok maradnak) és kevesebb távoli módus, ezért gyorsabb és kissé pontatlanabb görbe.
 */
export function computeBassCurves(layout: RoomLayout, t60: number = DEFAULT_T60, draft = false): BassResult {
  const issues = validateLayout(layout, t60);
  if (issues.length > 0) return { ok: false, issues };
  return { ok: true, curves: toBassCurves(rigidResponse(layout, t60, draft)) };
}

/** A merev falú szoba válasza ellenőrzött elrendezésre (`validateLayout`); a nyílások ebből számolnak tovább. */
export function rigidResponse(layout: RoomLayout, t60: number, draft: boolean): RoomResponse {
  const { width, depth, height } = layout.room;
  const c = SPEED_OF_SOUND;
  const delta = (3 * Math.LN10) / t60;
  const grid = draft ? GRID.filter((_, i) => i % DRAFT_GRID_STEP === 0 || i === GRID_POINTS - 1) : GRID;
  const farHz = draft ? DRAFT_FAR_HZ : FAR_HZ;
  const w2 = grid.map((f) => (2 * Math.PI * f) ** 2);
  const damp = grid.map((f) => 2 * delta * 2 * Math.PI * f);
  const damp2 = damp.map((d) => d * d);

  // A három irány szorzótényezői előre: hallgató × hangfal, a Λ súllyal együtt.
  const top = (2 * farHz) / c;
  const factors = (listener: number, source: number, size: number) => {
    const count = Math.floor(top * size) + 1;
    const a = cosines(listener / size, count);
    const b = cosines(source / size, count);
    return a.map((v, n) => (n === 0 ? 1 : 2) * v * b[n]!);
  };
  const forSpeaker = (s: RoomPoint) => ({
    x: factors(layout.listener.x, s.x, width),
    y: factors(layout.listener.y, s.y, depth),
    z: factors(layout.listener.z, s.z, height),
  });
  const L = forSpeaker(layout.left);
  const R = forSpeaker(layout.right);

  const n = grid.length;
  const lRe = new Float64Array(n);
  const lIm = new Float64Array(n);
  const rRe = new Float64Array(n);
  const rIm = new Float64Array(n);
  const farL = new Float64Array(FAR_TERMS);
  const farR = new Float64Array(FAR_TERMS);
  const near2 = (2 * Math.PI * NEAR_HZ) ** 2;
  const far2 = (2 * Math.PI * farHz) ** 2;

  for (let nx = 0; nx < L.x.length; nx++) {
    const wx2 = ((Math.PI * c * nx) / width) ** 2;
    for (let ny = 0; ny < L.y.length; ny++) {
      const wxy2 = wx2 + ((Math.PI * c * ny) / depth) ** 2;
      if (wxy2 >= far2) break;
      const lxy = L.x[nx]! * L.y[ny]!;
      const rxy = R.x[nx]! * R.y[ny]!;
      for (let nz = 0; nz < L.z.length; nz++) {
        const wn2 = wxy2 + ((Math.PI * c * nz) / height) ** 2;
        if (wn2 >= far2) break;
        const l = lxy * L.z[nz]!;
        const r = rxy * R.z[nz]!;
        // A hallgató vagy a hangfal a módus csomópontján áll: nincs hozzájárulás.
        if (Math.abs(l) + Math.abs(r) < 1e-12) continue;

        if (wn2 <= near2) {
          for (let k = 0; k < n; k++) {
            const d = wn2 - w2[k]!;
            const inv = 1 / (d * d + damp2[k]!);
            const re = d * inv;
            const im = -damp[k]! * inv;
            lRe[k]! += l * re;
            lIm[k]! += l * im;
            rRe[k]! += r * re;
            rIm[k]! += r * im;
          }
        } else {
          let term = farTaper(Math.sqrt(wn2) / (2 * Math.PI), farHz) / wn2;
          for (let k = 0; k < FAR_TERMS; k++) {
            farL[k]! += l * term;
            farR[k]! += r * term;
            term /= wn2;
          }
        }
      }
    }
  }

  const scale = (4 * Math.PI * c * c) / (width * depth * height);
  for (let k = 0; k < n; k++) {
    let sumL = 0;
    let sumR = 0;
    for (let s = FAR_TERMS - 1; s >= 0; s--) {
      sumL = sumL * w2[k]! + farL[s]!;
      sumR = sumR * w2[k]! + farR[s]!;
    }
    lRe[k] = scale * (lRe[k]! + sumL);
    lIm[k]! *= scale;
    rRe[k] = scale * (rRe[k]! + sumR);
    rIm[k]! *= scale;
  }
  return { freqs: grid.slice(), left: { re: lRe, im: lIm }, right: { re: rRe, im: rIm } };
}

/** A görbék frekvenciarácsa (20–300 Hz, logaritmikus); a hívó saját példánya. */
export const bassGrid = (): Float64Array => GRID.slice();

/** A szintek (dB) hangfalanként és a két hangfalra együtt. */
export function toBassCurves({ freqs, left, right }: RoomResponse): BassCurves {
  const toDb = (re: number, im: number) => 20 * Math.log10(Math.max(Math.hypot(re, im), 1e-6));
  return {
    freqs,
    left: left.re.map((re, k) => toDb(re, left.im[k]!)),
    right: right.re.map((re, k) => toDb(re, right.im[k]!)),
    both: left.re.map((re, k) => toDb(re + right.re[k]!, left.im[k]! + right.im[k]!)),
  };
}
