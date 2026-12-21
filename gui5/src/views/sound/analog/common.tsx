import type { CSSProperties } from "react";
import type { AnalogStyle } from "@/analog/analogSettings";

/**
 * Analóg fül (V1c): a három gép közös rajzelemei. Minden szín CSS-változó (`styles/analog.css` és a téma tokenjei),
 * `style`-ban megadva (a WebKit a megjelenítési attribútumban nem minden helyen fogad `var()`-t).
 */

/** Képkockánként változó elem: SVG-elem a rajzokon, HTML-elem a „Fotó – élő” 3D-síkjain. */
export type PartEl = SVGElement | HTMLElement;
/** A képkockánként változó elemek nyilvántartása (név → elem). */
export type PartMap = Record<string, PartEl | null>;
export type PartRegister = (name: string) => (el: PartEl | null) => void;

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
