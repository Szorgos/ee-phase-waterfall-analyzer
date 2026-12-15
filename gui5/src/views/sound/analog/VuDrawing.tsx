import { memo } from "react";
import { DEFAULT_VU_REF_DBFS, formatVuRef, needleAngleDeg, vuToFraction } from "@/analog/analogMath";
import { CommonDefs, font, paint, v, type DrawingProps } from "./common";
import { arcPath, f1, pt, VU_LAYOUT, vuLayout, vuPivot } from "./geometry";

/**
 * Két VU-mérő (Bal, Jobb):
 * - Tömör kártya (`card`, V3 alapértelmezett): két szimmetrikus műszer egyetlen tömör kártyán, kizárólag a 18 témára
 *   ellenőrzött `--vu-*` tokenekből (sötét/világos nem keveredik), 0–100% belső ívvel, elkeskenyedő tűvel és a
 *   forgáspont alá helyezett `0 VU = … dBFS` felirattal (a tű soha nem keresztezi).
 * - Fém (`metal`), Fa (`wood`), Vonalas (`line`): a meglévő három klasszikus megjelenés változatlanul.
 * Skála: −20…+3 VU, a kitérés a feszültséggel arányos; 0 VU = a választott referencia (−18 / −14 / −12 dBFS RMS,
 * alap −14). A skála és a piros ív VU-ban van, a referencia váltása ezeket nem mozdítja, csak a feliratot.
 * Képkockánként változó részek (`data-part`): needle0/1 (tűszög), lamp0/1 (csúcsfény), peaklabel0/1 (Tömör kártyán).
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
const VU_PCT = [0, 20, 40, 60, 80, 100] as const;

/** A skála SVG-szöge (fok) egy kitérésnél: a tű függőlegesből forog el, a skála a +x tengelyhez mér. */
const scaleAngle = (x: number): number => -90 + needleAngleDeg(x);

/** A skálafelirat a választott referenciából: „0 VU = −14 dBFS”. */
export function vuRefLabel(ref: number): string {
  return `0 VU = ${formatVuRef(ref)} dBFS`;
}

export type VuDrawingProps = DrawingProps & {
  /** 0 VU = ennyi dBFS RMS (a felület beállítása); hiányában az alapérték */
  vuRef?: number;
};

/** A csúcslámpa sora a mérőablak tetejétől (a skálaív legfelső pontja kb. 104 egységgel lejjebb van). */
const PEAK_ROW_Y = 34;
/** A lámpa középpontja és a felirat jobb széle a mérőablak jobb szélétől (SVG-egység). */
export const PEAK_LAMP_INSET = 30;
export const PEAK_LABEL_INSET = 50;
const PEAK_LAMP_R = 10;

function Meter({ i, look, idp, reg, t, refLabel }: DrawingProps & { i: 0 | 1; refLabel: string }) {
  const line = look === "line";
  const wood = look === "wood";
  // G2: a Fém / Fa / Vonalas mérő a grafikai terv arányait kapta (vuLayout); a rajz maga a G3-ban cserélődik.
  const { W, H, TOP, R, CX } = vuLayout(look);
  const cx = CX[i];
  const x0 = cx - W / 2;
  const [pvx, pvy] = vuPivot(i, look);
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
        <text
          data-part={`vuref${i}`}
          x={cx}
          y={TOP + H - 66}
          textAnchor="middle"
          style={font(14, 500, line ? v("ink-muted") : ink)}
        >
          {refLabel}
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

/** V3 „Tömör kártya” VU-mérő csatorna (saját vektoros geometria, kizárólag `--vu-*` tématokenekből). */
function CardMeter({ i, idp, reg, t, refLabel }: DrawingProps & { i: 0 | 1; refLabel: string }) {
  const { W, H, TOP, R } = VU_LAYOUT;
  const cx = VU_LAYOUT.CX[i];
  const x0 = cx - W / 2;
  const [pvx, pvy] = vuPivot(i, "card");
  const redFrom = vuToFraction(0);
  const tipY = pvy - R - 22;
  const baseY = pvy - 40;
  const footY = TOP + H - 46;
  // A makettel egyező, finom arányú csúcslámpa a jobb felső sarokban
  const lampX = x0 + W - 28;
  const lampY = TOP + 28;

  return (
    <g>
      <clipPath id={`${idp}cwin${i}`}>
        <rect x={x0} y={TOP} width={W} height={H} rx={12} />
      </clipPath>

      {/* Külső süllyesztett kártyakeret */}
      <rect
        x={x0 - 11}
        y={TOP - 11}
        width={W + 22}
        height={H + 22}
        rx={16}
        {...paint(`url(#${idp}cardBezel)`, v("vu-bezel-edge"), 1.5)}
      />

      {/* Számlap */}
      <rect x={x0} y={TOP} width={W} height={H} rx={12} {...paint(`url(#${idp}cardFace)`, v("vu-face-line"), 1)} />

      <g clipPath={`url(#${idp}cwin${i})`}>
        {/* Belső 0–100% feszültségmodulációs ív */}
        <path
          d={arcPath(pvx, pvy, R - 26, scaleAngle(0), scaleAngle(redFrom))}
          fill="none"
          {...paint(undefined, v("vu-scale-sub"), 1.2)}
        />

        {/* Fő −20…0 VU skálaív */}
        <path
          d={arcPath(pvx, pvy, R, scaleAngle(0), scaleAngle(redFrom))}
          fill="none"
          {...paint(undefined, v("vu-ink"), 2.2)}
        />

        {/* Piros túlvezérlési zóna (0…+3 VU): kettős stúdióív */}
        <path
          d={arcPath(pvx, pvy, R + 4.5, scaleAngle(redFrom), scaleAngle(1))}
          fill="none"
          {...paint(undefined, v("vu-red"), 9)}
        />
        <path
          d={arcPath(pvx, pvy, R - 2.5, scaleAngle(redFrom), scaleAngle(1))}
          fill="none"
          {...paint(undefined, v("vu-red"), 1.5)}
        />

        {/* Köztes rovátkák */}
        {MINOR.map((vu) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R, a);
          const [bx, by] = pt(pvx, pvy, R + 9, a);
          return (
            <line
              key={vu}
              x1={ax}
              y1={ay}
              x2={bx}
              y2={by}
              {...paint(undefined, vu > 0 ? v("vu-red") : v("vu-ink-2"), 1.3)}
            />
          );
        })}

        {/* Fő osztások + számok */}
        {MAJOR.map(([vu, label]) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R - 2, a);
          const [bx, by] = pt(pvx, pvy, R + 18, a);
          const [tx, ty] = pt(pvx, pvy, R + 35, a);
          const col = vu >= 0 ? v("vu-red") : v("vu-ink");
          return (
            <g key={vu}>
              <line x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, col, vu === 0 ? 2.8 : 2.1)} />
              <text
                className="vu-card-tick-txt"
                x={tx}
                y={f1(ty + 6)}
                textAnchor="middle"
                style={font(17, 600, col, true)}
              >
                {label}
              </text>
            </g>
          );
        })}

        {/* Belső 0–100% osztások */}
        {VU_PCT.map((pct) => {
          const frac = redFrom * (pct / 100);
          const a = scaleAngle(frac);
          const [ax, ay] = pt(pvx, pvy, R - 26, a);
          const [bx, by] = pt(pvx, pvy, R - 32, a);
          const [tx, ty] = pt(pvx, pvy, R - 44, a);
          return (
            <g key={pct}>
              <line x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, v("vu-scale-sub"), 1.2)} />
              {(pct === 0 || pct === 40 || pct === 100) && (
                <text x={tx} y={f1(ty + 4)} textAnchor="middle" style={font(11, 600, v("vu-ink-2"), true)}>
                  {pct === 100 ? "100%" : String(pct)}
                </text>
              )}
            </g>
          );
        })}

        {/* Bal felső sarok: L / R jelzés (makett: 14 px) */}
        <text x={x0 + 22} y={TOP + 32} textAnchor="start" style={font(14, 700, v("vu-ink-2"), true)}>
          {i === 0 ? "L" : "R"}
        </text>

        {/* Központi VU jelzés */}
        <text x={cx} y={TOP + H - 102} textAnchor="middle" style={{ ...font(32, 700, v("vu-ink")), letterSpacing: "0.08em" }}>
          VU
        </text>

        {/* Tű csoport (képkockánként csak ennek a transform attribútuma változik) */}
        <g ref={reg(`needle${i}`)} data-part={`needle${i}`} transform={`rotate(${needleAngleDeg(0)} ${pvx} ${pvy})`}>
          {/* Merev vektoros árnyékvonal (nulla filter/blur, Alacsony grafikában rejtett) */}
          <line
            x1={pvx + 4}
            y1={baseY}
            x2={pvx + 4}
            y2={tipY + 2}
            className="vu-needle-sh"
            strokeLinecap="round"
            {...paint(undefined, v("vu-needle-sh"), 3)}
          />
          <polygon
            points={`${f1(pvx - 2.6)},${baseY} ${f1(pvx + 2.6)},${baseY} ${f1(pvx + 0.95)},${tipY} ${f1(pvx - 0.95)},${tipY}`}
            {...paint(v("vu-needle"))}
          />
          <line
            x1={pvx}
            y1={tipY + 28}
            x2={pvx}
            y2={tipY}
            strokeLinecap="round"
            {...paint(undefined, v("vu-needle-tip"), 2.1)}
          />
        </g>

        {/* Alsó forgáspont-fedél és dóm (a tű fölött, eltakarja a tű alsó végét) */}
        <rect x={x0} y={footY} width={W} height={46} {...paint(`url(#${idp}cardPivot)`, v("vu-bezel-edge"), 1)} />
        <path
          d={`M${cx - 56} ${footY} A56 32 0 0 1 ${cx + 56} ${footY} Z`}
          {...paint(`url(#${idp}cardPivot)`, v("vu-bezel-edge"), 1.2)}
        />
        <circle cx={cx} cy={footY - 4} r={8.5} {...paint(v("vu-bezel"), v("vu-bezel-edge"), 1.2)} />
        <line x1={cx - 4.5} y1={footY - 6.5} x2={cx + 4.5} y2={footY - 1.5} {...paint(undefined, v("vu-ink-2"), 1.3)} />

        {/* „0 VU = … dBFS” a forgáspont ALATT, a fedélen: a tű soha nem keresztezi */}
        <text
          data-part={`vuref${i}`}
          x={cx}
          y={TOP + H - 14}
          textAnchor="middle"
          style={font(13, 600, v("vu-ink-2"), true)}
        >
          {refLabel}
        </text>

        {/* Visszafogott, statikus üvegtükröződés (Alacsony grafikában rejtett) */}
        <path
          d={`M${x0} ${TOP}H${f1(x0 + W * 0.54)}L${f1(x0 + W * 0.22)} ${f1(TOP + H * 0.5)}H${x0}Z`}
          className="vu-glass-el"
          {...paint(v("vu-glass"))}
        />
      </g>

      {/* Csúcslámpa a jobb felső sarokban: makett szerinti kis, nagybetűs, ritkított címke + lámpa (R15) */}
      <g>
        <circle cx={lampX} cy={lampY} r={10} {...paint(v("vu-lamp-socket"), v("vu-lamp-ring"), 1.4)} />
        <circle ref={reg(`lamp${i}`)} data-part={`lamp${i}`} cx={lampX} cy={lampY} r={6.8} {...paint(v("vu-lamp-off"))} />
        <circle cx={lampX - 2} cy={lampY - 2} r={1.7} className="vu-glass-el" {...paint(v("vu-lamp-glint"))} />
        <text
          ref={reg(`peaklabel${i}`)}
          data-part={`peaklabel${i}`}
          className="vu-card-lamp-txt"
          x={lampX - 17}
          y={lampY + 4.5}
          textAnchor="end"
          style={{
            ...font(13, 700, v("vu-ink-2")),
            letterSpacing: "0.06em",
            textTransform: "uppercase",
          }}
        >
          {t("analog.peak")}
        </text>
      </g>

      {/* Csatornanév a mérő alatt (makett: normál szövegméret, nem nagyobb a skálaszámoknál) */}
      <text
        data-part={`chlabel${i}`}
        x={cx}
        y={TOP + H + 38}
        textAnchor="middle"
        style={font(16, 600, v("ink-muted"))}
      >
        {t(i === 0 ? "analog.left" : "analog.right")}
      </text>
    </g>
  );
}

function VuDrawingBody({ vuRef = DEFAULT_VU_REF_DBFS, ...props }: VuDrawingProps) {
  const { look, idp } = props;
  const refLabel = vuRefLabel(vuRef);
  const wood = look === "wood";
  const card = look === "card";
  return (
    <svg
      viewBox={wood ? VU_VIEWBOX_WOOD : VU_VIEWBOX_BARE}
      className="w-full h-full block"
      preserveAspectRatio="xMidYMid meet"
      aria-hidden="true"
      focusable="false"
    >
      <defs>
        {card ? (
          <>
            <radialGradient id={`${idp}cardFace`} cx="50%" cy="94%" r="92%">
              <stop offset="0%" style={{ stopColor: v("vu-face-1") }} />
              <stop offset="68%" style={{ stopColor: v("vu-face-2") }} />
              <stop offset="100%" style={{ stopColor: v("vu-face-edge") }} />
            </radialGradient>
            <linearGradient id={`${idp}cardBezel`} x1="0" y1="0" x2="0" y2="1">
              <stop offset="0%" style={{ stopColor: v("vu-bezel-hi") }} />
              <stop offset="100%" style={{ stopColor: v("vu-bezel") }} />
            </linearGradient>
            <linearGradient id={`${idp}cardPivot`} x1="0" y1="0" x2="0" y2="1">
              <stop offset="0%" style={{ stopColor: v("vu-pivot-1") }} />
              <stop offset="100%" style={{ stopColor: v("vu-pivot-2") }} />
            </linearGradient>
          </>
        ) : (
          <>
            <CommonDefs idp={idp} />
            <radialGradient id={`${idp}face`} cx=".5" cy=".9" r=".95">
              <stop offset="0" style={{ stopColor: v("an-face") }} />
              <stop offset=".75" style={{ stopColor: v("an-face-mid") }} />
              <stop offset="1" style={{ stopColor: v("an-face-edge") }} />
            </radialGradient>
          </>
        )}
      </defs>
      {wood && (
        <>
          <rect x={20} y={40} width={1160} height={520} rx={16} {...paint(`url(#${idp}wood)`)} />
          <rect x={20} y={40} width={1160} height={520} rx={16} {...paint(`url(#${idp}grain)`)} />
          <rect x={48} y={66} width={1104} height={468} rx={6} {...paint(v("an-wood-well"))} />
        </>
      )}
      {card ? (
        <>
          <CardMeter i={0} {...props} refLabel={refLabel} />
          <CardMeter i={1} {...props} refLabel={refLabel} />
        </>
      ) : (
        <>
          <Meter i={0} {...props} refLabel={refLabel} />
          <Meter i={1} {...props} refLabel={refLabel} />
        </>
      )}
    </svg>
  );
}

export const VuDrawing = memo(VuDrawingBody);
