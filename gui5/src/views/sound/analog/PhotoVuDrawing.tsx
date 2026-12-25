import { memo, useRef } from "react";
import { DEFAULT_VU_REF_DBFS, needleAngleDeg, vuToFraction } from "@/analog/analogMath";
import {
  affineToMatrix,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_VU_CALIBRATION,
  PHOTO_VU_CANONICAL,
} from "@/analog/photoCalibration";
import {
  PHOTO_VU_CROPS,
  PHOTO_VU_NARROW_PX,
  PHOTO_VU_NEEDLE_LEN,
  PHOTO_VU_REF_LABEL,
  PHOTO_VU_WIDE_CROP,
  photoVuArcBand,
  photoVuLabelTransform,
  photoVuLocal,
  photoVuNeedleTransform,
  photoVuScaleAngle,
  photoVuTick,
  photoVuWindowBox,
  type PhotoCrop,
  type PhotoVuTick,
} from "@/analog/photoVu";
import plateUrl from "@/assets/plates/vu_plate.webp";
import { anFont, paint, v, type DrawingProps, type PartEl, type PartMap } from "./common";
import { f1 } from "./geometry";
import { useFitStage, useNarrowHost, type FitStageOptions } from "./photoStage";
import { vuRefLabel, type VuDrawingProps } from "./VuDrawing";

/**
 * „Fotó – élő” VU-mérőpár (F6). Fotóalaplap (két üres, borostyán ablak és két csúcslámpa), rá vetítve:
 * - ablakonként a skála és a tű, a F2-ben mért homográfiával JS-ben vetített pontokból (`photoVu`), így a skála alja a
 *   fotó ablakának alsó peremét követi, és a jobb ablak sem torzul; 3D-s CSS nincs, ezért gyorsítás nélkül is a helyén áll;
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
const NEEDLE_LEN = PHOTO_VU_NEEDLE_LEN;
const A_START = -90 + needleAngleDeg(0);
const A_ZERO = photoVuScaleAngle(0);
const A_END = -90 + needleAngleDeg(1);

/** Az ablakok álló rajza, egyszer kiszámolva (a képtérben, 1600×900). */
const FACES = SIDES.map((s) => ({
  box: photoVuWindowBox(s),
  quad: PHOTO_VU_CALIBRATION[s].windowQuad.map((p) => `${p.x},${p.y}`).join(" "),
  // az üvegfény átmenete az ablak síkjában: az egységnégyzet a teljes ablak
  glass: `${affineToMatrix(photoVuLocal(s, { x: CW / 2, y: CH / 2 }))} translate(${-CW / 2} ${-CH / 2}) scale(${CW} ${CH})`,
  arc: photoVuArcBand(s, R, 2.2, A_START, A_ZERO),
  redArc: photoVuArcBand(s, R + 3, 7, A_ZERO, A_END),
  subArc: photoVuArcBand(s, SR, 1.2, A_START, A_ZERO),
  pct: VU_PCT.map((pct) => {
    const a = -90 + needleAngleDeg(vuToFraction(0) * (pct / 100));
    return { pct, tick: photoVuTick(s, SR, SR - 6, a, 1.2), label: photoVuLabelTransform(s, SR - 17, a) };
  }),
  minor: MINOR.map((vu) => ({ vu, tick: photoVuTick(s, R, R + 8, photoVuScaleAngle(vu), 1.4) })),
  major: MAJOR.map(([vu, text]) => ({
    vu,
    text,
    tick: photoVuTick(s, R - 2, R + 14, photoVuScaleAngle(vu), vu === 0 ? 3 : 2.2),
    label: photoVuLabelTransform(s, R + 29, photoVuScaleAngle(vu)),
  })),
  name: affineToMatrix(photoVuLocal(s, { x: P.x, y: 185 })),
}));

const METERS_PAIR = [0, 1] as const;
const METERS_LEFT = [0] as const;
const METERS_RIGHT = [1] as const;

/**
 * Egy képkocka a fotós VU-n: a két tű szöge (`stepNeedle` kitérése) és a két csúcslámpa. Csak a változott értéket írja.
 */
export function applyPhotoVuFrame(parts: PartMap, needles: readonly [number, number], lamps: readonly [boolean, boolean]): void {
  for (const i of [0, 1] as const) {
    const n = parts[`needle${i}`];
    const tr = photoVuNeedleTransform(SIDES[i], needles[i]);
    if (n && n.getAttribute("transform") !== tr) n.setAttribute("transform", tr);
    const lamp: PartEl | null | undefined = parts[`lamp${i}`];
    if (lamp && lamp.classList.contains("is-on") !== lamps[i]) lamp.classList.toggle("is-on", lamps[i]);
  }
}

function Tick({ t, color, vu }: { t: PhotoVuTick; color: string; vu?: number }) {
  return <line data-vu={vu} x1={t.x1} y1={t.y1} x2={t.x2} y2={t.y2} {...paint(undefined, color, t.width)} />;
}

/** Skála és tű egy ablakban; az SVG a fotó koordinátáiban rajzol, és pontosan az ablak befoglalójára vág. */
function MeterFace({ i, idp, reg }: { i: 0 | 1; idp: string; reg: DrawingProps["reg"] }) {
  const ink = v("an-photo-vu-ink");
  const ink2 = v("an-photo-vu-ink-2");
  const red = v("an-photo-vu-red");
  const glassId = `${idp}-vglass${i}`;
  const face = FACES[i]!;
  const { box } = face;
  return (
    <svg
      viewBox={`${box.x} ${box.y} ${box.width} ${box.height}`}
      className="an-photo-vu-svg"
      style={{ left: box.x, top: box.y, width: box.width, height: box.height }}
      data-meter={i}
      aria-hidden="true"
      focusable="false"
    >
      <defs>
        {/* üvegtükröződés: a fotó ablakának fénycsíkja a skála fölött is látszik */}
        <linearGradient id={glassId} gradientUnits="userSpaceOnUse" x1="0" y1="0" x2="1" y2="0.62" gradientTransform={face.glass}>
          <stop offset="0.5" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0 }} />
          <stop offset="0.66" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.5 }} />
          <stop offset="0.8" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.2 }} />
          <stop offset="1" style={{ stopColor: v("an-photo-vu-glass"), stopOpacity: 0.35 }} />
        </linearGradient>
      </defs>

      {/* −20…0 VU fő ív és a 0…+3 VU piros ív (magas átlagszint, nem torzítás) */}
      <path d={face.arc} {...paint(ink)} />
      <path d={face.redArc} {...paint(red)} />

      {/* 0–100 % belső ív (feszültségarányos: 100 % = 0 VU) */}
      <path d={face.subArc} {...paint(ink2)} />
      {face.pct.map(({ pct, tick, label }) => (
        <g key={pct}>
          <Tick t={tick} color={ink2} />
          <text transform={label} y={4} textAnchor="middle" style={anFont(11, 600, ink2, "mono")}>
            {pct === 100 ? "100%" : String(pct)}
          </text>
        </g>
      ))}

      {face.minor.map(({ vu, tick }) => (
        <Tick key={vu} t={tick} color={vu > 0 ? red : ink} />
      ))}

      {face.major.map(({ vu, text, tick, label }) => {
        const col = vu > 0 ? red : ink;
        return (
          <g key={vu}>
            <Tick t={tick} color={col} vu={vu} />
            <text transform={label} y={6} textAnchor="middle" style={anFont(vu === 0 ? 19 : 17, 700, col, "cond")}>
              {text}
            </text>
          </g>
        );
      })}

      <text transform={face.name} y={11} textAnchor="middle" style={anFont(30, 700, ink, "ui", { letterSpacing: "0.12em" })}>
        VU
      </text>

      {/* Tű (képkockánként csak a csoport transform attribútuma változik); az árnyéka vele mozog */}
      <g ref={reg(`needle${i}`)} data-part={`needle${i}`} transform={photoVuNeedleTransform(SIDES[i], 0)}>
        <polygon
          className="an-fx"
          points={`3.4,0 7.4,0 5.6,${-NEEDLE_LEN + 4} 4.4,${-NEEDLE_LEN + 4}`}
          {...paint(v("an-photo-vu-needle-sh"))}
        />
        <polygon points={`-1.9,0 1.9,0 0.7,${-NEEDLE_LEN} -0.7,${-NEEDLE_LEN}`} {...paint(v("an-photo-vu-needle"))} />
      </g>

      <polygon className="an-fx" points={face.quad} fill={`url(#${glassId})`} />
    </svg>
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
  fitOptions,
}: {
  crop: PhotoCrop;
  meters: readonly (0 | 1)[];
  idp: string;
  reg: DrawingProps["reg"];
  refLabel: string;
  /** Telefonos kivágás: egy ablakdoboz pontosan a kivágásra vág, így a szomszéd mérő nem lóg be. */
  clipToCrop?: boolean;
  fitOptions?: FitStageOptions;
}) {
  const hostRef = useRef<HTMLDivElement | null>(null);
  const stageRef = useRef<HTMLDivElement | null>(null);
  const clipRef = useRef<HTMLDivElement | null>(null);
  useFitStage(hostRef, stageRef, crop, clipToCrop ? clipRef : undefined, fitOptions);
  const stage = (
    <div ref={stageRef} className="an-photo-stage" style={{ width: W, height: H }}>
      <img src={plateUrl} alt="" draggable={false} className="an-photo-plate" />
      {meters.map((i) => (
        <MeterFace key={i} i={i} idp={idp} reg={reg} />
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

interface PhotoVuProps extends VuDrawingProps {
  fitOptions?: FitStageOptions;
}

function PhotoVuDrawingBody({ idp, reg, vuRef = DEFAULT_VU_REF_DBFS, fitOptions }: PhotoVuProps) {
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
        <MeterStage crop={PHOTO_VU_WIDE_CROP} meters={METERS_PAIR} idp={idp} reg={reg} refLabel={refLabel} fitOptions={fitOptions} />
      )}
    </div>
  );
}

export const PhotoVuDrawing = memo(PhotoVuDrawingBody);
