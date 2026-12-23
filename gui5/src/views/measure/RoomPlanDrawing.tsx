import { useRef, type KeyboardEvent, type PointerEvent } from "react";
import type { RoomLayout, RoomPlace, RoomPoint } from "@/dsp/roomModes";
import { useAppStore } from "@/store/appStore";
import type { T } from "@/views/measure/useMeasureModel";

/** A rajz saját egységei; a böngésző a kerethez méretezi. */
const VIEW_W = 560;
const VIEW_H = 384;
/** Hely a falak feliratának a szoba körül. */
const MARGIN_X = 90;
const MARGIN_Y = 30;
/** Egy felirat becsült fél szélessége. */
const LABEL_HALF_W = 46;
const STEP_M = 0.05;
const FINE_STEP_M = 0.01;

const PLACES = ["left", "right", "listener"] as const;
const ARROWS: Record<string, [number, number]> = {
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

/**
 * A szoba felülnézete: elöl (fent) a hangfalak fala. A két hangfal és a hallgató egérrel, ujjal és nyilakkal mozgatható;
 * a rajz csak jelzi a mozgatást, a helyet a szülő őrzi.
 */
export function RoomPlanDrawing({
  layout,
  onMove,
  onDragChange,
  t,
}: {
  layout: RoomLayout;
  onMove: (place: RoomPlace, to: RoomPoint) => void;
  onDragChange: (dragging: boolean) => void;
  t: T;
}) {
  const lang = useAppStore((s) => s.lang);
  const svgRef = useRef<SVGSVGElement | null>(null);
  /** A fogás helye a jelhez képest (m), hogy a jel ne ugorjon a mutató alá. */
  const grab = useRef<{ place: RoomPlace; dx: number; dy: number } | null>(null);

  const { width, depth } = layout.room;
  const s = Math.min((VIEW_W - 2 * MARGIN_X) / width, (VIEW_H - 2 * MARGIN_Y) / depth);
  const x0 = (VIEW_W - width * s) / 2;
  const y0 = (VIEW_H - depth * s) / 2;
  const x1 = x0 + width * s;
  const y1 = y0 + depth * s;

  const toRoom = (e: PointerEvent): { x: number; y: number } => {
    const box = svgRef.current!.getBoundingClientRect();
    const k = Math.min(box.width / VIEW_W, box.height / VIEW_H) || 1;
    const vx = (e.clientX - box.left - (box.width - VIEW_W * k) / 2) / k;
    const vy = (e.clientY - box.top - (box.height - VIEW_H * k) / 2) / k;
    return { x: (vx - x0) / s, y: (vy - y0) / s };
  };

  const onDown = (place: RoomPlace) => (e: PointerEvent<SVGGElement>) => {
    if (e.button !== 0) return;
    const p = toRoom(e);
    grab.current = { place, dx: layout[place].x - p.x, dy: layout[place].y - p.y };
    e.currentTarget.setPointerCapture?.(e.pointerId);
    onDragChange(true);
  };
  const onDrag = (e: PointerEvent<SVGGElement>) => {
    const g = grab.current;
    if (!g) return;
    const p = toRoom(e);
    onMove(g.place, { x: p.x + g.dx, y: p.y + g.dy, z: layout[g.place].z });
  };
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

  return (
    <svg
      ref={svgRef}
      viewBox={`0 0 ${VIEW_W} ${VIEW_H}`}
      direction="ltr"
      className="block w-full h-[384px] touch-none select-none"
      role="group"
      aria-label={t("roomplan.drawing")}
      data-testid="room-plan-drawing"
    >
      <rect x={x0} y={y0} width={width * s} height={depth * s} fill="var(--surface-1)" stroke="var(--ink)" strokeWidth={4} />
      <path d={`M${VIEW_W / 2} ${y0}V${y1}`} stroke="var(--border-strong)" strokeDasharray="4 5" />
      <g fill="var(--ink-muted)" fontSize={11}>
        <text x={VIEW_W / 2} y={y0 - 10} textAnchor="middle">{t("roomplan.wallFront")}</text>
        <text x={VIEW_W / 2} y={y1 + 19} textAnchor="middle">{t("roomplan.wallBack")}</text>
        <text x={x0 - 10} y={VIEW_H / 2} textAnchor="end">{t("roomplan.wallLeft")}</text>
        <text x={x1 + 10} y={VIEW_H / 2}>{t("roomplan.wallRight")}</text>
        <text x={VIEW_W / 2 + 6} y={y1 - 8}>{t("roomplan.midline")}</text>
      </g>
      {PLACES.map((place) => {
        const p = layout[place];
        const px = x0 + p.x * s;
        const py = y0 + p.y * s;
        const name = t(PLACE_LABEL_KEY[place]);
        // A felirat a falnál álló jelnél is a szobán belül marad; a hátsó falnál a jel fölé kerül.
        const labelX = Math.min(Math.max(0, x0 + LABEL_HALF_W - px), x1 - LABEL_HALF_W - px);
        return (
          <g
            key={place}
            transform={`translate(${px} ${py})`}
            role="button"
            tabIndex={0}
            aria-label={t("roomplan.placeAria", { name, x: p.x.toLocaleString(lang), y: p.y.toLocaleString(lang) })}
            className="group cursor-grab active:cursor-grabbing outline-none"
            onPointerDown={onDown(place)}
            onPointerMove={onDrag}
            onPointerUp={onUp}
            onPointerCancel={onUp}
            onLostPointerCapture={onUp}
            onKeyDown={onKey(place)}
            data-testid={`room-plan-${place}`}
          >
            <circle r={22} fill="transparent" strokeWidth={3} className="group-focus-visible:stroke-(--focus)" />
            {place === "listener" ? (
              <circle r={11} fill="var(--accent)" stroke="var(--accent-text)" strokeWidth={2} />
            ) : (
              <rect x={-13} y={-10} width={26} height={20} rx={3} fill="var(--ink)" />
            )}
            <text
              x={labelX}
              y={py + 34 > y1 ? -17 : 27}
              textAnchor="middle"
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
