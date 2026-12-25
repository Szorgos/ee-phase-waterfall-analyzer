/**
 * „Fotó – élő” VU-mérőpár (F6): tiszta számítás a fotóalaplapra rajzolt skálához, tűhöz és kivágásokhoz.
 * A skála a kanonikus VU-ablakban van megadva (`PHOTO_VU_CANONICAL`, 400×260), és ablakonként a F2-ben mért homográfia
 * (`PHOTO_VU_CALIBRATION[side].homography`) vetíti a fotó két ablakára. A vetítést itt, pontonként számoljuk: a rajz
 * kész képponti koordinátákat kap, 3D-s CSS nélkül (gyorsítás nélkül a WebKitGTK azt torzan rajzolná). A skálajelek és a tű ugyanabból a láncból jönnek
 * (`vuToFraction` → `needleAngleDeg`), amelyik a többi VU-stílus tűjét forgatja, ezért 0 VU-nál a tű a „0” jelre mutat.
 */
import { needleAngleDeg, vuToFraction } from "./analogMath";
import {
  affineAt,
  affineToMatrix,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_VU_CALIBRATION,
  PHOTO_VU_CANONICAL,
  projectPoint,
  type Affine2D,
  type Point2D,
} from "./photoCalibration";

/** Az 1600×900-as alaplap egy téglalap alakú kivágása (képpontban). */
export interface PhotoCrop {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** A teljes alaplap. */
export const PHOTO_FULL_CROP: PhotoCrop = { x: 0, y: 0, width: PHOTO_PLATE_RESOLUTION.width, height: PHOTO_PLATE_RESOLUTION.height };

/** Szorosabb kivágás a fotós VU-mérőpárhoz széles helyen (1600×900 alaplapból, aránytorzítás nélkül). */
export const PHOTO_VU_WIDE_CROP: PhotoCrop = { x: 120, y: 50, width: 1360, height: 740 };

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

export type PhotoVuSide = "left" | "right";

/** A tű hossza a forgásponttól (a skálaív fölé ér), kanonikus egységben. */
export const PHOTO_VU_NEEDLE_LEN = PHOTO_VU_CANONICAL.arcRadius + 10;

const rad = (deg: number): number => (deg * Math.PI) / 180;
const f2 = (n: number): number => Math.round(n * 100) / 100;

/**
 * A tű SVG-`matrix`-a a fotó képterében. A tű helyi rajza a forgáspontból (0, 0) felfelé, a (0, −PHOTO_VU_NEEDLE_LEN)
 * hegyig tart; a forgáspont és a hegy pontosan vetített (egyenes képe egyenes), csak a pár képpontos vastagság közelítés.
 */
export function photoVuNeedleTransform(side: PhotoVuSide, x: number): string {
  const h = PHOTO_VU_CALIBRATION[side].homography;
  // tizedfokra kerekítve: álló tűnél a képkocka nem ír a DOM-ba
  const t = rad(Number(needleAngleDeg(x).toFixed(1)));
  const [cos, sin] = [Math.cos(t), Math.sin(t)];
  const at = (r: number): Point2D => ({ x: P.x + r * sin, y: P.y - r * cos });
  const base = projectPoint(h, P.x, P.y);
  const tipCan = at(PHOTO_VU_NEEDLE_LEN);
  const tip = projectPoint(h, tipCan.x, tipCan.y);
  const j = affineAt(h, at(PHOTO_VU_NEEDLE_LEN / 2));
  return affineToMatrix([
    j[0] * cos + j[2] * sin,
    j[1] * cos + j[3] * sin,
    (base.x - tip.x) / PHOTO_VU_NEEDLE_LEN,
    (base.y - tip.y) / PHOTO_VU_NEEDLE_LEN,
    base.x,
    base.y,
  ]);
}

/** Pont a skálán (`a`: SVG-szög, a +x tengelytől), a kanonikus ablakban. */
function polar(r: number, a: number): Point2D {
  return { x: P.x + r * Math.cos(rad(a)), y: P.y + r * Math.sin(rad(a)) };
}

/** Körív-sáv (középsugár, vastagság) pontosan vetített, kitöltendő körvonala. */
export function photoVuArcBand(side: PhotoVuSide, r: number, width: number, a1: number, a2: number): string {
  const h = PHOTO_VU_CALIBRATION[side].homography;
  const n = Math.max(2, Math.ceil(Math.abs(a2 - a1) / 1.5));
  const edge = (radius: number) =>
    Array.from({ length: n + 1 }, (_, k) => {
      const c = polar(radius, a1 + ((a2 - a1) * k) / n);
      const p = projectPoint(h, c.x, c.y);
      return `${f2(p.x)} ${f2(p.y)}`;
    });
  return `M${edge(r + width / 2).join("L")}L${edge(r - width / 2).reverse().join("L")}Z`;
}

export interface PhotoVuTick {
  readonly x1: number;
  readonly y1: number;
  readonly x2: number;
  readonly y2: number;
  /** vonalvastagság a képtérben */
  readonly width: number;
}

/** Sugárirányú skálavonás r1 → r2 között, pontosan vetítve; a vastagság a vonás közepén érvényes helyi nagyításból. */
export function photoVuTick(side: PhotoVuSide, r1: number, r2: number, a: number, width: number): PhotoVuTick {
  const h = PHOTO_VU_CALIBRATION[side].homography;
  const c1 = polar(r1, a);
  const c2 = polar(r2, a);
  const p1 = projectPoint(h, c1.x, c1.y);
  const p2 = projectPoint(h, c2.x, c2.y);
  const j = affineAt(h, polar((r1 + r2) / 2, a));
  const along = Math.hypot(j[0] * Math.cos(rad(a)) + j[2] * Math.sin(rad(a)), j[1] * Math.cos(rad(a)) + j[3] * Math.sin(rad(a)));
  return {
    x1: f2(p1.x),
    y1: f2(p1.y),
    x2: f2(p2.x),
    y2: f2(p2.y),
    width: f2((width * Math.abs(j[0] * j[3] - j[1] * j[2])) / along),
  };
}

/** Az ablak síkjának helyi 2D mátrixa egy kanonikus pontban (feliratokhoz): a helyi (0, 0) a pont képe. */
export function photoVuLocal(side: PhotoVuSide, p: Point2D): Affine2D {
  return affineAt(PHOTO_VU_CALIBRATION[side].homography, p);
}

/** Felirat helye a skálán (r sugár, `a` szög): SVG-`matrix`. */
export function photoVuLabelTransform(side: PhotoVuSide, r: number, a: number): string {
  return affineToMatrix(photoVuLocal(side, polar(r, a)));
}

/** Az ablak befoglaló téglalapja a fotón: az ablak SVG-je pontosan ekkora, így a tű alja az ablak alsó pereménél ér véget. */
export function photoVuWindowBox(side: PhotoVuSide): PhotoCrop {
  const q = PHOTO_VU_CALIBRATION[side].windowQuad;
  const xs = q.map((p) => p.x);
  const ys = q.map((p) => p.y);
  const x = Math.min(...xs);
  const y = Math.min(...ys);
  return { x, y, width: Math.max(...xs) - x, height: Math.max(...ys) - y };
}
