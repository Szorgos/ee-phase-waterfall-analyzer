/**
 * „Fotó – élő” (2.5D) analóg grafika: kalibráció és tiszta perspektíva-/érintőszámítás (DOM és React nélkül).
 *
 * A koordináták az F1-ben 1:1 felbontással (1600×900, skálázás 1,0) megőrzött alaplapokhoz szólnak.
 * - Orsós magnó: a `rear` és `front` homográfia tiszta függvényből készül a 4-4 sarokból;
 *   a régi, nem használt `leftReelEllipse` / `rightReelEllipse` mezők kimaradtak; a szalag ki- és belépő
 *   pontjai valódi külső érintők a görgők körül (`outerTangent2D`).
 * - VU-mérő: mindkét ablak a saját kanonikus téglalapjából homográfiával vetítődik a 4
 *   `windowQuad` sarokra, így a skála alja és a tű forgáspontja követi a 0°-os alsó peremet (a 12-16-i
 *   jobb oldali szöghiba javítása).
 * - Lemezjátszó: az alaplapra mért ellipszisek és az orsócsap (F2), valamint a hangkar 8 képkockájának közös
 *   forgáspontja, helye és tűhegyei (F1b/F5, `PHOTO_TURNTABLE_ARM_CALIBRATION`).
 *
 * A homográfia csak számításra való, CSS-be nem kerül: a WebKitGTK gyorsítás nélkül elhagyja a 3D-s CSS-transzformáció
 * perspektív osztását, és a rétegek elcsúsznak a fotón. A rajz ezért kizárólag 2D `matrix(a,b,c,d,e,f)`-et használ
 * (`affineAt`, `affineForCircle`), a VU pontjai pedig `projectPoint`-tal, pontosan vetítve készülnek.
 */
import { needleAngleDeg, vuToFraction } from "./analogMath";

export interface Point2D {
  readonly x: number;
  readonly y: number;
}

/** Négyszög sarkai kötött sorrendben: bal felső, jobb felső, jobb alsó, bal alsó. */
export type Quad2D = readonly [Point2D, Point2D, Point2D, Point2D];

/** Oszlopfolytonos 4×4-es homográfia (16 szám). */
export type Matrix4x4 = readonly [
  number, number, number, number,
  number, number, number, number,
  number, number, number, number,
  number, number, number, number,
];

export interface PlateEllipse {
  readonly cx: number;
  readonly cy: number;
  readonly rx: number;
  readonly ry: number;
}

export interface PlateRect {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** A három alaplap közös natív felbontása (F1: 1:1 skálázás). */
export const PHOTO_PLATE_RESOLUTION = { width: 1600, height: 900 } as const;

/* ---------- Homográfia és külső érintő (tiszta segédfüggvények) ---------- */

/** 8×8-as lineáris egyenletrendszer megoldása Gaussian-eliminációval és részleges főelemkiválasztással. */
function solveLinear8(a: number[][], b: number[]): number[] {
  const n = 8;
  const m = a.map((row, i) => [...row, b[i]!]);

  for (let col = 0; col < n; col++) {
    let pivotRow = col;
    let pivotAbs = Math.abs(m[col]![col]!);
    for (let r = col + 1; r < n; r++) {
      const v = Math.abs(m[r]![col]!);
      if (v > pivotAbs) {
        pivotAbs = v;
        pivotRow = r;
      }
    }
    if (pivotAbs < 1e-12) {
      throw new Error("A homográfia-rendszer szinguláris (elfajult négyszög).");
    }
    if (pivotRow !== col) {
      const tmp = m[col]!;
      m[col] = m[pivotRow]!;
      m[pivotRow] = tmp;
    }
    const diag = m[col]![col]!;
    for (let j = col; j <= n; j++) {
      m[col]![j]! /= diag;
    }
    for (let r = 0; r < n; r++) {
      if (r === col) continue;
      const factor = m[r]![col]!;
      for (let j = col; j <= n; j++) {
        m[r]![j]! -= factor * m[col]![j]!;
      }
    }
  }
  return m.map((row) => row[n]!);
}

/**
 * Projektív homográfia számítása a `(0, 0)–(srcW, srcH)` téglalapból a `dstQuad` 4 sarkára.
 * Visszaadott forma: oszlopfolytonos 4×4-es mátrix (16 elem).
 */
export function solveHomography(srcW: number, srcH: number, dstQuad: Quad2D): Matrix4x4 {
  const src: readonly Point2D[] = [
    { x: 0, y: 0 },
    { x: srcW, y: 0 },
    { x: srcW, y: srcH },
    { x: 0, y: srcH },
  ];
  const a: number[][] = [];
  const b: number[] = [];

  for (let i = 0; i < 4; i++) {
    const u = src[i]!.x;
    const v = src[i]!.y;
    const x = dstQuad[i]!.x;
    const y = dstQuad[i]!.y;
    a.push([u, v, 1, 0, 0, 0, -u * x, -v * x]);
    b.push(x);
    a.push([0, 0, 0, u, v, 1, -u * y, -v * y]);
    b.push(y);
  }

  const [h00, h01, h02, h10, h11, h12, h20, h21] = solveLinear8(a, b) as [
    number, number, number, number, number, number, number, number,
  ];
  return [
    h00, h10, 0, h20,
    h01, h11, 0, h21,
    0, 0, 1, 0,
    h02, h12, 0, 1,
  ];
}

/** Pont előrevetítése oszlopfolytonos homográfián keresztül. */
export function projectPoint(m: Matrix4x4, u: number, v: number): Point2D {
  const x = m[0] * u + m[4] * v + m[12];
  const y = m[1] * u + m[5] * v + m[13];
  const w = m[3] * u + m[7] * v + m[15];
  if (Math.abs(w) < 1e-12) {
    throw new Error("A vetített pont a végtelenbe esik (w ≈ 0).");
  }
  return { x: x / w, y: y / w };
}

/** 2D affin leképezés, a CSS és az SVG `matrix(a,b,c,d,e,f)` sorrendjében. */
export type Affine2D = readonly [number, number, number, number, number, number];

/** A homográfia helyi (Jacobi-) közelítése a `p` pontban: a helyi (0, 0) pontosan a `p` képére kerül. */
export function affineAt(m: Matrix4x4, p: Point2D): Affine2D {
  const w = m[3] * p.x + m[7] * p.y + m[15];
  const { x, y } = projectPoint(m, p.x, p.y);
  return [(m[0] - x * m[3]) / w, (m[1] - y * m[3]) / w, (m[4] - x * m[7]) / w, (m[5] - y * m[7]) / w, x, y];
}

/**
 * Affin közelítés egy `center` körül forgó laphoz. Perspektívában a kör képe ellipszis, de a kör középpontjának képe
 * nem az ellipszis középpontja. Itt a helyi (0, 0) a `radius` sugarú kör képének (az ellipszisnek) a középpontjára
 * kerül, így ez a kör a fotón a helyén látszik; a többi sugáron az eltérés az `affineAt`-hez képest kisebb.
 */
export function affineForCircle(m: Matrix4x4, center: Point2D, radius: number): Affine2D {
  const [a, b, c, d, e, f] = affineAt(m, center);
  const g = Math.hypot(m[3], m[7]);
  if (g < 1e-12) return [a, b, c, d, e, f]; // nincs perspektíva: a közelítés pontos
  // a perspektíva irányába eső átmérő két végpontjának képe az ellipszis egy átmérője
  const ux = (m[3] / g) * radius;
  const uy = (m[7] / g) * radius;
  const p = projectPoint(m, center.x + ux, center.y + uy);
  const q = projectPoint(m, center.x - ux, center.y - uy);
  return [a, b, c, d, (p.x + q.x) / 2, (p.y + q.y) / 2];
}

export function applyAffine(m: Affine2D, u: number, v: number): Point2D {
  return { x: m[0] * u + m[2] * v + m[4], y: m[1] * u + m[3] * v + m[5] };
}

/** `matrix(...)` szöveg; a CSS `transform` és az SVG `transform` attribútum is elfogadja. */
export function affineToMatrix(m: Affine2D): string {
  return `matrix(${m.map((n, i) => n.toFixed(i < 4 ? 5 : 2)).join(",")})`;
}

/** A 2D projektív 3×3 al-mátrix inverze oszlopfolytonos `Matrix4x4` alakban (képernyő → kanonikus sík). */
export function invertHomography(m: Matrix4x4): Matrix4x4 {
  const a = m[0], b = m[4], c = m[12];
  const d = m[1], e = m[5], f = m[13];
  const g = m[3], h = m[7], i = m[15];
  const det =
    a * (e * i - f * h) -
    b * (d * i - f * g) +
    c * (d * h - e * g);
  if (Math.abs(det) < 1e-15) {
    throw new Error("A homográfia nem invertálható.");
  }
  const s = 1 / det;
  const i00 = (e * i - f * h) * s;
  const i01 = (c * h - b * i) * s;
  const i02 = (b * f - c * e) * s;
  const i10 = (f * g - d * i) * s;
  const i11 = (a * i - c * g) * s;
  const i12 = (c * d - a * f) * s;
  const i20 = (d * h - e * g) * s;
  const i21 = (b * g - a * h) * s;
  const i22 = (a * e - b * d) * s;
  return [
    i00, i10, 0, i20,
    i01, i11, 0, i21,
    0, 0, 1, 0,
    i02, i12, 0, i22,
  ];
}

export interface OuterTangentResult {
  readonly normalRad: number;
  readonly ta: Point2D;
  readonly tb: Point2D;
}

/**
 * Két kör közös külső érintője (mindkét kör az egyenes ugyanazon oldalán van).
 * A `side` (±1) választja ki a bal vagy jobb oldali külső érintőt az `a → b` iránytól mérve.
 */
export function outerTangent2D(
  a: Point2D,
  ra: number,
  b: Point2D,
  rb: number,
  side: 1 | -1
): OuterTangentResult {
  const dx = b.x - a.x;
  const dy = b.y - a.y;
  const dist = Math.hypot(dx, dy);
  if (dist < 1e-9) {
    throw new Error("A két kör középpontja egybeesik.");
  }
  const cosTheta = Math.max(-1, Math.min(1, (ra - rb) / dist));
  const normalRad = Math.atan2(dy, dx) + side * Math.acos(cosTheta);
  const ux = Math.cos(normalRad);
  const uy = Math.sin(normalRad);
  return {
    normalRad,
    ta: { x: a.x + ra * ux, y: a.y + ra * uy },
    tb: { x: b.x + rb * ux, y: b.y + rb * uy },
  };
}

/* ---------- Orsós magnó kalibráció ---------- */

export const PHOTO_REEL_CALIBRATION = {
  canonicalPlane: {
    width: 1000,
    height: 880,
    reelRadius: 280,
    tapeMinRadius: 122,
    tapeMaxRadius: 258,
    leftHub: { x: 223.2, y: 181.2 } satisfies Point2D,
    rightHub: { x: 816.1, y: 179.7 } satisfies Point2D,
  },
  /** A hátsó orsó-/tekercssík 4 sarka (1600×900 képernyőtér). */
  rearFaceplateQuad: [
    { x: 448, y: 102 },
    { x: 1162, y: 166 },
    { x: 1216, y: 788 },
    { x: 452, y: 804 },
  ] satisfies Quad2D,
  /** Az első orsóperem-sík 4 sarka: a hátsótól előre eltolva az előlap-normális mentén. */
  frontFaceplateQuad: [
    { x: 459, y: 97 },
    { x: 1171, y: 161 },
    { x: 1225, y: 783 },
    { x: 463, y: 799 },
  ] satisfies Quad2D,
  hubCaps: {
    left: { x: 568, y: 176, width: 136, height: 140 } satisfies PlateRect,
    right: { x: 1000, y: 211, width: 122, height: 126 } satisfies PlateRect,
  },
  tapeWaypoints: {
    leftOuterRoller: { x: 544, y: 535 } satisfies Point2D,
    leftInnerRoller: { x: 624, y: 514 } satisfies Point2D,
    headLeft: { x: 714, y: 540 } satisfies Point2D,
    headCenter: { x: 844, y: 562 } satisfies Point2D,
    capstanPinch: { x: 986, y: 566 } satisfies Point2D,
    rightInnerRoller: { x: 1076, y: 532 } satisfies Point2D,
    rightOuterRoller: { x: 1154, y: 556 } satisfies Point2D,
    /** A két külső feszítőgörgő sugara kanonikus előlap-egységben (kb. 16 px a képen). */
    rollerCanonicalRadius: 22,
  },
  counterDisplayRect: { x: 1054, y: 602, width: 94, height: 46 } satisfies PlateRect,
} as const;

export const REEL_REAR_HOMOGRAPHY: Matrix4x4 = solveHomography(
  PHOTO_REEL_CALIBRATION.canonicalPlane.width,
  PHOTO_REEL_CALIBRATION.canonicalPlane.height,
  PHOTO_REEL_CALIBRATION.rearFaceplateQuad
);

export const REEL_FRONT_HOMOGRAPHY: Matrix4x4 = solveHomography(
  PHOTO_REEL_CALIBRATION.canonicalPlane.width,
  PHOTO_REEL_CALIBRATION.canonicalPlane.height,
  PHOTO_REEL_CALIBRATION.frontFaceplateQuad
);

const REEL_REAR_INV_HOMOGRAPHY: Matrix4x4 = invertHomography(REEL_REAR_HOMOGRAPHY);

/**
 * A két orsó 2D síkja (bal, jobb): a helyi (0, 0) az orsó tengelye. A `tapeMinRadius` sugarú kör, vagyis az álló agysapka
 * körüli gyűrű kerül pontosan a helyére, mert ott látszana legjobban, ha a forgó korong és az agy nem egytengelyű.
 */
const reelPlanes = (m: Matrix4x4): readonly [Affine2D, Affine2D] => {
  const { leftHub, rightHub, tapeMinRadius } = PHOTO_REEL_CALIBRATION.canonicalPlane;
  return [affineForCircle(m, leftHub, tapeMinRadius), affineForCircle(m, rightHub, tapeMinRadius)];
};
export const REEL_REAR_PLANES = reelPlanes(REEL_REAR_HOMOGRAPHY);
export const REEL_FRONT_PLANES = reelPlanes(REEL_FRONT_HOMOGRAPHY);

export interface ReelSideTapeTangent {
  /** Érintőpont a tekercsen (kanonikus előlap-síkban). */
  readonly packCanonical: Point2D;
  /** Érintőpont a külső görgőn (kanonikus előlap-síkban). */
  readonly rollerCanonical: Point2D;
  /** A görgő középpontja kanonikus előlap-síkban. */
  readonly rollerCenterCanonical: Point2D;
  /** Érintőpont a kirajzolt tekercsen (1600×900 képernyőtér, az orsó 2D síkjával). */
  readonly packScreen: Point2D;
  /** Érintőpont a külső görgőn (1600×900 képernyőtér). */
  readonly rollerScreen: Point2D;
}

/**
 * A bal és jobb szalagtekercs valódi külső érintője a külső feszítőgörgőkhöz.
 * A görgők középpontjait visszavetítjük a kanonikus síkba, ott számoljuk a külső érintőt
 * (`outerTangent2D`), majd előrevetítjük a `1600×900`-as képernyőtérbe.
 */
export function reelTapeTangents(
  leftPackR: number,
  rightPackR: number
): { left: ReelSideTapeTangent; right: ReelSideTapeTangent } {
  const { leftHub, rightHub } = PHOTO_REEL_CALIBRATION.canonicalPlane;
  const { leftOuterRoller, rightOuterRoller, rollerCanonicalRadius } = PHOTO_REEL_CALIBRATION.tapeWaypoints;

  const leftRollerCan = projectPoint(REEL_REAR_INV_HOMOGRAPHY, leftOuterRoller.x, leftOuterRoller.y);
  const rightRollerCan = projectPoint(REEL_REAR_INV_HOMOGRAPHY, rightOuterRoller.x, rightOuterRoller.y);

  // A bal tekercsről lefelé a bal oldalon (+1), a jobb tekercsre alulról a jobb oldalon (-1) fut a szalag.
  const tL = outerTangent2D(leftHub, leftPackR, leftRollerCan, rollerCanonicalRadius, 1);
  const tR = outerTangent2D(rightHub, rightPackR, rightRollerCan, rollerCanonicalRadius, -1);

  return {
    left: {
      packCanonical: tL.ta,
      rollerCanonical: tL.tb,
      rollerCenterCanonical: leftRollerCan,
      packScreen: applyAffine(REEL_REAR_PLANES[0], tL.ta.x - leftHub.x, tL.ta.y - leftHub.y),
      rollerScreen: projectPoint(REEL_REAR_HOMOGRAPHY, tL.tb.x, tL.tb.y),
    },
    right: {
      packCanonical: tR.ta,
      rollerCanonical: tR.tb,
      rollerCenterCanonical: rightRollerCan,
      packScreen: applyAffine(REEL_REAR_PLANES[1], tR.ta.x - rightHub.x, tR.ta.y - rightHub.y),
      rollerScreen: projectPoint(REEL_REAR_HOMOGRAPHY, tR.tb.x, tR.tb.y),
    },
  };
}

/* ---------- VU-mérő kalibráció (homográfia mindkét ablakra) ---------- */

export interface PhotoVuPeakLamp {
  readonly cx: number;
  readonly cy: number;
  readonly rx: number;
  readonly ry: number;
}

export interface PhotoVuSideCalibration {
  readonly windowQuad: Quad2D;
  readonly peakLamp: PhotoVuPeakLamp;
  readonly homography: Matrix4x4;
}

/** Kanonikus (síkbeli) VU-ablak, amelyet a 4 `windowQuad` sarokra vetítünk. */
export const PHOTO_VU_CANONICAL = {
  width: 400,
  height: 260,
  /** A tű forgáspontja az ablak alsó éle alatt (a valódi ablak alsó, 0°-os peremével párhuzamos síkban). */
  pivot: { x: 200, y: 312 } satisfies Point2D,
  arcRadius: 216,
  subArcRadius: 186,
  tickOuterRadius: 234,
} as const;

const VU_LEFT_QUAD: Quad2D = [
  { x: 376, y: 250 },
  { x: 806, y: 276 },
  { x: 806, y: 542 },
  { x: 376, y: 542 },
];

const VU_RIGHT_QUAD: Quad2D = [
  { x: 954, y: 286 },
  { x: 1308, y: 308 },
  { x: 1308, y: 542 },
  { x: 954, y: 542 },
];

export const PHOTO_VU_CALIBRATION: { left: PhotoVuSideCalibration; right: PhotoVuSideCalibration } = {
  left: {
    windowQuad: VU_LEFT_QUAD,
    peakLamp: { cx: 274, cy: 424, rx: 26, ry: 31 },
    homography: solveHomography(PHOTO_VU_CANONICAL.width, PHOTO_VU_CANONICAL.height, VU_LEFT_QUAD),
  },
  right: {
    windowQuad: VU_RIGHT_QUAD,
    peakLamp: { cx: 1414, cy: 456, rx: 21, ry: 26 },
    homography: solveHomography(PHOTO_VU_CANONICAL.width, PHOTO_VU_CANONICAL.height, VU_RIGHT_QUAD),
  },
};

/** Polár → kanonikus VU-ablak pont (`angleDeg`: 0° függőlegesen felfelé, + jobbra). */
export function vuCanonicalPolarPoint(radius: number, angleDeg: number): Point2D {
  const rad = ((angleDeg - 90) * Math.PI) / 180;
  return {
    x: PHOTO_VU_CANONICAL.pivot.x + radius * Math.cos(rad),
    y: PHOTO_VU_CANONICAL.pivot.y + radius * Math.sin(rad),
  };
}

/** VU-érték (−20…+3) vetített képernyőpontja (`1600×900`) az `analogMath` feszültségarányos skálájából. */
export function vuScalePointScreen(side: "left" | "right", vu: number, radius = PHOTO_VU_CANONICAL.arcRadius): Point2D {
  const angleDeg = needleAngleDeg(vuToFraction(vu));
  const p = vuCanonicalPolarPoint(radius, angleDeg);
  return projectPoint(PHOTO_VU_CALIBRATION[side].homography, p.x, p.y);
}

/** Pont ellenőrzése a konvex/trapéz `windowQuad` belsejében. */
export function isPointInVuWindow(side: "left" | "right", p: Point2D, marginPx = 0): boolean {
  const [tl, tr, br, bl] = PHOTO_VU_CALIBRATION[side].windowQuad;
  const xMin = Math.max(tl.x, bl.x) + marginPx;
  const xMax = Math.min(tr.x, br.x) - marginPx;
  if (p.x < xMin || p.x > xMax) return false;
  const tx = (p.x - tl.x) / (tr.x - tl.x);
  const bx = (p.x - bl.x) / (br.x - bl.x);
  const yTop = tl.y + tx * (tr.y - tl.y) + marginPx;
  const yBot = bl.y + bx * (br.y - bl.y) - marginPx;
  return p.y >= yTop && p.y <= yBot;
}

/* ---------- Lemezjátszó kalibráció ---------- */

/** A `turntable_plate.webp` (`1600×900`) képen közvetlenül mért ellipszisek és orsócsap. */
export const PHOTO_TURNTABLE_PLATE_CALIBRATION = {
  platterVinylEllipse: { cx: 711, cy: 338, rx: 400, ry: 111 } satisfies PlateEllipse,
  centerLabelEllipse: { cx: 711, cy: 328, rx: 132, ry: 38 } satisfies PlateEllipse,
  spindlePin: { x: 711, baseY: 326, topY: 299 },
  /**
   * A stroboszkóp-pöttyök kúpos sávja: a felső és az alsó perem ellipszise a fotó képpontjaiból illesztve (átlagos
   * eltérés 0,2–0,3 képpont). A fotó a bal és a jobb oldalon nem egészen szimmetrikus, ezért a két vízszintes félsugár
   * külön szám. A `rows` a három pöttysor helye a két perem között (0 = felső, 1 = alsó perem), a `halfHeight` a pötty
   * fél magassága ugyanebben az egységben.
   */
  strobeBand: {
    top: { cx: 694.5, cy: 373.9, rxLeft: 389.3, rxRight: 422, ry: 117.4 },
    bottom: { cx: 696.7, cy: 396, rxLeft: 408.1, rxRight: 436.4, ry: 125.5 },
    rows: [
      { v: 0.24, halfHeight: 0.076 },
      { v: 0.55, halfHeight: 0.07 },
      { v: 0.84, halfHeight: 0.061 },
    ],
    /** pöttyök száma egy sorban, a teljes körön (a fotón soronként 171–212, átlagosan kb. 190) */
    dotCount: 180,
    /** a pötty fél szélessége fokban (az osztás 2°) */
    halfWidthDeg: 0.33,
    /** a tisztított sáv és a pöttyfény képének helye az alaplapon */
    rect: { x: 284, y: 340, width: 860, height: 188 } satisfies PlateRect,
  },
} as const;

/**
 * Lemezjátszó hangkar (F1b/F5): az új 3D-s render-kör 8 képkockája (0 = parkoló, 1 = külső barázda … 7 = belső
 * kifutás) közös forgásponttal. Az F1b a képkockákat az alfa-befoglalóik uniójára vágta (+2 px); a téglalapok és a
 * tűhegyek a `1600×900`-as képtérben vannak (a forráskalibráció `stylusTip` értékei, ellenőrizve: a fejkagyló alsó
 * elülső sarka).
 */
export const PHOTO_TURNTABLE_ARM_CALIBRATION = {
  pivot: { x: 1292.6, y: 287.5 } satisfies Point2D,
  /** a 8 képkocka közös helye (a forrás `frameCanvasRect` = 760, 184, 720×328 kivágva) */
  frameRect: { x: 822, y: 225, width: 604, height: 230 } satisfies PlateRect,
  /** az álló kardántalp a kartámasszal (a forrás `gimbalBaseRect` = 1120, 286, 300×158 kivágva) */
  baseRect: { x: 1212, y: 296, width: 190, height: 102 } satisfies PlateRect,
  stylusTips: [
    { x: 1131.1, y: 451.8 },
    { x: 947.1, y: 435.4 },
    { x: 920.8, y: 425.5 },
    { x: 897.4, y: 415.4 },
    { x: 876.7, y: 405.1 },
    { x: 858.8, y: 394.6 },
    { x: 843.9, y: 384.1 },
    { x: 831.8, y: 373.5 },
  ] satisfies readonly Point2D[],
  /** az orsócsap körvonala a fotón: a forgó címke fölé ugyanebből a fotóból újra kirajzolódik */
  spindlePin: { x: 703.5, y: 296, width: 18, height: 35, capRadius: 7 },
} as const;
