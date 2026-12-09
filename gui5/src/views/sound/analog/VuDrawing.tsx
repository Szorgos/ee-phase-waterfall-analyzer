import { memo } from "react";
import { needleAngleDeg, VU_REF_DBFS, vuToFraction } from "@/analog/analogMath";
import { CommonDefs, font, paint, v, type DrawingProps } from "./common";
import { arcPath, pt, VU_LAYOUT, vuPivot } from "./geometry";

/**
 * Két VU-mérő (Bal, Jobb), a V0-makett rajza szerint. Fém: világító skála hátlap nélkül; Fa: diófa doboz,
 * krémszínű papírskála; Vonalas: a téma felületén, a tű a kiemelőszínű `--accent-text`.
 * Skála: −20…+3 VU, a kitérés a feszültséggel arányos; 0 VU = −18 dBFS RMS.
 * Képkockánként változó részek (`data-part`): needle0/1 (tűszög), lamp0/1 (csúcsfény).
 */

export const VU_VIEWBOX_WOOD = "0 0 1200 590";
/** hátlap nélkül a mérőkhöz szabva */
export const VU_VIEWBOX_BARE = "70 92 1060 430";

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

/** A skála SVG-szöge (fok) egy kitérésnél: a tű függőlegesből forog el, a skála a +x tengelyhez mér. */
const scaleAngle = (x: number): number => -90 + needleAngleDeg(x);

export const VU_REF_LABEL = `0 VU = −${Math.abs(VU_REF_DBFS)} dBFS`;

/** A csúcslámpa sora a mérőablak tetejétől (a skálaív legfelső pontja kb. 104 egységgel lejjebb van). */
const PEAK_ROW_Y = 34;
/** A lámpa középpontja és a felirat jobb széle a mérőablak jobb szélétől (SVG-egység). */
export const PEAK_LAMP_INSET = 30;
export const PEAK_LABEL_INSET = 50;
const PEAK_LAMP_R = 10;

function Meter({ i, look, idp, reg, t }: DrawingProps & { i: 0 | 1 }) {
  const line = look === "line";
  const wood = look === "wood";
  const { W, H, TOP, R } = VU_LAYOUT;
  const cx = VU_LAYOUT.CX[i];
  const x0 = cx - W / 2;
  const [pvx, pvy] = vuPivot(i);
  const ink = line ? v("ink") : v("an-face-ink");
  const redFrom = vuToFraction(0);
  const red = line ? v("danger") : v("an-scale-red");
  const face = line ? paint(v("surface-1"), v("border-strong")) : wood ? paint(v("an-paper")) : paint(`url(#${idp}face)`);
  return (
    <g>
      <clipPath id={`${idp}win${i}`}>
        <rect x={x0} y={TOP} width={W} height={H} rx={10} />
      </clipPath>
      <rect
        x={x0 - 12}
        y={TOP - 12}
        width={W + 24}
        height={H + 24}
        rx={16}
        {...line ? paint(v("surface-2"), v("border-strong")) : paint(v("an-bezel"), v("an-bezel-edge"))}
      />
      <rect x={x0} y={TOP} width={W} height={H} rx={10} {...face} />
      <g clipPath={`url(#${idp}win${i})`}>
        <path d={arcPath(pvx, pvy, R, scaleAngle(0), scaleAngle(redFrom))} fill="none" strokeWidth={2} {...paint(undefined, ink)} />
        <path
          d={arcPath(pvx, pvy, R + 4, scaleAngle(redFrom), scaleAngle(1))}
          fill="none"
          strokeWidth={9}
          {...paint(undefined, red)}
        />
        {MINOR.map((vu) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R, a);
          const [bx, by] = pt(pvx, pvy, R + 9, a);
          return <line key={vu} x1={ax} y1={ay} x2={bx} y2={by} strokeWidth={1.3} {...paint(undefined, ink)} />;
        })}
        {MAJOR.map(([vu, label]) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R, a);
          const [bx, by] = pt(pvx, pvy, R + 18, a);
          const [tx, ty] = pt(pvx, pvy, R + 36, a);
          const col = vu >= 0 ? red : ink;
          return (
            <g key={vu}>
              <line x1={ax} y1={ay} x2={bx} y2={by} strokeWidth={2.4} {...paint(undefined, col)} />
              <text x={tx} y={ty + 6} textAnchor="middle" style={font(19, 600, col)}>
                {label}
              </text>
            </g>
          );
        })}
        <text x={cx} y={TOP + H - 92} textAnchor="middle" style={{ ...font(40, 600, ink), letterSpacing: 1 }}>
          VU
        </text>
        <text x={cx} y={TOP + H - 66} textAnchor="middle" style={font(14, 500, line ? v("ink-muted") : ink)}>
          {VU_REF_LABEL}
        </text>
        <g ref={reg(`needle${i}`)} data-part={`needle${i}`} transform={`rotate(${needleAngleDeg(0)} ${pvx} ${pvy})`}>
          <line
            x1={pvx}
            y1={pvy}
            x2={pvx}
            y2={pvy - R - 24}
            strokeWidth={line ? 3 : 2.6}
            strokeLinecap="round"
            {...paint(undefined, line ? v("accent-text") : v("an-needle"))}
          />
        </g>
        <rect
          x={x0}
          y={TOP + H - 46}
          width={W}
          height={46}
          {...line ? paint(v("surface-2"), v("border-strong")) : paint(v("an-meter-foot"))}
        />
        {!line && <path d={`M${x0} ${TOP}h${W * 0.62}l-${W * 0.32} ${H * 0.55}H${x0}z`} {...paint(v("an-glass"))} />}
      </g>
      {/* Csúcslámpa a mérőablak jobb felső sarkában, a skálaív fölött. A lámpa áll a jobb szélen, a felirat jobbra
          igazítva tőle balra nő, így bármilyen hosszú fordítás az ablakon belül marad (telefonszélességen sem lóg a
          két mérő közti résbe vagy a keretre). A 36 egységes betű 375 px-en is olvasható. */}
      <g style={font(36, 500, line ? v("ink-muted") : ink)}>
        <circle
          ref={reg(`lamp${i}`)}
          data-part={`lamp${i}`}
          cx={x0 + W - PEAK_LAMP_INSET}
          cy={TOP + PEAK_ROW_Y}
          r={PEAK_LAMP_R}
          {...paint(v("an-lamp-off"))}
        />
        <text
          data-part={`peaklabel${i}`}
          x={x0 + W - PEAK_LABEL_INSET}
          y={TOP + PEAK_ROW_Y + 13}
          textAnchor="end"
        >
          {t("analog.peak")}
        </text>
      </g>
      <text
        x={cx}
        y={TOP + H + 46}
        textAnchor="middle"
        style={font(44, 500, wood ? v("an-wood-ink") : v("ink-muted"))}
      >
        {t(i === 0 ? "analog.left" : "analog.right")}
      </text>
    </g>
  );
}

function VuDrawingBody(props: DrawingProps) {
  const { look, idp } = props;
  const wood = look === "wood";
  return (
    <svg
      viewBox={wood ? VU_VIEWBOX_WOOD : VU_VIEWBOX_BARE}
      className="w-full h-full block"
      preserveAspectRatio="xMidYMid meet"
      aria-hidden="true"
      focusable="false"
    >
      <defs>
        <CommonDefs idp={idp} />
        <radialGradient id={`${idp}face`} cx=".5" cy=".9" r=".95">
          <stop offset="0" style={{ stopColor: v("an-face") }} />
          <stop offset=".75" style={{ stopColor: v("an-face-mid") }} />
          <stop offset="1" style={{ stopColor: v("an-face-edge") }} />
        </radialGradient>
      </defs>
      {wood && (
        <>
          <rect x={20} y={40} width={1160} height={520} rx={16} {...paint(`url(#${idp}wood)`)} />
          <rect x={20} y={40} width={1160} height={520} rx={16} {...paint(`url(#${idp}grain)`)} />
          <rect x={48} y={66} width={1104} height={468} rx={6} {...paint(v("an-wood-well"))} />
        </>
      )}
      <Meter i={0} {...props} />
      <Meter i={1} {...props} />
    </svg>
  );
}

export const VuDrawing = memo(VuDrawingBody);
