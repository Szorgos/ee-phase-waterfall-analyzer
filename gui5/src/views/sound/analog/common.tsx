import type { CSSProperties } from "react";
import type { AnalogStyle } from "@/analog/analogSettings";
import { pt } from "./geometry";

/**
 * Analóg fül (V1c): a három gép közös rajzelemei. Minden szín CSS-változó (`styles/analog.css` és a téma tokenjei),
 * `style`-ban megadva (a WebKit a megjelenítési attribútumban nem minden helyen fogad `var()`-t).
 */

/** A képkockánként változó elemek nyilvántartása (név → elem). */
export type PartMap = Record<string, SVGElement | null>;
export type PartRegister = (name: string) => (el: SVGElement | null) => void;

export interface DrawingProps {
  look: AnalogStyle;
  /** egyedi előtag a `defs` azonosítóihoz (több rajz egy lapon) */
  idp: string;
  reg: PartRegister;
  t: (key: string, vars?: Record<string, string | number>) => string;
}

export const v = (name: string): string => `var(--${name})`;

export interface PaintProps {
  fill?: string;
  stroke?: string;
  strokeWidth?: number;
  style?: CSSProperties;
}

/**
 * Kitöltés + körvonal, szétterítendő tulajdonságokként (`{...paint(…)}`). A `var(--…)` szín `style`-ba kerül; a
 * `url(#…)` hivatkozás (színátmenet, minta) és a `none` megjelenítési attribútumba, ahogy az SVG szabványos.
 */
export function paint(fill?: string, stroke?: string, strokeWidth?: number): PaintProps {
  const out: PaintProps = {};
  const style: CSSProperties = {};
  const asAttr = (x: string) => x.startsWith("url(") || x === "none";
  if (fill) {
    if (asAttr(fill)) out.fill = fill;
    else style.fill = fill;
  }
  if (stroke) {
    if (asAttr(stroke)) out.stroke = stroke;
    else style.stroke = stroke;
  }
  if (strokeWidth !== undefined) out.strokeWidth = strokeWidth;
  if (style.fill !== undefined || style.stroke !== undefined) out.style = style;
  return out;
}

const stop = (offset: number | string, color: string, opacity?: number) => (
  <stop offset={offset} style={opacity === undefined ? { stopColor: color } : { stopColor: color, stopOpacity: opacity }} />
);

/** Közös `defs`: szálcsiszolt fém, eloxált lap, csiszolási hajszálvonal, króm, dió, erezet. */
export function CommonDefs({ idp }: { idp: string }) {
  return (
    <>
      <linearGradient id={`${idp}plate`} x1="0" y1="0" x2="0" y2="1">
        {stop(0, v("an-plate-hi"))}
        {stop(0.55, v("an-plate"))}
        {stop(1, v("an-plate-lo"))}
      </linearGradient>
      <linearGradient id={`${idp}anod`} x1="0" y1="0" x2="0" y2="1">
        {stop(0, v("an-anod-hi"))}
        {stop(1, v("an-anod"))}
      </linearGradient>
      <pattern id={`${idp}hair`} width="9" height="5" patternUnits="userSpaceOnUse">
        <rect width="9" height="1" {...paint(v("an-hair"))} />
        <rect y="2.6" width="5" height=".7" {...paint(v("an-hair"))} />
      </pattern>
      <linearGradient id={`${idp}chrome`} x1="0" y1="0" x2="1" y2="1">
        {stop(0, v("an-chrome-hi"))}
        {stop(0.35, v("an-chrome-mid"))}
        {stop(0.55, v("an-chrome-lo"))}
        {stop(0.78, v("an-chrome-mid"))}
        {stop(1, v("an-chrome-hi"))}
      </linearGradient>
      <linearGradient id={`${idp}chromeV`} x1="0" y1="0" x2="0" y2="1">
        {stop(0, v("an-chrome-lo"))}
        {stop(0.35, v("an-chrome-hi"))}
        {stop(1, v("an-chrome-lo"))}
      </linearGradient>
      <linearGradient id={`${idp}wood`} x1="0" y1="0" x2="1" y2="0">
        {stop(0, v("an-wood-2"))}
        {stop(0.45, v("an-wood-1"))}
        {stop(0.7, v("an-wood-3"))}
        {stop(1, v("an-wood-2"))}
      </linearGradient>
      <pattern id={`${idp}grain`} width="160" height="90" patternUnits="userSpaceOnUse">
        <path
          d="M0 12C40 8 70 18 160 10M0 31C50 36 95 24 160 33M0 52C30 47 110 60 160 50M0 72C60 77 100 66 160 74M0 86C40 83 120 90 160 84"
          fill="none"
          {...paint(undefined, v("an-grain"), 1.6)}
        />
        <path d="M0 21C55 25 90 17 160 22M0 63C45 58 120 66 160 61" fill="none" {...paint(undefined, v("an-grain"), 0.8)} />
      </pattern>
    </>
  );
}

/** Csavarfej (a Fém és a Vonalas előlapon). */
export function Screw({ x, y, a = 30, line }: { x: number; y: number; a?: number; line: boolean }) {
  const [x1, y1] = pt(x, y, 5, a);
  const [x2, y2] = pt(x, y, 5, a + 180);
  return (
    <g>
      <circle
        cx={x}
        cy={y}
        r={7}
        {...line ? paint(v("surface-2"), v("border-strong")) : paint(v("an-chrome-mid"), v("an-plate-lo"))}
      />
      <path d={`M${x1} ${y1}L${x2} ${y2}`} {...paint(undefined, line ? v("border-strong") : v("an-plate-lo"), 1.6)} />
    </g>
  );
}

/** Szövegstílus az Analóg nézet saját betűivel (G1): keskeny gravírozás, gépírásos számjegy, vagy a felület betűje. */
export function anFont(
  size: number,
  weight: number,
  fill: string,
  fam: "cond" | "mono" | "ui",
  extra?: CSSProperties
): CSSProperties {
  const family = fam === "cond" ? v("an-font-cond") : fam === "mono" ? v("an-font-mono") : v("font-ui");
  return { fontFamily: family, fontSize: size, fontWeight: weight, fill, ...extra };
}

/** Szöveg stílusa: betűcsalád, méret, vastagság, szín. */
export function font(size: number, weight: number, fill: string, mono = false): CSSProperties {
  return {
    fontFamily: mono ? v("font-mono") : v("font-ui"),
    fontSize: size,
    fontWeight: weight,
    fill,
  };
}
