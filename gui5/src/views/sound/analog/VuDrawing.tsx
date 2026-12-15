import { memo, type CSSProperties } from "react";
import { DEFAULT_VU_REF_DBFS, formatVuRef, needleAngleDeg, vuToFraction } from "@/analog/analogMath";
import type { AnalogStyle } from "@/analog/analogSettings";
import { font, paint, v, type DrawingProps, type PaintProps } from "./common";
import { arcPath, f1, pt, VU_LAYOUT, vuLayout, vuPivot } from "./geometry";

/**
 * Két VU-mérő (Bal, Jobb):
 * - Tömör kártya (`card`, V3 alapértelmezett): két szimmetrikus műszer egyetlen tömör kártyán, kizárólag a 18 témára
 *   ellenőrzött `--vu-*` tokenekből (sötét/világos nem keveredik), 0–100% belső ívvel, elkeskenyedő tűvel és a
 *   forgáspont alá helyezett `0 VU = … dBFS` felirattal (a tű soha nem keresztezi). Változatlan.
 * - Fém (`metal`), Fa (`wood`), Vonalas (`line`), G3: a rajz a tulajdonos 2026-12-15-i grafikai terve alapján.
 *   Mérőnként külön SVG egy konténerrácsban (`.aq-vu-host` / `.aq-vu-grid`, analog.css): keskeny, álló helyen
 *   egymás alatt, széles helyen egymás mellett. Fém: izzófényes borostyán számlap, Titán (világos téma) vagy Grafit
 *   (sötét téma) keret; Fa: borostyán számlap, dió keret; Vonalas: lapos, csak a téma tokenjeiből.
 *   A koordináták a Tömör kártyáéval közösek (`vuLayout`, `vuPivot`), így az `applyFrame` tűforgatása változatlan.
 * Skála: −20…+3 VU, a kitérés a feszültséggel arányos; 0 VU = a választott referencia (−18 / −14 / −12 dBFS RMS,
 * alap −14). A skálajelek helye a `vuToFraction` → `needleAngleDeg` láncból jön, ugyanabból, ami a tűt forgatja.
 * Képkockánként változó részek (`data-part`): needle0/1 (tűszög), lamp0/1 (csúcsfény), peaklabel0/1 (Tömör kártyán).
 */

/** a Tömör kártya: hátlap nélkül a mérőkhöz szabva */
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

/* ---------- Fém / Fa / Vonalas (G3) ---------- */

/**
 * A grafikai terv mérője 360 egység széles; a miénk (VU_CLASSIC_LAYOUT) 480, ezért a terv méretei K-szorosak.
 * A kis feliratok (csúcs, csatorna, referencia, százalék) a tervnél nagyobbak, hogy telefonon is olvashatók legyenek.
 */
const K = 480 / 360;
/** a keret vastagsága a mérőablak körül (SVG-egység) */
export const VU_FRAME_PAD = 24;
/** a 0–100 % belső ív sugara (a terv 132-es íve) */
const SUB_R = Math.round(132 * K);
/** a forgáspont-takaró sáv magassága az ablak alján; a tű e fölött látszik, a „0 VU = …” felirat ezen van */
export const VU_FOOT_H = 30;
/** a forgáspont fölötti kupola sugara a sáv tetején */
const SHROUD_R = 34;
/** a tű hossza a forgásponttól és a színes hegy hossza */
const NEEDLE_LEN = Math.round(165 * K);
const NEEDLE_TIP = Math.round(21 * K);
/** csúcslámpa: a sor a mérőablak tetejétől, a lámpa közepe a jobb széltől, a foglalat és a lámpa sugara */
const PEAK_ROW_Y = 34;
export const PEAK_LAMP_INSET = 30;
const PEAK_SOCKET_R = 10;
const PEAK_LAMP_R = 6.5;
/**
 * a „Csúcs” felirat jobb széle ennyivel van a foglalattól balra; betűmérete (SVG-egység) a skálaszámokéval azonos
 * (a terv és a Tömör kártya aránya: a felirat nem nagyobb a skálaszámnál)
 */
export const PEAK_LABEL_GAP = 8;
export const VU_SCALE_NUM_SIZE = 20;
export const PEAK_LABEL_SIZE = VU_SCALE_NUM_SIZE;

/** Egy mérő SVG-nézete (a keretével együtt); a koordináták a két mérőnek közösek, ezért a tű forgatása is közös. */
export function vuMeterViewBox(i: 0 | 1, look: AnalogStyle): string {
  const { W, H, TOP, CX } = vuLayout(look);
  return `${CX[i] - W / 2 - VU_FRAME_PAD} ${TOP - VU_FRAME_PAD} ${W + 2 * VU_FRAME_PAD} ${H + 2 * VU_FRAME_PAD}`;
}

/** A csúcslámpa színe képkockánként (AnalogStage.applyFrame): Fém és Fa borostyán műszeren, Vonalas a témából. */
export function vuLampColors(look: AnalogStyle): { on: string; off: string } {
  return look === "line"
    ? { on: v("danger"), off: v("an-lamp-off") }
    : { on: v("an-amber-peak-on"), off: v("an-amber-peak-off") };
}

/** Szövegstílus az Analóg nézet saját betűivel (G1): keskeny skálaszám, gépírásos felirat. */
function anFont(size: number, weight: number, fill: string, fam: "cond" | "mono" | "ui", extra?: CSSProperties): CSSProperties {
  const family = fam === "cond" ? v("an-font-cond") : fam === "mono" ? v("an-font-mono") : v("font-ui");
  return { fontFamily: family, fontSize: size, fontWeight: weight, fill, ...extra };
}

/** Skála felirata előjel nélkül (a terv szerint), az előjelet a skála két végén a − és a + mutatja. */
const scaleLabel = (vu: number): string => String(Math.abs(vu));

interface VuSkin {
  /** a keret (Titán/Grafit, dió vagy lapos) */
  bezel: PaintProps;
  /** díszítő minta a kereten (csiszolás, erezet); Alacsony grafikán rejtett */
  bezelFx?: string;
  /** a számlap körüli sötét foglalat (a Vonalasnál nincs) */
  frame?: PaintProps;
  /** vékony réz szegély a foglalaton belül (Fa) */
  lip?: string;
  face: PaintProps;
  ink: string;
  ink2: string;
  red: string;
  /** a 0…+3 VU számai; a Vonalason a téma --danger-e nem minden témán olvasható szövegként, ott a jel piros, a szám --ink */
  redText: string;
  needle: string;
  tip: string;
  foot: PaintProps;
  footInk: string;
  socket: PaintProps;
  /** izzófény, tűárnyék, üveg (csak a borostyán számlapon) */
  glow: boolean;
}

function vuSkin(look: AnalogStyle, idp: string, i: 0 | 1): VuSkin {
  if (look === "line") {
    return {
      bezel: paint(v("surface-2"), v("border-strong"), 1.5),
      face: paint(v("surface-1"), v("border-strong"), 1.5),
      ink: v("ink"),
      ink2: v("ink-muted"),
      red: v("danger"),
      redText: v("ink"),
      needle: v("accent-text"),
      tip: v("accent-text"),
      foot: paint(v("surface-2"), v("border-strong"), 1.2),
      footInk: v("ink-muted"),
      socket: paint(v("surface-2"), v("border-strong"), 1.2),
      glow: false,
    };
  }
  const wood = look === "wood";
  return {
    bezel: paint(`url(#${idp}bezel${i})`, wood ? v("an-cu-edge") : v("an-metal-edge"), 1.5),
    bezelFx: `url(#${idp}bezelfx${i})`,
    frame: wood ? paint(v("an-cu-frame"), v("an-cu-frame-edge"), 1.5) : paint(v("an-metal-frame"), v("an-metal-frame-edge"), 1.5),
    lip: wood ? v("an-cu-accent") : undefined,
    face: paint(`url(#${idp}face${i})`),
    ink: v("an-amber-ink"),
    ink2: v("an-amber-ink-2"),
    red: v("an-amber-red"),
    redText: v("an-amber-red"),
    needle: v("an-amber-needle"),
    tip: v("an-amber-needle-tip"),
    foot: paint(v("an-amber-pivot")),
    footInk: v("an-amber-pivot-ink"),
    socket: paint(v("an-amber-socket")),
    glow: true,
  };
}

const gstop = (offset: number, color: string, opacity = 1) => (
  <stop offset={offset} style={opacity === 1 ? { stopColor: color } : { stopColor: color, stopOpacity: opacity }} />
);

/** Egy mérő színátmenetei és mintái (az azonosítók mérőnként egyediek, mert a két SVG egy dokumentumban van). */
function ClassicDefs({ look, idp, i }: { look: AnalogStyle; idp: string; i: 0 | 1 }) {
  if (look === "line") return null;
  const wood = look === "wood";
  return (
    <defs>
      {wood ? (
        <>
          <linearGradient id={`${idp}bezel${i}`} x1="0" y1="0" x2="0" y2="1">
            {gstop(0, v("an-walnut-1"))}
            {gstop(0.24, v("an-walnut-2"))}
            {gstop(0.78, v("an-walnut-3"))}
            {gstop(1, v("an-walnut-4"))}
          </linearGradient>
          {/* dióerezet: függőleges sávok (a terv mintája), Alacsony grafikán átlátszó */}
          <pattern id={`${idp}bezelfx${i}`} width="11" height="12" patternUnits="userSpaceOnUse">
            <rect width="3" height="12" {...paint(v("an-walnut-grain-dark"))} />
            <rect x="6" width="5" height="12" {...paint(v("an-walnut-grain-light"))} />
          </pattern>
        </>
      ) : (
        <>
          <linearGradient id={`${idp}bezel${i}`} x1="0" y1="0" x2="0" y2="1">
            {gstop(0, v("an-metal-plate-hi"))}
            {gstop(0.22, v("an-metal-plate"))}
            {gstop(0.72, v("an-metal-plate-mid"))}
            {gstop(1, v("an-metal-plate-lo"))}
          </linearGradient>
          {/* szálcsiszolás: vízszintes hajszálvonalak, Alacsony grafikán átlátszó */}
          <pattern id={`${idp}bezelfx${i}`} width="8" height="2" patternUnits="userSpaceOnUse">
            <rect width="8" height="1" {...paint(v("an-metal-hair"))} />
            <rect y="1" width="8" height="1" {...paint(v("an-metal-hair-dark"))} />
          </pattern>
        </>
      )}
      {/* izzófényes borostyán számlap: fent a legvilágosabb, a széle felé sötétedik */}
      <radialGradient id={`${idp}face${i}`} cx="50%" cy="14%" r="90%">
        {gstop(0, v("an-amber-face-1"))}
        {gstop(0.62, v("an-amber-face-2"))}
        {gstop(1, v("an-amber-edge"))}
      </radialGradient>
      {/* a két izzó szórt fénye a számlap tetején */}
      <radialGradient id={`${idp}glow${i}`} cx="50%" cy="0%" r="55%">
        {gstop(0, v("an-fx-sheen"), 0.6)}
        {gstop(1, v("an-fx-sheen"), 0)}
      </radialGradient>
      {/* süllyesztett keret árnyéka fent és lent */}
      <linearGradient id={`${idp}recess${i}`} x1="0" y1="0" x2="0" y2="1">
        {gstop(0, v("an-fx-shadow"), 1)}
        {gstop(0.14, v("an-fx-shadow"), 0.22)}
        {gstop(0.86, v("an-fx-shadow"), 0.08)}
        {gstop(1, v("an-fx-shadow"), 0.9)}
      </linearGradient>
      {/* üvegtükröződés átlósan */}
      <linearGradient id={`${idp}glass${i}`} x1="0" y1="0" x2="1" y2="1">
        {gstop(0, v("an-fx-glass"), 1)}
        {gstop(0.28, v("an-fx-glass"), 0.3)}
        {gstop(0.46, v("an-fx-glass"), 0)}
        {gstop(0.82, v("an-fx-glass"), 0)}
        {gstop(1, v("an-fx-glass"), 0.5)}
      </linearGradient>
    </defs>
  );
}

/** Egy klasszikus (Fém / Fa / Vonalas) mérő a saját SVG-jében. */
function ClassicMeter({ i, look, idp, reg, t, refLabel }: DrawingProps & { i: 0 | 1; refLabel: string }) {
  const { W, H, TOP, R, CX } = vuLayout(look);
  const cx = CX[i];
  const x0 = cx - W / 2;
  const [pvx, pvy] = vuPivot(i, look);
  const s = vuSkin(look, idp, i);
  const redFrom = vuToFraction(0);
  const footY = TOP + H - VU_FOOT_H;
  const lampX = x0 + W - PEAK_LAMP_INSET;
  const lampY = TOP + PEAK_ROW_Y;
  const P = VU_FRAME_PAD;
  return (
    <svg
      viewBox={vuMeterViewBox(i, look)}
      className="block w-full h-full min-w-0 min-h-0"
      preserveAspectRatio="xMidYMid meet"
      aria-hidden="true"
      focusable="false"
      data-meter={i}
    >
      <ClassicDefs look={look} idp={idp} i={i} />
      <clipPath id={`${idp}win${i}`}>
        <rect x={x0} y={TOP} width={W} height={H} rx={7} />
      </clipPath>

      {/* Keret: Titán/Grafit, dió vagy lapos; rajta a csiszolás / erezet */}
      <rect x={x0 - P + 1} y={TOP - P + 1} width={W + 2 * P - 2} height={H + 2 * P - 2} rx={16} {...s.bezel} />
      {s.bezelFx && (
        <rect
          className="an-fx"
          x={x0 - P + 1}
          y={TOP - P + 1}
          width={W + 2 * P - 2}
          height={H + 2 * P - 2}
          rx={16}
          fill={s.bezelFx}
        />
      )}
      {s.frame && <rect x={x0 - 8} y={TOP - 8} width={W + 16} height={H + 16} rx={11} {...s.frame} />}
      {s.lip && (
        <rect x={x0 - 2.5} y={TOP - 2.5} width={W + 5} height={H + 5} rx={8.5} fill="none" {...paint(undefined, s.lip, 1)} />
      )}

      {/* Számlap */}
      <rect x={x0} y={TOP} width={W} height={H} rx={7} {...s.face} />

      <g clipPath={`url(#${idp}win${i})`}>
        {s.glow && (
          <g className="an-fx">
            <ellipse cx={cx - 70 * K} cy={TOP + 4} rx={95 * K} ry={42 * K} fill={`url(#${idp}glow${i})`} />
            <ellipse cx={cx + 70 * K} cy={TOP + 4} rx={95 * K} ry={42 * K} fill={`url(#${idp}glow${i})`} />
          </g>
        )}

        {/* −20…0 VU fő ív és a 0…+3 VU piros ív (magas átlagszint, nem torzítás) */}
        <path d={arcPath(pvx, pvy, R, scaleAngle(0), scaleAngle(redFrom))} fill="none" {...paint(undefined, s.ink, 2.4)} />
        <path d={arcPath(pvx, pvy, R, scaleAngle(redFrom), scaleAngle(1))} fill="none" {...paint(undefined, s.red, 5.6)} />

        {/* 0–100 % belső ív (feszültségarányos: 100 % = 0 VU) */}
        <path d={arcPath(pvx, pvy, SUB_R, scaleAngle(0), scaleAngle(redFrom))} fill="none" {...paint(undefined, s.ink2, 1.3)} />

        {MINOR.map((vu) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R, a);
          const [bx, by] = pt(pvx, pvy, R + 9, a);
          return <line key={vu} x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, vu > 0 ? s.red : s.ink, 1.6)} />;
        })}

        {MAJOR.map(([vu]) => {
          const a = scaleAngle(vuToFraction(vu));
          const [ax, ay] = pt(pvx, pvy, R - 1.5, a);
          const [bx, by] = pt(pvx, pvy, R + 15, a);
          const [tx, ty] = pt(pvx, pvy, R + 31, a);
          const col = vu > 0 ? s.red : s.ink;
          const txt = vu > 0 ? s.redText : s.ink;
          const zero = vu === 0;
          return (
            <g key={vu}>
              <line data-vu={vu} x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, col, zero ? 3.2 : 2.2)} />
              <text x={tx} y={f1(ty + 7)} textAnchor="middle" style={anFont(zero ? VU_SCALE_NUM_SIZE + 3 : VU_SCALE_NUM_SIZE, 700, txt, "cond")}>
                {scaleLabel(vu)}
              </text>
            </g>
          );
        })}

        {/* előjelek a skála két végén, a szélső számok fölött (a terv szerint) */}
        {(() => {
          const [mx, my] = pt(pvx, pvy, R + 31, scaleAngle(0));
          const [px, py] = pt(pvx, pvy, R + 31, scaleAngle(1));
          return (
            <>
              <text x={f1(mx - 6)} y={f1(my - 17)} textAnchor="middle" style={anFont(22, 700, s.ink, "cond")}>
                −
              </text>
              <text x={f1(px + 6)} y={f1(py - 17)} textAnchor="middle" style={anFont(22, 700, s.redText, "cond")}>
                +
              </text>
            </>
          );
        })()}

        {VU_PCT.map((pct) => {
          const a = scaleAngle(redFrom * (pct / 100));
          const [ax, ay] = pt(pvx, pvy, SUB_R, a);
          const [bx, by] = pt(pvx, pvy, SUB_R - 7, a);
          const [tx, ty] = pt(pvx, pvy, SUB_R - 18, a);
          return (
            <g key={pct}>
              <line x1={ax} y1={ay} x2={bx} y2={by} {...paint(undefined, s.ink2, 1.3)} />
              <text x={tx} y={f1(ty + 4)} textAnchor="middle" style={anFont(12, 600, s.ink2, "mono")}>
                {pct === 100 ? "100%" : String(pct)}
              </text>
            </g>
          );
        })}

        <text x={cx} y={TOP + 176} textAnchor="middle" style={anFont(31, 700, s.ink, "ui", { letterSpacing: "0.15em" })}>
          VU
        </text>
        <text
          data-part={`chlabel${i}`}
          x={cx}
          y={TOP + 196}
          textAnchor="middle"
          style={anFont(14, 600, s.ink2, "mono", { letterSpacing: "0.14em", textTransform: "uppercase" })}
        >
          {t(i === 0 ? "analog.left" : "analog.right")}
        </text>

        {/* Tű (képkockánként csak a csoport transform attribútuma változik); az árnyék a tűvel együtt forog */}
        <g ref={reg(`needle${i}`)} data-part={`needle${i}`} transform={`rotate(${needleAngleDeg(0)} ${pvx} ${pvy})`}>
          {s.glow && (
            <polygon
              className="an-fx"
              points={`${f1(pvx + 1.3)},${pvy} ${f1(pvx + 7.1)},${pvy} ${f1(pvx + 5.1)},${pvy - NEEDLE_LEN + 2} ${f1(pvx + 3.3)},${pvy - NEEDLE_LEN + 2}`}
              {...paint(v("an-fx-shadow-soft"))}
            />
          )}
          <polygon
            points={`${f1(pvx - 2.9)},${pvy + 8} ${f1(pvx + 2.9)},${pvy + 8} ${f1(pvx + 0.9)},${pvy - NEEDLE_LEN} ${f1(pvx - 0.9)},${pvy - NEEDLE_LEN}`}
            {...paint(s.needle)}
          />
          <polygon
            points={`${f1(pvx - 1.3)},${pvy - NEEDLE_LEN + NEEDLE_TIP} ${f1(pvx + 1.3)},${pvy - NEEDLE_LEN + NEEDLE_TIP} ${f1(pvx + 0.9)},${pvy - NEEDLE_LEN} ${f1(pvx - 0.9)},${pvy - NEEDLE_LEN}`}
            {...paint(s.tip)}
          />
        </g>

        {/* Forgáspont-takaró: sáv és kupola a tű töve fölött, rajta a nullázócsavar */}
        <rect x={x0} y={footY} width={W} height={VU_FOOT_H} {...s.foot} />
        <path d={`M${cx - SHROUD_R} ${footY}A${SHROUD_R} ${SHROUD_R} 0 0 1 ${cx + SHROUD_R} ${footY}Z`} {...s.foot} />
        <circle cx={cx} cy={footY - 13} r={11} {...paint(v("an-steel-core"), v("an-steel-3"), 1)} />
        <circle cx={cx} cy={footY - 13} r={4.5} {...paint(v("an-steel-mark"))} />
        <line x1={cx - 3.5} y1={footY - 13} x2={cx + 3.5} y2={footY - 13} {...paint(undefined, v("an-steel-core"), 1.3)} />

        {/* „0 VU = … dBFS” a forgáspont alatt, a takarósávon: a tű soha nem keresztezi */}
        <text
          data-part={`vuref${i}`}
          x={cx}
          y={TOP + H - 10}
          textAnchor="middle"
          style={anFont(14, 500, s.footInk, "mono", { letterSpacing: "0.04em" })}
        >
          {refLabel}
        </text>

        {s.glow && (
          <g className="an-fx">
            <rect x={x0} y={TOP} width={W} height={H} fill={`url(#${idp}recess${i})`} />
            <rect x={x0} y={TOP} width={W} height={H} fill={`url(#${idp}glass${i})`} />
          </g>
        )}
      </g>

      {/* Csúcslámpa a jobb felső sarokban, a skálaív fölött. A lámpa a jobb szélen áll, a felirat jobbra igazítva
          tőle balra nő, így a hosszabb fordítás is az ablakon belül marad. */}
      <circle cx={lampX} cy={lampY} r={PEAK_SOCKET_R} {...s.socket} />
      <circle
        ref={reg(`lamp${i}`)}
        data-part={`lamp${i}`}
        cx={lampX}
        cy={lampY}
        r={PEAK_LAMP_R}
        {...paint(vuLampColors(look).off)}
      />
      {s.glow && <circle className="an-fx" cx={lampX - 2} cy={lampY - 2} r={1.8} {...paint(v("an-fx-sheen"))} />}
      <text
        data-part={`peaklabel${i}`}
        x={lampX - PEAK_SOCKET_R - PEAK_LABEL_GAP}
        y={lampY + 6}
        textAnchor="end"
        style={anFont(PEAK_LABEL_SIZE, 700, s.ink2, "cond", { letterSpacing: "0.08em", textTransform: "uppercase" })}
      >
        {t("analog.peak")}
      </text>
    </svg>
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
  if (look !== "card") {
    // G3: mérőnként külön SVG; a rács a konténer arányától függően egymás alá vagy mellé teszi őket (analog.css)
    return (
      <div className="aq-vu-host" data-testid="analog-vu-pair">
        <div className="aq-vu-grid">
          <ClassicMeter i={0} {...props} refLabel={refLabel} />
          <ClassicMeter i={1} {...props} refLabel={refLabel} />
        </div>
      </div>
    );
  }
  return (
    <svg
      viewBox={VU_VIEWBOX_BARE}
      className="w-full h-full block"
      preserveAspectRatio="xMidYMid meet"
      aria-hidden="true"
      focusable="false"
    >
      <defs>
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
      </defs>
      <CardMeter i={0} {...props} refLabel={refLabel} />
      <CardMeter i={1} {...props} refLabel={refLabel} />
    </svg>
  );
}

export const VuDrawing = memo(VuDrawingBody);
