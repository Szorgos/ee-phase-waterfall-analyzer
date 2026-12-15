import { memo } from "react";
import { reelRadii } from "@/analog/analogMath";
import type { AnalogStyle } from "@/analog/analogSettings";
import { anFont, paint, v, type DrawingProps, type PaintProps } from "./common";
import {
  arcPath,
  f1,
  nabFlangePath,
  pinchCenter,
  pt,
  REEL_LAYOUT,
  REEL_VIEW,
  reelTapePath,
  TAPE_Y,
} from "./geometry";

/**
 * Orsós magnó (Fém / Fa / Vonalas). A rajz a tulajdonos 2026-12-15-i grafikai terve alapján.
 * - Fém: Titán (világos téma) vagy Grafit (sötét téma) előlap, NAB-ezüst orsók. Fa: réz és dió (sötét előlap,
 *   diófa oldallap), pezsgőarany orsók. Vonalas: lapos, csak a téma tokenjeiből.
 * - Gomb, pozíciósáv és sebességválasztó nincs a rajzon (V0-döntés): a vezérlés a lejátszósávban van.
 * - WebKitGTK: csak az forog, aminek az alakja nem forgásszimmetrikus (a perem a kivágásokkal, a csavarok, az agy
 *   körmei, a görgők jelei). A perem kivágása `evenodd` útvonal; forgó csoportban nincs `mask` és `filter`.
 *   A fény, az árnyék és a csiszolt minta `.an-fx`: Alacsony grafikán nem rajzolódik ki.
 * Képkockánként változó részek (`data-part`): pack0/1 (a szalagtekercs sugara), rot0/1 és hub0/1 (az orsók
 * forgása), roller0/1 (a terelőgörgők forgása), pinch (a nyomógörgő helye) és pinchrot (a forgása), tape és tapehi
 * (a szalag útja), counter (számláló), speedlamp (forgáskor világít).
 */

export const REEL_VIEWBOX = `0 0 ${REEL_VIEW.W} ${REEL_VIEW.H}`;

/** A forgó csoportok (`data-part`): ezekben nem lehet `mask` és `filter` (a teszt ellenőrzi). */
export const REEL_ROTATING_PARTS = ["rot0", "rot1", "hub0", "hub1", "roller0", "roller1", "pinchrot"] as const;

interface ReelProps extends DrawingProps {
  /** „9,5” és „19 cm/s” a nyelv számformátumával */
  speedLabels: readonly [string, string];
}

/** a számláló doboza (középpont x = W/2) */
const COUNTER_Y = 58;
/** a sebességlámpák sora */
const SPEED_Y = 128;
/** a fejtakaró alja a szalag fölött, és a magassága */
const SHIELD_BOTTOM = TAPE_Y - 14;
const SHIELD_H = 40;
/** a felső panel és az alsó szalagvezető tálca határa */
const SEAM_Y = 268;
const TROUGH = { x: 56, y: 286, w: 848, h: 80 } as const;

interface ReelSkin {
  fx: boolean;
  plate: PaintProps;
  /** szálcsiszolás / erezet mintája az előlapon (Alacsony grafikán rejtett) */
  plateFx?: string;
  plateEdgeHi?: string;
  seamLo: string;
  seamHi?: string;
  trough: PaintProps;
  ink: string;
  ink2: string;
  screw: PaintProps;
  screwSlot: string;
  backFlange: PaintProps;
  flange: PaintProps;
  rim: string;
  rimHi: string;
  reelInk: string;
  hubOuter: PaintProps;
  hubAccent: PaintProps;
  hubInner: PaintProps;
  hubDark: string;
  /** az agy közepének fémpontja */
  hubDot: string;
  pack: PaintProps;
  ribbon: string;
  /** a szalag fényes széle (csak díszítés, `an-fx`) */
  ribbonHi: string;
  chrome: PaintProps;
  core: string;
  mark: string;
  cap: string;
  head: PaintProps;
  shield: PaintProps;
  shieldInk: string;
  pinch: PaintProps;
  counterBox: PaintProps;
  counterWin: PaintProps;
  counterInk: string;
  counterLabel: string;
  socket: PaintProps;
}

function reelSkin(look: AnalogStyle, idp: string): ReelSkin {
  if (look === "line") {
    const flat = paint(v("surface-2"), v("border-strong"), 1.2);
    return {
      fx: false,
      plate: paint(v("surface-1"), v("border-strong"), 1.5),
      seamLo: v("border-strong"),
      trough: paint(v("surface-0"), v("border-strong"), 1),
      ink: v("ink"),
      ink2: v("ink-muted"),
      screw: flat,
      screwSlot: v("border-strong"),
      backFlange: paint(v("surface-0"), v("border-strong"), 1),
      flange: paint(v("surface-1"), v("border-strong"), 1.6),
      rim: v("border-strong"),
      rimHi: v("border-strong"),
      reelInk: v("ink-muted"),
      hubOuter: flat,
      hubAccent: paint(v("surface-3"), v("border-strong"), 0.8),
      hubInner: paint(v("surface-1"), v("border-strong"), 1.2),
      hubDark: v("ink-muted"),
      hubDot: v("surface-3"),
      pack: paint(v("an-line-pack"), v("ink-muted"), 1.2),
      ribbon: v("ink-muted"),
      ribbonHi: v("ink-muted"),
      chrome: flat,
      core: v("surface-1"),
      mark: v("ink-muted"),
      cap: v("surface-3"),
      head: paint(v("surface-3"), v("border-strong"), 1.1),
      shield: flat,
      shieldInk: v("ink-muted"),
      pinch: paint(v("surface-2"), v("border-strong"), 1.2),
      counterBox: flat,
      counterWin: paint(v("surface-0"), v("border-strong"), 1),
      counterInk: v("ink"),
      counterLabel: v("ink-muted"),
      socket: paint(v("surface-0"), v("border-strong"), 1),
    };
  }
  const wood = look === "wood";
  const reel = wood ? "champ" : "nab";
  const chrome = paint(`url(#${idp}chrome)`, v("an-steel-core"), 1.1);
  return {
    fx: true,
    plate: paint(`url(#${idp}plate)`, wood ? v("an-cu-edge") : v("an-metal-edge"), 1.2),
    plateFx: `url(#${idp}hair)`,
    plateEdgeHi: wood ? v("an-cu-hair") : v("an-metal-seam-hi"),
    seamLo: wood ? v("an-cu-plate-lo") : v("an-metal-seam-lo"),
    seamHi: wood ? v("an-cu-edge") : v("an-metal-seam-hi"),
    trough: wood ? paint(v("an-cu-trough"), v("an-cu-edge"), 1) : paint(v("an-metal-trough"), v("an-metal-seam-lo"), 1),
    ink: wood ? v("an-cu-ink") : v("an-metal-ink"),
    ink2: wood ? v("an-cu-ink-2") : v("an-metal-ink-2"),
    screw: paint(wood ? v("an-cu-screw") : v("an-metal-screw"), v("an-steel-core"), 0.7),
    screwSlot: v("an-steel-core"),
    backFlange: paint(v(`an-${reel}-flange-3`)),
    flange: paint(`url(#${idp}flange)`, v(`an-${reel}-flange-3`), 1.6),
    rim: v(`an-${reel}-rim`),
    rimHi: v(`an-${reel}-rim-hi`),
    reelInk: v(`an-${reel}-ink`),
    hubOuter: paint(v(`an-${reel}-hub`), v("an-steel-core"), 1.5),
    hubAccent: paint(v(`an-${reel}-hub-accent`), v("an-steel-core"), 0.8),
    hubInner: paint(v(`an-${reel}-hub-inner`), v("an-steel-core"), 1.2),
    hubDark: v("an-steel-core"),
    hubDot: v(`an-${reel}-hub-accent`),
    pack: paint(`url(#${idp}tape)`, v("an-tape-edge"), 1.2),
    // a szalag színe az előlaptól függ: sötét (Grafit, réz) előlapon világosabb barna, hogy ≥ 3:1 legyen
    ribbon: wood ? v("an-cu-ribbon") : v("an-metal-ribbon"),
    ribbonHi: wood ? v("an-cu-ribbon-hi") : v("an-metal-ribbon-hi"),
    chrome,
    core: v("an-steel-core"),
    mark: v("an-steel-mark"),
    cap: v("an-steel-1"),
    head: paint(`url(#${idp}head)`, v("an-head-edge"), 1.1),
    shield: paint(`url(#${idp}shield)`, wood ? v("an-cu-shield-edge") : v("an-metal-shield-edge"), 1.2),
    shieldInk: wood ? v("an-cu-accent") : v("an-metal-ink"),
    pinch: paint(v("an-pinch"), v("an-pinch-edge"), 1.2),
    counterBox: paint(v("an-counter-bg"), v("an-counter-edge"), 1.2),
    counterWin: paint(v("an-counter-digit"), v("an-display-edge"), 1),
    counterInk: v("an-counter-ink"),
    counterLabel: v("an-counter-label"),
    // a lámpafoglalat pereme: a sötét előlapon a perem, a világoson a sötét foglalat adja a ≥ 3:1-et
    socket: paint(v("an-steel-core"), wood ? v("an-cu-screw") : v("an-steel-mark"), 1.2),
  };
}

const gstop = (offset: number, color: string, opacity = 1) => (
  <stop offset={offset} style={opacity === 1 ? { stopColor: color } : { stopColor: color, stopOpacity: opacity }} />
);

function ReelDefs({ look, idp }: { look: AnalogStyle; idp: string }) {
  if (look === "line") return null;
  const wood = look === "wood";
  const mat = wood ? "cu" : "metal";
  const reel = wood ? "champ" : "nab";
  return (
    <defs>
      <linearGradient id={`${idp}plate`} x1="0" y1="0" x2="0" y2="1">
        {gstop(0, v(`an-${mat}-plate-hi`))}
        {gstop(0.22, v(`an-${mat}-plate`))}
        {gstop(0.72, v(`an-${mat}-plate-mid`))}
        {gstop(1, v(`an-${mat}-plate-lo`))}
      </linearGradient>
      {/* szálcsiszolás: vízszintes hajszálvonalak (Alacsony grafikán átlátszó) */}
      <pattern id={`${idp}hair`} width="8" height="2" patternUnits="userSpaceOnUse">
        <rect width="8" height="1" {...paint(v(`an-${mat}-hair`))} />
        <rect y="1" width="8" height="1" {...paint(v(`an-${mat}-hair-dark`))} />
      </pattern>
      {wood && (
        <>
          {/* a teljes szélességre mért átmenet, hogy a két oldalsáv ugyanúgy nézzen ki, mint a teljes lap végei */}
          <linearGradient id={`${idp}walnut`} gradientUnits="userSpaceOnUse" x1="8" y1="0" x2={REEL_VIEW.W - 8} y2="0">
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
      {/* a perem színe a középponttól a szél felé (forgásszimmetrikus, ezért forgás közben sem vándorol a fény) */}
      <radialGradient id={`${idp}flange`} cx=".5" cy=".5" r=".5">
        {gstop(0, v(`an-${reel}-flange-1`))}
        {gstop(0.45, v(`an-${reel}-flange-1`))}
        {gstop(0.8, v(`an-${reel}-flange-2`))}
        {gstop(0.97, v(`an-${reel}-flange-2`))}
        {gstop(1, v(`an-${reel}-flange-3`))}
      </radialGradient>
      {/* a szalagtekercs: a tekercs sugarával együtt méreteződik */}
      <radialGradient id={`${idp}tape`} cx=".5" cy=".5" r=".5">
        {gstop(0.4, v("an-tape-1"))}
        {gstop(0.68, v("an-tape-2"))}
        {gstop(0.86, v("an-tape-3"))}
        {gstop(0.96, v("an-tape-4"))}
        {gstop(1, v("an-tape-5"))}
      </radialGradient>
      <radialGradient id={`${idp}rshadow`} cx=".5" cy=".5" r=".5">
        {gstop(0.76, v("an-fx-shadow"))}
        {gstop(0.92, v("an-fx-shadow"), 0.4)}
        {gstop(1, v("an-fx-shadow"), 0)}
      </radialGradient>
      <linearGradient id={`${idp}chrome`} x1="0" y1="0" x2="1" y2="1">
        {gstop(0, v("an-steel-1"))}
        {gstop(0.5, v("an-steel-2"))}
        {gstop(1, v("an-steel-3"))}
      </linearGradient>
      <linearGradient id={`${idp}head`} x1="0" y1="0" x2="1" y2="0">
        {gstop(0, v("an-head-1"))}
        {gstop(0.35, v("an-head-2"))}
        {gstop(0.52, v("an-head-3"))}
        {gstop(0.75, v("an-head-4"))}
        {gstop(1, v("an-head-5"))}
      </linearGradient>
      <linearGradient id={`${idp}shield`} x1="0" y1="0" x2="0" y2="1">
        {gstop(0, v(`an-${mat}-shield-1`))}
        {gstop(0.48, v(`an-${mat}-shield-2`))}
        {gstop(1, v(`an-${mat}-shield-3`))}
      </linearGradient>
    </defs>
  );
}

/**
 * A diófa oldallapok (G6): csak a két látható sáv, nem a teljes lap az előlap mögött. A teljes méretű
 * színátmenet és erezet a forgó orsók minden újrarajzolt területébe belelógott, és a Fa stílus a WebKitGTK
 * szoftveres rajzolásában ettől volt 30 %-kal drágább. A sáv 14 egységgel benyúlik az előlap alá, így a
 * belső lekerekítése nem látszik.
 */
export function WoodSides({ W, H, px, idp }: { W: number; H: number; px: number; idp: string }) {
  const sw = px - 8 + 14;
  return (
    <g>
      {[8, W - 8 - sw].map((x) => (
        <g key={x}>
          <rect x={x} y={8} width={sw} height={H - 16} rx={10} {...paint(`url(#${idp}walnut)`)} />
          <rect className="an-fx" x={x} y={8} width={sw} height={H - 16} rx={10} fill={`url(#${idp}grain)`} />
        </g>
      ))}
    </g>
  );
}

/** Süllyesztett hatlapfejű csavar. */
function HexScrew({ x, y, s }: { x: number; y: number; s: ReelSkin }) {
  const hex = [0, 60, 120, 180, 240, 300].map((a) => pt(x, y, 2.6, a - 90).join(",")).join(" ");
  return (
    <g>
      {s.fx && <circle className="an-fx" cx={x} cy={y} r={5.8} {...paint(v("an-fx-shadow"))} />}
      <circle cx={x} cy={y} r={4.6} {...s.screw} />
      <polygon points={hex} {...paint(s.screwSlot)} />
    </g>
  );
}

/** Egy orsó hátsó része: árnyék, hátsó perem, szalagtekercs (a szalag ez és az első perem között fut). */
function ReelBack({ i, s, idp, reg }: { i: 0 | 1; s: ReelSkin; idp: string; reg: DrawingProps["reg"] }) {
  const [x, y] = REEL_LAYOUT.C[i];
  const R = REEL_LAYOUT.FLANGE;
  const initR = i === 0 ? reelRadii(null).r1 : reelRadii(null).r2;
  return (
    <g>
      {s.fx && <circle className="an-fx" cx={x} cy={y + 10} r={R + 14} fill={`url(#${idp}rshadow)`} />}
      <circle cx={x} cy={y} r={R} fillOpacity={s.fx ? 0.55 : 1} {...s.backFlange} />
      <circle ref={reg(`pack${i}`)} data-part={`pack${i}`} cx={x} cy={y} r={f1(initR)} {...s.pack} />
    </g>
  );
}

/** Egy orsó első része: a forgó perem a kivágásokkal, a peremgyűrűk, a NAB-agy. */
function ReelFront({ i, s, reg }: { i: 0 | 1; s: ReelSkin; reg: DrawingProps["reg"] }) {
  const [x, y] = REEL_LAYOUT.C[i];
  const { FLANGE: R, HUB } = REEL_LAYOUT;
  return (
    <g>
      {/* forgó perem: a kivágások evenodd lyukak (nincs maszk); rajta a csavarok és a gravírozás */}
      <g ref={reg(`rot${i}`)} data-part={`rot${i}`}>
        <path d={nabFlangePath(x, y)} fillRule="evenodd" {...s.flange} />
        {[-30, 90, 210].map((a) => {
          const [sx, sy] = pt(x, y, 45, a);
          return (
            <g key={a}>
              <circle cx={sx} cy={sy} r={4.1} {...paint(s.hubDark)} />
              <circle cx={sx} cy={sy} r={3.3} {...paint(s.rim)} />
              <line x1={f1(sx - 2.1)} y1={sy} x2={f1(sx + 2.1)} y2={sy} {...paint(undefined, s.hubDark, 1)} />
            </g>
          );
        })}
        <text
          x={x}
          y={y - 131}
          textAnchor="middle"
          style={anFont(9, 700, s.reelInk, "cond", { letterSpacing: "0.3em" })}
        >
          AQULIFY
        </text>
      </g>

      {/* álló peremgyűrűk és fények (forgásszimmetrikusak, nem kell forgatni) */}
      <circle cx={x} cy={y} r={R - 7} fill="none" strokeOpacity={0.3} {...paint(undefined, s.rimHi, 0.8)} />
      <circle cx={x} cy={y} r={R - 3} fill="none" strokeOpacity={0.5} {...paint(undefined, s.rimHi, 1.2)} />
      <circle cx={x} cy={y} r={R} fill="none" {...paint(undefined, s.rim, 1.2)} />
      {s.fx && (
        <g className="an-fx">
          <circle cx={x} cy={y} r={R + 1.2} fill="none" {...paint(undefined, v("an-fx-shadow"), 1.2)} />
          <path d={arcPath(x, y, R - 1.5, 200, 250)} fill="none" strokeLinecap="round" {...paint(undefined, v("an-fx-sheen"), 2)} />
          <path d={arcPath(x, y, R - 1.5, 20, 60)} fill="none" strokeLinecap="round" {...paint(undefined, v("an-fx-sheen-dark"), 2)} />
        </g>
      )}

      {/* NAB-agy: a korong áll, a körmök és a belső agy forognak */}
      <circle cx={x} cy={y} r={HUB} {...s.hubOuter} />
      {s.fx && <circle className="an-fx" cx={x} cy={y} r={HUB - 5} fill="none" strokeOpacity={0.3} {...paint(undefined, v("an-fx-sheen"), 1)} />}
      <g ref={reg(`hub${i}`)} data-part={`hub${i}`}>
        {[0, 120, 240].map((a) => (
          <rect key={a} x={x - 4.5} y={y - 34} width={9} height={13} rx={2} transform={`rotate(${a} ${x} ${y})`} {...s.hubAccent} />
        ))}
        <circle cx={x} cy={y} r={22} {...s.hubInner} />
        <circle cx={x} cy={y} r={7.5} {...paint(s.hubDark)} />
        <circle cx={x} cy={y} r={4.2} {...paint(s.hubDot)} />
        {[30, 150, 270].map((a) => {
          const [lx, ly] = pt(x, y, 11, a);
          return <line key={a} x1={x} y1={y} x2={lx} y2={ly} strokeLinecap="round" {...paint(undefined, s.hubDark, 2.4)} />;
        })}
      </g>
    </g>
  );
}

function ReelDrawingBody({ look, idp, reg, t, speedLabels }: ReelProps) {
  const s = reelSkin(look, idp);
  const wood = look === "wood";
  const { W, H } = REEL_VIEW;
  const { ROLLER, ROLLER_R, GUIDE, GUIDE_R, CAPSTAN, CAPSTAN_R, PINCH_R, HEAD_X, HEAD_START_X } = REEL_LAYOUT;
  // a fa változatnál a diófa oldallapok közé kerül a réz előlap
  const px = wood ? 40 : 8;
  const pw = W - 2 * px;
  const prx = wood ? 4 : 14;
  const screwIn = px + 14;
  const { r1, r2 } = reelRadii(null);
  const tapeD = reelTapePath(r1, r2);
  const [pinchX, pinchY] = pinchCenter(0);
  const shieldW = 2 * (480 - HEAD_START_X);
  const shieldY = SHIELD_BOTTOM - SHIELD_H;
  const cw = W / 2;
  return (
    <svg viewBox={REEL_VIEWBOX} className="w-full h-full block" preserveAspectRatio="xMidYMid meet" aria-hidden="true" focusable="false">
      <ReelDefs look={look} idp={idp} />

      {/* előlap (Fa: diófa oldallapok és réz előlap) */}
      {wood && <WoodSides W={W} H={H} px={px} idp={idp} />}
      <rect x={px} y={8} width={pw} height={H - 16} rx={prx} {...s.plate} />
      {s.plateFx && <rect className="an-fx" x={px} y={8} width={pw} height={H - 16} rx={prx} fill={s.plateFx} />}
      {s.plateEdgeHi && (
        <rect x={px + 1.5} y={9.5} width={pw - 3} height={H - 19} rx={prx} fill="none" {...paint(undefined, s.plateEdgeHi, 1)} />
      )}

      {/* panelvarrat és a szalagvezető tálca */}
      <line x1={px + 20} y1={SEAM_Y} x2={px + pw - 20} y2={SEAM_Y} {...paint(undefined, s.seamLo, 1)} />
      {s.seamHi && <line x1={px + 20} y1={SEAM_Y + 1} x2={px + pw - 20} y2={SEAM_Y + 1} {...paint(undefined, s.seamHi, 1)} />}
      <rect x={TROUGH.x} y={TROUGH.y} width={TROUGH.w} height={TROUGH.h} rx={12} {...s.trough} />

      <HexScrew x={screwIn} y={22} s={s} />
      <HexScrew x={W - screwIn} y={22} s={s} />
      <HexScrew x={screwIn} y={H - 22} s={s} />
      <HexScrew x={W - screwIn} y={H - 22} s={s} />

      {/* számláló: a valódi pozíció (formatClock: pozíció nélkül „–:––”, órás hossznál „1:02:03”) */}
      <g>
        <rect x={cw - 76} y={COUNTER_Y - 22} width={152} height={68} rx={7} {...s.counterBox} />
        <text
          x={cw}
          y={COUNTER_Y - 7}
          textAnchor="middle"
          style={anFont(11, 600, s.counterLabel, "cond", { letterSpacing: "0.24em", textTransform: "uppercase" })}
        >
          {t("analog.time")}
        </text>
        <rect x={cw - 60} y={COUNTER_Y} width={120} height={36} rx={3} {...s.counterWin} />
        {s.fx && (
          <g className="an-fx">
            <rect x={cw - 59} y={COUNTER_Y + 1} width={118} height={9} {...paint(v("an-fx-shadow"))} />
            <rect x={cw - 59} y={COUNTER_Y + 26} width={118} height={9} {...paint(v("an-fx-shadow"))} />
          </g>
        )}
        <text
          ref={reg("counter")}
          data-part="counter"
          x={cw}
          y={COUNTER_Y + 26}
          textAnchor="middle"
          style={anFont(23, 600, s.counterInk, "mono", { letterSpacing: "0.06em" })}
        >
          –:––
        </text>
      </g>

      {/* szalagsebesség: a 19 cm/s lámpája forgáskor világít */}
      <g style={anFont(14, 600, s.ink2, "cond", { letterSpacing: "0.06em" })}>
        <circle cx={cw - 58} cy={SPEED_Y - 5} r={5.6} {...s.socket} />
        <circle cx={cw - 58} cy={SPEED_Y - 5} r={3.8} {...paint(v("an-lamp-off"))} />
        <text x={cw - 48} y={SPEED_Y}>
          {speedLabels[0]}
        </text>
        <circle cx={cw + 2} cy={SPEED_Y - 5} r={5.6} {...s.socket} />
        <circle ref={reg("speedlamp")} data-part="speedlamp" cx={cw + 2} cy={SPEED_Y - 5} r={3.8} {...paint(v("an-lamp-off"))} />
        <text x={cw + 12} y={SPEED_Y}>
          {speedLabels[1]}
        </text>
      </g>

      {/* orsók hátsó része és a szalagtekercsek; a szalag ezek és az első perem között fut */}
      <ReelBack i={0} s={s} idp={idp} reg={reg} />
      <ReelBack i={1} s={s} idp={idp} reg={reg} />
      <path
        ref={reg("tape")}
        data-part="tape"
        d={tapeD}
        fill="none"
        strokeLinejoin="round"
        strokeLinecap="round"
        {...paint(undefined, s.ribbon, s.fx ? 4.4 : 2.5)}
      />
      {s.fx && (
        <path
          ref={reg("tapehi")}
          data-part="tapehi"
          className="an-fx"
          d={tapeD}
          fill="none"
          strokeOpacity={0.62}
          strokeLinejoin="round"
          strokeLinecap="round"
          {...paint(undefined, s.ribbonHi, 1)}
        />
      )}
      <ReelFront i={0} s={s} reg={reg} />
      <ReelFront i={1} s={s} reg={reg} />

      {/* terelőgörgők (a szalag alattuk fut; a jelük forog) és vezetőcsapok */}
      {ROLLER.map(([x, y], i) => (
        <g key={`r${x}`}>
          {s.fx && <circle className="an-fx" cx={x} cy={y + 3} r={ROLLER_R + 1} {...paint(v("an-fx-shadow"))} />}
          <circle cx={x} cy={y} r={ROLLER_R} {...s.chrome} />
          <g ref={reg(`roller${i}`)} data-part={`roller${i}`}>
            <circle cx={x} cy={y} r={13} {...paint(s.core)} />
            <line x1={x - 11} y1={y} x2={x + 11} y2={y} {...paint(undefined, s.mark, 1.4)} />
            <line x1={x} y1={y - 11} x2={x} y2={y + 11} {...paint(undefined, s.mark, 1.4)} />
          </g>
          <circle cx={x} cy={y} r={4.5} {...paint(s.cap)} />
        </g>
      ))}
      {GUIDE.map(([x, y]) => (
        <g key={`g${x}`}>
          {s.fx && <circle className="an-fx" cx={x} cy={y + 2} r={GUIDE_R + 1} {...paint(v("an-fx-shadow"))} />}
          <circle cx={x} cy={y} r={GUIDE_R} {...s.chrome} />
          <circle cx={x} cy={y} r={3.2} {...paint(s.core)} />
        </g>
      ))}

      {/* fejek (törlő, felvevő, lejátszó) a szalagon, fölöttük a fejtakaró */}
      {HEAD_X.map((hx) => (
        <g key={hx}>
          <path d={`M${hx - 18} ${TAPE_Y - 25}H${hx + 18}L${hx + 14} ${TAPE_Y - 4.5}Q${hx} ${TAPE_Y + 2.5} ${hx - 14} ${TAPE_Y - 4.5}Z`} {...s.head} />
          <line x1={hx} y1={TAPE_Y - 16} x2={hx} y2={TAPE_Y - 2} {...paint(undefined, s.core, 1.1)} />
        </g>
      ))}
      <rect x={HEAD_START_X} y={shieldY} width={shieldW} height={SHIELD_H} rx={6} {...s.shield} />
      {s.fx && (
        <line
          className="an-fx"
          x1={HEAD_START_X + 6}
          y1={shieldY + 1.5}
          x2={HEAD_START_X + shieldW - 6}
          y2={shieldY + 1.5}
          strokeOpacity={0.5}
          {...paint(undefined, v("an-fx-sheen"), 1)}
        />
      )}
      {[HEAD_START_X + 20, HEAD_START_X + shieldW - 20].map((sx, k) => (
        <g key={sx}>
          <circle cx={sx} cy={shieldY + SHIELD_H / 2} r={4.8} {...paint(s.core)} />
          <circle cx={sx} cy={shieldY + SHIELD_H / 2} r={3.8} {...s.screw} />
          <line
            x1={sx - 2.4}
            y1={shieldY + SHIELD_H / 2 - (k ? 1 : -1)}
            x2={sx + 2.4}
            y2={shieldY + SHIELD_H / 2 + (k ? 1 : -1)}
            {...paint(undefined, s.screwSlot, 1)}
          />
        </g>
      ))}
      <text
        x={cw}
        y={shieldY + SHIELD_H / 2 + 5}
        textAnchor="middle"
        style={anFont(14, 700, s.shieldInk, "cond", { letterSpacing: "0.3em" })}
      >
        AQULIFY
      </text>

      {/* hajtótengely és nyomógörgő: lejátszáskor a tengelyhez szorul (a szalag köztük fut), szünetben elválik */}
      <circle cx={CAPSTAN[0]} cy={CAPSTAN[1]} r={CAPSTAN_R} {...s.chrome} />
      <circle cx={CAPSTAN[0]} cy={CAPSTAN[1]} r={2.6} {...paint(s.core)} />
      <g ref={reg("pinch")} data-part="pinch" transform={`translate(${pinchX} ${pinchY})`}>
        {s.fx && <circle className="an-fx" cy={2} r={PINCH_R + 1} {...paint(v("an-fx-shadow"))} />}
        <circle r={PINCH_R} {...s.pinch} />
        <g ref={reg("pinchrot")} data-part="pinchrot" transform="rotate(0)">
          <circle r={8.5} {...s.chrome} />
          <line x1={-6} y1={0} x2={6} y2={0} {...paint(undefined, s.core, 1.2)} />
        </g>
        <circle r={3} {...paint(s.core)} />
      </g>
    </svg>
  );
}

export const ReelDrawing = memo(ReelDrawingBody);
