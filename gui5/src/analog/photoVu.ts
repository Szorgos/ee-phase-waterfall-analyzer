/**
 * „Fotó – élő” VU-mérőpár (F6): tiszta számítás a fotóalaplapra rajzolt skálához, tűhöz és kivágásokhoz.
 * A skála a kanonikus VU-ablakban készül (`PHOTO_VU_CANONICAL`, 400×260), és ablakonként a F2-ben mért homográfia
 * (`PHOTO_VU_CALIBRATION[side].matrix3d`) vetíti a fotó két ablakára. A skálajelek és a tű ugyanabból a láncból jönnek
 * (`vuToFraction` → `needleAngleDeg`), amelyik a többi VU-stílus tűjét forgatja, ezért 0 VU-nál a tű a „0” jelre mutat.
 */
import { needleAngleDeg, vuToFraction } from "./analogMath";
import { PHOTO_PLATE_RESOLUTION, PHOTO_VU_CANONICAL } from "./photoCalibration";

/** Az 1600×900-as alaplap egy téglalap alakú kivágása (képpontban). */
export interface PhotoCrop {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** A teljes alaplap. */
export const PHOTO_FULL_CROP: PhotoCrop = { x: 0, y: 0, width: PHOTO_PLATE_RESOLUTION.width, height: PHOTO_PLATE_RESOLUTION.height };

/** E szélesség (CSS-képpont) alatt a két mérő egymás alá kerül, mérőnként külön kivágással (a tulajdonos döntése). */
export const PHOTO_VU_NARROW_PX = 600;

/**
 * Telefonos kivágások a `vu_plate.webp`-ből: mérőnként az ablak, a csúcslámpa, a „0 VU = …” felirat és az L/R jelölés.
 * A két kivágás egyforma méretű, így a két mérő ugyanakkora nagyításban látszik (a jobb a fotón is kisebb).
 */
export const PHOTO_VU_CROPS: readonly [PhotoCrop, PhotoCrop] = [
  { x: 232, y: 212, width: 620, height: 480 },
  { x: 896, y: 222, width: 620, height: 480 },
];

/**
 * A „0 VU = … dBFS” felirat helye az alaplapon: az ablak alatti sima előlapon, az ablak közepe alatt (a tű soha nem
 * keresztezi). A jobb mérő a fotón kisebb, ezért a betűje is.
 */
export const PHOTO_VU_REF_LABEL: readonly [{ x: number; y: number; size: number }, { x: number; y: number; size: number }] = [
  { x: 591, y: 599, size: 18 },
  { x: 1131, y: 605, size: 15 },
];

const P = PHOTO_VU_CANONICAL.pivot;

/** A skála SVG-szöge (fok, a +x tengelytől) egy VU-értéknél: a tű függőlegesből forog el. */
export function photoVuScaleAngle(vu: number): number {
  return -90 + needleAngleDeg(vuToFraction(vu));
}

/** A tű forgatása a kanonikus ablakban (`rotate(szög px py)`, a közös `needleAngleDeg` szerint). */
export function photoVuNeedleTransform(x: number): string {
  return `rotate(${needleAngleDeg(x).toFixed(1)} ${P.x} ${P.y})`;
}
