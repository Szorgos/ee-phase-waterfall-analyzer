import { memo } from "react";
import { reelRadii } from "@/analog/analogMath";
import { CommonDefs, font, paint, Screw, v, type DrawingProps } from "./common";
import { arcPath, f1, pt, REEL_LAYOUT, reelTapePath, ringPath, spokePath } from "./geometry";

/**
 * Orsós magnó (Fém / Fa / Vonalas), a V0-makett rajza szerint. Gomb és billentyűsor nincs (V0-döntés).
 * Képkockánként változó részek (`data-part`): pack0/1 (a szalagtekercs sugara), rot0/1 és hub0/1 (forgás),
 * tape (a szalag útja), counter (számláló), speedlamp (forgáskor világít).
 */

export const REEL_VIEWBOX = "0 0 1200 734";

interface ReelProps extends DrawingProps {
  /** „9,5” és „19 cm/s” a nyelv számformátumával */
  speedLabels: readonly [string, string];
}

function Reel({ i, look, idp, reg }: { i: 0 | 1; look: DrawingProps["look"]; idp: string; reg: DrawingProps["reg"] }) {
  const line = look === "line";
  const { C, FLANGE: RF, HUB } = REEL_LAYOUT;
  const [x, y] = C[i];
  const metal = line ? paint(v("surface-2"), v("border-strong"), 2) : paint(`url(#${idp}chrome)`);
  const initR = i === 0 ? reelRadii(null).r1 : reelRadii(null).r2;
  return (
    <g>
      {!line && <circle cx={x} cy={y} r={RF + 6} {...paint(v("an-shadow"))} />}
      <circle
        ref={reg(`pack${i}`)}
        data-part={`pack${i}`}
        cx={x}
        cy={y}
        r={f1(initR)}
        {...line ? paint(v("an-line-pack"), v("ink-muted")) : paint(`url(#${idp}tape)`)}
      />
      <g ref={reg(`rot${i}`)} data-part={`rot${i}`}>
        {[0, 120, 240].map((a) => (
          <path
            key={a}
            d={spokePath(x, y, HUB - 4, RF - 14, a - 90, 30, 17)}
            {...line ? metal : paint(`url(#${idp}spk${i})`, v("an-spoke-edge"), 1.2)}
          />
        ))}
        {[0, 120, 240].map((a) => {
          const [rx, ry] = pt(x, y, RF - 40, a - 90);
          return (
            <circle
              key={a}
              cx={rx}
              cy={ry}
              r={4.5}
              {...line ? paint("none", v("border-strong")) : paint(v("an-chrome-lo"))}
            />
          );
        })}
      </g>
      <path d={ringPath(x, y, RF - 14, RF)} fillRule="evenodd" {...metal} />
      {!line && (
        <>
          <path
            d={arcPath(x, y, RF - 7, 200, 250)}
            fill="none"
            strokeWidth={3}
            strokeLinecap="round"
            {...paint(undefined, v("an-glint"))}
          />
          <path
            d={arcPath(x, y, RF - 7, 20, 60)}
            fill="none"
            strokeWidth={3}
            strokeLinecap="round"
            {...paint(undefined, v("an-glint-dark"))}
          />
        </>
      )}
      <circle cx={x} cy={y} r={HUB} {...metal} />
      <circle cx={x} cy={y} r={34} {...line ? paint(v("surface-1"), v("border-strong")) : paint(v("an-chrome-lo"))} />
      <g ref={reg(`hub${i}`)} data-part={`hub${i}`}>
        {[0, 120, 240].map((a) => (
          <path
            key={a}
            d={spokePath(x, y, 14, 30, a - 90, 16, 9)}
            {...paint(line ? v("ink-muted") : v("an-chrome-lo"))}
          />
        ))}
      </g>
      <circle cx={x} cy={y} r={11} {...line ? paint(v("surface-2"), v("border-strong")) : paint(`url(#${idp}chrome)`)} />
    </g>
  );
}

function ReelDrawingBody({ look, idp, reg, t, speedLabels }: ReelProps) {
  const line = look === "line";
  const wood = look === "wood";
  const { C, FLANGE: RF, G1, G2, GR } = REEL_LAYOUT;
  const metal = line ? paint(v("surface-2"), v("border-strong"), 2) : paint(`url(#${idp}chrome)`);
  const plate = line
    ? paint(v("surface-1"), v("border-strong"))
    : wood
      ? paint(`url(#${idp}anod)`)
      : paint(`url(#${idp}plate)`);
  const px = wood ? 70 : 18;
  const pw = wood ? 1060 : 1164;
  const prx = wood ? 4 : 20;
  const engrave = line ? v("ink-muted") : wood ? v("an-wood-ink") : v("an-engrave");
  const { r1, r2 } = reelRadii(null);
  const roller = ([x, y]: readonly [number, number]) => (
    <g key={`${x}`}>
      <circle cx={x} cy={y} r={GR} {...metal} />
      <circle cx={x} cy={y} r={4} {...paint(line ? v("ink-muted") : v("an-chrome-lo"))} />
    </g>
  );
  const armStroke = paint(undefined, line ? v("border-strong") : v("an-chrome-mid"), 10);
  return (
    <svg viewBox={REEL_VIEWBOX} className="w-full h-full block" preserveAspectRatio="xMidYMid meet" aria-hidden="true" focusable="false">
      <defs>
        <CommonDefs idp={idp} />
        <radialGradient id={`${idp}tape`} cx=".5" cy=".5" r=".5">
          <stop offset="0" style={{ stopColor: v("an-tape") }} />
          <stop offset=".93" style={{ stopColor: v("an-tape-hi") }} />
          <stop offset="1" style={{ stopColor: v("an-tape") }} />
        </radialGradient>
        {C.map(([cx, cy], i) => (
          <radialGradient key={i} id={`${idp}spk${i}`} cx={cx} cy={cy} r={RF} gradientUnits="userSpaceOnUse">
            <stop offset=".2" style={{ stopColor: v("an-chrome-hi") }} />
            <stop offset=".7" style={{ stopColor: v("an-chrome-mid") }} />
            <stop offset="1" style={{ stopColor: v("an-chrome-lo") }} />
          </radialGradient>
        ))}
      </defs>

      {wood && (
        <>
          <rect x={18} y={14} width={1164} height={706} rx={14} {...paint(`url(#${idp}wood)`)} />
          <rect x={18} y={14} width={1164} height={706} rx={14} {...paint(`url(#${idp}grain)`)} />
        </>
      )}
      <rect x={px} y={14} width={pw} height={706} rx={prx} {...plate} />
      {!line && (
        <>
          <rect x={px} y={14} width={pw} height={706} rx={prx} {...paint(`url(#${idp}hair)`)} />
          <rect x={px + 1} y={15} width={pw - 2} height={704} rx={prx} fill="none" {...paint(undefined, v("an-edge-hi"))} />
        </>
      )}
      {!wood && (
        <>
          <Screw x={48} y={44} line={line} />
          <Screw x={1152} y={44} a={70} line={line} />
          <Screw x={48} y={692} a={110} line={line} />
          <Screw x={1152} y={692} a={160} line={line} />
        </>
      )}

      <path
        ref={reg("tape")}
        data-part="tape"
        d={reelTapePath(r1, r2)}
        fill="none"
        strokeLinejoin="round"
        {...paint(undefined, line ? v("ink-muted") : v("an-tape"), line ? 2.5 : 4)}
      />
      <Reel i={0} look={look} idp={idp} reg={reg} />
      <Reel i={1} look={look} idp={idp} reg={reg} />

      {/* feszítőkarok és terelőgörgők */}
      <line x1={210} y1={640} x2={G1[0]} y2={G1[1]} strokeLinecap="round" {...armStroke} />
      <line x1={990} y1={640} x2={G2[0]} y2={G2[1]} strokeLinecap="round" {...armStroke} />
      <circle cx={210} cy={640} r={9} {...metal} />
      <circle cx={990} cy={640} r={9} {...metal} />
      {roller(G1)}
      {roller(G2)}

      {/* fejtakaró, fejek, tengely és gumigörgő */}
      <rect
        x={440}
        y={566}
        width={320}
        height={64}
        rx={12}
        {...line ? paint(v("surface-2"), v("border-strong")) : wood ? paint(v("an-dark-part"), v("an-display-edge")) : paint(`url(#${idp}anod)`)}
      />
      {[488, 560, 640, 712].map((x, i) => (
        <rect
          key={x}
          x={x - 15}
          y={628}
          width={30}
          height={i === 0 ? 16 : 22}
          rx={4}
          {...line ? paint(v("surface-3"), v("border-strong")) : paint(`url(#${idp}chromeV)`)}
        />
      ))}
      <circle cx={812} cy={658} r={8} {...metal} />
      <circle
        cx={812}
        cy={684}
        r={19}
        {...line ? paint(v("surface-2"), v("border-strong")) : paint(v("an-rubber"), v("an-display-edge"))}
      />
      <circle cx={812} cy={684} r={6} {...metal} />

      {/* számláló */}
      <g transform="translate(600 448)">
        <rect
          x={-78}
          y={-22}
          width={156}
          height={44}
          rx={6}
          {...line ? paint(v("surface-0"), v("border-strong")) : paint(v("an-display"), v("an-display-edge"))}
        />
        <text
          ref={reg("counter")}
          data-part="counter"
          y={9}
          textAnchor="middle"
          style={{ ...font(25, 600, line ? v("ink") : v("an-display-ink"), true), letterSpacing: 2 }}
        >
          –:––
        </text>
        <text y={42} textAnchor="middle" style={font(13, 500, engrave)}>
          {t("analog.time")}
        </text>
      </g>

      {/* szalagsebesség: a 19 cm/s fénye forgáskor világít */}
      <g transform="translate(600 528)" style={font(13, 500, engrave)}>
        <circle cx={-52} cy={-4} r={4} {...paint(v("an-lamp-off"))} />
        <text x={-42} y={0}>
          {speedLabels[0]}
        </text>
        <circle ref={reg("speedlamp")} data-part="speedlamp" cx={8} cy={-4} r={4} {...paint(v("an-lamp-off"))} />
        <text x={18} y={0}>
          {speedLabels[1]}
        </text>
      </g>
    </svg>
  );
}

export const ReelDrawing = memo(ReelDrawingBody);
