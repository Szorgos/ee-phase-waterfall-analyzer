/**
 * Analóg fül: a tűmozgás, a forgás, a szalagtekercs és a hangkar tiszta számítása (DOM és React nélkül).
 *
 * A számok a rajzok egységeiben vannak (G2 óta a tulajdonos 2026-12-15-i grafikai tervének arányaival), hogy az
 * SVG-rajzok ugyanezeket a függvényeket hívhassák. A „mm” csak a rajz méretarányából (egység/mm) adódó becslés.
 */

/** Csend / nincs adat: a motor alsó határa a csatornánkénti mezőkre (dBFS). */
export const LEVEL_FLOOR_DB = -120;

/**
 * A VU-referencia (0 VU = ennyi dBFS RMS) választható értékei. A felület saját beállítása, a motor nem tud róla.
 * −18: a klasszikus érték (5.2.0-ig rögzített alap); −14 / −12: a mai, hangosabb masteringhez.
 */
export const VU_REF_OPTIONS = [-18, -14, -12] as const;
export type VuRefDbfs = (typeof VU_REF_OPTIONS)[number];
/** Alapérték: 0 VU = −14 dBFS RMS (a tulajdonos döntése, 2026-12-15). */
export const DEFAULT_VU_REF_DBFS: VuRefDbfs = -14;

export function isVuRef(v: unknown): v is VuRefDbfs {
  return typeof v === "number" && (VU_REF_OPTIONS as readonly number[]).includes(v);
}

/** A skálán és a választón megjelenő szám: „−14” (U+2212 mínuszjellel). */
export function formatVuRef(ref: number): string {
  return ref < 0 ? `−${Math.abs(ref)}` : String(ref);
}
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

/** LED-sáv és kompakt szintcsík: 0 dBFS túlvezérlés-küszöb és csúcstartás lecsengési sebessége (dB/s). */
export const CLIP_DB = 0;
export const LED_PEAK_DECAY_DB_PER_S = 28;

/**
 * 36 szegmenses nemlineáris stúdióskála (−60…0 dBFS).
 * Alul 3–4 dB, −18 dBFS körül 2 dB, −12…0 dBFS közt 1…0,2 dB felbontás.
 * A −18 dBFS (0 VU) pontosan a 12. indexű (13.) szegmensre esik.
 */
export const LED_THRESHOLDS: readonly number[] = [
  -60, -56, -52, -48, -44, -40, -36, -33, -30, -27, -24, -21,
  -18, -16, -14, -12, -11, -10, -9, -8, -7, -6, -5, -4,
  -3.5, -3, -2.5, -2, -1.5, -1.2, -1.0, -0.8, -0.6, -0.4, -0.2, 0.0,
];
export const LED_COUNT = LED_THRESHOLDS.length;
export const LED_MIN_DB = LED_THRESHOLDS[0]!;

export interface LedScaleTick {
  idx: number;
  label: string;
  ref?: boolean;
}

/** A LED-sáv fő skálafeliratai (szegmens-indexhez igazítva). */
export const LED_SCALE_TICKS: readonly LedScaleTick[] = [
  { idx: 0, label: "−60" },
  { idx: 3, label: "−48" },
  { idx: 6, label: "−36" },
  { idx: 10, label: "−24" },
  { idx: 12, label: "−18", ref: true },
  { idx: 15, label: "−12" },
  { idx: 21, label: "−6" },
  { idx: 25, label: "−3" },
  { idx: 30, label: "−1" },
  { idx: 35, label: "0" },
];

export type LedZone = "lo" | "mid" | "hi";

/** A szegmens színzónája: −60…−18 (normál), −18…−3 (meleg/tartalék), −3…0 dBFS (csúcs). */
export function ledZoneOf(db: number): LedZone {
  if (db >= -3) return "hi";
  if (db >= -18) return "mid";
  return "lo";
}

/** dBFS → világító szegmensek száma (0…LED_COUNT). */
export function dbToLedCount(db: number): number {
  if (!Number.isFinite(db) || db < LED_MIN_DB) return 0;
  let count = 0;
  for (let i = 0; i < LED_COUNT; i++) {
    if (db >= LED_THRESHOLDS[i]!) count = i + 1;
    else break;
  }
  return count;
}

/** dBFS → csúcsjelző szegmens indexe (−1 ha a tartomány alatt van, különben 0…LED_COUNT−1). */
export function dbToLedIndex(db: number): number {
  const c = dbToLedCount(db);
  return c > 0 ? c - 1 : -1;
}

/** Kompakt sztereó szintcsík: folytonos arány 0…1 a −60…0 dBFS tartományban (két szakaszos skála). */
export function dbToCompactFraction(db: number): number {
  if (!Number.isFinite(db) || db <= -60) return 0;
  if (db >= 0) return 1;
  // −60…−18 dB a sáv első 42 %-a, −18…0 dB a felső 58 %-a (jobban olvasható csúcstartomány)
  if (db <= -18) {
    return ((db + 60) / 42) * 0.42;
  }
  return 0.42 + ((db + 18) / 18) * 0.58;
}

/** Indulás és megállás simítása (s). Csak a mozgás simítása; a lejátszási állapot valós. */
export const SPIN_TAU_S = 0.35;

/** Lemezjátszó: 33⅓ ford./perc = 200°/s. */
export const PLATTER_DEG_PER_S = 200;

/**
 * Orsós magnó (G2: a 960×388-as rajz egységeiben): a tekercs magja (üres tekercs) R0, teli tekercs RMAX, egység/mm,
 * szalagsebesség mm/s. A 10,5"-os orsó pereme 144 egység = 133,35 mm, ebből 1,08 egység/mm. 19 cm/s; a mag kb.
 * 56 mm, a teli tekercs kb. 122 mm sugarú. A mag a NAB-agy (39) és a perem (144) között van.
 */
export const REEL = {
  R0: 61,
  RMAX: 132,
  UNITS_PER_MM: 1.08,
  TAPE_MM_PER_S: 190,
  /** a két terelőgörgő és a nyomógörgő sugara (egység); a szalag ezeket is v / r szögsebességgel forgatja */
  ROLLER_R: 20,
  PINCH_R: 15.5,
} as const;

/** A nyomógörgő be- és kiállásának időállandója (s): gyors, de nem ugrik. */
export const PINCH_TAU_S = 0.05;

/**
 * Lemezjátszó (G2: a 760×408-as rajz egységeiben): a tányér középpontja C, a kar forgáspontja P, a karhossz L
 * (forgáspont → tű), a tű sugara a lemez elején RSTART, a végén REND, pozíció nélkül RMID, nyugalmi karszög REST
 * (fok). A lemez sugara 161 egység; a forgáspont 245, a kar 262 egységre van, a túlnyúlás 17 egység (kb. 16 mm).
 */
export const TT = {
  C: [296, 204] as const,
  P: [526, 120] as const,
  L: 262,
  RSTART: 156,
  REND: 68,
  RMID: 112,
  REST: 100,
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
export function vuFraction(rmsDbfs: number, refDbfs: number = DEFAULT_VU_REF_DBFS): number {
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

/**
 * A nyomógörgő állása (0 = elengedve, 1 = a tengelyhez szorítva) a cél felé. Kevesebb mozgásnál azonnal a helyén:
 * ez állapot, nem forgás.
 */
export function stepPinch(pinch: number, target: number, dt: number, reducedMotion = false): number {
  if (reducedMotion) return target;
  if (!(dt > 0)) return pinch;
  const next = target + (pinch - target) * Math.exp(-dt / PINCH_TAU_S);
  return Math.abs(next - target) < 0.002 ? target : next;
}

/**
 * Egy szalaggal hajtott kerék (orsó, terelőgörgő, nyomógörgő) szögsebessége (rad/s) a sugarából: ω = v / r.
 * A `spin` 0…1 a forgás aránya.
 */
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
