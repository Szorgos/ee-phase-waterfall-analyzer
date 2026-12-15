import { memo } from "react";
import { TT } from "@/analog/analogMath";
import { CommonDefs, font, paint, v, type DrawingProps } from "./common";
import { f1, grooveRadii, pt, shortLabel, TT_LAYOUT, TT_VIEW } from "./geometry";

/**
 * Lemezjátszó (Fém / Fa / Vonalas): gomb nincs, csak a gravírozott fordulatszám és a forgáskor világító fény
 * (V0-döntések). G2: a V0-makett rajza az új geometriára (760 × 408 egység, a tulajdonos 2026-12-15-i grafikai
 * terve) igazítva; az új anyagú rajz és az S-kar a G5 dolga.
 * Képkockánként változó részek (`data-part`): disc és strobe (tányérszög), arm (karszög), runlamp.
 * A `stylus` a tű hegye a kar koordinátáiban (a tesztek ebből mérik, hogy a tű a barázdán van).
 * A címke a borítót mutatja (körre vágva, a lemezzel forog); borító nélkül a címet és az előadót.
 */

export const TT_VIEWBOX = `0 0 ${TT_VIEW.W} ${TT_VIEW.H}`;

export interface TurntableLabel {
  title: string;
  artist: string;
  art: string | null;
}

interface TurntableProps extends DrawingProps {
  label: TurntableLabel;
  rpmLabel: string;
}

const GROOVES = grooveRadii();

function TurntableDrawingBody({ look, idp, reg, label, rpmLabel }: TurntableProps) {
  const line = look === "line";
  const wood = look === "wood";
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  const L = TT.L;
  const { PLATTER: RP, RECORD: RREC, LABEL: RLBL, BANDS, STROBE_R } = TT_LAYOUT;
  const { W, H } = TT_VIEW;
  const metal = line ? paint(v("surface-2"), v("border-strong"), 2) : paint(`url(#${idp}chrome)`);
  const plinth = line
    ? paint(v("surface-1"), v("border-strong"))
    : wood
      ? paint(`url(#${idp}wood)`)
      : paint(`url(#${idp}plate)`);
  const strobe: Array<{ x: number; y: number; a: number }> = [];
  for (let i = 0; i < 90; i++) {
    const [x, y] = pt(cx, cy, STROBE_R, i * 4);
    strobe.push({ x, y, a: i * 4 + 90 });
  }
  const [rx, ry] = pt(px, py, L * TT_LAYOUT.REST_AT, TT.REST);
  const sheen: Array<{ d: string; o: number }> = [];
  if (!line) {
    for (const [mid, o] of [
      [216, 1],
      [36, 0.7],
    ] as const) {
      for (const [w, a] of [
        [8, 0.45],
        [16, 0.3],
        [26, 0.2],
        [38, 0.12],
      ] as const) {
        const [x1, y1] = pt(cx, cy, RREC, mid - w);
        const [x2, y2] = pt(cx, cy, RREC, mid + w);
        sheen.push({ d: `M${cx} ${cy}L${x1} ${y1}A${RREC} ${RREC} 0 0 1 ${x2} ${y2}Z`, o: f1(a * o * 100) / 100 });
      }
    }
  }
  const engrave = line ? v("ink-muted") : wood ? v("an-wood-ink") : v("an-engrave");
  const hasText = !label.art && (label.title !== "" || label.artist !== "");

  return (
    <svg viewBox={TT_VIEWBOX} className="w-full h-full block" preserveAspectRatio="xMidYMid meet" aria-hidden="true" focusable="false">
      <defs>
        <CommonDefs idp={idp} />
        <radialGradient id={`${idp}vinyl`} cx=".5" cy=".5" r=".5">
          <stop offset="0" style={{ stopColor: v("an-vinyl-hi") }} />
          <stop offset="1" style={{ stopColor: v("an-vinyl") }} />
        </radialGradient>
        <radialGradient id={`${idp}sheen`} cx={cx} cy={cy} r={RREC} gradientUnits="userSpaceOnUse">
          <stop offset=".35" style={{ stopColor: v("an-sheen"), stopOpacity: 0 }} />
          <stop offset=".72" style={{ stopColor: v("an-sheen"), stopOpacity: 0.13 }} />
          <stop offset=".97" style={{ stopColor: v("an-sheen"), stopOpacity: 0.02 }} />
        </radialGradient>
        <clipPath id={`${idp}lbl`}>
          <circle cx={cx} cy={cy} r={RLBL} />
        </clipPath>
        <linearGradient id={`${idp}tube`} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" style={{ stopColor: v("an-chrome-lo") }} />
          <stop offset=".4" style={{ stopColor: v("an-chrome-hi") }} />
          <stop offset="1" style={{ stopColor: v("an-chrome-lo") }} />
        </linearGradient>
      </defs>

      {/* lábazat */}
      <rect x={8} y={8} width={W - 16} height={H - 16} rx={line ? 12 : 14} {...plinth} />
      {wood && (
        <>
          <rect x={8} y={8} width={W - 16} height={H - 16} rx={14} {...paint(`url(#${idp}grain)`)} />
          <rect x={22} y={22} width={W - 44} height={H - 44} rx={6} fill="none" {...paint(undefined, v("an-wood-inset"))} />
          {/* porvédő-zsanérok */}
          <rect x={140} y={4} width={56} height={9} rx={2} {...paint(v("an-chrome-mid"))} />
          <rect x={560} y={4} width={56} height={9} rx={2} {...paint(v("an-chrome-mid"))} />
        </>
      )}
      {!line && !wood && (
        <>
          <rect x={8} y={8} width={W - 16} height={H - 16} rx={14} {...paint(`url(#${idp}hair)`)} />
          <rect x={9} y={9} width={W - 18} height={H - 18} rx={13} fill="none" {...paint(undefined, v("an-edge-hi"))} />
        </>
      )}

      {/* tányér, stroboszkóp-pöttyök, alátét, lemez */}
      {!line && <circle cx={cx} cy={cy + 4} r={RP + 3} {...paint(v("an-shadow"))} />}
      <circle cx={cx} cy={cy} r={RP} {...metal} />
      <g ref={reg("strobe")} data-part="strobe" {...paint(line ? v("ink-subtle") : v("an-strobe"))}>
        {strobe.map((s, i) => (
          <rect key={i} x={f1(s.x - 1.2)} y={f1(s.y - 2.2)} width={2.4} height={4.4} transform={`rotate(${s.a} ${s.x} ${s.y})`} />
        ))}
      </g>
      <circle
        cx={cx}
        cy={cy}
        r={RREC + 2}
        {...paint(line ? v("surface-2") : wood ? v("an-dark-part") : v("an-rubber"))}
      />
      <circle cx={cx} cy={cy} r={RREC} {...paint(line ? v("surface-3") : `url(#${idp}vinyl)`)} />
      <g fill="none" strokeWidth={1} {...paint(undefined, line ? v("an-line-groove") : v("an-groove"))}>
        {GROOVES.map((r) => (
          <circle key={r} cx={cx} cy={cy} r={r} />
        ))}
      </g>
      <g fill="none" strokeWidth={2.2} {...paint(undefined, line ? v("surface-1") : v("an-band"))}>
        {BANDS.map((r) => (
          <circle key={r} cx={cx} cy={cy} r={r} />
        ))}
      </g>
      {/* álló fényvisszaverődés (nem forog) */}
      {sheen.map((s, i) => (
        <path key={i} d={s.d} opacity={s.o} {...paint(`url(#${idp}sheen)`)} />
      ))}

      {/* címke: a lemezzel forog */}
      <g ref={reg("disc")} data-part="disc">
        <circle cx={cx} cy={cy} r={RLBL} {...paint(v("an-label"))} />
        {label.art && (
          <image
            data-part="art"
            href={label.art}
            clipPath={`url(#${idp}lbl)`}
            x={cx - RLBL}
            y={cy - RLBL}
            width={2 * RLBL}
            height={2 * RLBL}
            preserveAspectRatio="xMidYMid slice"
          />
        )}
        {hasText && (
          <g data-part="labeltext" textAnchor="middle">
            <text x={cx} y={cy - 19} style={font(9, 600, v("an-label-ink"))}>
              {shortLabel(label.title, 18)}
            </text>
            <text x={cx} y={cy + 25} style={font(8, 500, v("an-label-ink"))}>
              {shortLabel(label.artist, 22)}
            </text>
          </g>
        )}
      </g>
      <circle cx={cx} cy={cy} r={5} {...metal} />

      {/* hangkar: alap, kartámasz, kar */}
      <circle
        cx={px}
        cy={py}
        r={44}
        {...line ? paint(v("surface-2"), v("border-strong")) : wood ? paint(v("an-dark-part")) : paint(`url(#${idp}anod)`)}
      />
      <circle cx={px} cy={py} r={24} {...metal} />
      <rect
        x={f1(rx - 6)}
        y={f1(ry - 9)}
        width={12}
        height={18}
        rx={3}
        {...line ? paint(v("surface-3"), v("border-strong")) : paint(v("an-rubber"))}
      />
      <g ref={reg("arm")} data-part="arm" transform={`translate(${px} ${py}) rotate(${TT.REST})`}>
        <rect x={-62} y={-12} width={32} height={24} rx={6} {...metal} />
        <rect
          x={-34}
          y={-3.5}
          width={L - 32}
          height={7}
          rx={3.5}
          {...line ? paint(v("surface-2"), v("border-strong")) : paint(`url(#${idp}tube)`)}
        />
        <g transform={`translate(${L} 0) rotate(-22)`}>
          <rect
            x={-40}
            y={-10}
            width={46}
            height={20}
            rx={4}
            {...line ? paint(v("surface-3"), v("border-strong")) : wood ? paint(v("an-dark-part")) : paint(`url(#${idp}tube)`)}
          />
          <path d="M-6 -10l14 -12" strokeWidth={3} strokeLinecap="round" {...paint(undefined, line ? v("border-strong") : v("an-chrome-mid"))} />
          <circle data-part="stylus" r={2} {...paint(line ? v("accent-text") : v("an-stylus"))} />
        </g>
        <circle r={11} {...metal} />
      </g>

      {/* gravírozott fordulatszám és a forgáskor világító fény (gomb nincs) */}
      <g style={font(14, 500, engrave)}>
        <circle ref={reg("runlamp")} data-part="runlamp" cx={600} cy={384} r={4} {...paint(v("an-lamp-off"))} />
        <text x={614} y={389}>
          {rpmLabel}
        </text>
      </g>
    </svg>
  );
}

export const TurntableDrawing = memo(TurntableDrawingBody);
