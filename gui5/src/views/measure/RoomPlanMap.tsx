import { useEffect, useMemo, useRef, useState, type PointerEvent, type ReactNode } from "react";
import { shouldDrawFrame, isStageVisible, useReducedMotion } from "@/analog/useAnalogFeed";
import { sliderReset } from "@/components/sliderReset";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import {
  contourSegments,
  FIELD_F_MAX,
  FIELD_F_MIN,
  fieldLevelAt,
  fieldStats,
  fieldVerdict,
  type FieldStats,
  type RoomField,
  type RoomFieldInput,
} from "@/dsp/roomField";
import { RoomCurvesRunner } from "@/dsp/roomCurvesRunner";
import type { RoomFieldJob } from "@/dsp/roomJobs";
import type { RoomLayout, RoomPoint, RoomSize } from "@/dsp/roomModes";
import type { RoomOpening } from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { planGeometry, VIEW_H, VIEW_W, viewScale } from "@/views/measure/RoomPlanDrawing";
import { DEFAULT_MAP_FREQ, type RoomPlanChannel, type RoomPlanMap } from "@/views/measure/roomPlanStore";
import type { T } from "@/views/measure/useMeasureModel";

/** A hangerőtérkép szintvonalainak távolsága és a színskála hossza (dB). */
const STEP_DB = 6;
const SPAN_DB = 24;
/** A lassított hullám szögsebessége: egy teljes rezgés kb. 2,4 s. */
const WAVE_RAD_PER_S = 2.6;

/** A színskála teteje: a szoba hangos részeinek szintje, 6 dB-es lépcsőre felfelé kerekítve. */
export const mapTopDb = (stats: FieldStats) => Math.ceil((20 * Math.log10(stats.peak)) / STEP_DB - 1e-9) * STEP_DB;

export interface RoomFieldView {
  field: RoomField;
  stats: FieldStats;
}

/**
 * A térkép adata a háttérből. A hallgató vízszintes helye nem bemenet: a kész térből olvassuk ki, ezért húzás közben a
 * szintje azonnal követi. Amíg az új tér készül, az előző látszik; `null`: kikapcsolva, még nincs kész vagy nem számolható.
 */
export function useRoomField(
  layout: RoomLayout,
  openings: readonly RoomOpening[],
  t60: number,
  channel: RoomPlanChannel,
  freq: number,
  enabled: boolean
): RoomFieldView | null {
  const speakers: RoomPoint[] = channel === "both" ? [layout.left, layout.right] : [layout[channel]];
  const input: RoomFieldInput = { room: layout.room, speakers, z: layout.listener.z, openings, t60, freq };
  const key = enabled ? JSON.stringify(input) : null;
  const [view, setView] = useState<RoomFieldView | null>(null);
  const runner = useRef<RoomCurvesRunner<RoomFieldJob> | null>(null);

  useEffect(() => {
    if (!enabled) return;
    const r = new RoomCurvesRunner<RoomFieldJob>();
    runner.current = r;
    return () => {
      r.dispose();
      runner.current = null;
      setView(null);
    };
  }, [enabled]);

  useEffect(() => {
    if (key === null) return;
    const field = JSON.parse(key) as RoomFieldInput;
    runner.current?.run({ field }, (f) => setView(f && { field: f, stats: fieldStats(f, field.speakers) }));
  }, [key]);

  return enabled ? view : null;
}

interface MapColors {
  paper: string;
  ink: string;
  level: string;
  push: string;
  pull: string;
}

/** Hatjegyű hex alak; az építés a tokenek színét három jegyre rövidítheti. Más alaknál `null`. */
export function longHex(css: string): string | null {
  const m = /^#(?:([0-9a-f]{6})|([0-9a-f])([0-9a-f])([0-9a-f]))$/i.exec(css.trim());
  if (!m) return null;
  return `#${m[1] ?? [m[2], m[3], m[4]].map((c) => c! + c!).join("")}`;
}

function readMapColors(): MapColors {
  const s = getComputedStyle(document.documentElement);
  const v = (name: string) => s.getPropertyValue(name).trim();
  return {
    paper: v("--surface-1"),
    ink: v("--ink"),
    level: v("--accent-text"),
    push: v("--series-1"),
    pull: v("--series-2"),
  };
}

/** Nem hex értéknél középszürke: a szintvonal és az előjel akkor is olvasható. */
const rgbOf = (css: string): [number, number, number] => {
  const hex = longHex(css);
  if (!hex) return [128, 128, 128];
  const n = parseInt(hex.slice(1), 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
};
/** A legerősebb szín is hagy annyit az alapból, hogy a rajz jelei és feliratai kiváljanak belőle. */
const FULL = 0.85;

/** A képpontok a rácspontok; a szoba kerete a szélső rácspontokon megy át. */
function paintField(ctx: CanvasRenderingContext2D, view: RoomFieldView, room: RoomSize, off: HTMLCanvasElement, rgb: (k: number) => readonly number[]) {
  const { field: f } = view;
  if (off.width !== f.nx) off.width = f.nx;
  if (off.height !== f.ny) off.height = f.ny;
  const octx = off.getContext("2d");
  if (!octx) return;
  const img = octx.createImageData(f.nx, f.ny);
  for (let i = 0; i < f.nx; i++) {
    for (let j = 0; j < f.ny; j++) {
      const o = 4 * (j * f.nx + i);
      const c = rgb(i * f.ny + j);
      img.data[o] = c[0]!;
      img.data[o + 1] = c[1]!;
      img.data[o + 2] = c[2]!;
      img.data[o + 3] = 255;
    }
  }
  octx.putImageData(img, 0, 0);
  const g = planGeometry(room);
  const cw = (g.x1 - g.x0) / (f.nx - 1);
  const ch = (g.y1 - g.y0) / (f.ny - 1);
  ctx.imageSmoothingEnabled = true;
  ctx.drawImage(off, g.x0 - cw / 2, g.y0 - ch / 2, cw * f.nx, ch * f.ny);
}

function haloText(ctx: CanvasRenderingContext2D, c: MapColors, text: string, x: number, y: number) {
  ctx.strokeStyle = c.paper;
  ctx.lineWidth = 3.5;
  ctx.lineJoin = "round";
  ctx.strokeText(text, x, y);
  ctx.fillStyle = c.ink;
  ctx.fillText(text, x, y);
}

/** Ezeken az egyeneseken áll a szintvonalak értéke: irány (0: x, 1: y) és hely a szoba arányában. */
const LABEL_LINES: ReadonlyArray<readonly [0 | 1, number]> = [
  [0, 0.27],
  [0, 0.77],
  [1, 0.47],
];

/** Hangerőtérkép: színskála, 6 dB-enként szintvonal, a vonalakon az értékük. */
function paintLevel(ctx: CanvasRenderingContext2D, view: RoomFieldView, layout: RoomLayout, off: HTMLCanvasElement, c: MapColors, format: (db: number) => string) {
  const { field: f, stats } = view;
  const top = mapTopDb(stats);
  const from = rgbOf(c.paper);
  const to = rgbOf(c.level);
  const ramp = Array.from({ length: 65 }, (_, i) => from.map((v, ch) => v + ((to[ch]! - v) * FULL * i) / 64));
  paintField(ctx, view, layout.room, off, (k) => ramp[Math.round(Math.min(Math.max((stats.db[k]! - top) / SPAN_DB + 1, 0), 1) * 64)]!);

  const g = planGeometry(layout.room);
  const px = (i: number) => g.x0 + ((g.x1 - g.x0) * i) / (f.nx - 1);
  const py = (j: number) => g.y0 + ((g.y1 - g.y0) * j) / (f.ny - 1);
  // A jelek és a feliratuk helyén nincs szám
  const taken: Array<[number, number, number]> = [layout.left, layout.right, layout.listener].map((p) => [
    g.x0 + p.x * g.s,
    g.y0 + p.y * g.s + 8,
    44,
  ]);
  ctx.strokeStyle = c.ink;
  ctx.lineWidth = 1;
  const labels: Array<[string, number, number]> = [];
  for (let level = top - SPAN_DB; level <= top; level += STEP_DB) {
    const segs = contourSegments(stats.db, f.nx, f.ny, level);
    ctx.globalAlpha = 0.55;
    ctx.beginPath();
    for (const [a, b, d, e] of segs) {
      ctx.moveTo(px(a), py(b));
      ctx.lineTo(px(d), py(e));
    }
    ctx.stroke();
    // Három álló egyenesen (két hosszanti, egy keresztirányú) legfeljebb egy-egy szám: húzás közben így nem ugrálnak.
    for (const [axis, at] of LABEL_LINES) {
      const cut = at * ((axis === 0 ? f.nx : f.ny) - 1);
      const hit = segs.find((s) => {
        if (s[axis]! >= cut === s[axis + 2]! >= cut) return false;
        const x = px(s[0]);
        const y = py(s[1]);
        const inside = x > g.x0 + 20 && x < g.x1 - 20 && y > g.y0 + 12 && y < g.y1 - 12;
        return inside && !taken.some(([tx, ty, r]) => Math.hypot(tx - x, ty - y) < r);
      });
      if (!hit) continue;
      taken.push([px(hit[0]), py(hit[1]), 32]);
      labels.push([format(level), px(hit[0]), py(hit[1])]);
    }
  }
  ctx.globalAlpha = 1;
  ctx.font = `600 11px ${getComputedStyle(document.documentElement).getPropertyValue("--font-ui") || "sans-serif"}`;
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  for (const [text, x, y] of labels) haloText(ctx, c, text, x, y);
}

/** A hullám egy pillanata: színnel és a nyomás előjelével (+ nyomás, − szívás); az erősebb helyen a jel nagyobb. */
function paintWave(ctx: CanvasRenderingContext2D, view: RoomFieldView, room: RoomSize, off: HTMLCanvasElement, c: MapColors, phase: number) {
  const { field: f, stats } = view;
  const cp = Math.cos(phase) / stats.peak;
  const sp = Math.sin(phase) / stats.peak;
  const paper = rgbOf(c.paper);
  const push = rgbOf(c.push);
  const pull = rgbOf(c.pull);
  const out = [0, 0, 0];
  const value = (k: number) => Math.min(Math.max(f.re[k]! * cp - f.im[k]! * sp, -1), 1);
  paintField(ctx, view, room, off, (k) => {
    const v = value(k);
    const to = v > 0 ? push : pull;
    const a = Math.abs(v) * FULL;
    for (let i = 0; i < 3; i++) out[i] = paper[i]! + (to[i]! - paper[i]!) * a;
    return out;
  });
  const g = planGeometry(room);
  const cols = Math.max(2, Math.round((g.x1 - g.x0) / 34));
  const rows = Math.max(2, Math.round((g.y1 - g.y0) / 34));
  ctx.strokeStyle = c.ink;
  ctx.lineWidth = 1.75;
  ctx.beginPath();
  for (let i = 0; i < cols; i++) {
    for (let j = 0; j < rows; j++) {
      const u = (i + 0.5) / cols;
      const w = (j + 0.5) / rows;
      const v = value(Math.round(u * (f.nx - 1)) * f.ny + Math.round(w * (f.ny - 1)));
      const r = 6 * Math.abs(v);
      if (r < 1) continue;
      const x = g.x0 + u * (g.x1 - g.x0);
      const y = g.y0 + w * (g.y1 - g.y0);
      ctx.moveTo(x - r, y);
      ctx.lineTo(x + r, y);
      if (v > 0) {
        ctx.moveTo(x, y - r);
        ctx.lineTo(x, y + r);
      }
    }
  }
  ctx.stroke();
}

const signed = (lang: string) => {
  const nf = new Intl.NumberFormat(lang, { maximumFractionDigits: 0, signDisplay: "exceptZero" });
  // A −0,4 is 0-ra kerekedik: előjel nélkül
  return (db: number) => `${nf.format(Math.round(db) || 0).replace("-", "−")} dB`;
};

/**
 * A térkép a felülnézet alatt, és a mutató alatti szint buboréka. A rajz (SVG) a gyereke: fölötte fekszik, ugyanazzal a
 * leképezéssel. Mozgás csak akkor fut, ha a lap és a rajz látszik; a képkockaszám korlátja az analóg gépekével közös.
 */
export function RoomFieldStage({
  view,
  mode,
  layout,
  playing,
  children,
}: {
  view: RoomFieldView | null;
  mode: RoomPlanMap;
  layout: RoomLayout;
  playing: boolean;
  children: ReactNode;
}) {
  const lang = useAppStore((s) => s.lang);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const drawRef = useRef<() => void>(() => {});
  const phase = useRef(0);
  const [hover, setHover] = useState<{ left: number; top: number; x: number; y: number } | null>(null);
  const on = mode !== "off" && view !== null;

  // Álló képnél az a pillanat látszik, amelyikben a legtöbb van; megállításkor az marad, ahol tartott.
  useEffect(() => {
    if (view && !playing) phase.current = view.stats.stillPhase;
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [view]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!on || !view || !canvas) return;
    const off = document.createElement("canvas");
    let colors = readMapColors();
    const format = signed(lang);
    const draw = () => {
      const w = canvas.clientWidth || VIEW_W;
      const h = canvas.clientHeight || VIEW_H;
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      const cw = Math.round(w * dpr);
      const ch = Math.round(h * dpr);
      if (canvas.width !== cw) canvas.width = cw;
      if (canvas.height !== ch) canvas.height = ch;
      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(1, 0, 0, 1, 0, 0);
      ctx.clearRect(0, 0, cw, ch);
      const k = viewScale(w, h) * dpr;
      ctx.setTransform(k, 0, 0, k, (cw - VIEW_W * k) / 2, (ch - VIEW_H * k) / 2);
      const g = planGeometry(layout.room);
      ctx.save();
      ctx.beginPath();
      ctx.rect(g.x0, g.y0, g.x1 - g.x0, g.y1 - g.y0);
      ctx.clip();
      if (mode === "level") paintLevel(ctx, view, layout, off, colors, format);
      else paintWave(ctx, view, layout.room, off, colors, phase.current);
      ctx.restore();
    };
    drawRef.current = draw;
    draw();
    const ro = typeof ResizeObserver === "undefined" ? null : new ResizeObserver(draw);
    ro?.observe(canvas);
    const mo = new MutationObserver(() => {
      colors = readMapColors();
      draw();
    });
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ["data-theme"] });
    return () => {
      ro?.disconnect();
      mo.disconnect();
    };
  }, [on, view, mode, layout, lang]);

  const moving = on && mode === "wave" && playing;
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!moving || !canvas) return;
    let raf: number | null = null;
    let last: number | null = null;
    let intersecting = true;
    const visible = () => isStageVisible(document.hidden, useAppStore.getState().occluded, intersecting);
    const frame = (now: number) => {
      raf = null;
      if (!visible()) {
        last = null;
        return;
      }
      if (shouldDrawFrame(last, now, useAppStore.getState().gfxMode === "low")) {
        phase.current = (phase.current + (last === null ? 0 : Math.min(0.1, (now - last) / 1000)) * WAVE_RAD_PER_S) % (2 * Math.PI);
        last = now;
        drawRef.current();
      }
      raf = window.requestAnimationFrame(frame);
    };
    const kick = () => {
      if (raf === null && visible()) raf = window.requestAnimationFrame(frame);
    };
    const io =
      typeof IntersectionObserver === "undefined"
        ? null
        : new IntersectionObserver((entries) => {
            intersecting = entries[entries.length - 1]?.isIntersecting ?? true;
            kick();
          });
    io?.observe(canvas);
    document.addEventListener("visibilitychange", kick);
    const unsub = useAppStore.subscribe(kick);
    kick();
    return () => {
      io?.disconnect();
      document.removeEventListener("visibilitychange", kick);
      unsub();
      if (raf !== null) window.cancelAnimationFrame(raf);
    };
  }, [moving]);

  const onMove = (e: PointerEvent<HTMLDivElement>) => {
    if (!on || e.pointerType === "touch" || e.buttons !== 0) return setHover(null);
    const box = e.currentTarget.getBoundingClientRect();
    const k = viewScale(box.width, box.height);
    const g = planGeometry(layout.room);
    const x = ((e.clientX - box.left - (box.width - VIEW_W * k) / 2) / k - g.x0) / g.s;
    const y = ((e.clientY - box.top - (box.height - VIEW_H * k) / 2) / k - g.y0) / g.s;
    const inside = x >= 0 && y >= 0 && x <= layout.room.width && y <= layout.room.depth;
    setHover(inside ? { left: e.clientX - box.left, top: e.clientY - box.top, x, y } : null);
  };

  return (
    <div className="relative" onPointerMove={onMove} onPointerDown={() => setHover(null)} onPointerLeave={() => setHover(null)}>
      {on && (
        <canvas
          ref={canvasRef}
          className="absolute inset-0 h-full w-full"
          aria-hidden="true"
          data-testid="room-plan-map-canvas"
        />
      )}
      {children}
      {on && hover && (
        <span
          className="pointer-events-none absolute whitespace-nowrap rounded-(--r-sm) border border-border bg-surface-2 px-1.5 text-[12px] font-semibold text-ink"
          style={{ left: hover.left, top: hover.top, transform: "translate(-50%, calc(-100% - 10px))" }}
          aria-hidden="true"
          data-testid="room-plan-map-hover"
        >
          {signed(lang)(fieldLevelAt(view.field, hover.x, hover.y))}
        </span>
      )}
    </div>
  );
}

const VERDICT_KEY = {
  boost: "roomplan.mapBoost",
  average: "roomplan.mapAverage",
  quiet: "roomplan.mapQuiet",
  null: "roomplan.mapNull",
} as const;

/** A térkép lejátszása: csökkentett mozgásnál álló képpel indul. */
export function useMapPlaying(): [boolean, (on: boolean) => void] {
  const reduced = useReducedMotion();
  const [playing, setPlaying] = useState(!reduced);
  useEffect(() => setPlaying(!reduced), [reduced]);
  return [playing, setPlaying];
}

interface MapSelectProps {
  mode: RoomPlanMap;
  onMode: (m: RoomPlanMap) => void;
  t: T;
}

/** A térkép választója; a „Panelhelyek” fejlécében is ez áll. */
export function RoomMapSelect({ mode, onMode, t }: MapSelectProps) {
  return (
    <SegmentedControl
      ariaLabel={t("roomplan.map")}
      value={mode}
      onChange={onMode}
      options={[
        { value: "off", label: t("roomplan.mapOff"), testId: "room-plan-map-off" },
        { value: "level", label: t("roomplan.mapLevel"), testId: "room-plan-map-level" },
        { value: "wave", label: t("roomplan.mapWave"), testId: "room-plan-map-wave" },
      ]}
    />
  );
}

/** A rétegváltó a rajz fölött. */
export function RoomMapSwitch({ mode, onMode, t }: MapSelectProps) {
  return (
    <div className="flex flex-wrap items-center gap-x-3 gap-y-2 p-2.5">
      <RoomMapSelect mode={mode} onMode={onMode} t={t} />
      {mode !== "off" && (
        <strong
          className="rounded-full border border-accent bg-(--accent-soft) px-3 py-0.5 text-accent-text"
          data-testid="room-plan-map-calculated"
        >
          {t("roomplan.notMeasured")}
        </strong>
      )}
    </div>
  );
}

/** A térkép kezelőszervei és szövege a rajz alatt: a hang, a hallgató szintje, a jelmagyarázat. */
export function RoomMapPanel({
  view,
  mode,
  layout,
  freq,
  onFreq,
  playing,
  onPlaying,
  blocked,
  dragging,
  t,
}: {
  view: RoomFieldView | null;
  mode: Exclude<RoomPlanMap, "off">;
  layout: RoomLayout;
  freq: number;
  onFreq: (f: number) => void;
  playing: boolean;
  onPlaying: (on: boolean) => void;
  /** Miért nem számolható a hallgató szintje; `null`: számolható. */
  blocked: string | null;
  dragging: boolean;
  t: T;
}) {
  const lang = useAppStore((s) => s.lang);
  const fmt = useMemo(() => signed(lang), [lang]);
  const hz = (f: number) => `${f.toLocaleString(lang, { maximumFractionDigits: 1 })} Hz`;

  let line = "";
  if (blocked) line = blocked;
  else if (view) {
    const db = fieldLevelAt(view.field, layout.listener.x, layout.listener.y);
    const diff = db - view.stats.mean;
    const text = t(VERDICT_KEY[fieldVerdict(diff)], { d: Math.abs(Math.round(diff)) });
    line = t("roomplan.mapAt", { f: hz(view.field.freq), db: fmt(db), text });
  }
  const top = view ? mapTopDb(view.stats) : 0;

  return (
    <div className="flex flex-col gap-2.5 px-3 pb-3 pt-1">
      <div className="flex items-center gap-2.5">
        <label className="shrink-0 text-ink-muted" htmlFor="room-plan-map-freq">
          {t("roomplan.mapFreq")}
        </label>
        <input
          id="room-plan-map-freq"
          type="range"
          className="aq-range flex-1 min-w-0"
          min={FIELD_F_MIN}
          max={FIELD_F_MAX}
          step={0.5}
          value={freq}
          onChange={(e) => onFreq(Number(e.target.value))}
          aria-valuetext={hz(freq)}
          {...sliderReset(t, hz(DEFAULT_MAP_FREQ), () => onFreq(DEFAULT_MAP_FREQ))}
          data-testid="room-plan-map-freq"
        />
        <strong className="w-[68px] shrink-0 text-end text-ink tabular-nums" data-testid="room-plan-map-hz">
          {hz(freq)}
        </strong>
        {mode === "wave" && (
          <button type="button" className="aq-btn" onClick={() => onPlaying(!playing)} data-testid="room-plan-map-play">
            {t(playing ? "roomplan.mapPause" : "roomplan.mapPlay")}
          </button>
        )}
      </div>
      <span className="text-[12px] text-ink-muted">{t("roomplan.mapPick", { max: FIELD_F_MAX })}</span>
      <p
        className="m-0 min-h-[20px] text-center text-[15px] font-semibold text-ink"
        role="status"
        aria-live={dragging ? "off" : "polite"}
        data-testid="room-plan-map-listener"
      >
        {line}
      </p>
      {mode === "level" && view && (
        <div className="flex flex-col gap-1" data-testid="room-plan-map-legend">
          <div
            className="h-2.5 rounded-(--r-sm) border border-border"
            style={{
              background: `linear-gradient(to right, var(--surface-1), color-mix(in srgb, var(--accent-text) ${FULL * 100}%, var(--surface-1)))`,
            }}
          />
          <div className="flex justify-between text-[12px] text-ink-muted tabular-nums">
            {[4, 3, 2, 1, 0].map((i) => (
              <span key={i}>
                {i === 4 ? "≤ " : i === 0 ? "≥ " : ""}
                {fmt(top - i * STEP_DB)}
              </span>
            ))}
          </div>
          <span className="text-[12px] text-ink-muted">{t("roomplan.mapLevelNote")}</span>
        </div>
      )}
      {mode === "wave" && (
        <div className="flex flex-wrap items-center gap-x-4 gap-y-1 text-[12px] text-ink-muted" data-testid="room-plan-map-legend">
          {(["push", "pull"] as const).map((k) => (
            <span key={k} className="flex items-center gap-1.5">
              <span
                className="inline-flex h-4 w-4 items-center justify-center rounded-(--r-sm) border border-border font-semibold text-ink"
                style={{ background: `color-mix(in srgb, var(${k === "push" ? "--series-1" : "--series-2"}) ${FULL * 100}%, var(--surface-1))` }}
                aria-hidden="true"
              >
                {k === "push" ? "+" : "−"}
              </span>
              {t(k === "push" ? "roomplan.mapPush" : "roomplan.mapPull")}
            </span>
          ))}
          <span>{t("roomplan.mapWaveNote")}</span>
        </div>
      )}
    </div>
  );
}
