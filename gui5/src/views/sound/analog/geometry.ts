/**
 * Analóg fül: a rajzok geometriája (tiszta függvények).
 * G2 (2026-12-15): az orsós magnó és a lemezjátszó a tulajdonos 2026-12-15-i grafikai tervének arányait és
 * koordinátáit kapta (magnó 960×388, lemezjátszó 760×408 egység); a VU Fém / Fa / Vonalas mérője ugyanennek a
 * tervnek az arányaival készül, a Tömör kártya változatlan.
 * A mozgás számai (tekercssugár, karszög, tűszög) az `@/analog/analogMath` modulban vannak; itt csak az alakok.
 */
import { REEL, TT } from "@/analog/analogMath";
import type { AnalogStyle } from "@/analog/analogSettings";

export type Pt = readonly [number, number];

/** Egy tizedesre kerekítés (rövidebb SVG-útvonal). */
export const f1 = (n: number): number => Math.round(n * 10) / 10;

const rad = (d: number): number => (d * Math.PI) / 180;

/** Pont a (cx, cy) középpontú, r sugarú körön, `a` fokban (SVG-irány: 0° jobbra, az óramutató szerint nő). */
export function pt(cx: number, cy: number, r: number, a: number): [number, number] {
  return [f1(cx + r * Math.cos(rad(a))), f1(cy + r * Math.sin(rad(a)))];
}

/** Gyűrű (két kör, evenodd kitöltéssel). */
export function ringPath(cx: number, cy: number, r1: number, r2: number): string {
  return (
    `M${cx - r2} ${cy}a${r2} ${r2} 0 1 0 ${2 * r2} 0a${r2} ${r2} 0 1 0 ${-2 * r2} 0Z` +
    `M${cx - r1} ${cy}a${r1} ${r1} 0 1 1 ${2 * r1} 0a${r1} ${r1} 0 1 1 ${-2 * r1} 0Z`
  );
}

/** Kúposodó küllő: belül szélesebb (wi fok), kívül keskenyebb (wo fok). */
export function spokePath(cx: number, cy: number, r1: number, r2: number, a: number, wi: number, wo: number): string {
  const [x1, y1] = pt(cx, cy, r2, a - wo);
  const [x2, y2] = pt(cx, cy, r2, a + wo);
  const [x3, y3] = pt(cx, cy, r1, a + wi);
  const [x4, y4] = pt(cx, cy, r1, a - wi);
  return `M${x1} ${y1}A${r2} ${r2} 0 0 1 ${x2} ${y2}L${x3} ${y3}A${r1} ${r1} 0 0 0 ${x4} ${y4}Z`;
}

/** Körív a1 → a2 fok között (az óramutató szerint). */
export function arcPath(cx: number, cy: number, r: number, a1: number, a2: number): string {
  const [x1, y1] = pt(cx, cy, r, a1);
  const [x2, y2] = pt(cx, cy, r, a2);
  return `M${x1} ${y1}A${r} ${r} 0 ${a2 - a1 > 180 ? 1 : 0} 1 ${x2} ${y2}`;
}

/**
 * Érintőpont egy külső pontból (qx, qy) a körre. `side` = −1: a bal oldali, +1: a jobb oldali érintőpont.
 * Ha a pont a körön belül van, a kör legközelebbi pontját adja.
 */
export function tangentPoint(cx: number, cy: number, r: number, qx: number, qy: number, side: -1 | 1): [number, number] {
  const d = Math.hypot(qx - cx, qy - cy);
  const phi = Math.atan2(qy - cy, qx - cx);
  const al = Math.acos(Math.min(1, r / Math.max(d, 1e-9)));
  const cand = [phi + al, phi - al].map((x) => [cx + r * Math.cos(x), cy + r * Math.sin(x)] as [number, number]);
  cand.sort((p, q) => side * (q[0] - p[0]));
  const best = cand[0]!;
  return [f1(best[0]), f1(best[1])];
}

/**
 * Két kör közös külső érintője (mindkét kör az egyenes ugyanazon oldalán van). A normális iránya az a → b iránytól
 * `s`·θ szögre áll, ahol cos θ = (ra − rb) / |ab|; az érintőpontok a középpontokból ebbe az irányba esnek.
 * Visszaad: a normális szöge (fok, SVG-irány) és a két érintőpont (kerekítés nélkül).
 */
export function outerTangent(
  a: Pt,
  ra: number,
  b: Pt,
  rb: number,
  s: 1 | -1
): { n: number; ta: [number, number]; tb: [number, number] } {
  const dx = b[0] - a[0];
  const dy = b[1] - a[1];
  const dist = Math.hypot(dx, dy);
  const th = Math.acos(Math.max(-1, Math.min(1, (ra - rb) / Math.max(dist, 1e-9))));
  const n = Math.atan2(dy, dx) + s * th;
  const ux = Math.cos(n);
  const uy = Math.sin(n);
  return {
    n: (n * 180) / Math.PI,
    ta: [a[0] + ra * ux, a[1] + ra * uy],
    tb: [b[0] + rb * ux, b[1] + rb * uy],
  };
}

/** Az érintőpont szöge (fok) egy külső pontból (q) a körre; `s` a két érintő közül választ. */
function tangentAngleFrom(c: Pt, r: number, q: Pt, s: 1 | -1): number {
  const d = Math.hypot(q[0] - c[0], q[1] - c[1]);
  const phi = Math.atan2(q[1] - c[1], q[0] - c[0]);
  const al = Math.acos(Math.min(1, r / Math.max(d, 1e-9)));
  return ((phi + s * al) * 180) / Math.PI;
}

/* ---------- Orsós magnó ---------- */

export const REEL_VIEW = { W: 960, H: 388 } as const;

export const REEL_LAYOUT = {
  /** a két orsó középpontja (bal: leadó, jobb: felvevő) */
  C: [
    [242, 178],
    [718, 178],
  ] as const,
  /** a 10,5"-os NAB-orsó peremének sugara és a forgó NAB-agy sugara; a szalagtekercs magja REEL.R0 (a kettő közt) */
  FLANGE: 144,
  HUB: 39,
  /** a perem három kivágásának belső és külső sugara (a kivágáson át látszik a tekercs) */
  WINDOW_IN: 56,
  WINDOW_OUT: 123,
  /** a kivágás fél szélessége (fok) a belső és a külső ívén, és a három kivágás közepének iránya (fok, SVG-irány) */
  WINDOW_HALF_IN: 25,
  WINDOW_HALF_OUT: 32,
  WINDOW_AT: [-90, 30, 150] as const,
  /** a két terelőgörgő (a szalag alattuk fut) */
  ROLLER: [
    [130, 326],
    [830, 326],
  ] as const,
  ROLLER_R: REEL.ROLLER_R,
  /** a két vezetőcsap (a szalag alattuk fut) */
  GUIDE: [
    [246, 334],
    [714, 334],
  ] as const,
  GUIDE_R: 9.5,
  /** a hajtótengely; a szalag az alján fut, alatta a nyomógörgő */
  CAPSTAN: [646, 316] as const,
  CAPSTAN_R: 7.5,
  PINCH_R: REEL.PINCH_R,
  /** elengedett nyomógörgőnél a rés a tengely és a görgő között */
  PINCH_GAP: 6,
  /** a fejek közepe (törlő, felvevő, lejátszó) és a fejsor eleje */
  HEAD_X: [408, 480, 552] as const,
  HEAD_START_X: 354,
} as const;

/** Egy peremkivágás zárt útvonala (a belső ív, a két oldal és a külső ív) a (cx, cy) középpontú orsón. */
function nabWindowPath(cx: number, cy: number, at: number): string {
  const { WINDOW_IN: ri, WINDOW_OUT: ro, WINDOW_HALF_IN: hi, WINDOW_HALF_OUT: ho } = REEL_LAYOUT;
  const [x1, y1] = pt(cx, cy, ri, at - hi);
  const [x2, y2] = pt(cx, cy, ri, at + hi);
  const [x3, y3] = pt(cx, cy, ro, at + ho);
  const [x4, y4] = pt(cx, cy, ro, at - ho);
  return `M${x1} ${y1}A${ri} ${ri} 0 0 1 ${x2} ${y2}L${x3} ${y3}A${ro} ${ro} 0 0 0 ${x4} ${y4}Z`;
}

/**
 * A NAB-orsó első pereme a három kivágással, egyetlen útvonalként: a külső kör és a három kivágás. `evenodd`
 * kitöltéssel a kivágások lyukak, így nem kell maszk (a forgó csoportban maszk és szűrő nincs, WebKitGTK).
 */
export function nabFlangePath(cx: number, cy: number): string {
  const R = REEL_LAYOUT.FLANGE;
  return (
    `M${cx - R} ${cy}a${R} ${R} 0 1 0 ${2 * R} 0a${R} ${R} 0 1 0 ${-2 * R} 0Z` +
    REEL_LAYOUT.WINDOW_AT.map((a) => nabWindowPath(cx, cy, a)).join("")
  );
}

/** A szalag szintje a fejek alatt: a hajtótengely alja (itt fut át a tengely és a nyomógörgő között). */
export const TAPE_Y = REEL_LAYOUT.CAPSTAN[1] + REEL_LAYOUT.CAPSTAN_R;

/** A nyomógörgő középpontja: `pinch` = 1: a tengelyhez szorítva (érintik egymást, köztük a szalag), 0: elengedve. */
export function pinchCenter(pinch: number): [number, number] {
  const { CAPSTAN, CAPSTAN_R, PINCH_R, PINCH_GAP } = REEL_LAYOUT;
  const p = Math.max(0, Math.min(1, pinch));
  return [CAPSTAN[0], f1(CAPSTAN[1] + CAPSTAN_R + PINCH_R + (1 - p) * PINCH_GAP)];
}

export interface ReelTape {
  /** a szalag `d` útvonala a bal tekercstől a jobbig */
  d: string;
  /** a szalag érintőpontja a bal és a jobb tekercsen (az útvonal első és utolsó pontja) */
  reelTangent: [[number, number], [number, number]];
}

const P = (p: readonly [number, number]): string => `${f1(p[0])} ${f1(p[1])}`;

/** Körív a kör `c` középpontja körül, `from` → `to` fokig, az óramutatóval ellentétes irányban (csökkenő szög). */
function arcCcw(c: Pt, r: number, from: number, to: number): string {
  const span = (((from - to) % 360) + 360) % 360;
  const end: [number, number] = [c[0] + r * Math.cos(rad(to)), c[1] + r * Math.sin(rad(to))];
  return `A${r} ${r} 0 ${span > 180 ? 1 : 0} 0 ${P(end)}`;
}

/**
 * A szalag útja: a bal tekercsről közös érintőn a bal terelőgörgőre, alatta és a vezetőcsap alatt át a fejekhez, a
 * hajtótengely alján (a nyomógörgő fölött) tovább, a jobb vezetőcsap és terelőgörgő alatt, majd érintőn a jobb
 * tekercsre. Minden kanyar valódi érintő és körív. r1, r2: a két szalagtekercs pillanatnyi sugara.
 */
export function reelTape(r1: number, r2: number): ReelTape {
  const { C, ROLLER, ROLLER_R, GUIDE, GUIDE_R, CAPSTAN, HEAD_START_X } = REEL_LAYOUT;
  const [c1, c2] = C;
  const [ro1, ro2] = ROLLER;
  const [g1, g2] = GUIDE;
  const head: [number, number] = [HEAD_START_X, TAPE_Y];
  const nip: [number, number] = [CAPSTAN[0], TAPE_Y];

  // bal oldal: tekercs → terelőgörgő (a bal oldalukon) → vezetőcsap (alattuk)
  const inL = outerTangent(c1, r1, ro1, ROLLER_R, 1);
  const rgL = outerTangent(ro1, ROLLER_R, g1, GUIDE_R, 1);
  const gOutL = tangentAngleFrom(g1, GUIDE_R, head, 1);
  // jobb oldal: vezetőcsap → terelőgörgő (alattuk) → tekercs (a jobb oldalukon)
  const gInR = tangentAngleFrom(g2, GUIDE_R, nip, -1);
  const grR = outerTangent(g2, GUIDE_R, ro2, ROLLER_R, 1);
  const inR = outerTangent(c2, r2, ro2, ROLLER_R, -1);

  // a bal vezetőcsap kimenő pontja az ív végpontja (arcCcw), külön nem kell
  const guideInR: [number, number] = [g2[0] + GUIDE_R * Math.cos(rad(gInR)), g2[1] + GUIDE_R * Math.sin(rad(gInR))];

  const d =
    `M${P(inL.ta)}L${P(inL.tb)}${arcCcw(ro1, ROLLER_R, inL.n, rgL.n)}` +
    `L${P(rgL.tb)}${arcCcw(g1, GUIDE_R, rgL.n, gOutL)}` +
    `L${P(head)}L${P(nip)}` +
    `L${P(guideInR)}${arcCcw(g2, GUIDE_R, gInR, grR.n)}` +
    `L${P(grR.tb)}${arcCcw(ro2, ROLLER_R, grR.n, inR.n)}` +
    `L${P(inR.ta)}`;
  return {
    d,
    reelTangent: [
      [f1(inL.ta[0]), f1(inL.ta[1])],
      [f1(inR.ta[0]), f1(inR.ta[1])],
    ],
  };
}

/** A szalag `d` útvonala (lásd `reelTape`). */
export function reelTapePath(r1: number, r2: number): string {
  return reelTape(r1, r2).d;
}

/* ---------- Lemezjátszó ---------- */

export const TT_VIEW = { W: 760, H: 408 } as const;

export const TT_LAYOUT = {
  /** tányér, lemez és címke sugara (a középpont és a kar az analogMath.TT-ben) */
  PLATTER: 175,
  RECORD: 161,
  LABEL: 54,
  /** a tányér süllyesztett ágya és a gumialátét sugara */
  WELL: 184,
  MAT: 171.5,
  /** a stroboszkóp-pöttyök köre a tányér peremén (két sor: STROBE_R − 2 és + 2) */
  STROBE_R: 167.5,
  /** a track-hézagok sugarai (két barázda között) */
  BANDS: [96.8, 123.8] as const,
  /** a kifutóbarázda a címke körül */
  RUNOUT: 64,
  /** a kar alapjának sugara a forgáspont körül */
  ARM_BASE: 64,
} as const;

/**
 * Az S-kar alakja (G5) a grafikai terv saját koordinátáiban: a forgáspont az origó, a kar cső a +y felé indul, és
 * a WAND_END pontban HEAD_DEG fokkal elforgatott fejrész folytatja; a tű a fejrész (0, TIP_Y) pontja.
 * A rajz egy forgatással és egyenletes nagyítással viszi át a mi karunk koordinátáiba (a +x a forgáspontból a tű
 * felé mutat), úgy, hogy a tű pontosan a (TT.L, 0) pontba essen: így a G2 karszög-számítása változatlan.
 */
export const TT_ARM = {
  /** a cső: egyenes szakasz, majd köbös görbe a fejrészig */
  WAND: [
    [0, 18],
    [0, 98],
    [0, 146],
    [-18, 174],
    [-48, 204],
  ] as const,
  HEAD_DEG: 36,
  TIP_Y: 46,
  /** a kartámasz a cső görbéjén, ennél a görbeparaméternél */
  REST_T: 0.75,
} as const;

/** Az S-kar átvitele: forgatás (fok) és nagyítás a terv koordinátáiból, és a fejrész szöge a mi karunkban. */
export function ttArmFrame(): { rot: number; scale: number; headRot: number } {
  const end = TT_ARM.WAND[4];
  const h = rad(TT_ARM.HEAD_DEG);
  const tip: Pt = [end[0] - TT_ARM.TIP_Y * Math.sin(h), end[1] + TT_ARM.TIP_Y * Math.cos(h)];
  const rot = (-Math.atan2(tip[1], tip[0]) * 180) / Math.PI;
  return { rot, scale: TT.L / Math.hypot(tip[0], tip[1]), headRot: TT_ARM.HEAD_DEG + rot };
}

/** A terv koordinátáiban adott pont a mi karunk koordinátáiban (a forgáspont az origó, a tű a (TT.L, 0)). */
export function ttArmLocal(p: Pt): [number, number] {
  const { rot, scale } = ttArmFrame();
  const c = Math.cos(rad(rot));
  const s = Math.sin(rad(rot));
  return [scale * (p[0] * c - p[1] * s), scale * (p[0] * s + p[1] * c)];
}

/** A kar csövének pontja a görbe t paraméterénél (a terv koordinátáiban). */
function wandPoint(t: number): Pt {
  const [, p0, p1, p2, p3] = TT_ARM.WAND;
  const u = 1 - t;
  const k = [u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t] as const;
  return [
    k[0] * p0[0] + k[1] * p1[0] + k[2] * p2[0] + k[3] * p3[0],
    k[0] * p0[1] + k[1] * p1[1] + k[2] * p2[1] + k[3] * p3[1],
  ];
}

/** A kartámasz helye a rajzon: ahol a nyugalmi szögben (TT.REST) álló kar csöve átmegy. */
export function ttRestPoint(): [number, number] {
  const [lx, ly] = ttArmLocal(wandPoint(TT_ARM.REST_T));
  const a = rad(TT.REST);
  return [f1(TT.P[0] + lx * Math.cos(a) - ly * Math.sin(a)), f1(TT.P[1] + lx * Math.sin(a) + ly * Math.cos(a))];
}

/** A barázdák száma mínusz egy: a lemez eleje (TT.RSTART) és vége (TT.REND) között egyenletes osztás. */
export const GROOVE_STEPS = 26;

/**
 * A barázdák sugarai: a TT.REND-től a TT.RSTART-ig, egyenletes osztással (mindkét vég és a közép is barázda),
 * így a tű a lemez elején, közepén és végén is egy kirajzolt barázdán áll.
 */
export function grooveRadii(): number[] {
  const out: number[] = [];
  const step = (TT.RSTART - TT.REND) / GROOVE_STEPS;
  for (let k = 0; k <= GROOVE_STEPS; k++) out.push(f1(TT.REND + k * step));
  return out;
}

/* ---------- VU-mérő ---------- */

export interface VuLayout {
  /** a mérőablak szélessége, magassága, teteje */
  W: number;
  H: number;
  TOP: number;
  /** a skálaív sugara; a forgáspont az ablak alja alatt PIVOT_BELOW egységgel */
  R: number;
  PIVOT_BELOW: number;
  /** a két mérő középvonala */
  CX: readonly [number, number];
}

/** Tömör kártya (V3 3c, alapértelmezett): változatlan. */
export const VU_LAYOUT: VuLayout = {
  W: 480,
  H: 330,
  TOP: 120,
  R: 282,
  PIVOT_BELOW: 92,
  CX: [330, 870],
};

/**
 * Fém / Fa / Vonalas (G2): a grafikai terv mérőjének arányai (360 × 198-as ablak, 148-as skálaív, a forgáspont
 * 30 egységgel az ablak alatt), a Tömör kártyával azonos 480 egység szélességre nagyítva, függőlegesen középre.
 */
export const VU_CLASSIC_LAYOUT: VuLayout = {
  W: 480,
  H: 264,
  TOP: 153,
  R: 197,
  PIVOT_BELOW: 40,
  CX: [330, 870],
};

/** A stílus mérőgeometriája. */
export function vuLayout(look: AnalogStyle): VuLayout {
  return look === "card" ? VU_LAYOUT : VU_CLASSIC_LAYOUT;
}

/** A tű forgáspontja stílusonként. */
export function vuPivot(i: 0 | 1, look: AnalogStyle): [number, number] {
  const l = vuLayout(look);
  return [l.CX[i], l.TOP + l.H + l.PIVOT_BELOW];
}

/** Rövid szöveg a lemezcímkére: legfeljebb `max` karakter, utána „…”. */
export function shortLabel(s: string, max: number): string {
  const t = s.trim();
  return t.length <= max ? t : `${t.slice(0, Math.max(1, max - 1)).trimEnd()}…`;
}
