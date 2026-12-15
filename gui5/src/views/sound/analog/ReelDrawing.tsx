import { memo } from "react";
import { reelRadii } from "@/analog/analogMath";
import { CommonDefs, font, paint, Screw, v, type DrawingProps } from "./common";
import { arcPath, f1, pinchCenter, pt, REEL_LAYOUT, REEL_VIEW, reelTapePath, ringPath, spokePath, TAPE_Y } from "./geometry";

/**
 * Orsós magnó (Fém / Fa / Vonalas). Gomb és billentyűsor nincs (V0-döntés).
 * G2: a V0-makett rajza az új geometriára (960 × 388 egység, a tulajdonos 2026-12-15-i grafikai terve) igazítva;
 * az új anyagú rajz a G4 dolga.
 * Képkockánként változó részek (`data-part`): pack0/1 (a szalagtekercs sugara), rot0/1 és hub0/1 (forgás),
 * tape (a szalag útja), counter (számláló), speedlamp (forgáskor világít).
 */

export const REEL_VIEWBOX = `0 0 ${REEL_VIEW.W} ${REEL_VIEW.H}`;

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
      {!line && <circle cx={x} cy={y} r={RF + 4} {...paint(v("an-shadow"))} />}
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
          const [rx, ry] = pt(x, y, RF - 26, a - 90);
          return (
            <circle
              key={a}
              cx={rx}
              cy={ry}
              r={3}
              {...line ? paint("none", v("border-strong")) : paint(v("an-chrome-lo"))}
            />
          );
        })}
      </g>
      <path d={ringPath(x, y, RF - 9, RF)} fillRule="evenodd" {...metal} />
      {!line && (
        <>
          <path
            d={arcPath(x, y, RF - 4.5, 200, 250)}
            fill="none"
            strokeWidth={2}
            strokeLinecap="round"
            {...paint(undefined, v("an-glint"))}
          />
          <path
            d={arcPath(x, y, RF - 4.5, 20, 60)}
            fill="none"
            strokeWidth={2}
            strokeLinecap="round"
            {...paint(undefined, v("an-glint-dark"))}
          />
        </>
      )}
      <circle cx={x} cy={y} r={HUB} {...metal} />
      <circle cx={x} cy={y} r={26} {...line ? paint(v("surface-1"), v("border-strong")) : paint(v("an-chrome-lo"))} />
      <g ref={reg(`hub${i}`)} data-part={`hub${i}`}>
        {[0, 120, 240].map((a) => (
          <path
            key={a}
            d={spokePath(x, y, 9, 22, a - 90, 16, 9)}
            {...paint(line ? v("ink-muted") : v("an-chrome-lo"))}
          />
        ))}
      </g>
      <circle cx={x} cy={y} r={7} {...line ? paint(v("surface-2"), v("border-strong")) : paint(`url(#${idp}chrome)`)} />
    </g>
  );
}

function ReelDrawingBody({ look, idp, reg, t, speedLabels }: ReelProps) {
  const line = look === "line";
  const wood = look === "wood";
  const { C, FLANGE: RF, ROLLER, ROLLER_R, GUIDE, GUIDE_R, CAPSTAN, CAPSTAN_R, PINCH_R, HEAD_X, HEAD_START_X } =
    REEL_LAYOUT;
  const metal = line ? paint(v("surface-2"), v("border-strong"), 2) : paint(`url(#${idp}chrome)`);
  const plate = line
    ? paint(v("surface-1"), v("border-strong"))
    : wood
      ? paint(`url(#${idp}anod)`)
      : paint(`url(#${idp}plate)`);
  const { W, H } = REEL_VIEW;
  const px = wood ? 40 : 8;
  const pw = wood ? W - 80 : W - 16;
  const prx = wood ? 4 : 14;
  const engrave = line ? v("ink-muted") : wood ? v("an-wood-ink") : v("an-engrave");
  const { r1, r2 } = reelRadii(null);
  const roller = ([x, y]: readonly [number, number], r: number, hub: number) => (
    <g key={`${x} ${y}`}>
      <circle cx={x} cy={y} r={r} {...metal} />
      <circle cx={x} cy={y} r={hub} {...paint(line ? v("ink-muted") : v("an-chrome-lo"))} />
    </g>
  );
  // a nyomógörgő itt még állóképként a tengelyhez szorítva áll (a mozgatása a G4 dolga)
  const [pinchX, pinchY] = pinchCenter(1);
  const headL = HEAD_START_X;
  const headW = 2 * (HEAD_X[1] - HEAD_START_X);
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
          <rect x={8} y={8} width={W - 16} height={H - 16} rx={10} {...paint(`url(#${idp}wood)`)} />
          <rect x={8} y={8} width={W - 16} height={H - 16} rx={10} {...paint(`url(#${idp}grain)`)} />
        </>
      )}
      <rect x={px} y={8} width={pw} height={H - 16} rx={prx} {...plate} />
      {!line && (
        <>
          <rect x={px} y={8} width={pw} height={H - 16} rx={prx} {...paint(`url(#${idp}hair)`)} />
          <rect x={px + 1} y={9} width={pw - 2} height={H - 18} rx={prx} fill="none" {...paint(undefined, v("an-edge-hi"))} />
        </>
      )}
      {!wood && (
        <>
          <Screw x={22} y={22} line={line} />
          <Screw x={W - 22} y={22} a={70} line={line} />
          <Screw x={22} y={H - 22} a={110} line={line} />
          <Screw x={W - 22} y={H - 22} a={160} line={line} />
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

      {/* terelőgörgők és vezetőcsapok (a szalag alattuk fut) */}
      {ROLLER.map((p) => roller(p, ROLLER_R, 4))}
      {GUIDE.map((p) => roller(p, GUIDE_R, 3))}

      {/* fejtakaró, fejek, hajtótengely és nyomógörgő */}
      <rect
        x={headL}
        y={TAPE_Y - 50}
        width={headW}
        height={34}
        rx={6}
        {...line ? paint(v("surface-2"), v("border-strong")) : wood ? paint(v("an-dark-part"), v("an-display-edge")) : paint(`url(#${idp}anod)`)}
      />
      {HEAD_X.map((x, i) => (
        <rect
          key={x}
          x={x - 12}
          y={TAPE_Y - (i === 0 ? 12 : 16)}
          width={24}
          height={i === 0 ? 12 : 16}
          rx={3}
          {...line ? paint(v("surface-3"), v("border-strong")) : paint(`url(#${idp}chromeV)`)}
        />
      ))}
      <circle cx={CAPSTAN[0]} cy={CAPSTAN[1]} r={CAPSTAN_R} {...metal} />
      <circle
        cx={pinchX}
        cy={pinchY}
        r={PINCH_R}
        {...line ? paint(v("surface-2"), v("border-strong")) : paint(v("an-rubber"), v("an-display-edge"))}
      />
      <circle cx={pinchX} cy={pinchY} r={5} {...metal} />

      {/* számláló */}
      <g transform={`translate(${W / 2} 62)`}>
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
      <g transform={`translate(${W / 2} 142)`} style={font(13, 500, engrave)}>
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
