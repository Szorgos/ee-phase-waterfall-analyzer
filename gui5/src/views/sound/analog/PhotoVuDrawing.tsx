import { memo, useRef } from "react";
import { DEFAULT_VU_REF_DBFS, needleAngleDeg, vuToFraction } from "@/analog/analogMath";
import {
  homographyToCssMatrix3d,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_VU_CALIBRATION,
  PHOTO_VU_CANONICAL,
} from "@/analog/photoCalibration";
import {
  PHOTO_FULL_CROP,
  PHOTO_VU_CROPS,
  PHOTO_VU_NARROW_PX,
  PHOTO_VU_REF_LABEL,
  photoVuNeedleTransform,
  photoVuScaleAngle,
  type PhotoCrop,
} from "@/analog/photoVu";
import plateUrl from "@/assets/plates/vu_plate.webp";
import { anFont, paint, v, type DrawingProps, type PartEl, type PartMap } from "./common";
import { arcPath, f1, pt } from "./geometry";
import { useFitStage, useNarrowHost } from "./photoStage";
import { vuRefLabel, type VuDrawingProps } from "./VuDrawing";

/**
 * „Fotó – élő” VU-mérőpár (F6). Fotóalaplap (két üres, borostyán ablak és két csúcslámpa), rá vetítve:
 * - ablakonként a skála és a tű a kanonikus VU-ablakban, a F2-ben mért homográfiával (CSS `matrix3d`), így a skála
 *   alja a fotó ablakának alsó peremét követi, és a jobb ablak sem torzul;
 * - a csúcslámpán sötétítő fátyol (nem világít) vagy fény (világít), a `peakLampL/R` jelből;
 * - a „0 VU = … dBFS” felirat az ablak alatti előlapon, a választott referenciából.
 * A tű a közös `stepNeedle` ballisztikával mozog (`useAnalogAnimation`, `applyPhotoVuFrame`); a dBFS-számkijelzés az
 * `AnalogStage`-ben marad. Gomb nincs a rajzon (V0). Keskeny helyen a két mérő egymás alá kerül, mérőnként külön
 * kivágással.
 */

/** A képkockánként (vagy a referencia váltásakor) változó elemek. */
export const PHOTO_VU_PARTS = ["needle0", "needle1", "lamp0", "lamp1", "vuref0", "vuref1"] as const;

const { width: W, height: H } = PHOTO_PLATE_RESOLUTION;
const { width: CW, height: CH, pivot: P, arcRadius: R, subArcRadius: SR } = PHOTO_VU_CANONICAL;
const SIDES = ["left", "right"] as const;
const PLANE_CSS = SIDES.map((s) => homographyToCssMatrix3d(PHOTO_VU_CALIBRATION[s].matrix3d));

const MAJOR: ReadonlyArray<readonly [number, string]> = [
  [-20, "−20"],
  [-10, "−10"],
  [-7, "−7"],
  [-5, "−5"],
  [-3, "−3"],
  [-2, "−2"],
  [-1, "−1"],
  [0, "0"],
  [1, "+1"],
  [2, "+2"],
  [3, "+3"],
];
const MINOR = [-15, -8.5, -6, -4, -2.5, -1.5, -0.5, 0.5, 1.5, 2.5];
const VU_PCT = [0, 20, 40, 60, 80, 100] as const;
/** a tű hossza a forgásponttól (a skálaív fölé ér) */
const NEEDLE_LEN = R + 10;
const A_START = -90 + needleAngleDeg(0);
const A_ZERO = photoVuScaleAngle(0);
const A_END = -90 + needleAngleDeg(1);

const METERS_PAIR = [0, 1] as const;
const METERS_LEFT = [0] as const;
const METERS_RIGHT = [1] as const;

/**
 * Egy képkocka a fotós VU-n: a két tű szöge (`stepNeedle` kitérése) és a két csúcslámpa. Csak a változott értéket írja.
 */
export function applyPhotoVuFrame(parts: PartMap, needles: readonly [number, number], lamps: readonly [boolean, boolean]): void {
  for (const i of [0, 1] as const) {
    const n = parts[`needle${i}`];
    const tr = photoVuNeedleTransform(needles[i]);
    if (n && n.getAttribute("transform") !== tr) n.setAttribute("transform", tr);
    const lamp: PartEl | null | undefined = parts[`lamp${i}`];
    if (lamp && lamp.classList.contains("is-on") !== lamps[i]) lamp.classList.toggle("is-on", lamps[i]);
  }
}

/** Skála és tű egy ablakban (kanonikus 400×260-as sík, a fotó ablakára vetítve). */
function MeterPlane({ i, idp, reg }: { i: 0 | 1; idp: string; reg: DrawingProps["reg"] }) {
  const ink = v("an-photo-vu-ink");
  const ink2 = v("an-photo-vu-ink-2");
  const red = v("an-photo-vu-red");
  const glassId = `${idp}-vglass${i}`;
  return (
    <div className="an-photo-plane" style={{ width: CW, height: CH, transform: PLANE_CSS[i] }} data-meter={i}>
      <svg
        viewBox={`0 0 ${CW} ${CH}`}
        width={CW}
        height={CH}
        className="an-photo-vu-svg"
        aria-hidden="true"
        focusable="false"
      >
        <defs>
          {/* üvegtükröződés: a fotó ablakának fénycsíkja a skála fölött is látszik */}
          <linearGradient id={glassId} x1="0" y1="0" x2="1" y2="0.62">
            <stop offset="0.5" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0 }} />
            <stop offset="0.66" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.5 }} />
            <stop offset="0.8" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.2 }} />
            <stop offset="1" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.35 }} />
          </linearGradient>
        </defs>

        {/* −20…0 VU fő ív és a 0…+3 VU piros ív (magas átlagszint, nem torzítás) */}
        <path d={arcPath(P.x, P.y, R, A_START, A_ZERO)} fill="none" {...paint(undefined, ink, 2.2)} />
        <path d={arcPath(P.x, P.y, R + 3, A_ZERO, A_END)} fill="none" {...paint(undefined, red, 7)} />

        {/* 0–100 % belső ív (feszültségarányos: 100 % = 0 VU) */}
        <path d={arcPath(P.x, P.y, SR, A_START, A_ZERO)} fill="none" {...paint(undefined, ink2, 1.2)} />
        {VU_PCT.map((pct) => {
          const a = -90 + needleAngleDeg(vuToFraction(0) * (pct / 100));
          const [ax, ay] = pt(P.x, P.y, SR, a);
          const [bx, by] = pt(P.x, P.y, SR - 6, a);
          const [tx, ty] = pt(P.x, P.y, SR - 17, a);
          return (
            <g key={pct}>
              <line x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, ink2, 1.2)} />
              <text x={tx} y={f1(ty + 4)} textAnchor="middle" style={anFont(11, 600, ink2, "mono")}>
                {pct === 100 ? "100%" : String(pct)}
              </text>
            </g>
          );
        })}

        {MINOR.map((vu) => {
          const a = photoVuScaleAngle(vu);
          const [ax, ay] = pt(P.x, P.y, R, a);
          const [bx, by] = pt(P.x, P.y, R + 8, a);
          return <line key={vu} x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, vu > 0 ? red : ink, 1.4)} />;
        })}

        {MAJOR.map(([vu, label]) => {
          const a = photoVuScaleAngle(vu);
          const [ax, ay] = pt(P.x, P.y, R - 2, a);
          const [bx, by] = pt(P.x, P.y, R + 14, a);
          const [tx, ty] = pt(P.x, P.y, R + 29, a);
          const col = vu > 0 ? red : ink;
          return (
            <g key={vu}>
              <line data-vu={vu} x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, col, vu === 0 ? 3 : 2.2)} />
              <text x={tx} y={f1(ty + 6)} textAnchor="middle" style={anFont(vu === 0 ? 19 : 17, 700, col, "cond")}>
                {label}
              </text>
            </g>
          );
        })}

        <text x={P.x} y={196} textAnchor="middle" style={anFont(30, 700, ink, "ui", { letterSpacing: "0.12em" })}>
          VU
        </text>

        {/* Tű (képkockánként csak a csoport transform attribútuma változik); az árnyéka vele forog */}
        <g ref={reg(`needle${i}`)} data-part={`needle${i}`} transform={photoVuNeedleTransform(0)}>
          <polygon
            className="an-fx"
            points={`${f1(P.x + 3.4)},${P.y} ${f1(P.x + 7.4)},${P.y} ${f1(P.x + 5.6)},${P.y - NEEDLE_LEN + 4} ${f1(P.x + 4.4)},${P.y - NEEDLE_LEN + 4}`}
            {...paint(v("an-photo-vu-needle-sh"))}
          />
          <polygon
            points={`${f1(P.x - 1.9)},${P.y} ${f1(P.x + 1.9)},${P.y} ${f1(P.x + 0.7)},${P.y - NEEDLE_LEN} ${f1(P.x - 0.7)},${P.y - NEEDLE_LEN}`}
            {...paint(v("an-photo-vu-needle"))}
          />
        </g>

        <rect className="an-fx" x={0} y={0} width={CW} height={CH} fill={`url(#${glassId})`} />
      </svg>
    </div>
  );
}

/** Csúcslámpa a fotó lámpáján: fátyol (nem világít) vagy mag + derengés (világít); a képkocka az `is-on` osztályt váltja. */
function Lamp({ i, idp, reg }: { i: 0 | 1; idp: string; reg: DrawingProps["reg"] }) {
  const l = PHOTO_VU_CALIBRATION[SIDES[i]].peakLamp;
  return (
    <g ref={reg(`lamp${i}`)} data-part={`lamp${i}`} className="an-photo-lamp">
      <ellipse
        className="an-photo-lamp-halo an-fx"
        cx={l.cx}
        cy={l.cy}
        rx={f1(l.rx * 2.3)}
        ry={f1(l.ry * 2.3)}
        fill={`url(#${idp}-vhalo${i})`}
      />
      <ellipse className="an-photo-lamp-veil" cx={l.cx} cy={l.cy} rx={l.rx + 2} ry={l.ry + 2} {...paint(v("an-photo-vu-lamp-veil"))} />
      <ellipse
        className="an-photo-lamp-core"
        cx={l.cx}
        cy={l.cy}
        rx={f1(l.rx * 0.62)}
        ry={f1(l.ry * 0.62)}
        {...paint(v("an-photo-vu-lamp-core"))}
      />
    </g>
  );
}

/** A fotó egy kivágása a rá vetített mérő(k)kel. */
function MeterStage({
  crop,
  meters,
  idp,
  reg,
  refLabel,
  clipToCrop = false,
}: {
  crop: PhotoCrop;
  meters: readonly (0 | 1)[];
  idp: string;
  reg: DrawingProps["reg"];
  refLabel: string;
  /** Telefonos kivágás: egy ablakdoboz pontosan a kivágásra vág, így a szomszéd mérő nem lóg be. */
  clipToCrop?: boolean;
}) {
  const hostRef = useRef<HTMLDivElement | null>(null);
  const stageRef = useRef<HTMLDivElement | null>(null);
  const clipRef = useRef<HTMLDivElement | null>(null);
  useFitStage(hostRef, stageRef, crop, clipToCrop ? clipRef : undefined);
  const stage = (
    <div ref={stageRef} className="an-photo-stage" style={{ width: W, height: H }}>
      <img src={plateUrl} alt="" draggable={false} className="an-photo-plate" />
      {meters.map((i) => (
        <MeterPlane key={i} i={i} idp={idp} reg={reg} />
      ))}
      <svg viewBox={`0 0 ${W} ${H}`} className="an-photo-svg" aria-hidden="true" focusable="false">
        <defs>
          {meters.map((i) => (
            <radialGradient key={i} id={`${idp}-vhalo${i}`} cx="50%" cy="50%" r="50%">
              <stop offset="0%" style={{ stopColor: v("an-photo-vu-lamp-halo") }} />
              <stop offset="100%" style={{ stopColor: v("an-photo-vu-lamp-halo-end") }} />
            </radialGradient>
          ))}
        </defs>
        {meters.map((i) => {
          const lb = PHOTO_VU_REF_LABEL[i];
          return (
            <g key={i}>
              <Lamp i={i} idp={idp} reg={reg} />
              <text
                data-part={`vuref${i}`}
                x={lb.x}
                y={lb.y}
                textAnchor="middle"
                style={anFont(lb.size, 500, v("an-photo-vu-legend"), "mono", { letterSpacing: "0.06em" })}
              >
                {refLabel}
              </text>
            </g>
          );
        })}
      </svg>
    </div>
  );
  return (
    <div ref={hostRef} className="an-photo-host" data-meters={meters.join("")}>
      {clipToCrop ? (
        <div ref={clipRef} className="an-photo-crop">
          {stage}
        </div>
      ) : (
        stage
      )}
    </div>
  );
}

function PhotoVuDrawingBody({ idp, reg, vuRef = DEFAULT_VU_REF_DBFS }: VuDrawingProps) {
  const outerRef = useRef<HTMLDivElement | null>(null);
  const narrow = useNarrowHost(outerRef, PHOTO_VU_NARROW_PX);
  const refLabel = vuRefLabel(vuRef);
  return (
    <div
      ref={outerRef}
      className="an-photo-vu"
      aria-hidden="true"
      data-testid="analog-photo-vu"
      data-layout={narrow ? "stack" : "pair"}
    >
      {narrow ? (
        <div className="an-photo-vu-stack">
          <MeterStage crop={PHOTO_VU_CROPS[0]} meters={METERS_LEFT} idp={idp} reg={reg} refLabel={refLabel} clipToCrop />
          <MeterStage crop={PHOTO_VU_CROPS[1]} meters={METERS_RIGHT} idp={idp} reg={reg} refLabel={refLabel} clipToCrop />
        </div>
      ) : (
        <MeterStage crop={PHOTO_FULL_CROP} meters={METERS_PAIR} idp={idp} reg={reg} refLabel={refLabel} />
      )}
    </div>
  );
}

export const PhotoVuDrawing = memo(PhotoVuDrawingBody);
