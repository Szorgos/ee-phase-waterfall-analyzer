/**
 * Analóg fül (V1c): a rajzok geometriája (tiszta függvények, a V0-makett számaival).
 * A mozgás számai (tekercssugár, karszög, tűszög) az `@/analog/analogMath` modulban vannak; itt csak az alakok.
 */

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

/* ---------- Orsós magnó ---------- */

export const REEL_LAYOUT = {
  /** a két orsó középpontja */
  C: [
    [300, 290],
    [900, 290],
  ] as const,
  /** a fémorsó peremének sugara és az agy sugara */
  FLANGE: 238,
  HUB: 60,
  /** a két terelőgörgő és sugaruk */
  G1: [112, 600] as const,
  G2: [1088, 600] as const,
  GR: 15,
  /** a fejtakaró alatti szalagszakasz magassága */
  HEAD_Y: 652,
} as const;

/**
 * A szalag útja: a bal tekercsről érintővel a bal görgőre, a fejek alatt át, a jobb görgőn fel a jobb tekercsre.
 * r1, r2: a két szalagtekercs pillanatnyi sugara.
 */
export function reelTapePath(r1: number, r2: number): string {
  const { C, G1, G2, GR, HEAD_Y } = REEL_LAYOUT;
  const [c1, c2] = C;
  const t1 = tangentPoint(c1[0], c1[1], r1, G1[0] - GR, G1[1], -1);
  const t2 = tangentPoint(c2[0], c2[1], r2, G2[0] + GR, G2[1], 1);
  return (
    `M${t1[0]} ${t1[1]}L${G1[0] - GR} ${G1[1]}A${GR} ${GR} 0 0 0 ${G1[0]} ${G1[1] + GR}` +
    `L440 ${HEAD_Y}L800 ${HEAD_Y}L${G2[0]} ${G2[1] + GR}A${GR} ${GR} 0 0 0 ${G2[0] + GR} ${G2[1]}L${t2[0]} ${t2[1]}`
  );
}

/* ---------- Lemezjátszó ---------- */

export const TT_LAYOUT = {
  /** tányér, lemez és címke sugara (a középpont és a kar az analogMath.TT-ben) */
  PLATTER: 312,
  RECORD: 292,
  LABEL: 96,
  /** a track-hézagok sugarai */
  BANDS: [150, 186, 214, 246] as const,
  /** a kartámasz helye a karhossz arányában */
  REST_AT: 0.74,
} as const;

/** A barázdák sugarai (díszítés; állandó osztás). */
export function grooveRadii(): number[] {
  const out: number[] = [];
  for (let r = TT_LAYOUT.LABEL + 30; r < TT_LAYOUT.RECORD - 6; r += 3.2) out.push(f1(r));
  return out;
}

/* ---------- VU-mérő ---------- */

export const VU_LAYOUT = {
  /** a mérőablak szélessége, magassága, teteje */
  W: 480,
  H: 330,
  TOP: 120,
  /** a skálaív sugara; a forgáspont az ablak alja alatt 92 egységgel */
  R: 282,
  PIVOT_BELOW: 92,
  /** a két mérő középvonala */
  CX: [330, 870] as const,
} as const;

export function vuPivot(i: 0 | 1): [number, number] {
  return [VU_LAYOUT.CX[i], VU_LAYOUT.TOP + VU_LAYOUT.H + VU_LAYOUT.PIVOT_BELOW];
}

/** Rövid szöveg a lemezcímkére: legfeljebb `max` karakter, utána „…”. */
export function shortLabel(s: string, max: number): string {
  const t = s.trim();
  return t.length <= max ? t : `${t.slice(0, Math.max(1, max - 1)).trimEnd()}…`;
}
