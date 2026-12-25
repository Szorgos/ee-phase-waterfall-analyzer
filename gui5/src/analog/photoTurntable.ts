/**
 * „Fotó – élő” lemezjátszó (F5): tiszta számítás a mozgásállapotból (DOM és React nélkül).
 * - A kar ugyanabból a `stepMotion` → `armDeg` értékből mozog, mint a rajzolt lemezjátszónál (`stepArm` simítás,
 *   álló gépnél parkol, szünetben a helyén marad, pozíció nélkül a lemez közepén). A szögből a „karfázis” lesz:
 *   0 = parkoló képkocka, 1 = külső barázda … 7 = belső kifutás (`photoArmPhase`).
 * - A 8 képkocka közti folyamatos mozgás (`photoArmFrame`): a lemezen a félúton legközelebbi képkocka látszik, a közös
 *   forgáspont körül elforgatva és kicsit nagyítva úgy, hogy a tűhegye pontosan a két szomszédos képkocka tűhegye
 *   közti egyenesen legyen. Így a tű nem ugrik, csak egy réteg látszik (nincs áttűnés), és a félúti váltáskor a két
 *   képkocka már egyformán közel van egymáshoz. A parkoló → külső barázda szakaszon (más a kar rálátása) a két
 *   képkocka áttűnik.
 */
import { armAngleForRadius, clamp, stylusPoint, TT } from "./analogMath";
import { PHOTO_TURNTABLE_ARM_CALIBRATION, type Point2D } from "./photoCalibration";
import type { PhotoCrop } from "./photoVu";

/** Szorosabb kivágás a fotós lemezjátszóhoz (1600×900 alaplapból, aránytorzítás nélkül). */
export const PHOTO_TT_CROP: PhotoCrop = { x: 75, y: 190, width: 1450, height: 680 };

const ARM = PHOTO_TURNTABLE_ARM_CALIBRATION;
export const PHOTO_ARM_FRAME_COUNT = ARM.stylusTips.length;
/** az utolsó (belső kifutás) képkocka fázisa */
export const PHOTO_ARM_PHASE_MAX = PHOTO_ARM_FRAME_COUNT - 1;

/** a kar szöge a lemez elején (külső barázda) és a végén (belső kifutás), a rajzolt lemezjátszó geometriájában */
const A_OUTER = armAngleForRadius(TT.RSTART);

/**
 * A karszög (`armDeg`, fok) → karfázis (0…7). A parkoló és a külső barázda között a szöggel arányos (a kar a
 * támaszról a lemezre lendül); a lemezen a tű sugarából visszaszámolt pozícióval arányos (a képkockák a
 * barázdaterületet egyenletesen osztják).
 */
export function photoArmPhase(armDeg: number): number {
  if (armDeg <= A_OUTER) return clamp((armDeg - TT.REST) / (A_OUTER - TT.REST), 0, 1);
  const [sx, sy] = stylusPoint(armDeg);
  const rg = Math.hypot(sx - TT.C[0], sy - TT.C[1]);
  const g = clamp((TT.RSTART - rg) / (TT.RSTART - TT.REND), 0, 1);
  return 1 + g * (PHOTO_ARM_PHASE_MAX - 1);
}

export interface PhotoArmFrame {
  /** a 8 képkocka átlátszatlansága (0 = rejtett) */
  opacity: number[];
  /** a karcsoport SVG-transzformációja (üres: a képkocka a saját helyén) */
  transform: string;
  /** a tűhegy helye (1600×900) */
  tip: Point2D;
  /** a látható (vagy áttűnéskor az erősebb) képkocka */
  active: number;
}

const lerp = (a: Point2D, b: Point2D, t: number): Point2D => ({ x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t });
const r3 = (n: number) => (Math.round(n * 1000) / 1000).toString();

/**
 * A `j`. képkocka elforgatása és nagyítása a forgáspont körül úgy, hogy a tűhegye a `target` pontra essen
 * (SVG-transzformáció; azonos képkockánál üres).
 */
export function photoArmTransform(j: number, target: Point2D): string {
  const p = ARM.pivot;
  const tip = ARM.stylusTips[j]!;
  const a0 = Math.atan2(tip.y - p.y, tip.x - p.x);
  const a1 = Math.atan2(target.y - p.y, target.x - p.x);
  const deg = ((a1 - a0) * 180) / Math.PI;
  const s = Math.hypot(target.x - p.x, target.y - p.y) / Math.hypot(tip.x - p.x, tip.y - p.y);
  if (Math.abs(deg) < 0.0005 && Math.abs(s - 1) < 0.00001) return "";
  return `rotate(${r3(deg)} ${p.x} ${p.y}) translate(${p.x} ${p.y}) scale(${(Math.round(s * 1e5) / 1e5).toString()}) translate(${-p.x} ${-p.y})`;
}

/** Egy képkocka a karfázisból (0…7): melyik kép látszik, mennyire, és hogyan áll. */
export function photoArmFrame(phase: number): PhotoArmFrame {
  const u = clamp(Number.isFinite(phase) ? phase : 0, 0, PHOTO_ARM_PHASE_MAX);
  const opacity = new Array<number>(PHOTO_ARM_FRAME_COUNT).fill(0);
  const tips = ARM.stylusTips;
  if (u < 1) {
    // parkoló → külső barázda: áttűnés a saját helyükön (más a rálátás, a forgatás nem vinné át)
    const t = Math.round(u * 1000) / 1000;
    opacity[0] = 1 - t;
    opacity[1] = t;
    return { opacity, transform: "", tip: lerp(tips[0]!, tips[1]!, t), active: t < 0.5 ? 0 : 1 };
  }
  const k = Math.min(PHOTO_ARM_PHASE_MAX - 1, Math.floor(u));
  const t = u - k;
  const target = lerp(tips[k]!, tips[k + 1]!, t);
  const j = t < 0.5 ? k : k + 1;
  opacity[j] = 1;
  return { opacity, transform: photoArmTransform(j, target), tip: target, active: j };
}
