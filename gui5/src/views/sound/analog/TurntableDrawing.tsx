import { memo, useLayoutEffect, useRef } from "react";
import { TT } from "@/analog/analogMath";
import type { AnalogStyle } from "@/analog/analogSettings";
import { anFont, paint, v, type DrawingProps, type PaintProps } from "./common";
import { WoodSides } from "./ReelDrawing";
import { f1, grooveRadii, pt, shortLabel, TT_ARM, TT_LAYOUT, TT_VIEW, ttArmFrame, ttRestPoint } from "./geometry";

/**
 * Lemezjátszó (Fém / Fa / Vonalas). A rajz a tulajdonos 2026-12-15-i grafikai terve alapján.
 * - Fém: Titán (világos téma) vagy Grafit (sötét téma) előlap. Fa: réz előlap diófa oldallapokkal. Vonalas: lapos,
 *   csak a téma tokenjeiből. A lemez mindhárom anyagnál klasszikus fekete bakelit.
 * - Gomb, pozíciósáv és fordulatszám-választó nincs a rajzon (V0-döntés): a vezérlés a lejátszósávban van. A
 *   fordulatszám gravírozott (33⅓), a lámpa forgáskor világít.
 * - Az S-kar a G2 geometriáján mozog (`TT.P` forgáspont, `TT.L` karhossz): a terv karformáját a `ttArmFrame()`
 *   úgy viszi át, hogy a tű a kar (TT.L, 0) pontjában legyen.
 * - A címke a valódi borítót mutatja (körre vágva), borító nélkül a címet és az előadót; „AQULIFY” csak akkor, ha
 *   egyik sincs.
 * - WebKitGTK: csak az forog, aminek az alakja nem forgásszimmetrikus (a címke és a stroboszkóp-pöttyök). A
 *   barázdák, a lemez színátmenete és a fénycsík áll; forgó csoportban nincs `mask` és `filter`.
 *   Az árnyék, a fény és a csiszolt minta `.an-fx`: Alacsony grafikán nem rajzolódik ki.
 * Képkockánként változó részek (`data-part`): disc és strobe (tányérszög), arm (karszög), runlamp.
 * A `stylus` a tű hegye a kar koordinátáiban (a tesztek ebből mérik, hogy a tű a barázdán van).
 */

export const TT_VIEWBOX = `0 0 ${TT_VIEW.W} ${TT_VIEW.H}`;

/** A forgó csoportok (`data-part`): ezekben nem lehet `mask` és `filter` (a teszt ellenőrzi). */
export const TT_ROTATING_PARTS = ["disc", "strobe", "arm"] as const;
/** Álló részek, amelyek a lemezen vannak, de nem forognak (a teszt ellenőrzi). */
export const TT_STATIC_PARTS = ["vinyl", "grooves", "sheen"] as const;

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
/** a címke piros gyűrűje, belső díszgyűrűje és a borító sugara (a gyűrűn belül) */
const LABEL_RING = 49;
const LABEL_ACCENT = 44.5;
const ART_R = 47;
/**
 * G6: a címkeszöveg legnagyobb szélessége a gyűrűn belül (a húr a betűk felső / alsó szélénél, 2 egység ráhagyással
 * oldalanként). A karakterszámos rövidítés után a széles betűs (nagybetűs, „W”-s) szöveg még kilógna; ilyenkor a
 * mért szélesség alapján összenyomjuk (`textLength`). Böngészőben mérve (G6): a vegyes betűs cím ennyibe belefér.
 */
const chord = (dy: number) => 2 * Math.sqrt(LABEL_RING * LABEL_RING - dy * dy) - 4;
export const LABEL_TITLE_MAX = f1(chord(30));
export const LABEL_ARTIST_MAX = f1(chord(27));

/** Ha a szöveg szélesebb, mint `max`, összenyomja (`textLength`), különben a természetes szélességén hagyja. */
export function fitLabelText(el: SVGTextContentElement | null, max: number): void {
  if (!el) return;
  el.removeAttribute("textLength");
  el.removeAttribute("lengthAdjust");
  // a jsdom-ban nincs szövegmérés; ott a szöveg a természetes szélességén marad
  if (typeof el.getComputedTextLength !== "function") return;
  if (el.getComputedTextLength() > max) {
    el.setAttribute("textLength", String(max));
    el.setAttribute("lengthAdjust", "spacingAndGlyphs");
  }
}
/** a futáslámpa helye (bal alsó sarok) */
const LAMP: readonly [number, number] = [106, 336];

interface TtSkin {
  fx: boolean;
  plate: PaintProps;
  plateFx?: string;
  plateEdgeHi?: string;
  well: PaintProps;
  platter: PaintProps;
  mat: string;
  strobe: string;
  vinyl: PaintProps;
  vinylRim: string;
  groove: string;
  gap: string;
  runout: string;
  label: PaintProps;
  labelRing: string;
  labelAccent: string;
  labelInk: string;
  spindle: string;
  spindleCap: PaintProps;
  base: PaintProps;
  baseMark: string;
  dial: PaintProps;
  dialCap: PaintProps;
  dialMark: string;
  tube: string;
  tubeIn?: string;
  yoke: PaintProps;
  hub: PaintProps;
  hubDot: string;
  weight: PaintProps;
  weightBand: string;
  weightMark: string;
  collar: PaintProps;
  shell: PaintProps;
  lift: string;
  cart: PaintProps;
  shellScrew: string;
  stylus: string;
  rest: PaintProps;
  restDot: string;
  housing: PaintProps;
  socket: PaintProps;
  ink: string;
}

function ttSkin(look: AnalogStyle, idp: string): TtSkin {
  if (look === "line") {
    const flat = paint(v("surface-2"), v("border-strong"), 1.2);
    return {
      fx: false,
      plate: paint(v("surface-1"), v("border-strong"), 1.5),
      well: paint(v("surface-0"), v("border-strong"), 1.2),
      platter: paint(v("surface-2"), v("border-strong"), 1.5),
      mat: v("surface-1"),
      strobe: v("ink-subtle"),
      vinyl: paint(v("surface-3"), v("border-strong"), 1.5),
      vinylRim: v("border-strong"),
      groove: v("an-line-groove"),
      gap: v("border-strong"),
      runout: v("an-line-groove"),
      label: paint(v("surface-2"), v("border-strong"), 1.2),
      labelRing: v("border-strong"),
      labelAccent: v("border-strong"),
      labelInk: v("ink"),
      spindle: v("border-strong"),
      spindleCap: paint(v("surface-3"), v("border-strong"), 0.8),
      base: paint(v("surface-2"), v("border-strong"), 1.5),
      baseMark: v("border-strong"),
      dial: flat,
      dialCap: paint(v("surface-3"), v("border-strong"), 0.8),
      dialMark: v("border-strong"),
      tube: v("border-strong"),
      tubeIn: v("surface-2"),
      yoke: flat,
      hub: paint(v("surface-3"), v("border-strong"), 1.2),
      hubDot: v("border-strong"),
      weight: flat,
      weightBand: v("border-strong"),
      weightMark: v("surface-1"),
      collar: flat,
      shell: flat,
      lift: v("border-strong"),
      cart: paint(v("surface-3"), v("border-strong"), 1),
      shellScrew: v("border-strong"),
      stylus: v("accent-text"),
      rest: flat,
      restDot: v("border-strong"),
      housing: flat,
      socket: paint(v("surface-0"), v("border-strong"), 1),
      ink: v("ink-muted"),
    };
  }
  const wood = look === "wood";
  const mat = wood ? "cu" : "metal";
  const armTube = `url(#${idp}armtube)`;
  return {
    fx: true,
    plate: paint(`url(#${idp}plate)`, v(`an-${mat}-edge`), 1.2),
    plateFx: `url(#${idp}hair)`,
    plateEdgeHi: wood ? v("an-cu-hair") : v("an-metal-seam-hi"),
    well: paint(v(`an-${mat}-well`), v(`an-${mat}-well-edge`), 1.5),
    platter: paint(`url(#${idp}pbevel)`, v("an-steel-core"), 1.5),
    mat: v("an-platter-mat"),
    strobe: v("an-strobe-dot"),
    vinyl: paint(`url(#${idp}vinyl)`, v("an-vinyl-edge"), 1.8),
    vinylRim: v("an-vinyl-gap"),
    groove: v("an-vinyl-groove"),
    gap: v("an-vinyl-gap"),
    runout: v("an-vinyl-runout"),
    label: paint(v("an-vinyl-label"), v("an-vinyl-edge"), 1.2),
    labelRing: v("an-vinyl-label-ring"),
    labelAccent: v("an-vinyl-label-accent"),
    labelInk: v("an-vinyl-label-ink"),
    spindle: v("an-steel-core"),
    spindleCap: paint(armTube, v("an-vinyl-edge"), 0.8),
    base: paint(v(`an-${mat}-frame`), v(`an-${mat}-frame-edge`), 1.5),
    baseMark: v("an-base-mark"),
    dial: paint(v("an-dial"), v("an-arm-edge"), 1.2),
    dialCap: paint(`url(#${idp}pbevel)`),
    dialMark: v("an-steel-core"),
    tube: armTube,
    yoke: paint(v("an-arm-yoke"), v("an-arm-edge"), 1.2),
    hub: paint(armTube, v("an-steel-core"), 1.2),
    hubDot: v("an-arm-yoke"),
    weight: paint(armTube, v("an-steel-core"), 1.2),
    weightBand: v("an-arm-yoke"),
    weightMark: v("an-arm-mark"),
    collar: paint(v("an-steel-core"), v("an-steel-mark"), 0.8),
    shell: paint(v("an-arm-yoke"), v("an-headshell-edge"), 1.2),
    lift: v("an-arm-mark"),
    cart: paint(wood ? v("an-cu-cartridge") : v("an-cartridge"), v("an-vinyl-edge"), 0.9),
    shellScrew: v("an-arm-mark"),
    stylus: v("an-stylus"),
    rest: paint(v("an-arm-yoke"), v("an-arm-edge"), 1),
    restDot: v("an-lamp-socket"),
    housing: paint(v(`an-${mat}-frame`), v(`an-${mat}-frame-edge`), 1.2),
    socket: paint(v("an-lamp-socket"), v("an-arm-edge"), 1),
    ink: wood ? v("an-cu-ink-2") : v("an-metal-ink-2"),
  };
}

const gstop = (offset: number, color: string, opacity = 1) => (
  <stop offset={offset} style={opacity === 1 ? { stopColor: color } : { stopColor: color, stopOpacity: opacity }} />
);

function TtDefs({ look, idp }: { look: AnalogStyle; idp: string }) {
  const [cx, cy] = TT.C;
  return (
    <defs>
      {/* a borító körre vágva (a címke a lemezzel forog; a vágás nem maszk és nem szűrő) */}
      <clipPath id={`${idp}lbl`}>
        <circle cx={cx} cy={cy} r={ART_R} />
      </clipPath>
      {look !== "line" && (
        <>
          <linearGradient id={`${idp}plate`} x1="0" y1="0" x2="0" y2="1">
            {gstop(0, v(`an-${look === "wood" ? "cu" : "metal"}-plate-hi`))}
            {gstop(0.22, v(`an-${look === "wood" ? "cu" : "metal"}-plate`))}
            {gstop(0.72, v(`an-${look === "wood" ? "cu" : "metal"}-plate-mid`))}
            {gstop(1, v(`an-${look === "wood" ? "cu" : "metal"}-plate-lo`))}
          </linearGradient>
          {/* szálcsiszolás: vízszintes hajszálvonalak (Alacsony grafikán átlátszó) */}
          <pattern id={`${idp}hair`} width="8" height="2" patternUnits="userSpaceOnUse">
            <rect width="8" height="1" {...paint(v(`an-${look === "wood" ? "cu" : "metal"}-hair`))} />
            <rect y="1" width="8" height="1" {...paint(v(`an-${look === "wood" ? "cu" : "metal"}-hair-dark`))} />
          </pattern>
          {look === "wood" && (
            <>
              <linearGradient id={`${idp}walnut`} gradientUnits="userSpaceOnUse" x1="8" y1="0" x2={TT_VIEW.W - 8} y2="0">
                {gstop(0, v("an-walnut-3"))}
                {gstop(0.4, v("an-walnut-1"))}
                {gstop(0.75, v("an-walnut-2"))}
                {gstop(1, v("an-walnut-4"))}
              </linearGradient>
              <pattern id={`${idp}grain`} width="11" height="12" patternUnits="userSpaceOnUse">
                <rect width="3" height="12" {...paint(v("an-walnut-grain-dark"))} />
                <rect x="6" width="5" height="12" {...paint(v("an-walnut-grain-light"))} />
              </pattern>
            </>
          )}
          {/* a tányér öntött pereme: a tányér áll, ezért a ferde fény nem vándorol */}
          <linearGradient id={`${idp}pbevel`} x1=".15" y1=".05" x2=".85" y2=".95">
            {gstop(0, v("an-platter-1"))}
            {gstop(0.35, v("an-platter-2"))}
            {gstop(0.68, v("an-platter-3"))}
            {gstop(1, v("an-platter-4"))}
          </linearGradient>
          <radialGradient id={`${idp}vinyl`} cx=".5" cy=".5" r=".5">
            {gstop(0.34, v("an-vinyl-inner"))}
            {gstop(0.72, v("an-vinyl-mid"))}
            {gstop(1, v("an-vinyl-outer"))}
          </radialGradient>
          <linearGradient id={`${idp}armtube`} x1="0" y1="0" x2="1" y2="0">
            {gstop(0, v("an-arm-1"))}
            {gstop(0.35, v("an-arm-2"))}
            {gstop(0.58, v("an-arm-3"))}
            {gstop(0.85, v("an-arm-4"))}
            {gstop(1, v("an-arm-5"))}
          </linearGradient>
          <radialGradient id={`${idp}pshadow`} cx=".5" cy=".5" r=".5">
            {gstop(0.8, v("an-fx-shadow"))}
            {gstop(0.93, v("an-fx-shadow"), 0.4)}
            {gstop(1, v("an-fx-shadow"), 0)}
          </radialGradient>
          {/* álló fénycsík a lemezen (két átlós sáv) */}
          <linearGradient id={`${idp}bowA`} x1="0" y1="0" x2="1" y2="1">
            {gstop(0.44, v("an-fx-sheen"), 0)}
            {gstop(0.49, v("an-fx-sheen"), 0.34)}
            {gstop(0.51, v("an-fx-sheen"), 0.34)}
            {gstop(0.56, v("an-fx-sheen"), 0)}
          </linearGradient>
          <linearGradient id={`${idp}bowB`} x1="1" y1="0" x2="0" y2="1">
            {gstop(0.46, v("an-fx-sheen"), 0)}
            {gstop(0.5, v("an-fx-sheen"), 0.15)}
            {gstop(0.54, v("an-fx-sheen"), 0)}
          </linearGradient>
        </>
      )}
    </defs>
  );
}

/** A címke: a lemezzel forog (a nem szimmetrikus sáv és a szöveg miatt). */
function Label({ s, idp, label, reg }: { s: TtSkin; idp: string; label: TurntableLabel; reg: DrawingProps["reg"] }) {
  const [cx, cy] = TT.C;
  const R = TT_LAYOUT.LABEL;
  const hasText = !label.art && (label.title.trim() !== "" || label.artist.trim() !== "");
  const brand = !label.art && !hasText;
  const titleText = shortLabel(label.title, 16);
  const artistText = shortLabel(label.artist, 20);
  const titleRef = useRef<SVGTextElement>(null);
  const artistRef = useRef<SVGTextElement>(null);
  useLayoutEffect(() => {
    if (!hasText) return;
    const fit = () => {
      fitLabelText(titleRef.current, LABEL_TITLE_MAX);
      fitLabelText(artistRef.current, LABEL_ARTIST_MAX);
    };
    fit();
    // a beágyazott betűk betöltése után újramérünk (más a szélességük, mint a tartalék betűé)
    let alive = true;
    document.fonts?.ready.then(() => alive && fit(), () => undefined);
    return () => {
      alive = false;
    };
  }, [hasText, titleText, artistText]);
  return (
    <g ref={reg("disc")} data-part="disc">
      <circle cx={cx} cy={cy} r={R} {...s.label} />
      {label.art && (
        <image
          data-part="art"
          href={label.art}
          clipPath={`url(#${idp}lbl)`}
          x={cx - ART_R}
          y={cy - ART_R}
          width={2 * ART_R}
          height={2 * ART_R}
          preserveAspectRatio="xMidYMid slice"
        />
      )}
      <circle cx={cx} cy={cy} r={LABEL_RING} fill="none" {...paint(undefined, s.labelRing, 3.2)} />
      {!label.art && (
        <>
          <circle cx={cx} cy={cy} r={LABEL_ACCENT} fill="none" strokeOpacity={0.45} {...paint(undefined, s.labelAccent, 0.7)} />
          <rect x={cx - 46} y={cy - 5} width={92} height={10} fillOpacity={0.16} {...paint(s.labelRing)} />
        </>
      )}
      {hasText && (
        <g data-part="labeltext" textAnchor="middle">
          <text ref={titleRef} x={cx} y={cy - 20} style={anFont(10, 700, s.labelInk, "cond", { letterSpacing: "0.04em" })}>
            {titleText}
          </text>
          <text ref={artistRef} x={cx} y={cy + 25} style={anFont(7.5, 500, s.labelInk, "ui")}>
            {artistText}
          </text>
        </g>
      )}
      {brand && (
        <text
          data-part="labelbrand"
          x={cx}
          y={cy - 20}
          textAnchor="middle"
          style={anFont(10.5, 700, s.labelInk, "cond", { letterSpacing: "0.27em" })}
        >
          AQULIFY
        </text>
      )}
    </g>
  );
}

/** Az S-kar a kar koordinátáiban (a forgáspont az origó, +x a tű felé); a `stylus` a tű hegye. */
function Arm({ s, reg }: { s: TtSkin; reg: DrawingProps["reg"] }) {
  const [px, py] = TT.P;
  const { rot, scale, headRot } = ttArmFrame();
  const [w0, w1, w2, w3, w4] = TT_ARM.WAND;
  const wand = `M${w0[0]} ${w0[1]}L${w1[0]} ${w1[1]}C${w2[0]} ${w2[1]} ${w3[0]} ${w3[1]} ${w4[0]} ${w4[1]}`;
  // három tizedes: a cső vége és a fejrész így 0,1 egységen belül találkozik
  const r3 = (n: number) => Math.round(n * 1000) / 1000;
  return (
    <g ref={reg("arm")} data-part="arm" transform={`translate(${px} ${py}) rotate(${TT.REST})`}>
      {/* a terv koordinátái: a cső a +y felé indul */}
      <g transform={`rotate(${r3(rot)}) scale(${r3(scale)})`}>
        {s.fx && (
          <path
            className="an-fx"
            d={wand.replace("M0 18", "M0 -58")}
            transform="translate(6 8)"
            fill="none"
            strokeLinecap="round"
            strokeOpacity={0.8}
            {...paint(undefined, v("an-fx-shadow"), 10)}
          />
        )}
        {/* ellensúly */}
        <rect x={-15} y={-64} width={30} height={34} rx={4} {...s.weight} />
        <rect x={-15} y={-36} width={30} height={7} {...paint(s.weightBand)} />
        <line x1={-11} y1={-32.5} x2={11} y2={-32.5} strokeDasharray="2 2" {...paint(undefined, s.weightMark, 0.9)} />
        {/* kardolog és tengely */}
        <rect x={-24} y={-22} width={48} height={44} rx={8} {...s.yoke} />
        <circle r={14} {...s.hub} />
        <circle r={5} {...paint(s.hubDot)} />
        {/* a cső */}
        <path d={wand} fill="none" strokeLinecap="round" {...paint(undefined, s.tube, 7.8)} />
        {s.tubeIn && <path d={wand} fill="none" strokeLinecap="round" {...paint(undefined, s.tubeIn, 4.6)} />}
        {s.fx && (
          <path className="an-fx" d={wand} fill="none" strokeLinecap="round" strokeOpacity={0.6} {...paint(undefined, v("an-fx-sheen"), 1.4)} />
        )}
      </g>
      {/* fejrész: a tű hegye a (TT.L, 0) pont */}
      <g transform={`translate(${TT.L} 0) rotate(${r3(headRot)})`}>
        <g transform={`scale(${r3(scale)}) translate(0 ${-TT_ARM.TIP_Y})`}>
          <rect x={-5.5} y={-6} width={11} height={10} rx={1.5} {...s.collar} />
          <path d="M-9 4L9 4L11 40L-11 40Z" {...s.shell} />
          <path d="M9 14Q24 14 27 25" fill="none" strokeLinecap="round" {...paint(undefined, s.lift, 2.4)} />
          <rect x={-7} y={32} width={14} height={14} rx={2} {...s.cart} />
          <circle cx={-4.5} cy={18} r={1.8} {...paint(s.shellScrew)} />
          <circle cx={4.5} cy={18} r={1.8} {...paint(s.shellScrew)} />
        </g>
        <circle data-part="stylus" r={1.6} {...paint(s.stylus)} />
      </g>
    </g>
  );
}

/** Kör alakú út két ívből (az `evenodd` lyukakhoz). */
const circlePath = (x: number, y: number, r: number) => `M${f1(x - r)},${y}a${r},${r} 0 1,0 ${2 * r},0a${r},${r} 0 1,0 ${-2 * r},0Z`;

/** Gyűrű: a belső kör lyuk (`evenodd`). A befoglaló doboza a külső köré, ezért a színátmenet ugyanúgy esik rá. */
const ringPath = (x: number, y: number, R: number, r: number) => circlePath(x, y, R) + circlePath(x, y, r);

/** Lekerekített téglalap kör alakú lyukkal (`evenodd`). */
function holedRect(x: number, y: number, w: number, h: number, rr: number, hx: number, hy: number, hr: number): string {
  const rect =
    `M${x + rr},${y}H${x + w - rr}A${rr},${rr} 0 0,1 ${x + w},${y + rr}V${y + h - rr}A${rr},${rr} 0 0,1 ${x + w - rr},${y + h}` +
    `H${x + rr}A${rr},${rr} 0 0,1 ${x},${y + h - rr}V${y + rr}A${rr},${rr} 0 0,1 ${x + rr},${y}Z`;
  return rect + circlePath(hx, hy, hr);
}

function TurntableDrawingBody({ look, idp, reg, label, rpmLabel }: TurntableProps) {
  const s = ttSkin(look, idp);
  const wood = look === "wood";
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  const { W, H } = TT_VIEW;
  const { PLATTER, RECORD, WELL, MAT, STROBE_R, BANDS, RUNOUT, ARM_BASE } = TT_LAYOUT;
  // a fa változatnál a diófa oldallapok közé kerül a réz előlap (ahogy a magnónál)
  const plx = wood ? 40 : 8;
  const plw = W - 2 * plx;
  const prx = wood ? 4 : 14;
  const [rx, ry] = ttRestPoint();
  const [lx, ly] = LAMP;
  const strobe: Array<{ x: number; y: number; r: number }> = [];
  for (let i = 0; i < 72; i++) {
    const [x, y] = pt(cx, cy, STROBE_R - 2, i * 5);
    strobe.push({ x, y, r: i % 2 === 0 ? 1.55 : 0.95 });
  }
  const strobeOuter: Array<{ x: number; y: number }> = [];
  for (let i = 0; i < 36; i++) {
    const [x, y] = pt(cx, cy, STROBE_R + 2, i * 10);
    strobeOuter.push({ x, y });
  }
  const ticks = Array.from({ length: 18 }, (_, i) => [pt(px, py, ARM_BASE - 9, i * 20), pt(px, py, ARM_BASE - 4, i * 20)] as const);
  const [dx, dy] = [px + 42, py + 42];

  return (
    <svg viewBox={TT_VIEWBOX} className="w-full h-full block" preserveAspectRatio="xMidYMid meet" aria-hidden="true" focusable="false">
      <TtDefs look={look} idp={idp} />

      {/* lábazat (Fa: diófa oldallapok és réz előlap) */}
      {wood && <WoodSides W={W} H={H} px={plx} idp={idp} />}
      <rect x={plx} y={8} width={plw} height={H - 16} rx={prx} {...s.plate} />
      {s.plateFx && <path className="an-fx" d={holedRect(plx, 8, plw, H - 16, prx, cx, cy, WELL - 2)} fillRule="evenodd" fill={s.plateFx} />}
      {s.plateEdgeHi && (
        <rect x={plx + 1.5} y={9.5} width={plw - 3} height={H - 19} rx={prx} fill="none" {...paint(undefined, s.plateEdgeHi, 1)} />
      )}

      {/* a tányér süllyesztett ágya és árnyéka */}
      <circle cx={cx} cy={cy} r={WELL} {...s.well} />
      {s.fx && (
        <path className="an-fx" d={ringPath(cx, cy + 8, WELL + 2, PLATTER - 12)} fillRule="evenodd" fill={`url(#${idp}pshadow)`} />
      )}

      {/* tányér (áll), gumialátét, stroboszkóp-pöttyök (forognak) */}
      <circle cx={cx} cy={cy} r={PLATTER} {...s.platter} />
      <circle cx={cx} cy={cy} r={MAT} {...paint(s.mat)} />
      <g ref={reg("strobe")} data-part="strobe" {...paint(s.strobe)}>
        {strobe.map((d, i) => (
          <circle key={i} cx={d.x} cy={d.y} r={d.r} />
        ))}
        {strobeOuter.map((d, i) => (
          <circle key={`o${i}`} cx={d.x} cy={d.y} r={1.15} fillOpacity={0.8} />
        ))}
      </g>

      {/* a lemez, a barázdák, a track-hézagok és a kifutó: forgásszimmetrikusak, ezért állnak */}
      <circle data-part="vinyl" cx={cx} cy={cy} r={RECORD} {...s.vinyl} />
      <g data-part="grooves" fill="none">
        <circle cx={cx} cy={cy} r={RECORD - 2} {...paint(undefined, s.vinylRim, 0.9)} />
        <g {...paint(undefined, s.groove, 0.65)}>
          {GROOVES.map((r) => (
            <circle key={r} cx={cx} cy={cy} r={r} />
          ))}
        </g>
        <g {...paint(undefined, s.gap, 1.35)}>
          {BANDS.map((r) => (
            <circle key={r} cx={cx} cy={cy} r={r} />
          ))}
        </g>
        <circle cx={cx} cy={cy} r={RUNOUT} {...paint(undefined, s.runout, 4)} />
      </g>

      {/* címke: a lemezzel forog */}
      <Label s={s} idp={idp} label={label} reg={reg} />

      {/* álló fénycsík a lemezen */}
      {s.fx && (
        <g data-part="sheen" className="an-fx">
          <circle cx={cx} cy={cy} r={RECORD - 1} fill={`url(#${idp}bowA)`} />
          <circle cx={cx} cy={cy} r={RECORD - 1} fill={`url(#${idp}bowB)`} />
        </g>
      )}

      {/* középső tengely (áll) */}
      <circle cx={cx} cy={cy} r={7.5} {...paint(s.spindle)} />
      <circle cx={cx} cy={cy} r={5.5} {...s.spindleCap} />
      {s.fx && <circle className="an-fx" cx={f1(cx - 1.5)} cy={f1(cy - 1.5)} r={1.4} {...paint(v("an-fx-sheen"))} />}

      {/* a kar alapja: eloxált korong jelekkel, felirat nélküli tárcsa, kartámasz */}
      {s.fx && <circle className="an-fx" cx={px} cy={py + 5} r={ARM_BASE + 2} fillOpacity={0.75} {...paint(v("an-fx-shadow"))} />}
      <circle cx={px} cy={py} r={ARM_BASE} {...s.base} />
      <circle cx={px} cy={py} r={ARM_BASE - 10} fill="none" {...paint(undefined, s.baseMark, 1)} />
      <g {...paint(undefined, s.baseMark, 1)}>
        {ticks.map(([a, b], i) => (
          <line key={i} x1={a[0]} y1={a[1]} x2={b[0]} y2={b[1]} />
        ))}
      </g>
      <circle cx={dx} cy={dy} r={16} {...s.dial} />
      <circle cx={dx} cy={dy} r={11} {...s.dialCap} />
      <line x1={dx} y1={dy - 9} x2={dx} y2={dy - 3} {...paint(undefined, s.dialMark, 1.8)} />
      <rect x={f1(rx - 8)} y={f1(ry - 5)} width={16} height={10} rx={3} {...s.rest} />
      <circle cx={rx} cy={ry} r={3} {...paint(s.restDot)} />

      <Arm s={s} reg={reg} />

      {/* futáslámpa: forgáskor világít (gomb nincs) */}
      <rect x={lx - 22} y={ly - 16} width={44} height={32} rx={6} {...s.housing} />
      <circle cx={lx} cy={ly} r={9} {...s.socket} />
      <circle ref={reg("runlamp")} data-part="runlamp" cx={lx} cy={ly} r={5.5} {...paint(v("an-lamp-off"))} />
      {s.fx && <circle className="an-fx" cx={lx - 1.5} cy={ly - 1.5} r={1.6} fillOpacity={0.5} {...paint(v("an-fx-sheen"))} />}

      {/* gravírozott fordulatszám */}
      <text
        x={W - plx - 40}
        y={H - 26}
        textAnchor="end"
        style={anFont(14, 600, s.ink, "cond", { letterSpacing: "0.08em" })}
      >
        {rpmLabel}
      </text>
    </svg>
  );
}

export const TurntableDrawing = memo(TurntableDrawingBody);
