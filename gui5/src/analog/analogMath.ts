/**
 * Analóg fül: a tűmozgás, a forgás, a szalagtekercs és a hangkar tiszta számítása (DOM és React nélkül).
 *
 * A számok a V0-makett (`_eszkozok/makett-analog-ful.html`) rajzainak egységeiben vannak, hogy a V1c SVG-rajzai
 * ugyanezeket a függvényeket hívhassák. A „mm” csak a makett méretarányából (egység/mm) adódó becslés.
 */

/** Csend / nincs adat: a motor alsó határa a csatornánkénti mezőkre (dBFS). */
export const LEVEL_FLOOR_DB = -120;

/** 0 VU = −18 dBFS RMS (a tulajdonos döntése, rögzítve). */
export const VU_REF_DBFS = -18;
/** A VU-skála felső vége (+3 VU) a kitérés 100 %-a. */
export const VU_TOP = 3;
/** A tű legnagyobb kitérése a skála végén túl (ütköző). */
export const NEEDLE_MAX = 1.06;

/** A tű másodrendű rendszere: ω = 13,1 rad/s, ζ = 0,81 (a makettel azonos). */
export const NEEDLE_OMEGA = 13.1;
export const NEEDLE_ZETA = 0.81;
/** Kevesebb mozgásnál: elsőrendű beállás, túllendülés nélkül (1/s). */
export const NEEDLE_RM_RATE = 8;

/** A tű szöge fokban: −42° (bal ütköző) … +42° (+3 VU). */
export const NEEDLE_ANGLE_MIN = -42;
export const NEEDLE_ANGLE_MAX = 42;

/** „Csúcs” fény: −1 dBFS fölötti csúcsnál 1,5 s-ig világít. */
export const PEAK_LAMP_DB = -1;
export const PEAK_HOLD_MS = 1500;

/** Indulás és megállás simítása (s). Csak a mozgás simítása; a lejátszási állapot valós. */
export const SPIN_TAU_S = 0.35;

/** Lemezjátszó: 33⅓ ford./perc = 200°/s. */
export const PLATTER_DEG_PER_S = 200;

/**
 * Orsós magnó (makett-egységek): agy (üres tekercs) R0, teli tekercs RMAX, egység/mm, szalagsebesség mm/s.
 * 19 cm/s; az agy kb. 53 mm, a teli tekercs kb. 124 mm sugarú.
 */
export const REEL = { R0: 96, RMAX: 224, UNITS_PER_MM: 1.8, TAPE_MM_PER_S: 190 } as const;

/**
 * Lemezjátszó (makett-egységek): a tányér középpontja C, a kar forgáspontja P, a karhossz L,
 * a tű sugara a lemez elején RSTART, a végén REND, pozíció nélkül RMID, nyugalmi karszög REST (fok).
 */
export const TT = {
  C: [372, 392] as const,
  P: [690, 158] as const,
  L: 445,
  RSTART: 283,
  REND: 118,
  RMID: 205,
  REST: 87,
} as const;

/** A kar beállásának sebessége (1/s). */
export const ARM_RATE = 6;

export function clamp(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

/** Érvényes dBFS-érték, különben az alsó határ. */
export function sanitizeDb(v: unknown): number {
  return typeof v === "number" && Number.isFinite(v) ? Math.max(LEVEL_FLOOR_DB, v) : LEVEL_FLOOR_DB;
}

/**
 * RMS dBFS → a tű célkitérése (0…NEEDLE_MAX). A kitérés a feszültséggel arányos, 0 VU a skála kb. 71 %-ánál.
 */
export function vuFraction(rmsDbfs: number, refDbfs = VU_REF_DBFS): number {
  const vu = rmsDbfs - refDbfs;
  const u = Math.pow(10, vu / 20) / Math.pow(10, VU_TOP / 20);
  return clamp(u, 0, NEEDLE_MAX);
}

/** A kitérés (0…1) a skála VU-értékében; a skálajelek elhelyezéséhez. */
export function vuToFraction(vu: number): number {
  return Math.pow(10, vu / 20) / Math.pow(10, VU_TOP / 20);
}

export function needleAngleDeg(x: number): number {
  return NEEDLE_ANGLE_MIN + (NEEDLE_ANGLE_MAX - NEEDLE_ANGLE_MIN) * x;
}

export interface NeedleState {
  /** kitérés (0 = bal ütköző, 1 = +3 VU) */
  x: number;
  /** sebesség (1/s) */
  v: number;
}

export const NEEDLE_REST: Readonly<NeedleState> = { x: 0, v: 0 };

/**
 * Egy képkockányi tűmozgás. A másodrendű rendszert pontos (analitikus) állapotátmenettel lépteti az alatt
 * a dt alatt állandó célra, ezért a mozgás nem függ a képkocka-ütemtől.
 */
export function stepNeedle(s: NeedleState, target: number, dt: number, reducedMotion = false): NeedleState {
  if (!(dt > 0)) return { x: s.x, v: s.v };
  const u = clamp(target, 0, NEEDLE_MAX);
  if (reducedMotion) {
    return { x: u + (s.x - u) * Math.exp(-NEEDLE_RM_RATE * dt), v: 0 };
  }
  const w = NEEDLE_OMEGA;
  const z = NEEDLE_ZETA;
  const sigma = z * w;
  const wd = w * Math.sqrt(1 - z * z);
  const e0 = s.x - u;
  const a = e0;
  const b = (s.v + sigma * e0) / wd;
  const decay = Math.exp(-sigma * dt);
  const c = Math.cos(wd * dt);
  const sn = Math.sin(wd * dt);
  let x = u + decay * (a * c + b * sn);
  let v = decay * ((b * wd - sigma * a) * c - (a * wd + sigma * b) * sn);
  // ütközők (a makettel azonos)
  if (x < -0.02) {
    x = -0.02;
    v = 0;
  } else if (x > 1.08) {
    x = 1.08;
    v = 0;
  }
  return { x, v };
}

/** A tű nyugalomban van (a rajzot nem kell tovább animálni). */
export function needleResting(s: NeedleState, target = 0): boolean {
  return Math.abs(s.x - target) < 0.002 && Math.abs(s.v) < 0.002;
}

/** Indulás / megállás simítása: a forgás aránya (0…1) a cél felé. */
export function stepSpin(spin: number, target: number, dt: number): number {
  if (!(dt > 0)) return spin;
  const next = target + (spin - target) * Math.exp(-dt / SPIN_TAU_S);
  return Math.abs(next - target) < 0.002 ? target : next;
}

/** A pozíció aránya (0…1), vagy null, ha nincs ismert pozíció. */
export function progressOf(position: number | null, duration: number | null): number | null {
  if (position === null || duration === null || !(duration > 0) || !Number.isFinite(position)) return null;
  return clamp(position / duration, 0, 1);
}

/**
 * A két szalagtekercs sugara (makett-egység) a pozícióból, területmegmaradással:
 * r₁ = √(R² − p·(R² − r₀²)), r₂ = √(r₀² + p·(R² − r₀²)). Pozíció nélkül a két tekercs egyforma.
 */
export function reelRadii(progress: number | null): { r1: number; r2: number } {
  const { R0, RMAX } = REEL;
  const area = RMAX * RMAX - R0 * R0;
  const p = progress === null ? 0.5 : clamp(progress, 0, 1);
  return {
    r1: Math.sqrt(RMAX * RMAX - p * area),
    r2: Math.sqrt(R0 * R0 + p * area),
  };
}

/** Az orsó szögsebessége (rad/s) a tekercs sugarából: ω = v / r. A `spin` 0…1 a forgás aránya. */
export function reelOmega(radiusUnits: number, spin = 1): number {
  const rMm = radiusUnits / REEL.UNITS_PER_MM;
  return rMm > 0 ? (REEL.TAPE_MM_PER_S * spin) / rMm : 0;
}

/** A tű sugara a lemezen (makett-egység): a pozícióval lineárisan csökken (állandó barázdaosztás). */
export function grooveRadius(progress: number | null): number {
  if (progress === null) return TT.RMID;
  return TT.RSTART - clamp(progress, 0, 1) * (TT.RSTART - TT.REND);
}

/**
 * A kar szöge (fok, a forgásponttól mérve, SVG-irányban) úgy, hogy a tű a tányér középpontjától `rg` távolságra
 * legyen: a forgáspont körüli L sugarú kör és a tányér körüli rg sugarú kör metszéspontja (a lemez elülső oldalán).
 */
export function armAngleForRadius(rg: number): number {
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  const L = TT.L;
  const d = Math.hypot(cx - px, cy - py);
  const ux = (cx - px) / d;
  const uy = (cy - py) / d;
  const a = (L * L - rg * rg + d * d) / (2 * d);
  const h = Math.sqrt(Math.max(0, L * L - a * a));
  const sx = px + a * ux + h * uy;
  const sy = py + a * uy - h * ux;
  return (Math.atan2(sy - py, sx - px) * 180) / Math.PI;
}

/** A tű pontja (makett-egység) egy karszögnél; a rajzhoz és a tesztekhez. */
export function stylusPoint(angleDeg: number): [number, number] {
  const r = (angleDeg * Math.PI) / 180;
  return [TT.P[0] + TT.L * Math.cos(r), TT.P[1] + TT.L * Math.sin(r)];
}

export type TransportState = "playing" | "paused" | "stopped";

/** A kar célszöge: álló gépnél a támaszon, különben a pozíció (vagy pozíció nélkül a lemez közepe) szerint. */
export function armTargetAngle(state: TransportState, progress: number | null): number {
  if (state === "stopped") return TT.REST;
  return armAngleForRadius(grooveRadius(progress));
}

/** A kar beállása a célra (kevesebb mozgásnál azonnal). */
export function stepArm(angle: number, target: number, dt: number, reducedMotion = false): number {
  if (reducedMotion || !(dt > 0)) return reducedMotion ? target : angle;
  const next = target + (angle - target) * Math.exp(-ARM_RATE * dt);
  return Math.abs(next - target) < 0.01 ? target : next;
}

/** Idő kijelzése „p:mm” vagy „ó:pp:mm” alakban; ismeretlen pozíciónál „–:––”. */
export function formatClock(sec: number | null): string {
  if (sec === null || !Number.isFinite(sec) || sec < 0) return "–:––";
  const s = Math.floor(sec);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const r = s % 60;
  const mm = h > 0 ? String(m).padStart(2, "0") : String(m);
  return `${h > 0 ? `${h}:` : ""}${mm}:${String(r).padStart(2, "0")}`;
}
