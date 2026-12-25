import { useLayoutEffect, useMemo, useRef, useState } from "react";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import {
  firstNullHz,
  PANEL_WIDTH,
  panelLimitHz,
  placeDistance,
  strengthOf,
  type PanelPlace,
  type PanelPlan,
  type ReflectionStrength,
} from "@/dsp/firstReflections";
import { absorption, absorptionCurve, FLOW_RESISTIVITY, GOOD_ABSORPTION, reflectionChangeDb, type AbsorberLayer } from "@/dsp/porousAbsorber";
import { SPEED_OF_SOUND, type RoomLayout } from "@/dsp/roomModes";
import type { RoomOpening } from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import {
  PANEL_GAP_CM,
  PANEL_MATERIALS,
  PANEL_THICKNESS_CM,
  useRoomPlanStore,
  type RoomPanelSpec,
} from "@/views/measure/roomPlanStore";
import type { T } from "@/views/measure/useMeasureModel";

const STRENGTH_KEY: Record<ReflectionStrength, string> = {
  strong: "roomplan.panelStrong",
  medium: "roomplan.panelMedium",
  weak: "roomplan.panelWeak",
};
const SURFACE_KEY: Record<PanelPlace["surface"], string> = {
  front: "roomplan.wallFront",
  back: "roomplan.wallBack",
  left: "roomplan.wallLeft",
  right: "roomplan.wallRight",
  ceiling: "roomplan.panelCeiling",
  floor: "roomplan.panelFloor",
};
const FROM_KEY = {
  leftCorner: "roomplan.panelFromLeft",
  rightCorner: "roomplan.panelFromRight",
  frontWall: "roomplan.panelFromFront",
  backWall: "roomplan.panelFromBack",
} as const;
const MATERIAL_KEY = { rockwool: "roomplan.panelRock", glasswool: "roomplan.panelGlass", foam: "roomplan.panelFoam" } as const;

export const panelLayer = (p: RoomPanelSpec): AbsorberLayer => ({
  flowResistivity: FLOW_RESISTIVITY[p.material],
  thickness: p.thicknessCm / 100,
  airGap: p.gapCm / 100,
});

/** Két értékes jegy körüli kerekítés: a számítás ennél pontosabbat nem mond. */
function hzText(f: number, lang: string): string {
  const step = f >= 1000 ? 100 : f >= 100 ? 10 : 5;
  const v = Math.round(f / step) * step;
  return v >= 1000 ? `${(v / 1000).toLocaleString(lang, { maximumFractionDigits: 1 })} kHz` : `${v} Hz`;
}
const dbNumber = (v: number, digits: number, lang: string) => {
  const text = Math.abs(v).toLocaleString(lang, { minimumFractionDigits: digits, maximumFractionDigits: digits });
  return Number(Math.abs(v).toFixed(digits)) === 0 ? text : `−${text}`;
};

/** A panel anyaga, vastagsága, légrése és az elnyelési görbéje a legerősebb hely valódi beesési szögével. */
export function RoomPanelAbsorption({ plan, t }: { plan: PanelPlan | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const panel = useRoomPlanStore((s) => s.panel);
  const { setPanel } = useRoomPlanStore.getState();
  const cos = plan?.places.find((p) => p.surface !== "floor")?.cosAngle ?? 1;
  const curve = useMemo(() => absorptionCurve(panelLayer(panel), cos), [panel, cos]);

  const cm = (n: number) => t("roomplan.panelCm", { n });
  const rows = [
    <SegmentedControl
      key="m"
      ariaLabel={t("roomplan.panelMaterial")}
      value={panel.material}
      onChange={(material) => setPanel({ material })}
      options={PANEL_MATERIALS.map((m) => ({ value: m, label: t(MATERIAL_KEY[m]), testId: `room-panel-material-${m}` }))}
    />,
    <SegmentedControl
      key="t"
      ariaLabel={t("roomplan.panelThickness")}
      value={String(panel.thicknessCm)}
      onChange={(v) => setPanel({ thicknessCm: PANEL_THICKNESS_CM.find((n) => String(n) === v)! })}
      options={PANEL_THICKNESS_CM.map((n) => ({ value: String(n), label: cm(n), testId: `room-panel-thickness-${n}` }))}
    />,
    <SegmentedControl
      key="g"
      ariaLabel={t("roomplan.panelGap")}
      value={String(panel.gapCm)}
      onChange={(v) => setPanel({ gapCm: PANEL_GAP_CM.find((n) => String(n) === v)! })}
      options={PANEL_GAP_CM.map((n) => ({ value: String(n), label: n ? cm(n) : t("roomplan.panelNoGap"), testId: `room-panel-gap-${n}` }))}
    />,
  ];
  const names = ["roomplan.panelMaterial", "roomplan.panelThickness", "roomplan.panelGap"];

  // A görbe: 20 Hz – 20 kHz, logaritmikusan
  const [W, H, L, TOP, PH] = [690, 112, 28, 26, 54];
  const X = (f: number) => L + ((W - 40) * Math.log(f / 20)) / Math.log(1000);
  const Y = (a: number) => TOP + PH * (1 - a);
  const line = curve.freqs.map((f, i) => `${X(f).toFixed(1)} ${Y(curve.values[i]!).toFixed(1)}`).join("L");
  const good = curve.goodFrom === null ? null : { x: X(curve.goodFrom), text: t(curve.steady ? "roomplan.panelGood" : "roomplan.panelGoodMostly", { f: hzText(curve.goodFrom, lang) }) };
  const goodLeft = good !== null && good.x > W - 200;
  // A két felirat egy sorban áll, ha elfér; hosszabb szövegű nyelven a sarokcsapdáé egy sorral feljebb kerül
  const goodRef = useRef<SVGTextElement | null>(null);
  const trapRef = useRef<SVGTextElement | null>(null);
  const [trapUp, setTrapUp] = useState(false);
  useLayoutEffect(() => {
    const g = goodRef.current?.getBBox?.();
    const s = trapRef.current?.getBBox?.();
    setTrapUp(Boolean(g && s && g.x < s.x + s.width + 8 && s.x < g.x + g.width + 8));
  }, [good?.x, good?.text, goodLeft, lang]);

  // A négy legerősebb hely első kioltása; a közeliek egy jelvényen
  const marks: Array<{ x: number; f: number; ranks: number[]; strength: ReflectionStrength }> = [];
  (plan?.places ?? []).slice(0, 4).forEach((p, i) => {
    const f = firstNullHz(p.delayMs);
    if (p.strength === "weak" || f === null) return;
    const x = X(Math.max(20, f));
    const near = marks.find((m) => Math.abs(m.x - x) < 36);
    if (near) near.ranks.push(i + 1);
    else marks.push({ x, f, ranks: [i + 1], strength: p.strength });
  });
  const half = (m: { ranks: number[] }) => (m.ranks.length > 1 ? 7 * m.ranks.length + 3 : 8);
  const wave = (f: number) => {
    const m = SPEED_OF_SOUND / f;
    return m >= 1
      ? `${m.toLocaleString(lang, { maximumFractionDigits: m >= 10 ? 0 : 1 })} m`
      : `${(m * 100).toLocaleString(lang, { maximumFractionDigits: m >= 0.1 ? 0 : 1 })} cm`;
  };
  const at = (f: number) => Math.round(absorption(panelLayer(panel), f, cos) * 100);

  return (
    <section className="aq-rp-strip" aria-label={t("roomplan.panelQuestion")} data-testid="room-panel-strip">
      <div className="aq-rp-choices">
        <h3>{t("roomplan.panelQuestion")}</h3>
        {rows.map((row, i) => (
          <div key={names[i]}>
            <span aria-hidden="true">{t(names[i]!)}</span>
            {row}
          </div>
        ))}
      </div>
      <svg
        viewBox={`0 0 ${W} ${H}`}
        direction="ltr"
        role="img"
        aria-label={t("roomplan.panelCurveAria", { a: at(125), b: at(500), c: at(2000) })}
        data-testid="room-panel-curve"
      >
        <rect className="aq-rp-ground" x={X(20)} y={TOP} width={X(20000) - X(20)} height={PH} rx={5} />
        <path className="aq-rp-area" d={`M${X(20)} ${Y(0)}L${line}L${X(20000)} ${Y(0)}Z`} />
        <path className="aq-rp-curve" d={`M${line}`} />
        {good && (
          <>
            <path className="aq-rp-good" d={`M${good.x} ${Y(GOOD_ABSORPTION)}V${Y(0)}`} />
            <text ref={goodRef} className="aq-rp-good-text" textAnchor={goodLeft ? "end" : "start"} x={good.x + (goodLeft ? -8 : 8)} y={Y(0) - 22} data-testid="room-panel-good">{good.text}</text>
          </>
        )}
        <text ref={trapRef} className="aq-rp-text" x={X(20) + 8} y={Y(0) - (trapUp ? 38 : 22)} data-testid="room-panel-trap">{t("roomplan.panelTrap")}</text>
        <text className="aq-rp-mono" textAnchor="end" x={X(20) - 4} y={Y(0)}>0%</text>
        <text className="aq-rp-mono" textAnchor="end" x={X(20) - 4} y={Y(1) + 7}>100%</text>
        {marks.map((m) => {
          const h = half(m);
          const text = hzText(m.f, lang);
          // a felirat jobbra kerül, ha a következő jelvényig és a sáv végéig elfér
          const need = m.x + text.length * 6 + 12 + h;
          const left = need > X(20000) || marks.some((o) => o.x > m.x && o.x - half(o) < need);
          return (
            <g key={m.ranks[0]}>
              <path className="aq-rp-stem" data-strength={m.strength} d={`M${m.x} 17V${TOP}`} />
              <rect className="aq-rp-badge" data-strength={m.strength} x={m.x - h} y={1} width={2 * h} height={16} rx={8} />
              <text className="aq-rp-badge-n" data-strength={m.strength} x={m.x} y={12.5}>{m.ranks.join(" · ")}</text>
              <text className="aq-rp-mono" textAnchor={left ? "end" : "start"} x={left ? m.x - h - 4 : m.x + h + 4} y={12.5}>{text}</text>
            </g>
          );
        })}
        {[20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000].map((f) => {
          const anchor = f === 20 ? "start" : f === 20000 ? "end" : "middle";
          return (
            <g key={f}>
              <path className="aq-rp-tick" d={`M${X(f)} ${Y(0)}v4`} />
              <text className="aq-rp-mono" textAnchor={anchor} x={X(f)} y={Y(0) + 14}>{hzText(f, lang)}</text>
              {[20, 100, 500, 1000, 5000, 10000].includes(f) && (
                <text className="aq-rp-mono" textAnchor={anchor} x={X(f)} y={Y(0) + 26}>{wave(f)}</text>
              )}
            </g>
          );
        })}
      </svg>
    </section>
  );
}

/** Jelmagyarázat és súgószöveg a rajz alatt. */
export function RoomPanelLegend({ plan, t }: { plan: PanelPlan | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const items: Array<[string, string]> = [
    ["strong", "roomplan.panelStrong"],
    ["medium", "roomplan.panelMedium"],
    ["weak", "roomplan.panelWeakEarly"],
    ["direct", "roomplan.panelDirect"],
    ["zone", "roomplan.panelZone"],
    ["corner", "roomplan.panelCorner"],
  ];
  if (plan?.reflections.some((r) => r.inOpening)) items.push(["nopanel", "roomplan.panelNoOpening"]);
  return (
    <>
      <ul className="aq-rp-legend" data-testid="room-panel-legend">
        {items.map(([kind, key]) => (
          <li key={kind}>
            <i data-kind={kind} aria-hidden="true" />
            {t(key)}
          </li>
        ))}
      </ul>
      <p className="aq-rp-help">
        <strong>{t("roomplan.panelHelpLead")}</strong>
        {t("roomplan.panelHelp")}
        <span className="block" data-testid="room-panel-size-note">
          {t("roomplan.panelSizeNote", { f: hzText(panelLimitHz, lang), cm: PANEL_WIDTH * 100 })}
        </span>
      </p>
    </>
  );
}

/** Oldalnézet a bal fal felől: balra az elülső fal. A mennyezeti panel és a szőnyeg helye. */
export function RoomPanelSideCard({ layout, openings, plan, t }: { layout: RoomLayout; openings: readonly RoomOpening[]; plan: PanelPlan | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const { depth: D, height: H } = layout.room;
  const W = 312;
  const s = Math.min(248 / D, 164 / H);
  const ox = (W - D * s) / 2;
  const top = 24;
  const A = (y: number) => ox + y * s;
  const B = (z: number) => top + (H - z) * s;
  const ear = layout.listener;
  const flat = (plan?.reflections ?? []).filter((r) => r.surface === "ceiling" || r.surface === "floor");
  const places = (plan?.places ?? []).map((p, i) => ({ ...p, rank: i + 1 }));
  return (
    <Card aria-label={t("roomplan.panelSide")} className="aq-roomplan-side">
      <div className="flex flex-wrap items-center justify-between gap-2 mb-2">
        <h2 className="m-0 text-[13px] font-semibold text-ink">{t("roomplan.panelSide")}</h2>
        <span className="aq-rp-tag" data-testid="room-panel-calculated">{t("roomplan.notMeasured")}</span>
      </div>
      <p className="mt-0 mb-2 text-[12px] font-semibold text-ink" data-testid="room-panel-not-replace">{t("roomplan.notReplace")}</p>
      <svg className="aq-rp-side" viewBox={`0 0 ${W} ${top + H * s + 24}`} direction="ltr" role="img" aria-label={t("roomplan.panelSideNote")} data-testid="room-panel-side">
        <rect className="aq-rp-room" x={A(0)} y={B(H)} width={D * s} height={H * s} />
        {openings.filter((o) => o.wall === "left" || o.wall === "right").map((o, i) => (
          <g key={i}>
            <rect className="aq-rp-gap" x={A(o.start)} y={B(o.height)} width={o.width * s} height={o.height * s} />
            <text className="aq-rp-mono" textAnchor="middle" x={A(o.start + o.width / 2)} y={B(o.height / 2) + 3}>{t("roomplan.panelOpeningShort")}</text>
          </g>
        ))}
        {flat.map((r) => {
          const f = layout[r.speaker];
          return (
            <polyline
              key={`${r.surface}-${r.speaker}`}
              className="aq-rp-path"
              data-strength={strengthOf(r.levelDb)}
              points={[f, r.point, ear].map((p) => `${A(p.y)},${B(p.z)}`).join(" ")}
            />
          );
        })}
        {(["left", "right"] as const).map((f) => (
          <line key={f} className="aq-rp-direct" x1={A(layout[f].y)} y1={B(layout[f].z)} x2={A(ear.y)} y2={B(ear.z)} />
        ))}
        <rect className="aq-rp-frame" x={A(0)} y={B(H)} width={D * s} height={H * s} />
        {openings.filter((o) => o.wall === "front" || o.wall === "back").map((o, i) => {
          const d = `M${A(o.wall === "front" ? 0 : D)} ${B(o.height)}V${B(0)}`;
          return (
            <g key={i}>
              <path className="aq-rp-frame-cut" d={d} />
              <path className="aq-rp-gap" d={d} />
            </g>
          );
        })}
        {(["ceiling", "floor"] as const).map((surface) => {
          const own = places.filter((p) => p.surface === surface);
          if (own.length === 0) return null;
          const up = surface === "ceiling";
          const [y0, y1] = [Math.min(...own.map((p) => p.from)), Math.max(...own.map((p) => p.to))];
          const strength = own[0]!.strength;
          const h = own.length > 1 ? 15 : 8;
          const cx = A((y0 + y1) / 2);
          const cy = up ? B(H) - 12 : B(0) + 13;
          const name = t(up ? "roomplan.panelCeilingPanel" : "roomplan.panelRug");
          // a felirat a jelvény mellett jobbra; ha ott kilógna, balra
          const left = cx + h + 5 + name.length * 6 > W;
          return (
            <g key={surface}>
              <rect className="aq-rp-panel" data-strength={strength} x={A(y0)} y={up ? B(H) + 2 : B(0) - 8} width={(y1 - y0) * s} height={6} rx={2} />
              <rect className="aq-rp-badge" data-strength={strength} x={cx - h} y={cy - 8} width={2 * h} height={16} rx={8} />
              <text className="aq-rp-badge-n" data-strength={strength} x={cx} y={cy + 3.5}>{own.map((p) => p.rank).join(" · ")}</text>
              <text className="aq-rp-mono" textAnchor={left ? "end" : "start"} x={left ? cx - h - 5 : cx + h + 5} y={cy + 3.5}>{name}</text>
            </g>
          );
        })}
        {(["left", "right"] as const).map((f) => (
          <rect key={f} className="aq-rp-speaker" x={A(layout[f].y) - 5} y={B(layout[f].z) - 9} width={10} height={18} rx={2.5} />
        ))}
        <circle className="aq-rp-seat" cx={A(ear.y)} cy={B(ear.z)} r={6} />
        <text className="aq-rp-wallname" textAnchor="middle" transform={`translate(${A(0) - 9} ${B(H / 2)}) rotate(-90)`}>{t("roomplan.wallFront")}</text>
        <text className="aq-rp-wallname" textAnchor="middle" transform={`translate(${A(D) + 15} ${B(H / 2)}) rotate(-90)`}>{t("roomplan.wallBack")}</text>
        <text className="aq-rp-mono" textAnchor="end" x={A(D) - 6} y={B(H) + 18}>
          {H.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 })} m
        </text>
      </svg>
      <p className="m-0 mt-2 text-[11px] text-ink-muted">{t("roomplan.panelSideNote")}</p>
    </Card>
  );
}

/** Ennyi hely fér a listába; több helynél eggyel kevesebb látszik, és egy sor szól a többiről. */
const LIST_MAX = 6;

/** „Melyik hozhatja a legtöbbet?”: a helyek erősség szerint, a visszavert hang szintje panel nélkül és panellel. */
export function RoomPanelRankCard({ layout, plan, blocked, t }: { layout: RoomLayout; plan: PanelPlan | null; blocked: string | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const panel = useRoomPlanStore((s) => s.panel);
  const places = plan?.places ?? [];
  const visible = places.length > LIST_MAX ? LIST_MAX - 1 : places.length;
  const row = (p: PanelPlace, i: number) => {
    const both = p.points.length > 1;
    const name =
      p.surface === "floor" && both
        ? t("roomplan.panelFloorRug")
        : `${t(SURFACE_KEY[p.surface])}${both ? "" : ` · ${t(p.points[0]!.speaker === "left" ? "roomplan.panelLeftSpeaker" : "roomplan.panelRightSpeaker")}`}`;
    const dist = placeDistance(layout.room, p);
    const [a, b] = [...dist.cm].sort((m, n) => m - n);
    const cm = b === undefined || a === b ? String(a) : t("roomplan.panelAnd", { a: a!, b });
    const bare = dbNumber(p.levelDb, 1, lang);
    // a szőnyegre nincs számítás: a padlónál csak a mai szint áll
    const after = p.surface === "floor" ? null : dbNumber(p.levelDb + reflectionChangeDb(panelLayer(panel), 1000, p.cosAngle), 0, lang);
    const nullHz = firstNullHz(p.delayMs);
    return (
      <li key={`${p.surface}-${p.points.map((r) => r.speaker).join("-")}`} className={i < visible ? undefined : "sr-only"} data-testid={`room-panel-rank-${i + 1}`}>
        <span className="aq-rp-n" data-strength={p.strength}>{i + 1}</span>
        <span className="aq-rp-where">
          <b title={name}>{name}</b>
          <small>{t(FROM_KEY[dist.from], { cm })}</small>
        </span>
        <span className="aq-rp-level">
          <b data-strength={p.strength}>{t(STRENGTH_KEY[p.strength])}</b>
          {after === null ? `${bare} dB` : <>{bare} <i>→</i> {after} dB</>}
        </span>
        {nullHz !== null && <span className="sr-only">{t("roomplan.panelNullAria", { f: hzText(nullHz, lang) })}</span>}
      </li>
    );
  };
  return (
    <Card aria-label={t("roomplan.panelRank")} className="aq-roomplan-rank">
      <h2 className="m-0 mb-1.5 text-[13px] font-semibold text-ink">{t("roomplan.panelRank")}</h2>
      {blocked ? (
        <p className="m-0 text-[12px] text-ink" role="status" data-testid="room-panel-blocked">{blocked}</p>
      ) : (
        <ol className="aq-rp-list" data-testid="room-panel-list">{places.map(row)}</ol>
      )}
      {visible < places.length && (
        <p className="aq-rp-more" aria-hidden="true" data-testid="room-panel-more">{t("roomplan.panelMore", { a: visible + 1, b: places.length })}</p>
      )}
      <p className="aq-rp-note">{t("roomplan.panelNote")}</p>
    </Card>
  );
}
