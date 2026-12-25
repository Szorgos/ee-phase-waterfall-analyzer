import { strengthOf, type PanelPlan } from "@/dsp/firstReflections";
import type { RoomLayout } from "@/dsp/roomModes";
import type { RoomWall } from "@/dsp/roomOpening";

/** A „Panelhelyek” felülnézet saját egységei; a böngésző a kerethez méretezi. */
export const PANEL_VIEW_W = 1036;
export const PANEL_VIEW_H = 500;

/** A szoba egy nézete: `s` rajzegység méterenként, a bal elülső sarok helye. */
export interface PlanFrame {
  s: number;
  ox: number;
  oy: number;
}
export interface Box {
  x: number;
  y: number;
  w: number;
  h: number;
}
export interface PanelViews {
  main: PlanFrame;
  /** Kinagyított részlet, ha a hangfalak és a hallgató a szoba kis részén ülnek; `area` a szobából látszó rész (m). */
  zoom: (PlanFrame & { box: Box; area: { x0: number; y0: number; x1: number; y1: number }; onRight: boolean }) | null;
}

const ZOOM_W = 404;
const ZOOM_H = 440;
/** Ha a lényeges rész a rajzon ennél kisebb, nagyítás kerül mellé (rajzegység). */
const CROWDED = 225;
/** Ennyi látszik a falon túl a nagyításban, és ennyi hely marad az elemek körül (m). */
const BEYOND = 0.2;
const AROUND = 0.42;

const isWall = (s: string): s is RoomWall => s !== "ceiling" && s !== "floor";

/** A felülnézet elrendezése: egy nagy rajz, vagy kisebb rajz és mellette a kinagyított részlet. */
export function panelViews(layout: RoomLayout, plan: PanelPlan | null): PanelViews {
  const { width: W, depth: D } = layout.room;
  const s = Math.min(408 / D, 800 / W);
  const single: PanelViews = { main: { s, ox: (PANEL_VIEW_W - W * s) / 2, oy: 50 + (408 - D * s) / 2 }, zoom: null };
  const points = [layout.left, layout.right, layout.listener];
  for (const r of plan?.reflections ?? []) {
    if (isWall(r.surface) && !r.inOpening && strengthOf(r.levelDb) !== "weak") points.push(r.point);
  }
  const xs = points.map((p) => p.x);
  const ys = points.map((p) => p.y);
  let [x0, x1, y0, y1] = [Math.min(...xs), Math.max(...xs), Math.min(...ys), Math.max(...ys)];
  if (Math.max(x1 - x0, y1 - y0) * s > CROWDED) return single;

  x0 = Math.max(-BEYOND, x0 - AROUND);
  x1 = Math.min(W + BEYOND, x1 + AROUND);
  y0 = Math.max(-BEYOND, y0 - AROUND);
  y1 = Math.min(D + BEYOND, y1 + AROUND);
  const zs = Math.min(300, ZOOM_W / (x1 - x0), ZOOM_H / (y1 - y0));
  const ms = Math.min(392 / D, 490 / W);
  if (zs < 1.4 * s) return single;

  const [hw, hh] = [ZOOM_W / zs / 2, ZOOM_H / zs / 2];
  // a kinagyított rész a szobán belül marad; ha a szoba kisebb nála, középre kerül
  const fit = (c: number, half: number, size: number) =>
    2 * half >= size + 2 * BEYOND ? size / 2 : Math.min(Math.max(c, half - BEYOND), size + BEYOND - half);
  const cx = fit((x0 + x1) / 2, hw, W);
  const cy = fit((y0 + y1) / 2, hh, D);
  const onRight = cx > W / 2;
  const box: Box = { x: onRight ? PANEL_VIEW_W - ZOOM_W - 20 : 20, y: 30, w: ZOOM_W, h: ZOOM_H };
  return {
    main: { s: ms, ox: onRight ? 62 + (490 - W * ms) / 2 : PANEL_VIEW_W - 62 - (490 + W * ms) / 2, oy: (PANEL_VIEW_H - D * ms) / 2 + 4 },
    zoom: {
      s: zs,
      ox: box.x - (cx - hw) * zs,
      oy: box.y - (cy - hh) * zs,
      box,
      area: { x0: cx - hw, y0: cy - hh, x1: cx + hw, y1: cy + hh },
      onRight,
    },
  };
}

type Edges = { x0: number; y0: number; x1: number; y1: number };

/**
 * Feliratok helye: a jelölt helyek közül az nyer, amelyik a legkevésbé takar el elemet, másik feliratot és hangutat.
 * A sorrend az előnyben részesített helyeké.
 */
export class LabelPlacer {
  private readonly taken: Edges[] = [];
  private readonly lines: Array<[number, number, number, number, number]> = [];

  block(b: Edges) {
    this.taken.push(b);
  }
  line(x0: number, y0: number, x1: number, y1: number, weight: number) {
    this.lines.push([x0, y0, x1, y1, weight]);
  }
  private cost(b: Edges): number {
    let cost = 0;
    for (const f of this.taken) if (b.x0 < f.x1 && b.x1 > f.x0 && b.y0 < f.y1 && b.y1 > f.y0) cost += 100;
    for (const [ax, ay, bx, by, w] of this.lines) {
      const n = Math.max(2, Math.ceil(Math.hypot(bx - ax, by - ay) / 4));
      for (let i = 0; i <= n; i++) {
        const x = ax + ((bx - ax) * i) / n;
        const y = ay + ((by - ay) * i) / n;
        if (x > b.x0 && x < b.x1 && y > b.y0 && y < b.y1) {
          cost += w;
          break;
        }
      }
    }
    return cost;
  }
  /** `half`: a felirat fél szélessége és magassága; a választott hely foglalt lesz. */
  place(spots: ReadonlyArray<{ x: number; y: number; penalty?: number }>, half: [number, number]): { x: number; y: number } {
    const box = (p: { x: number; y: number }): Edges => ({ x0: p.x - half[0], y0: p.y - half[1], x1: p.x + half[0], y1: p.y + half[1] });
    let best = spots[0]!;
    let low = Infinity;
    spots.forEach((p, i) => {
      const c = this.cost(box(p)) + (p.penalty ?? 0) + i * 0.01;
      if (c < low) {
        low = c;
        best = p;
      }
    });
    this.taken.push(box(best));
    return best;
  }
}
