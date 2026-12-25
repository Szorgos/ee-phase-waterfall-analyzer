import { useRef, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";
import { panelViews, LabelPlacer, PANEL_VIEW_H, PANEL_VIEW_W, type Box, type PanelViews, type PlanFrame } from "@/views/measure/roomPanelViews";
import { placeDistance, strengthOf, type PanelPlan } from "@/dsp/firstReflections";
import type { RoomLayout, RoomPlace, RoomPoint } from "@/dsp/roomModes";
import { wallLength, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { ARROWS, FINE_STEP_M, solidParts, STEP_M } from "@/views/measure/RoomPlanDrawing";
import type { T } from "@/views/measure/useMeasureModel";

const PLACES = ["left", "right", "listener"] as const;
/** A „Panelhelyek” rajzán az elem neve a tervé: a hallgató helye „Fotel”. */
export const PANEL_PLACE_KEY: Record<RoomPlace, string> = {
  left: "roomplan.left",
  right: "roomplan.right",
  listener: "roomplan.panelSeat",
};
/** A sarokelnyelő jelének mérete (m). */
const CORNER_M = 0.38;
const isWall = (s: string): s is RoomWall => s !== "ceiling" && s !== "floor";
const isSide = (w: RoomWall) => w === "left" || w === "right";
const deg = (from: RoomPoint, to: { x: number; y: number }) => (Math.atan2(to.y - from.y, to.x - from.x) * 180) / Math.PI;

interface SceneProps {
  layout: RoomLayout;
  openings: readonly RoomOpening[];
  plan: PanelPlan | null;
  frame: PlanFrame;
  /** Centik és pontosabb jelek (a nagyításban, illetve ha nincs nagyítás, a fő rajzon). */
  detailed: boolean;
  /** A szoba méretei, a falak neve és a nyílások szélessége. */
  sizes: boolean;
  mark: number;
  /** A feliratok ezen belül maradnak. */
  bounds: Box;
  grab: (place: RoomPlace) => (e: PointerEvent<SVGGElement>) => void;
  /** Billentyűvel csak a fő rajz jelei foghatók, hogy a nagyítás megjelenése ne vigye el a fókuszt. */
  onKey?: (place: RoomPlace) => (e: KeyboardEvent) => void;
  t: T;
  lang: string;
}

/** A szoba egy nézetben: falak, sarkok, hangutak, panelek, elemek. */
function Scene({ layout, openings, plan, frame, detailed, sizes, mark, bounds, grab, onKey, t, lang }: SceneProps) {
  const { width: W, depth: D } = layout.room;
  const { s } = frame;
  const X = (m: number) => frame.ox + m * s;
  const Y = (m: number) => frame.oy + m * s;
  const wallPx = detailed ? 10 : 7;
  const panelPx = detailed ? 13 : 9;
  const meters = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  const labels = new LabelPlacer();
  for (const p of PLACES) {
    const [x, y, r] = [X(layout[p].x), Y(layout[p].y), 15 * mark];
    labels.block({ x0: x - r, y0: y - r, x1: x + r, y1: y + r });
  }
  const ear = layout.listener;
  const places = plan?.places ?? [];

  // Hangutak: előbb a gyengék, a végén az erősek
  const paths: ReactNode[] = [];
  const onWalls = (plan?.reflections ?? []).filter((r) => isWall(r.surface) && !r.inOpening);
  for (const strength of ["weak", "medium", "strong"] as const) {
    for (const r of onWalls) {
      if (strengthOf(r.levelDb) !== strength) continue;
      const from = layout[r.speaker];
      const w = strength === "weak" ? 1 : 3;
      labels.line(X(from.x), Y(from.y), X(r.point.x), Y(r.point.y), w);
      labels.line(X(r.point.x), Y(r.point.y), X(ear.x), Y(ear.y), w);
      paths.push(
        <polyline
          key={`${r.surface}-${r.speaker}`}
          className="aq-rp-path"
          data-strength={strength}
          points={[from, r.point, ear].map((p) => `${X(p.x)},${Y(p.y)}`).join(" ")}
        />
      );
    }
  }

  // Falak a nyílások kihagyásával; a vízszintes falak a sarkot is lefedik
  const walls = (["front", "back", "left", "right"] as const).flatMap((wall) => {
    const len = wallLength(layout.room, wall);
    return solidParts(len, openings.filter((o) => o.wall === wall)).map(([a, b]) => {
      const ext0 = a === 0 ? wallPx : 0;
      const ext1 = b === len ? wallPx : 0;
      return isSide(wall) ? (
        <rect key={`${wall}${a}`} className="aq-rp-wall" x={wall === "left" ? X(0) - wallPx : X(W)} y={Y(a)} width={wallPx} height={(b - a) * s} />
      ) : (
        <rect key={`${wall}${a}`} className="aq-rp-wall" x={X(a) - ext0} y={wall === "front" ? Y(0) - wallPx : Y(D)} width={(b - a) * s + ext0 + ext1} height={wallPx} />
      );
    });
  });

  // Panelek, pontok, sorszámok
  const badges: Array<{ wall: RoomWall; x: number; y: number }> = [];
  const cms: Array<{ x: number; y: number; cm: number; strength: string; wall: RoomWall }> = [];
  const panels = places.map((h, i) => {
    if (!isWall(h.surface)) return null;
    const wall = h.surface;
    const side = isSide(wall);
    const len = (h.to - h.from) * s;
    const out = wallPx + 15;
    const inner = wall === "left" ? X(0) + 1 : wall === "right" ? X(W) - panelPx - 1 : wall === "front" ? Y(0) + 1 : Y(D) - panelPx - 1;
    const box = side ? { x: inner, y: Y(h.from), w: panelPx, h: len } : { x: X(h.from), y: inner, w: len, h: panelPx };
    labels.block({ x0: box.x, y0: box.y, x1: box.x + box.w, y1: box.y + box.h });
    const mid = (h.from + h.to) / 2;
    const badge = side
      ? { wall, x: wall === "left" ? X(0) - out : X(W) + out, y: Y(mid) }
      : { wall, x: X(mid), y: wall === "front" ? Y(0) - out : Y(D) + out };
    badges.push(badge);
    const dist = placeDistance(layout.room, h);
    return (
      <g key={`${wall}-${h.points.map((p) => p.speaker).join("")}`} data-testid={sizes ? `room-panel-${wall}-${h.points.map((p) => p.speaker).join("-")}` : undefined}>
        <rect className="aq-rp-panel" data-strength={h.strength} x={box.x} y={box.y} width={box.w} height={box.h} rx={3} />
        {h.points.map((p, k) => {
          const strength = strengthOf(p.levelDb);
          const x = side ? inner + panelPx / 2 : X(p.point.x);
          const y = side ? Y(p.point.y) : inner + panelPx / 2;
          if (detailed && h.strength !== "weak") cms.push({ x, y, cm: dist.cm[k]!, strength, wall });
          return <circle key={p.speaker} className="aq-rp-point" data-strength={strength} cx={x} cy={y} r={detailed ? 4.2 : 3} />;
        })}
        <circle className="aq-rp-badge" data-strength={h.strength} cx={badge.x} cy={badge.y} r={9.5} />
        <text className="aq-rp-badge-n" data-strength={h.strength} x={badge.x} y={badge.y + 3.5}>{i + 1}</text>
      </g>
    );
  });

  // Mennyezet és padló: a helyük felülről nézve
  const flat = places.filter((h) => !isWall(h.surface));
  const zone = flat.length > 0 && {
    x0: Math.min(...flat.map((h) => h.xFrom!)),
    x1: Math.max(...flat.map((h) => h.xTo!)),
    y0: Math.min(...flat.map((h) => h.from)),
    y1: Math.max(...flat.map((h) => h.to)),
  };

  const cmLabels = cms.map((c, i) => {
    const text = t("roomplan.panelCm", { n: c.cm });
    const w = text.length * 6.6;
    const inward = c.wall === "front" || c.wall === "left" ? 1 : -1;
    const spots = isSide(c.wall)
      ? [0, 15, -15, 29, -29].map((d) => ({ x: c.x + inward * (12 + w / 2), y: c.y + d }))
      : [22, 37].flatMap((d) => [0, -0.62, 0.62, -1.15, 1.15].map((k) => ({ x: c.x + k * w, y: c.y + inward * d })));
    const at = labels.place(spots, [w / 2 + 2, 7]);
    return (
      <text key={i} className="aq-rp-cm" data-strength={c.strength} textAnchor="middle" x={at.x} y={at.y + 3.8}>{text}</text>
    );
  });

  for (const f of ["left", "right"] as const) labels.line(X(layout[f].x), Y(layout[f].y), X(ear.x), Y(ear.y), 3);
  const center = { x: (layout.left.x + layout.right.x + ear.x) / 3, y: (layout.left.y + layout.right.y + ear.y) / 3 };
  const chip = (place: RoomPlace) => {
    const p = layout[place];
    const text = t(PANEL_PLACE_KEY[place]);
    const w = text.length * 6.3 + 18;
    const h = 22;
    const gap = 16 * mark + 8;
    const vx = p.x >= center.x ? 1 : -1;
    const vy = p.y >= center.y ? 1 : -1;
    const dirs: Array<[number, number]> = [[0, vy], [-vx, 0], [0, -vy], [vx, 0]];
    if (Math.abs(p.x - center.x) >= 0.05) dirs.unshift([vx, 0]);
    const spots = dirs.map(([dx, dy]) => {
      const x = X(p.x) + dx * (gap + w / 2);
      const y = Y(p.y) + dy * (gap + h / 2 - 2);
      const outside =
        x - w / 2 < Math.max(X(0), bounds.x) + 7 ||
        x + w / 2 > Math.min(X(W), bounds.x + bounds.w) - 7 ||
        y - h / 2 < Math.max(Y(0), bounds.y) + 7 ||
        y + h / 2 > Math.min(Y(D), bounds.y + bounds.h) - 7;
      return { x, y, penalty: outside ? 1000 : 0 };
    });
    const at = labels.place(spots, [w / 2 + 3, h / 2 + 3]);
    return (
      <g key={place} className="aq-rp-chip" data-seat={place === "listener" || undefined}>
        <rect x={at.x - w / 2} y={at.y - h / 2} width={w} height={h} rx={7} />
        <text textAnchor="middle" x={at.x} y={at.y + 4}>{text}</text>
      </g>
    );
  };
  const chips = detailed ? PLACES.map(chip) : null;

  const marker = (place: RoomPlace) => {
    const p = layout[place];
    const turn =
      place === "listener"
        ? deg(p, { x: (layout.left.x + layout.right.x) / 2, y: (layout.left.y + layout.right.y) / 2 })
        : deg(p, ear);
    const keyboard = onKey && {
      role: "button",
      tabIndex: 0,
      "aria-label": t("roomplan.placeAria", { name: t(PANEL_PLACE_KEY[place]), x: p.x.toLocaleString(lang), y: p.y.toLocaleString(lang) }),
      onKeyDown: onKey(place),
      "data-testid": `room-plan-${place}`,
    };
    return (
      <g
        key={place}
        className="group cursor-grab active:cursor-grabbing outline-none"
        transform={`translate(${X(p.x)} ${Y(p.y)})`}
        onPointerDown={grab(place)}
        {...keyboard}
      >
        <circle r={Math.max(16, 20 * mark)} fill="transparent" strokeWidth={3} className="group-focus-visible:stroke-(--focus)" />
        <g transform={`rotate(${turn}) scale(${mark})`}>
          {place === "listener" ? (
            <>
              <path className="aq-rp-seat-dir" d="M9 -6 L17 0 L9 6 Z" />
              <circle className="aq-rp-seat" r={10.5} />
            </>
          ) : (
            <>
              <rect className="aq-rp-speaker" x={-10} y={-13} width={20} height={26} rx={4} />
              <circle className="aq-rp-cone" cx={3} r={5.5} />
            </>
          )}
        </g>
      </g>
    );
  };

  return (
    <g>
      <rect className="aq-rp-room" x={X(0)} y={Y(0)} width={W * s} height={D * s} />
      {([[0, 0, 1, 1], [W, 0, -1, 1], [0, D, 1, -1], [W, D, -1, -1]] as const).map(([cx, cy, dx, dy]) => {
        // ahol a sarok mellett nyílás van, ott nincs sarok
        const open = openings.some((o) => {
          const at = isSide(o.wall) ? cy : cx;
          const here = isSide(o.wall) ? cx === (o.wall === "left" ? 0 : W) : cy === (o.wall === "front" ? 0 : D);
          return here && (at === 0 ? o.start < CORNER_M : o.start + o.width > at - CORNER_M);
        });
        const r = CORNER_M * s;
        return open ? null : (
          <path key={`${cx}-${cy}`} className="aq-rp-corner" d={`M${X(cx)} ${Y(cy)}h${dx * r}A${r} ${r} 0 0 ${dx * dy > 0 ? 1 : 0} ${X(cx)} ${Y(cy) + dy * r}Z`} />
        );
      })}
      {zone && (
        <>
          <rect className="aq-rp-zone" x={X(zone.x0)} y={Y(zone.y0)} width={(zone.x1 - zone.x0) * s} height={(zone.y1 - zone.y0) * s} rx={8} />
          {detailed && <text className="aq-rp-mono aq-rp-zone-name" textAnchor="end" x={X(zone.x1) - 7} y={Y(zone.y1) - 7}>{t("roomplan.panelCeilFloor")}</text>}
        </>
      )}
      {paths}
      {(["left", "right"] as const).map((f) => (
        <line key={f} className="aq-rp-direct" x1={X(layout[f].x)} y1={Y(layout[f].y)} x2={X(ear.x)} y2={Y(ear.y)} />
      ))}
      {walls}
      {openings.map((o, i) => {
        const side = isSide(o.wall);
        const mid = wallPx / 2;
        const at = o.wall === "left" ? X(0) - mid : o.wall === "right" ? X(W) + mid : o.wall === "front" ? Y(0) - mid : Y(D) + mid;
        const c = o.start + o.width / 2;
        const text = t("roomplan.panelOpening", { m: meters(o.width) });
        // a szélesség felirata kijjebb kerül, ha a fal sorszámába érne
        const half = text.length * 3.1 + 12;
        const clash = badges.some((b) => b.wall === o.wall && Math.abs(side ? b.y - Y(c) : b.x - X(c)) < half);
        const off = wallPx + (clash ? 33 : 15);
        return (
          <g key={i}>
            <path className="aq-rp-gap" d={side ? `M${at} ${Y(o.start)}V${Y(o.start + o.width)}` : `M${X(o.start)} ${at}H${X(o.start + o.width)}`} />
            {sizes && (side ? (
              <text className="aq-rp-mono" textAnchor="middle" transform={`translate(${o.wall === "left" ? X(0) - off : X(W) + off + 1} ${Y(c)}) rotate(-90)`}>{text}</text>
            ) : (
              <text className="aq-rp-mono" textAnchor="middle" x={X(c)} y={o.wall === "front" ? Y(0) - off + 5 : Y(D) + off + 2}>{text}</text>
            ))}
          </g>
        );
      })}
      {panels}
      {(plan?.reflections ?? []).filter((r) => r.inOpening).map((r) => (
        <circle key={`${r.surface}-${r.speaker}`} className="aq-rp-nopanel" cx={X(r.point.x)} cy={Y(r.point.y)} r={4.5} />
      ))}
      {sizes && (
        <>
          <text className="aq-rp-mono" textAnchor="middle" x={X(W / 2)} y={Y(0) - 38}>{t("roomplan.panelWidth", { m: meters(W) })}</text>
          <text className="aq-rp-mono" textAnchor="middle" transform={`translate(${X(0) - 44} ${Y(D / 2)}) rotate(-90)`}>{t("roomplan.panelDepth", { m: meters(D) })}</text>
          {(["front", "back"] as const).map((wall) => {
            const text = t(wall === "front" ? "roomplan.wallFront" : "roomplan.wallBack");
            const w = text.length * 7;
            const y = wall === "front" ? Y(0) - 16 : Y(D) + 24;
            // a fal neve a bal szélen; ha ott sorszám vagy nyílás van, a jobb szélen
            const busy = (a: number, b: number) =>
              badges.some((g) => g.wall === wall && g.x > a - 12 && g.x < b + 12) ||
              openings.some((o) => o.wall === wall && X(o.start + o.width / 2) + 50 > a && X(o.start + o.width / 2) - 50 < b);
            const right = busy(X(0), X(0) + w) && !busy(X(W) - w, X(W));
            return (
              <text key={wall} className="aq-rp-wallname" textAnchor={right ? "end" : "start"} x={X(right ? W : 0)} y={y}>{text}</text>
            );
          })}
        </>
      )}
      {cmLabels}
      {PLACES.map(marker)}
      <g className="pointer-events-none">{chips}</g>
    </g>
  );
}

/**
 * A „Panelhelyek” felülnézete. A fotel és a két hangfal a nagyításban és a fő rajzon is húzható, és minden azonnal
 * követi; húzás közben a nagyítás kerete nem ugrál, elengedéskor igazodik.
 */
export function RoomPanelDrawing({
  layout,
  openings,
  plan,
  dragging,
  onMove,
  onDragChange,
  t,
}: {
  layout: RoomLayout;
  openings: readonly RoomOpening[];
  /** `null`: a hallgató túl közel van egy hangfalhoz, nincs mit rajzolni. */
  plan: PanelPlan | null;
  dragging: boolean;
  onMove: (place: RoomPlace, to: RoomPoint) => void;
  onDragChange: (dragging: boolean) => void;
  t: T;
}) {
  const lang = useAppStore((s) => s.lang);
  const svgRef = useRef<SVGSVGElement | null>(null);
  const held = useRef<{ place: RoomPlace; frame: PlanFrame; dx: number; dy: number } | null>(null);
  const shown = useRef<PanelViews | null>(null);
  if (!dragging || !shown.current) shown.current = panelViews(layout, plan);
  const { main, zoom } = shown.current;

  const toRoom = (e: PointerEvent, f: PlanFrame) => {
    const box = svgRef.current!.getBoundingClientRect();
    const k = Math.min(box.width / PANEL_VIEW_W, box.height / PANEL_VIEW_H) || 1;
    return {
      x: ((e.clientX - box.left - (box.width - PANEL_VIEW_W * k) / 2) / k - f.ox) / f.s,
      y: ((e.clientY - box.top - (box.height - PANEL_VIEW_H * k) / 2) / k - f.oy) / f.s,
    };
  };
  const grab = (frame: PlanFrame) => (place: RoomPlace) => (e: PointerEvent<SVGGElement>) => {
    if (e.button !== 0) return;
    const p = toRoom(e, frame);
    held.current = { place, frame, dx: layout[place].x - p.x, dy: layout[place].y - p.y };
    svgRef.current!.setPointerCapture?.(e.pointerId);
    onDragChange(true);
  };
  const onDrag = (e: PointerEvent) => {
    const h = held.current;
    if (!h) return;
    const p = toRoom(e, h.frame);
    onMove(h.place, { x: p.x + h.dx, y: p.y + h.dy, z: layout[h.place].z });
  };
  const onUp = () => {
    if (!held.current) return;
    held.current = null;
    onDragChange(false);
  };
  const onKey = (place: RoomPlace) => (e: KeyboardEvent) => {
    const dir = ARROWS[e.key];
    if (!dir) return;
    e.preventDefault();
    const d = e.shiftKey ? FINE_STEP_M : STEP_M;
    const p = layout[place];
    onMove(place, { x: p.x + dir[0] * d, y: p.y + dir[1] * d, z: p.z });
  };

  const common = { layout, openings, plan, t, lang };
  const zoomed = t("roomplan.panelZoomed");
  return (
    <svg
      ref={svgRef}
      viewBox={`0 0 ${PANEL_VIEW_W} ${PANEL_VIEW_H}`}
      direction="ltr"
      className="aq-rp-top"
      role="group"
      aria-label={t("roomplan.drawing")}
      data-testid="room-panel-drawing"
      onPointerMove={onDrag}
      onPointerUp={onUp}
      onPointerCancel={onUp}
      onLostPointerCapture={onUp}
    >
      <defs>
        <pattern id="aq-rp-hatch" width="7" height="7" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">
          <path className="aq-rp-hatch" d="M0 0V7" />
        </pattern>
        {zoom && (
          <clipPath id="aq-rp-zoom">
            <rect x={zoom.box.x} y={zoom.box.y} width={zoom.box.w} height={zoom.box.h} rx={14} />
          </clipPath>
        )}
      </defs>
      <Scene {...common} frame={main} detailed={!zoom} sizes mark={zoom ? 0.62 : 1} bounds={{ x: 0, y: 0, w: PANEL_VIEW_W, h: PANEL_VIEW_H }} grab={grab(main)} onKey={onKey} />
      {zoom && (() => {
        const { box, area, onRight } = zoom;
        const [x0, x1] = [main.ox + area.x0 * main.s, main.ox + area.x1 * main.s];
        const [y0, y1] = [main.oy + area.y0 * main.s, main.oy + area.y1 * main.s];
        const from = onRight ? x1 : x0;
        const to = onRight ? box.x : box.x + box.w;
        const w = zoomed.length * 6 + 34;
        return (
          <g data-testid="room-panel-zoom" aria-hidden="true">
            <rect className="aq-rp-lens" x={x0} y={y0} width={x1 - x0} height={y1 - y0} rx={6} />
            <path className="aq-rp-lens-ray" d={`M${from} ${y0}L${to} ${box.y + 14}M${from} ${y1}L${to} ${box.y + box.h - 14}`} />
            <g clipPath="url(#aq-rp-zoom)">
              <rect className="aq-rp-ground" x={box.x} y={box.y} width={box.w} height={box.h} />
              <Scene {...common} frame={zoom} detailed sizes={false} mark={1.25} bounds={box} grab={grab(zoom)} />
            </g>
            <rect className="aq-rp-zoom-edge" x={box.x} y={box.y} width={box.w} height={box.h} rx={14} />
            <g className="aq-rp-chip" data-light>
              <rect x={box.x + 10} y={box.y + box.h - 30} width={w} height={20} rx={10} />
              <text textAnchor="middle" x={box.x + 10 + w / 2} y={box.y + box.h - 16}>{zoomed}</text>
            </g>
          </g>
        );
      })()}
    </svg>
  );
}
