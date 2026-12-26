/**
 * „Bármilyen alak · 3D”: az alaprajz szerkesztője. A sarkok, a hangfalak, a hallgató és a bútorok húzhatók, billentyűvel
 * is mozgathatók; a kijelölt falon a + új sarkot tesz, a Delete a kijelölt sarkot veszi le.
 */
import { useRef, useState, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";
import { FURNITURE, furnitureParts, furnitureSize } from "@/dsp/roomFurnish";
import { wallDistances } from "@/dsp/roomDistance";
import { insidePlan, planOutline, SHAPE_LIMITS, shapeBounds, wallPoints } from "@/dsp/roomShape";
import type { RoomPlace } from "@/dsp/roomModes";
import { useAppStore } from "@/store/appStore";
import { PLACE_LABEL_KEY } from "@/views/measure/RoomPlanDrawing";
import { useRoomShapeStore } from "@/views/measure/roomShapeStore";
import type { T } from "@/views/measure/useMeasureModel";

const W = 860;
const H = 560;
const PAD = 64;
/** A nagy rajzon a falak neve is kifér oldalt. */
const PAD_NAMED = 88;

interface View {
  k: number;
  ox: number;
  oy: number;
}

const PLACES: readonly RoomPlace[] = ["left", "right", "listener"];

export function ShapePlanEditor({ t, compact = false }: { t: T; compact?: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const shape = useRoomShapeStore((s) => s.shape);
  const places = useRoomShapeStore((s) => s.places);
  const furniture = useRoomShapeStore((s) => s.furniture);
  const selectedWall = useRoomShapeStore((s) => s.selectedWall);
  const selectedFurniture = useRoomShapeStore((s) => s.selectedFurniture);
  const selectedPlace = useRoomShapeStore((s) => s.selectedPlace);
  const placeWalls = useRoomShapeStore((s) => s.placeWalls);
  const st = useRoomShapeStore.getState();
  const svg = useRef<SVGSVGElement | null>(null);
  // Húzás közben a nézet áll, hogy a rajz ne ugráljon az egér alatt
  const [held, setHeld] = useState<View | null>(null);

  const line = planOutline(shape);
  const b = shapeBounds(line);
  const k = Math.min((W - 2 * (compact ? PAD : PAD_NAMED)) / (b.x1 - b.x0), (H - 2 * PAD) / (b.y1 - b.y0));
  const fit: View = { k, ox: W / 2 - ((b.x0 + b.x1) / 2) * k, oy: H / 2 - ((b.y0 + b.y1) / 2) * k };
  const v = held ?? fit;
  const X = (x: number) => v.ox + x * v.k;
  const Y = (y: number) => v.oy + y * v.k;
  const len = (m: number) => `${m.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 })} m`;

  const toRoom = (e: PointerEvent) => {
    const r = svg.current!.getBoundingClientRect();
    const s = Math.max(W / r.width, H / r.height);
    // preserveAspectRatio="xMidYMid meet": a rajz középen áll a dobozában
    const px = (e.clientX - r.left - (r.width - W / s) / 2) * s;
    const py = (e.clientY - r.top - (r.height - H / s) / 2) * s;
    return { x: (px - v.ox) / v.k, y: (py - v.oy) / v.k };
  };

  const drag = (move: (p: { x: number; y: number }) => void, at: { x: number; y: number }) => ({
    onPointerDown: (e: PointerEvent<SVGGElement>) => {
      if (e.button !== 0) return;
      e.stopPropagation();
      const g = e.currentTarget;
      const from = toRoom(e);
      const off = { x: at.x - from.x, y: at.y - from.y };
      g.setPointerCapture?.(e.pointerId);
      setHeld(v);
      st.setDragging(true);
      const onMove = (ev: globalThis.PointerEvent) => {
        const p = toRoom(ev as unknown as PointerEvent);
        move({ x: p.x + off.x, y: p.y + off.y });
      };
      const done = () => {
        g.removeEventListener("pointermove", onMove);
        g.removeEventListener("pointerup", done);
        g.removeEventListener("pointercancel", done);
        setHeld(null);
        useRoomShapeStore.getState().setDragging(false);
      };
      g.addEventListener("pointermove", onMove);
      g.addEventListener("pointerup", done);
      g.addEventListener("pointercancel", done);
    },
  });

  const keys =
    (at: { x: number; y: number }, move: (p: { x: number; y: number }) => void, remove?: () => void, rotate?: () => void) => (e: KeyboardEvent) => {
      const s = e.shiftKey ? 0.01 : 0.05;
      const d: Record<string, [number, number]> = { ArrowLeft: [-s, 0], ArrowRight: [s, 0], ArrowUp: [0, -s], ArrowDown: [0, s] };
      const step = d[e.key];
      if (step) move({ x: at.x + step[0], y: at.y + step[1] });
      else if ((e.key === "Delete" || e.key === "Backspace") && remove) remove();
      else if ((e.key === "r" || e.key === "R") && rotate) rotate();
      else return;
      e.preventDefault();
      e.stopPropagation();
    };

  const n = shape.corners.length;
  const slopes: ReactNode[] = shape.slopes.map((s) => {
    const a = shape.corners[s.wall]!;
    const c = shape.corners[(s.wall + 1) % n]!;
    const l = Math.hypot(c.x - a.x, c.y - a.y);
    // A ferde rész sávja a fal mentén, a belső oldalon
    const nx = -(c.y - a.y) / l;
    const ny = (c.x - a.x) / l;
    const mx = (a.x + c.x) / 2;
    const my = (a.y + c.y) / 2;
    const side = insidePlan(shape.corners, mx + nx * 0.02, my + ny * 0.02) ? 1 : -1;
    const back = shape.arcs?.some((o) => o.wall === s.wall && o.out) ? wallPoints(shape, s.wall).reverse() : [c, a];
    const q = [...back.reverse(), { x: c.x + nx * s.width * side, y: c.y + ny * s.width * side }, { x: a.x + nx * s.width * side, y: a.y + ny * s.width * side }];
    return <polygon key={s.wall} points={q.map((p) => `${X(p.x)},${Y(p.y)}`).join(" ")} className="aq-shape-slope" data-on={s.wall === selectedWall || undefined} />;
  });

  const outline = line.map((p) => `${X(p.x)},${Y(p.y)}`).join(" ");
  return (
    <svg
      ref={svg}
      viewBox={`0 0 ${W} ${H}`}
      className={`aq-shape-plan ${compact ? "aq-shape-plan-small" : ""}`}
      role="group"
      aria-label={t("shape.planLabel")}
      data-testid="shape-plan"
      onPointerDown={() => st.selectFurniture(null)}
    >
      <defs>
        <clipPath id="aq-shape-clip">
          <polygon points={outline} />
        </clipPath>
      </defs>
      <polygon points={outline} className="aq-shape-floor" />
      <g clipPath="url(#aq-shape-clip)">{slopes}</g>

      {furniture.map((f, i) => {
        const [w] = furnitureSize(f);
        const part = furnitureParts(f)[0]!;
        const name = t(`shape.f.${f.kind}`);
        const move = (p: { x: number; y: number }) => st.updateFurniture(i, p);
        const h = drag(move, f);
        return (
          <g
            key={i}
            transform={`translate(${X(f.x)} ${Y(f.y)}) rotate(${f.turn})`}
            className="aq-shape-thing"
            data-on={i === selectedFurniture || undefined}
            tabIndex={0}
            role="button"
            aria-label={name}
            data-testid={`shape-furniture-${i}`}
            onFocus={() => st.selectFurniture(i)}
            onKeyDown={keys(f, move, () => st.removeFurniture(i), () => st.updateFurniture(i, { turn: f.turn + 15 }))}
            onPointerDown={(e) => {
              st.selectFurniture(i);
              h.onPointerDown(e);
            }}
          >
            {furnitureParts(f).map((q, k) => (
              <rect key={k} x={(q.x - q.w / 2) * v.k} y={(q.y - q.d / 2) * v.k} width={q.w * v.k} height={q.d * v.k} rx={f.kind === "rug" || f.kind === "panel" ? 2 : 6} data-kind={f.kind} />
            ))}
            {/* A fali elemek neve csak kijelölve látszik, különben egymásra csúsznának */}
            {!compact && w * v.k > 46 && (FURNITURE[f.kind].wall === undefined || i === selectedFurniture) && (
              <text transform={`translate(${part.x * v.k} ${part.y * v.k}) rotate(${-f.turn})`} dominantBaseline="central" textAnchor="middle">
                {name}
              </text>
            )}
          </g>
        );
      })}

      {shape.corners.map((a, i) => {
        const c = shape.corners[(i + 1) % n]!;
        const l = Math.hypot(c.x - a.x, c.y - a.y);
        const pts = wallPoints(shape, i);
        const path = pts.map((p) => `${X(p.x)},${Y(p.y)}`).join(" ");
        const arc = shape.arcs?.find((o) => o.wall === i);
        // Ívelt falnál a felirat és a + az ív közepén áll
        const half = pts.length / 2;
        const pm = pts.length > 2 ? pts[Math.floor(half)]! : { x: (a.x + c.x) / 2, y: (a.y + c.y) / 2 };
        const mx = X(pm.x);
        const my = Y(pm.y);
        const ox = ((c.y - a.y) / l) * 22;
        const oy = (-(c.x - a.x) / l) * (compact ? 22 : 32);   // két sor (név és hossz) a „+” gomb mellett is kifér
        // A felirat a szobán kívül áll
        const out = insidePlan(line, pm.x + ox / v.k / 2, pm.y + oy / v.k / 2) ? -1 : 1;
        const on = i === selectedWall;
        return (
          <g key={i} className="aq-shape-wall" data-on={on || undefined}>
            <polyline points={path} className="aq-shape-wall-line" />
            <polyline
              points={path}
              className="aq-shape-wall-hit"
              tabIndex={0}
              role="button"
              aria-pressed={on}
              aria-label={t("shape.wallN", { n: i + 1 }) + `, ${len(l)}`}
              onFocus={() => st.selectWall(i)}
              onPointerDown={(e) => {
                e.stopPropagation();
                st.selectWall(i);
              }}
              data-testid={`shape-wall-${i}`}
            />
            {shape.openings?.map(
              (o, k) =>
                o.wall === i && (
                  <line
                    key={k}
                    x1={X(a.x + ((c.x - a.x) / l) * o.start)}
                    y1={Y(a.y + ((c.y - a.y) / l) * o.start)}
                    x2={X(a.x + ((c.x - a.x) / l) * (o.start + o.width))}
                    y2={Y(a.y + ((c.y - a.y) / l) * (o.start + o.width))}
                    className="aq-shape-opening"
                    data-window={o.window || undefined}
                    data-testid={`shape-opening-${k}`}
                  />
                )
            )}
            {(!compact || on) && l * v.k > 34 && (
              <text x={mx + ox * out} y={my + oy * out} dominantBaseline="central" textAnchor={ox * out > 6 ? "start" : ox * out < -6 ? "end" : "middle"}>
                {!compact && (
                  <tspan x={mx + ox * out} dy="-0.6em">
                    {t("shape.wallN", { n: i + 1 })}
                  </tspan>
                )}
                <tspan x={mx + ox * out} dy={compact ? 0 : "1.2em"}>
                  {arc ? `R ${len(Math.max(arc.radius, l / 2))}` : len(l)}
                </tspan>
              </text>
            )}
            {on && !compact && n < SHAPE_LIMITS.corners.max && l * v.k > 40 && (
              <g
                className="aq-shape-add"
                transform={`translate(${mx} ${my})`}
                tabIndex={0}
                role="button"
                aria-label={t("shape.addCorner")}
                data-testid="shape-add-corner"
                onPointerDown={(e) => {
                  e.stopPropagation();
                  st.splitWall(i);
                }}
                onKeyDown={(e) => {
                  if (e.key !== "Enter" && e.key !== " ") return;
                  e.preventDefault();
                  st.splitWall(i);
                }}
              >
                <title>{t("shape.addCorner")}</title>
                <circle r={10} />
                <path d="M-4.5 0H4.5M0 -4.5V4.5" />
              </g>
            )}
          </g>
        );
      })}

      {!compact && selectedPlace && (
        <g className="aq-shape-dims" data-testid="shape-dims">
          {wallDistances(shape, places[selectedPlace], placeWalls[selectedPlace]).map((q) => {
            const [x0, y0, x1, y1] = [X(q.foot.x), Y(q.foot.y), X(places[selectedPlace].x), Y(places[selectedPlace].y)];
            const upright = Math.abs(y1 - y0) >= Math.abs(x1 - x0);
            return (
              <g key={q.wall}>
                <line x1={x0} y1={y0} x2={x1} y2={y1} />
                <text x={(x0 + x1) / 2 + (upright ? 8 : 0)} y={(y0 + y1) / 2 + (upright ? 0 : -9)} dominantBaseline={upright ? "central" : undefined} textAnchor={upright ? "start" : "middle"}>
                  {len(q.distance)}
                </text>
              </g>
            );
          })}
        </g>
      )}

      {PLACES.map((place) => {
        const key = PLACE_LABEL_KEY[place];
        const p = places[place];
        const move = (q: { x: number; y: number }) => st.movePlace(place, { ...p, ...q });
        const h = drag(move, p);
        return (
          <g
            key={place}
            className="aq-shape-place"
            transform={`translate(${X(p.x)} ${Y(p.y)})`}
            tabIndex={0}
            role="button"
            aria-label={`${t(key)}, ${len(p.x - b.x0)} × ${len(p.y - b.y0)}`}
            data-testid={`shape-place-${place}`}
            data-on={place === selectedPlace || undefined}
            onFocus={() => st.selectPlace(place)}
            onKeyDown={keys(p, move)}
            onPointerDown={(e) => {
              st.selectPlace(place);
              h.onPointerDown(e);
            }}
          >
            <circle r={18} className="aq-shape-hit" />
            {place === "listener" ? <circle r={9} data-place="listener" /> : <rect x={-9} y={-8} width={18} height={16} rx={3} />}
            {!compact && (
              <text y={24} textAnchor="middle">
                {t(key)}
              </text>
            )}
          </g>
        );
      })}

      {!compact &&
        shape.corners.map((p, i) => {
          const move = (q: { x: number; y: number }) => void st.moveCorner(i, q);
          return (
            <g
              key={i}
              className="aq-shape-corner"
              transform={`translate(${X(p.x)} ${Y(p.y)})`}
              tabIndex={0}
              role="button"
              aria-label={t("shape.cornerN", { n: i + 1 })}
              data-testid={`shape-corner-${i}`}
              onKeyDown={keys(p, move, () => st.removeCorner(i))}
              onDoubleClick={() => st.removeCorner(i)}
              {...drag(move, p)}
            >
              <title>{t("shape.cornerHint")}</title>
              <circle r={16} className="aq-shape-hit" />
              <circle r={6.5} />
            </g>
          );
        })}
    </svg>
  );
}
