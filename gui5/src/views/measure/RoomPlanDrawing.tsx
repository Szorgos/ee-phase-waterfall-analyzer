import { useRef, type KeyboardEvent, type PointerEvent } from "react";
import type { RoomLayout, RoomPlace, RoomPoint, RoomSize } from "@/dsp/roomModes";
import { OPENING_MIN, wallLength, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { openingName } from "@/views/measure/RoomPlanOpenings";
import type { T } from "@/views/measure/useMeasureModel";

/** A rajz saját egységei; a böngésző a kerethez méretezi. */
export const VIEW_W = 560;
export const VIEW_H = 384;
/** Hely a falak feliratának a szoba körül. */
const MARGIN_X = 90;
const MARGIN_Y = 40;
/** Egy felirat becsült fél szélessége. */
const LABEL_HALF_W = 46;
/** A szoba helye a rajzon; `s`: rajzegység méterenként. A térkép is ezzel rajzol. */
export function planGeometry({ width, depth }: Pick<RoomSize, "width" | "depth">) {
  const s = Math.min((VIEW_W - 2 * MARGIN_X) / width, (VIEW_H - 2 * MARGIN_Y) / depth);
  const x0 = (VIEW_W - width * s) / 2;
  const y0 = (VIEW_H - depth * s) / 2;
  return { s, x0, y0, x1: x0 + width * s, y1: y0 + depth * s };
}
/** Egy rajzegység mérete (px) a megadott keretben: a rajz középen, arányosan fér bele. */
export const viewScale = (w: number, h: number) => Math.min(w / VIEW_W, h / VIEW_H) || 1;

export const STEP_M = 0.05;
export const FINE_STEP_M = 0.01;

const PLACES = ["left", "right", "listener"] as const;
export const ARROWS: Record<string, [number, number]> = {
  ArrowLeft: [-1, 0],
  ArrowRight: [1, 0],
  ArrowUp: [0, -1],
  ArrowDown: [0, 1],
};

export const PLACE_LABEL_KEY: Record<RoomPlace, string> = {
  left: "roomplan.left",
  right: "roomplan.right",
  listener: "roomplan.listener",
};

const WALL_KEY: Record<RoomWall, string> = {
  left: "roomplan.wallLeft",
  right: "roomplan.wallRight",
  front: "roomplan.wallFront",
  back: "roomplan.wallBack",
};

/** Mit fogott meg a felhasználó: egy helyet, vagy egy nyílást (egészben, illetve az egyik végénél). */
type Grab =
  | { kind: "place"; place: RoomPlace; dx: number; dy: number }
  | { kind: "opening"; index: number; part: "all" | "start" | "end"; off: number };

const isSideWall = (wall: RoomWall) => wall === "left" || wall === "right";

/** Egy felirat helye a jeléhez képest (rajzegység), a szöveg igazításával és a rajzon elfoglalt dobozával. */
export interface LabelSpot {
  x: number;
  y: number;
  anchor: "middle" | "start" | "end";
  /** bal, felső, jobb, alsó él a rajz egységeiben */
  box: [number, number, number, number];
}

/** A jel (hangfal vagy hallgató) rajza ekkora sugarú körben fér el. */
const MARK_R = 15;
/** Egy felirat becsült fél szélessége a szövege hosszából (12 px-es félkövér betű). */
const labelHalfW = (name: string) => Math.max(20, name.length * 3.6 + 3);
const overlap = (a: readonly number[], b: readonly number[]) =>
  a[0]! < b[2]! && b[0]! < a[2]! && a[1]! < b[3]! && b[1]! < a[3]!;

/**
 * A három felirat helye úgy, hogy közel álló hangfalaknál és hallgatónál se csússzanak egymásra, és ne takarják a
 * másik jelét (P6, 2026-12-24). Alaphelyzetben minden felirat a jele alatt van, középre igazítva (a hátsó falnál
 * fölötte), ahogy eddig; ütközéskor sorban ezek jönnek: alul kifelé tolva, fölül, fölül kifelé tolva, a jel mellett
 * kívül, a jel mellett belül. A három feliratra együtt a legkisebb költségű ütközésmentes elrendezést választja.
 */
export function placeLabelSpots(layout: RoomLayout, names: Record<RoomPlace, string>): Record<RoomPlace, LabelSpot> {
  const { s, x0, y0, x1, y1 } = planGeometry(layout.room);
  const at = (place: RoomPlace): [number, number] => [x0 + layout[place].x * s, y0 + layout[place].y * s];
  const marks = PLACES.map((place) => {
    const [px, py] = at(place);
    return { place, px, py, box: [px - MARK_R, py - MARK_R, px + MARK_R, py + MARK_R] as const };
  });

  const options = (place: RoomPlace): Array<LabelSpot & { cost: number }> => {
    const [px, py] = at(place);
    const hw = labelHalfW(names[place]);
    // kifelé: a másik hangfaltól (a hallgatónál a közelebbi hangfaltól) távolodva
    const others = marks.filter((m) => m.place !== place && (place === "listener" || m.place !== "listener"));
    const near = others.reduce((a, b) => (Math.abs(b.px - px) < Math.abs(a.px - px) ? b : a));
    const out = px < near.px || (px === near.px && place === "left") ? -1 : 1;
    // középre igazítva a felirat a falnál álló jelnél is a szobán belül marad
    const cx = Math.min(Math.max(0, x0 + LABEL_HALF_W - px), x1 - LABEL_HALF_W - px);
    const nearBack = py + 34 > y1;
    const raw: Array<[number, number, LabelSpot["anchor"], number]> = [
      [cx, 27, "middle", nearBack ? 100 : 0],
      [-out * 14, 27, out < 0 ? "end" : "start", nearBack ? 101 : 1],
      [cx, -17, "middle", nearBack ? 0 : 3],
      [-out * 14, -17, out < 0 ? "end" : "start", nearBack ? 1 : 4],
      [out * 20, 4, out < 0 ? "end" : "start", 5],
      [-out * 20, 4, out < 0 ? "start" : "end", 6],
    ];
    return raw.map(([x, y, anchor, base]) => {
      const l = px + x - (anchor === "middle" ? hw : anchor === "end" ? 2 * hw : 0);
      const box: LabelSpot["box"] = [l, py + y - 11, l + 2 * hw, py + y + 3];
      // a szobán kívülre lógó felirat csak végső esetben
      const outside = box[0] < x0 - 1 || box[2] > x1 + 1 || box[1] < y0 - 1 || box[3] > y1 + 1;
      const onMark = marks.filter((m) => m.place !== place && overlap(box, m.box)).length;
      return { x, y, anchor, box, cost: base + (outside ? 100 : 0) + onMark * 1000 };
    });
  };

  const [L, R, H] = PLACES.map(options) as [ReturnType<typeof options>, ReturnType<typeof options>, ReturnType<typeof options>];
  let best: { cost: number; pick: [LabelSpot, LabelSpot, LabelSpot] } | null = null;
  for (const a of L) {
    for (const b of R) {
      for (const c of H) {
        const clash = Number(overlap(a.box, b.box)) + Number(overlap(a.box, c.box)) + Number(overlap(b.box, c.box));
        const cost = a.cost + b.cost + c.cost + clash * 1000;
        if (!best || cost < best.cost) best = { cost, pick: [a, b, c] };
      }
    }
  }
  const strip = ({ x, y, anchor, box }: LabelSpot): LabelSpot => ({ x, y, anchor, box });
  return { left: strip(best!.pick[0]), right: strip(best!.pick[1]), listener: strip(best!.pick[2]) };
}

/** A fal ép szakaszai (m), a nyílások nélkül. */
export function solidParts(length: number, openings: readonly RoomOpening[]): Array<[number, number]> {
  const parts: Array<[number, number]> = [];
  let at = 0;
  for (const o of [...openings].sort((a, b) => a.start - b.start)) {
    if (o.start > at) parts.push([at, o.start]);
    at = Math.max(at, o.start + o.width);
  }
  if (at < length) parts.push([at, length]);
  return parts;
}

/**
 * A szoba felülnézete: elöl (fent) a hangfalak fala. A két hangfal és a hallgató egérrel, ujjal és nyilakkal mozgatható,
 * a nyílás a falon tolható és a két végénél átméretezhető; a rajz csak jelzi a mozgatást, a helyet a szülő őrzi.
 */
export function RoomPlanDrawing({
  layout,
  openings,
  onMove,
  onOpening,
  onDragChange,
  overMap = false,
  t,
}: {
  layout: RoomLayout;
  openings: readonly RoomOpening[];
  onOpening: (index: number, patch: Partial<RoomOpening>) => void;
  onMove: (place: RoomPlace, to: RoomPoint) => void;
  onDragChange: (dragging: boolean) => void;
  /** Térkép van a rajz alatt: a szoba átlátszó, a jelek és a feliratok világos vagy sötét szegélyt kapnak. */
  overMap?: boolean;
  t: T;
}) {
  const lang = useAppStore((s) => s.lang);
  const svgRef = useRef<SVGSVGElement | null>(null);
  /** A fogás helye a jelhez képest (m), hogy a jel ne ugorjon a mutató alá. */
  const grab = useRef<Grab | null>(null);

  const { width, depth } = layout.room;
  const { s, x0, y0, x1, y1 } = planGeometry(layout.room);

  const toRoom = (e: PointerEvent): { x: number; y: number } => {
    const box = svgRef.current!.getBoundingClientRect();
    const k = viewScale(box.width, box.height);
    const vx = (e.clientX - box.left - (box.width - VIEW_W * k) / 2) / k;
    const vy = (e.clientY - box.top - (box.height - VIEW_H * k) / 2) / k;
    return { x: (vx - x0) / s, y: (vy - y0) / s };
  };

  const onDown = (place: RoomPlace) => (e: PointerEvent<SVGGElement>) => {
    if (e.button !== 0) return;
    const p = toRoom(e);
    grab.current = { kind: "place", place, dx: layout[place].x - p.x, dy: layout[place].y - p.y };
    e.currentTarget.setPointerCapture?.(e.pointerId);
    onDragChange(true);
  };
  const onDrag = (e: PointerEvent<SVGGElement>) => {
    const g = grab.current;
    if (!g) return;
    const p = toRoom(e);
    if (g.kind === "place") {
      onMove(g.place, { x: p.x + g.dx, y: p.y + g.dy, z: layout[g.place].z });
      return;
    }
    const o = openings[g.index];
    if (o) shapeOpening(g.index, g.part, (isSideWall(o.wall) ? p.y : p.x) + g.off);
  };
  /** A nyílás eltolása (`all`: az eleje kerül `at`-ra) vagy az egyik végének áthelyezése; a másik vége marad. */
  const shapeOpening = (index: number, part: "all" | "start" | "end", at: number) => {
    const o = openings[index]!;
    const len = wallLength(layout.room, o.wall);
    const end = o.start + o.width;
    if (part === "all") onOpening(index, { start: Math.min(Math.max(at, 0), len - o.width) });
    else if (part === "end") onOpening(index, { width: Math.min(Math.max(at, o.start + OPENING_MIN.width), len) - o.start });
    else {
      const start = Math.min(Math.max(at, 0), end - OPENING_MIN.width);
      onOpening(index, { start, width: end - start });
    }
  };
  const partAt = (o: RoomOpening, part: "all" | "start" | "end") => (part === "end" ? o.start + o.width : o.start);
  const onOpeningDown = (index: number, part: "all" | "start" | "end") => (e: PointerEvent<SVGGElement>) => {
    if (e.button !== 0) return;
    const o = openings[index]!;
    const p = toRoom(e);
    grab.current = { kind: "opening", index, part, off: partAt(o, part) - (isSideWall(o.wall) ? p.y : p.x) };
    e.currentTarget.setPointerCapture?.(e.pointerId);
    onDragChange(true);
  };
  const onOpeningKey = (index: number, part: "all" | "start" | "end") => (e: KeyboardEvent) => {
    const o = openings[index]!;
    const dir = ARROWS[e.key]?.[isSideWall(o.wall) ? 1 : 0];
    if (!dir) return;
    e.preventDefault();
    shapeOpening(index, part, partAt(o, part) + dir * (e.shiftKey ? FINE_STEP_M : STEP_M));
  };
  const handlers = (down: (e: PointerEvent<SVGGElement>) => void, key: (e: KeyboardEvent) => void) => ({
    onPointerDown: down,
    onPointerMove: onDrag,
    onPointerUp: () => onUp(),
    onPointerCancel: () => onUp(),
    onLostPointerCapture: () => onUp(),
    onKeyDown: key,
  });
  /** Egy falpont a rajzon: `at` m a fal mentén, `out` rajzegység kifelé. */
  const onWall = (wall: RoomWall, at: number, out = 0): [number, number] =>
    wall === "left" ? [x0 - out, y0 + at * s]
    : wall === "right" ? [x1 + out, y0 + at * s]
    : wall === "front" ? [x0 + at * s, y0 - out]
    : [x0 + at * s, y1 + out];
  const onUp = () => {
    if (!grab.current) return;
    grab.current = null;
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

  /** Az elfordulás szöge: a jel alaphelyzetben a hátsó fal felé néz. */
  const toListener = (p: RoomPoint) =>
    Math.round((Math.atan2(layout.listener.y - p.y, layout.listener.x - p.x) * 180) / Math.PI - 90);

  // P6: a három felirat helye együtt, hogy közel álló jeleknél se fedjék egymást
  const labelSpots = placeLabelSpots(layout, {
    left: t(PLACE_LABEL_KEY.left),
    right: t(PLACE_LABEL_KEY.right),
    listener: t(PLACE_LABEL_KEY.listener),
  });

  const halo = overMap
    ? ({ stroke: "var(--surface-1)", strokeWidth: 4, strokeLinejoin: "round", paintOrder: "stroke" } as const)
    : {};

  return (
    <svg
      ref={svgRef}
      viewBox={`0 0 ${VIEW_W} ${VIEW_H}`}
      direction="ltr"
      className="relative block w-full h-[384px] touch-none select-none"
      role="group"
      aria-label={t("roomplan.drawing")}
      data-testid="room-plan-drawing"
    >
      <rect x={x0} y={y0} width={width * s} height={depth * s} fill={overMap ? "none" : "var(--surface-1)"} />
      {(["left", "right", "front", "back"] as const).map((wall) => (
        <path
          key={wall}
          d={solidParts(wallLength(layout.room, wall), openings.filter((o) => o.wall === wall))
            .map(([a, b]) => `M${onWall(wall, a).join(" ")}L${onWall(wall, b).join(" ")}`)
            .join("")}
          stroke="var(--ink)"
          strokeWidth={4}
          strokeLinecap="square"
          data-testid={`room-plan-wall-${wall}`}
        />
      ))}
      <path d={`M${VIEW_W / 2} ${y0}V${y1}`} stroke="var(--border-strong)" strokeDasharray="4 5" />
      <g fill="var(--ink-muted)" fontSize={11}>
        <text x={VIEW_W / 2} y={y0 - 10} textAnchor="middle">{t("roomplan.wallFront")}</text>
        <text x={VIEW_W / 2} y={y1 + 19} textAnchor="middle">{t("roomplan.wallBack")}</text>
        <text x={x0 - 10} y={VIEW_H / 2} textAnchor="end">{t("roomplan.wallLeft")}</text>
        <text x={x1 + 10} y={VIEW_H / 2}>{t("roomplan.wallRight")}</text>
        <text x={VIEW_W / 2 + 6} y={y1 - 8} {...(overMap ? { ...halo, fill: "var(--ink)" } : {})}>{t("roomplan.midline")}</text>
      </g>
      {openings.map((o, i) => {
        const side = isSideWall(o.wall);
        const name = openingName(t, i, openings.length);
        const mid = o.start + o.width / 2;
        const [mx, my] = onWall(o.wall, mid);
        const long = o.width * s;
        // A fal nevével egy magasságban a két felirat összeérne: ilyenkor a nyílásé lejjebb kerül.
        const sideY = Math.abs(my - VIEW_H / 2) < 15 ? VIEW_H / 2 + 16 : my + 4;
        const [lx, ly] = side
          ? [o.wall === "left" ? x0 - 14 : x1 + 14, sideY]
          : [mx, o.wall === "front" ? y0 - 24 : y1 + 33];
        const info = { name, wall: t(WALL_KEY[o.wall]), m: o.width.toLocaleString(lang) };
        return (
          <g key={i} data-testid={`room-plan-opening-${i}`}>
            <g
              role="button"
              tabIndex={0}
              aria-label={t("roomplan.openingAria", info)}
              className="group cursor-grab active:cursor-grabbing outline-none"
              data-testid={`room-plan-opening-${i}-move`}
              {...handlers(onOpeningDown(i, "all"), onOpeningKey(i, "all"))}
            >
              <rect
                x={side ? mx - 9 : mx - long / 2}
                y={side ? my - long / 2 : my - 9}
                width={side ? 18 : long}
                height={side ? long : 18}
                fill="transparent"
                strokeWidth={2}
                className="group-focus-visible:stroke-(--focus)"
              />
            </g>
            <text
              x={lx}
              y={ly}
              textAnchor={side ? (o.wall === "left" ? "end" : "start") : "middle"}
              fontSize={12}
              fontWeight={600}
              fill="var(--accent-text)"
            >
              {name}
            </text>
            {(["start", "end"] as const).map((part) => {
              const [hx, hy] = onWall(o.wall, partAt(o, part));
              return (
                <g
                  key={part}
                  role="button"
                  tabIndex={0}
                  aria-label={t(part === "start" ? "roomplan.openingStartAria" : "roomplan.openingEndAria", info)}
                  className={`group outline-none ${side ? "cursor-ns-resize" : "cursor-ew-resize"}`}
                  data-testid={`room-plan-opening-${i}-${part}-handle`}
                  {...handlers(onOpeningDown(i, part), onOpeningKey(i, part))}
                >
                  <circle cx={hx} cy={hy} r={11} fill="transparent" strokeWidth={2} className="group-focus-visible:stroke-(--focus)" />
                  <path
                    d={side ? `M${hx - 7} ${hy}H${hx + 7}` : `M${hx} ${hy - 7}V${hy + 7}`}
                    stroke="var(--accent-text)"
                    strokeWidth={4}
                    strokeLinecap="round"
                  />
                </g>
              );
            })}
          </g>
        );
      })}
      {PLACES.map((place) => {
        const p = layout[place];
        const px = x0 + p.x * s;
        const py = y0 + p.y * s;
        const name = t(PLACE_LABEL_KEY[place]);
        // A felirat a falnál álló jelnél is a szobán belül marad, a hátsó falnál a jel fölé kerül, és nem csúszik
        // rá a másik két feliratra vagy jelre (placeLabelSpots).
        const label = labelSpots[place];
        return (
          <g
            key={place}
            transform={`translate(${px} ${py})`}
            role="button"
            tabIndex={0}
            aria-label={t("roomplan.placeAria", { name, x: p.x.toLocaleString(lang), y: p.y.toLocaleString(lang) })}
            className="group cursor-grab active:cursor-grabbing outline-none"
            {...handlers(onDown(place), onKey(place))}
            data-testid={`room-plan-${place}`}
          >
            <circle r={22} fill="transparent" strokeWidth={3} className="group-focus-visible:stroke-(--focus)" />
            {overMap && place === "listener" && <circle r={15} fill="var(--surface-1)" />}
            {place === "listener" ? (
              <circle r={11} fill="var(--accent)" stroke="var(--accent-text)" strokeWidth={2} />
            ) : (
              // Hangfal: a szélesebb, kiemelt oldala az eleje, ez néz a hallgató felé
              <g transform={`rotate(${toListener(p)})`} data-testid={`room-plan-${place}-body`}>
                {overMap && <path d="M-8 -10H8L13 9H-13Z" stroke="var(--surface-1)" strokeWidth={8} strokeLinejoin="round" />}
                <path d="M-8 -10H8L13 7H-13Z" fill="var(--ink)" />
                <path d="M-13 9H13" stroke="var(--ink)" strokeWidth={3} strokeLinecap="round" />
              </g>
            )}
            <text
              x={label.x}
              y={label.y}
              textAnchor={label.anchor}
              data-testid={`room-plan-${place}-label`}
              fontSize={12}
              fontWeight={600}
              fill="var(--ink)"
              stroke="var(--surface-1)"
              strokeWidth={4}
              strokeLinejoin="round"
              paintOrder="stroke"
            >
              {name}
            </text>
          </g>
        );
      })}
    </svg>
  );
}
