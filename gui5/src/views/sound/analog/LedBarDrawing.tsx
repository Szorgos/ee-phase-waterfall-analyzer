import { memo } from "react";
import { LED_SCALE_TICKS, LED_THRESHOLDS, ledZoneOf } from "@/analog/analogMath";
import { font, paint, v, type DrawingProps } from "./common";
import { f1 } from "./geometry";

/**
 * LED-szegmenses sztereó szintmérő (−60…0 dBFS, 36 szegmens, 1,5 s csúcstartás, 0 dBFS CLIP).
 * Saját vektoros SVG-rajz a V3 „Tömör kártya” stílusban, kizárólag tématokenekből (`--led-*`, `--vu-*`).
 * Képkockánként változó részek (`data-part`):
 * - `ledRms0` / `ledRms1`: a 36 szegmens `<g>` csoportja (diff-alapon csak a megváltozott szegmensek `opacity`-ja frissül)
 * - `ledPeak0` / `ledPeak1`: 1,5 s-os csúcstartó jelző (`translate(x 0)` + `opacity`)
 * - `ledClip0` / `ledClip1` és `ledClipText0` / `ledClipText1`: 0 dBFS túlvezérlés-jelző színnel és szöveggel (R15)
 */

export const LED_VIEWBOX = "0 0 1120 176";

export const LED_GEO = {
  X0: 66,
  SEG_W: 21,
  SEG_GAP: 3.5,
  SEG_H: 30,
  Y: [28, 118] as const,
  SCALE_Y: 88,
  CLIP_X: 966,
  CLIP_W: 122,
} as const;

export function ledSegX(idx: number): number {
  return f1(LED_GEO.X0 + idx * (LED_GEO.SEG_W + LED_GEO.SEG_GAP));
}

function LedBarBody({ reg, t }: DrawingProps) {
  return (
    <svg
      viewBox={LED_VIEWBOX}
      className="w-full h-full block"
      preserveAspectRatio="xMidYMid meet"
      aria-hidden="true"
      focusable="false"
    >
      {/* Külső süllyesztett műszerágy */}
      <rect
        x={8}
        y={8}
        width={1104}
        height={160}
        rx={14}
        {...paint(v("led-well"), v("vu-bezel-edge"), 1.2)}
      />

      {/* Középső dBFS-skála a két csatorna között */}
      <g>
        {LED_SCALE_TICKS.map((tk) => {
          const cx = f1(ledSegX(tk.idx) + LED_GEO.SEG_W / 2);
          const strokeCol = tk.ref ? v("accent-text") : v("vu-scale-sub");
          const strokeW = tk.ref ? 1.6 : 1;
          return (
            <g key={tk.idx}>
              <line
                x1={cx}
                y1={LED_GEO.Y[0] + LED_GEO.SEG_H + 5}
                x2={cx}
                y2={LED_GEO.SCALE_Y - 12}
                {...paint(undefined, strokeCol, strokeW)}
              />
              <line
                x1={cx}
                y1={LED_GEO.SCALE_Y + 8}
                x2={cx}
                y2={LED_GEO.Y[1] - 5}
                {...paint(undefined, strokeCol, strokeW)}
              />
              <text
                x={cx}
                y={LED_GEO.SCALE_Y + 2}
                textAnchor="middle"
                style={font(12, tk.ref ? 700 : 600, tk.ref ? v("accent-text") : v("ink-muted"), true)}
              >
                {tk.label}
              </text>
            </g>
          );
        })}

        <text x={36} y={LED_GEO.SCALE_Y + 2} textAnchor="middle" style={font(11.5, 600, v("ink-muted"), true)}>
          dBFS
        </text>
        <text
          x={LED_GEO.CLIP_X + LED_GEO.CLIP_W / 2}
          y={LED_GEO.SCALE_Y + 2}
          textAnchor="middle"
          style={font(11.5, 600, v("ink-muted"), true)}
        >
          {t("analog.clipCol")}
        </text>
      </g>

      {([0, 1] as const).map((ch) => {
        const y = LED_GEO.Y[ch];
        return (
          <g key={ch}>
            {/* Bal oldali csatorna-azonosító (L / R) */}
            <rect
              x={20}
              y={y + 2}
              width={32}
              height={LED_GEO.SEG_H - 4}
              rx={6}
              {...paint(v("surface-2"), v("border"), 1)}
            />
            <text x={36} y={y + 20} textAnchor="middle" style={font(14, 700, v("ink-muted"), true)}>
              {ch === 0 ? "L" : "R"}
            </text>

            {/* Kikapcsolt szegmens-foglalatok (statikus réteg) */}
            <g>
              {LED_THRESHOLDS.map((db, idx) => (
                <rect
                  key={db}
                  x={ledSegX(idx)}
                  y={y}
                  width={LED_GEO.SEG_W}
                  height={LED_GEO.SEG_H}
                  rx={3.5}
                  {...paint(v("led-off-seg"))}
                />
              ))}
            </g>

            {/* Aktív RMS-szegmensek rétege (diff-alapon csak a változott szegmensek opacity-ja íródik) */}
            <g ref={reg(`ledRms${ch}`)} data-part={`ledRms${ch}`}>
              {LED_THRESHOLDS.map((db, idx) => {
                const zone = ledZoneOf(db);
                const col = zone === "hi" ? v("led-hi") : zone === "mid" ? v("led-mid") : v("led-lo");
                return (
                  <rect
                    key={db}
                    x={ledSegX(idx)}
                    y={y}
                    width={LED_GEO.SEG_W}
                    height={LED_GEO.SEG_H}
                    rx={3.5}
                    opacity={0}
                    {...paint(col)}
                  />
                );
              })}
            </g>

            {/* 1,5 s csúcstartó jelző (csak transform + opacity változik) */}
            <g ref={reg(`ledPeak${ch}`)} data-part={`ledPeak${ch}`} opacity={0} transform="translate(0 0)">
              <rect
                x={0}
                y={y - 2}
                width={LED_GEO.SEG_W}
                height={LED_GEO.SEG_H + 4}
                rx={3.5}
                {...paint(v("led-peak-mk"))}
              />
            </g>

            {/* 0 dBFS túlvezérlés-jelző blokk (szín + szöveg, R15) */}
            <g>
              <rect
                ref={reg(`ledClip${ch}`)}
                data-part={`ledClip${ch}`}
                x={LED_GEO.CLIP_X}
                y={y}
                width={LED_GEO.CLIP_W}
                height={LED_GEO.SEG_H}
                rx={7}
                {...paint(v("led-clip-off-bg"), v("border"), 1.2)}
              />
              <text
                ref={reg(`ledClipText${ch}`)}
                data-part={`ledClipText${ch}`}
                className="led-clip-txt"
                x={LED_GEO.CLIP_X + LED_GEO.CLIP_W / 2}
                y={y + 19.5}
                textAnchor="middle"
                style={{ fontFamily: v("font-mono"), fontSize: 12, fontWeight: 600 }}
              >
                {t("analog.clipOk")}
              </text>
            </g>
          </g>
        );
      })}
    </svg>
  );
}

export const LedBarDrawing = memo(LedBarBody);
