/**
 * „Fotó – élő” orsós magnó (F4): tiszta számítás a mozgásállapotból (DOM és React nélkül).
 * - A tekercsek sugara ugyanabból a `stepMotion` → `reelRadius` értékből jön, mint a rajzolt magnónál; a makett-egységet
 *   területmegmaradással vetítjük a fotó kanonikus előlap-síkjára (a pozíció aránya mindkét rendszerben ugyanaz).
 * - Az orsószög a `reelDeg`; a hátsó és az első perem ugyanazzal a szöggel forog (egy orsó két pereme).
 * - A szalagút végpontjai a `reelTapeTangents` valódi külső érintői (F2).
 */
import { REEL } from "./analogMath";
import type { AnalogMotionState } from "./analogMotion";
import { PHOTO_REEL_CALIBRATION, reelTapeTangents, type Point2D } from "./photoCalibration";
import type { PhotoCrop } from "./photoVu";

/** Szorosabb kivágás a fotós orsós magnóhoz (1600×900 alaplapból, aránytorzítás nélkül). */
export const PHOTO_REEL_CROP: PhotoCrop = { x: 240, y: 12, width: 1080, height: 824 };

const PLANE = PHOTO_REEL_CALIBRATION.canonicalPlane;

/**
 * Az orsókép (`reel_sprite.webp`): 640×640, a középpont (320, 320). A perem külső sugara az alfa-csatornán mérve
 * 295 px (az 50%-os alfa határa, F4).
 */
export const PHOTO_REEL_SPRITE = { size: 640, rimRadius: 295 } as const;

/** Az orsókép oldalhossza kanonikus egységben: a kép pereme pontosan a kalibrált peremsugárra esik. */
export const PHOTO_REEL_SPRITE_CANON = (PLANE.reelRadius / PHOTO_REEL_SPRITE.rimRadius) * PHOTO_REEL_SPRITE.size;

/** A két orsó induló elfordítása (fok), hogy a két orsó küllője ne álljon egyformán. */
export const PHOTO_REEL_DEG_OFFSET: readonly [number, number] = [12, 44];

/**
 * Makett-egységű tekercssugár → kanonikus fotós sugár, területmegmaradással:
 * f = (r² − R0²) / (RMAX² − R0²), r' = √(tMin² + f · (tMax² − tMin²)).
 */
export function photoPackRadius(modelR: number): number {
  const { R0, RMAX } = REEL;
  const { tapeMinRadius: tMin, tapeMaxRadius: tMax } = PLANE;
  const f = Math.min(1, Math.max(0, (modelR * modelR - R0 * R0) / (RMAX * RMAX - R0 * R0)));
  return Math.sqrt(tMin * tMin + f * (tMax * tMax - tMin * tMin));
}

const p1 = (p: Point2D) => `${p.x.toFixed(1)} ${p.y.toFixed(1)}`;

/**
 * A szalag útja a képernyőtérben (1600×900): a bal tekercs külső érintőjétől a bal feszítőgörgő alatt, a fejek és a
 * hajtótengely előtt át a jobb feszítőgörgőig, majd a jobb tekercs érintőjéig. A két végpont a valódi érintő.
 */
export function photoReelTapePath(leftPackR: number, rightPackR: number): string {
  const t = reelTapeTangents(leftPackR, rightPackR);
  const w = PHOTO_REEL_CALIBRATION.tapeWaypoints;
  const lo = w.leftOuterRoller;
  const ro = w.rightOuterRoller;
  return [
    `M${p1(t.left.packScreen)}`,
    `L${p1(t.left.rollerScreen)}`,
    `Q${lo.x} ${lo.y + 18} ${lo.x + 14} ${lo.y + 4}`,
    `L${w.leftInnerRoller.x} ${w.leftInnerRoller.y - 18}`,
    `L${w.headLeft.x} ${w.headLeft.y}`,
    `Q${w.headCenter.x} ${w.headCenter.y + 12} ${w.capstanPinch.x} ${w.capstanPinch.y}`,
    `L${w.rightInnerRoller.x} ${w.rightInnerRoller.y - 16}`,
    `L${ro.x - 10} ${ro.y + 12}`,
    `Q${ro.x + 12} ${ro.y + 12} ${p1(t.right.rollerScreen)}`,
    `L${p1(t.right.packScreen)}`,
  ].join("");
}

export interface PhotoReelFrame {
  /** a két orsó CSS-forgatása (a hátsó és az első perem közös) */
  rotate: [string, string];
  /** a két szalagtekercs CSS-nagyítása (a legnagyobb tekercshez képest) */
  packScale: [string, string];
  /** a szalag útja (SVG `d`) */
  tapeD: string;
}

/** Egy képkocka attribútumai a mozgásállapotból. */
export function photoReelFrame(m: Pick<AnalogMotionState, "reelDeg" | "reelRadius">): PhotoReelFrame {
  const rL = photoPackRadius(m.reelRadius[0]);
  const rR = photoPackRadius(m.reelRadius[1]);
  const tMax = PLANE.tapeMaxRadius;
  const rot = (i: 0 | 1) => `rotate(${(m.reelDeg[i] + PHOTO_REEL_DEG_OFFSET[i]).toFixed(1)}deg)`;
  return {
    rotate: [rot(0), rot(1)],
    packScale: [`scale(${(rL / tMax).toFixed(4)})`, `scale(${(rR / tMax).toFixed(4)})`],
    tapeD: photoReelTapePath(rL, rR),
  };
}
