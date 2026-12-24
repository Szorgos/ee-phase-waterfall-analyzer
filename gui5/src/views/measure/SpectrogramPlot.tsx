import { useEffect, useMemo, useRef, useState, type KeyboardEvent, type PointerEvent } from "react";
import { AlertTriangle, Loader2, RotateCcw } from "lucide-react";
import { chartInnerBox, drawAxisTitles, PAD, readColors, uiColor, type ChartColors, type ChartState } from "@/components/chart/MeasureChart";
import { formatMs, formatValue, freqTickLabel, niceTicks, tickLabel } from "@/components/chart/chartModel";
import {
  cellValue,
  defaultCell,
  hasSilence,
  hzText,
  isMains,
  nearestIndex,
  noiseHzText,
  rampPosition,
  SPECTROGRAM_RANGE_DB,
  spectrogramOk,
  stepCell,
  type SpectrogramCell,
} from "@/dsp/noiseRing";
import { mixHex } from "@/theme/chartSeries";
import type { AnalysisResonancesResult, AnalysisSpectrogramResult } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

const TEST_ID = "room-spectrogram";
/** A mérés előtti csend oszlopa a kép bal szélén, és a rés utána. */
const SILENCE_W = 30;
const SILENCE_GAP = 8;
/** A színskála oszlopa jobbra, a feliratával együtt. */
const SCALE_W = 54;
/** A kép fölötti sáv a szakaszok nevének („csend”, „a hang előtt”, „a hang megérkezik”). */
const TOP = 26;
const RAMP_STEPS = 64;
const FREQ_LABELS = [20, 30, 50, 70, 100, 150, 200, 300, 500, 1000, 2000, 5000, 10000, 20000];
const STATUS_THROTTLE_MS = 250;

/**
 * A színskála a téma színeiből: háttér → `--series-1` → a szöveg színe. A világossága végig egy irányba változik
 * (sötét témán világosodik, világoson sötétedik), ezért szürkeárnyalatban és színtévesztéssel is olvasható.
 */
export function rampColors(c: ChartColors): string[] {
  const mid = c.series[0]!;
  return Array.from({ length: RAMP_STEPS }, (_, i) => {
    const p = i / (RAMP_STEPS - 1);
    return p < 0.6 ? mixHex(c.bg, mid, p / 0.6) : mixHex(mid, c.strong, (p - 0.6) / 0.4);
  });
}

interface Layout {
  plot: { l: number; t: number; w: number; h: number };
  /** A csend oszlopának bal széle; `null`: nincs ilyen adat. */
  silenceX: number | null;
  xOf: (tMs: number) => number;
  yOf: (hz: number) => number;
  cellAt: (px: number, py: number) => SpectrogramCell;
  center: (c: SpectrogramCell) => [number, number];
}

function layoutOf(s: AnalysisSpectrogramResult, w: number, h: number): Layout {
  const silence = hasSilence(s);
  const l = PAD.l + (silence ? SILENCE_W + SILENCE_GAP : 0);
  const plot = { l, t: TOP, w: Math.max(1, w - l - SCALE_W), h: Math.max(1, h - TOP - PAD.b) };
  const t0 = s.t_ms[0]!;
  const t1 = s.t_ms[s.t_ms.length - 1]!;
  const f0 = Math.log(s.f[0]!);
  const f1 = Math.log(s.f[s.f.length - 1]!);
  const xOf = (t: number) => plot.l + ((t - t0) / (t1 - t0)) * plot.w;
  const yOf = (f: number) => plot.t + ((f1 - Math.log(f)) / (f1 - f0)) * plot.h;
  const silenceX = silence ? PAD.l : null;
  return {
    plot,
    silenceX,
    xOf,
    yOf,
    cellAt: (px, py) => {
      const u = Math.max(0, Math.min(1, (py - plot.t) / plot.h));
      const fi = nearestIndex(s.f, Math.exp(f1 - u * (f1 - f0)), true);
      if (silenceX !== null && px < plot.l - SILENCE_GAP / 2) return { ti: -1, fi };
      return { ti: nearestIndex(s.t_ms, t0 + ((px - plot.l) / plot.w) * (t1 - t0)), fi };
    },
    center: (c) => [c.ti < 0 ? PAD.l + SILENCE_W / 2 : xOf(s.t_ms[c.ti]!), yOf(s.f[c.fi]!)],
  };
}

/** Ferde csíkozás: „nem dönthető el” (nem szín jelzi, hanem minta, hogy a halk résszel ne legyen összetéveszthető). */
function hatch(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, color: string) {
  ctx.save();
  ctx.beginPath();
  ctx.rect(x, y, w, h);
  ctx.clip();
  ctx.strokeStyle = color;
  ctx.globalAlpha = 0.45;
  ctx.lineWidth = 1;
  ctx.setLineDash([]);
  ctx.beginPath();
  for (let i = -h; i < w; i += 7) {
    ctx.moveTo(x + i, y + h);
    ctx.lineTo(x + i + h, y);
  }
  ctx.stroke();
  ctx.restore();
}

function paint(
  ctx: CanvasRenderingContext2D,
  s: AnalysisSpectrogramResult,
  marks: ReadonlyArray<{ hz: number; text: string; noise: boolean }>,
  w: number,
  h: number,
  c: ChartColors,
  t: T
): Layout {
  const L = layoutOf(s, w, h);
  const { plot } = L;
  const ramp = rampColors(c);
  const colorOf = (db: number) => ramp[Math.round(rampPosition(db) * (RAMP_STEPS - 1))]!;
  const muted = uiColor(c, "--ink-muted");
  ctx.fillStyle = c.bg;
  ctx.fillRect(0, 0, w, h);

  // A cellák határa két rácspont közt félúton van; egész képpontra kerekítve, hogy ne maradjon köztük rés
  const edges = (n: number, at: (i: number) => number, lo: number, hi: number) =>
    Array.from({ length: n + 1 }, (_, i) => Math.round(i === 0 ? lo : i === n ? hi : (at(i - 1) + at(i)) / 2));
  const xs = edges(s.t_ms.length, (i) => L.xOf(s.t_ms[i]!), plot.l, plot.l + plot.w);
  const ys = edges(s.f.length, (i) => L.yOf(s.f[i]!), plot.t + plot.h, plot.t);
  const column = (x0: number, x1: number, at: (fi: number) => number | null | undefined) => {
    let unknownTo = -1;
    for (let k = 0; k < s.f.length; k++) {
      const v = at(k);
      if (typeof v !== "number" || !Number.isFinite(v)) {
        if (k === unknownTo + 1) unknownTo = k;
        continue;
      }
      ctx.fillStyle = colorOf(v);
      ctx.fillRect(x0, ys[k + 1]!, x1 - x0, ys[k]! - ys[k + 1]!);
    }
    return unknownTo;
  };
  let unknown = -1;
  let unknownCols = 0;
  s.db.forEach((row, i) => {
    const u = column(xs[i]!, xs[i + 1]!, (k) => row[k]);
    if (u >= 0) {
      unknown = Math.max(unknown, u);
      unknownCols = i + 1;
    }
  });
  if (unknown >= 0) hatch(ctx, plot.l, ys[unknown + 1]!, xs[unknownCols]! - plot.l, ys[0]! - ys[unknown + 1]!, muted);
  if (L.silenceX !== null) {
    const u = column(L.silenceX, L.silenceX + SILENCE_W, (k) => s.noise_db![k]);
    if (u >= 0) hatch(ctx, L.silenceX, ys[u + 1]!, SILENCE_W, ys[0]! - ys[u + 1]!, muted);
  }

  // Tengelyek: idő alul, frekvencia balra
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.setLineDash([]);
  ctx.textBaseline = "top";
  ctx.textAlign = "center";
  const tt = niceTicks(s.t_ms[0]!, s.t_ms[s.t_ms.length - 1]!, Math.max(3, Math.floor(plot.w / 90)));
  for (const v of tt.ticks) {
    const x = Math.round(L.xOf(v)) + 0.5;
    ctx.beginPath();
    ctx.moveTo(x, plot.t + plot.h);
    ctx.lineTo(x, plot.t + plot.h + 4);
    ctx.stroke();
    ctx.fillText(tickLabel(v, tt.step), x, plot.t + plot.h + 5);
  }
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  let lastY = Infinity;
  for (const f of FREQ_LABELS) {
    if (f < s.f[0]! * 0.999 || f > s.f[s.f.length - 1]! * 1.001) continue;
    const y = Math.round(L.yOf(f)) + 0.5;
    if (lastY - y < 13) continue;
    lastY = y;
    ctx.beginPath();
    ctx.moveTo(PAD.l - 4, y);
    ctx.lineTo(PAD.l, y);
    ctx.stroke();
    ctx.fillText(freqTickLabel(f), PAD.l - 6, y);
  }
  drawAxisTitles(ctx, c, w, h, t("chart.axis.time"), t("chart.axis.freq"));

  // Szakaszok: a mérés előtti csend, a hang előtti rész és a megérkezés vonala
  const x0 = Math.round(L.xOf(0)) + 0.5;
  ctx.font = "10px Inter, system-ui, sans-serif";
  ctx.textBaseline = "alphabetic";
  ctx.fillStyle = c.text;
  if (L.silenceX !== null) {
    ctx.strokeRect(L.silenceX + 0.5, plot.t + 0.5, SILENCE_W - 1, plot.h - 1);
    ctx.textAlign = "center";
    ctx.fillText(t("noise.spec.silenceShort"), L.silenceX + SILENCE_W / 2, plot.t - 6);
  }
  ctx.strokeRect(plot.l + 0.5, plot.t + 0.5, plot.w - 1, plot.h - 1);
  if (x0 > plot.l + 2) {
    // A felirat csak akkor fér a „hang előtti” rész fölé, ha az elég széles; a vonal és a megérkezés neve mindig ott van
    const before = t("noise.spec.before");
    if (ctx.measureText(before).width < x0 - plot.l - 6) {
      ctx.textAlign = "center";
      ctx.fillText(before, (plot.l + x0) / 2, plot.t - 6);
    }
    // Kettős vonal (háttér + szöveg színe): világos és sötét cellák fölött is látszik
    for (const [color, width] of [
      [c.bg, 4],
      [c.strong, 2],
    ] as const) {
      ctx.strokeStyle = color;
      ctx.lineWidth = width;
      ctx.beginPath();
      ctx.moveTo(x0, plot.t - 4);
      ctx.lineTo(x0, plot.t + plot.h);
      ctx.stroke();
    }
    ctx.fillStyle = c.strong;
    ctx.textAlign = "left";
    ctx.fillText(t("noise.spec.arrival"), x0 + 5, plot.t - 6);
  }

  // A listák sorai a képen, felirattal: így szín nélkül is látszik, melyik csík mi. Ami egymásra csúszna, kimarad.
  ctx.font = "11px Inter, system-ui, sans-serif";
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  const taken: number[] = [];
  const right = plot.l + plot.w;
  for (const m of marks) {
    if (m.hz < s.f[0]! || m.hz > s.f[s.f.length - 1]!) continue;
    const y = L.yOf(m.hz);
    if (taken.some((v) => Math.abs(v - y) < 14)) continue;
    taken.push(y);
    const tw = ctx.measureText(m.text).width;
    ctx.fillStyle = c.bg;
    ctx.globalAlpha = 0.85;
    ctx.fillRect(right - tw - 24, y - 7, tw + 8, 14);
    ctx.globalAlpha = 1;
    ctx.fillStyle = c.strong;
    ctx.fillText(m.text, right - 20, y + 0.5);
    ctx.strokeStyle = c.strong;
    ctx.lineWidth = 1.5;
    ctx.setLineDash(m.noise ? [3, 2] : []);
    ctx.beginPath();
    ctx.moveTo(right - 14, y);
    ctx.lineTo(right - 2, y);
    ctx.stroke();
    ctx.setLineDash([]);
  }

  // Színskála jobbra, dB-felirattal
  const sx = w - SCALE_W + 14;
  const sw = 10;
  for (let i = 0; i < RAMP_STEPS; i++) {
    const a = plot.t + plot.h * (1 - (i + 1) / RAMP_STEPS);
    ctx.fillStyle = ramp[i]!;
    ctx.fillRect(sx, Math.floor(a), sw, Math.ceil(plot.h / RAMP_STEPS) + 1);
  }
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.strokeRect(sx + 0.5, plot.t + 0.5, sw, plot.h - 1);
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.textAlign = "left";
  for (let db = 0; db >= -SPECTROGRAM_RANGE_DB; db -= 20) {
    const y = plot.t + plot.h * (1 - rampPosition(db));
    ctx.fillText(db === 0 ? "0" : `−${-db}`, sx + sw + 4, Math.max(plot.t + 5, Math.min(plot.t + plot.h - 5, y)));
  }
  ctx.textAlign = "center";
  ctx.textBaseline = "alphabetic";
  ctx.fillText("dB", sx + sw / 2, plot.t - 6);
  return L;
}

/**
 * Az idő–frekvencia kép (a motor `spectrogram` válasza): balról jobbra az idő, alulról felfelé a frekvencia, a szín a
 * szint. A hang megérkezése előtti rész külön jelölt; balra a mérés előtti csend. A kurzor helye és értéke szövegként is
 * kiíródik (egér: követ, kattintás: rögzít; billentyűzet: nyilak). Csak a kapott adatból rajzol.
 */
export function SpectrogramPlot({
  result,
  resonances,
  state,
  lang,
  t,
}: {
  result: AnalysisSpectrogramResult | null;
  resonances: AnalysisResonancesResult | null;
  state: ChartState;
  lang: string;
  t: T;
}) {
  const data = spectrogramOk(result) ? result : null;
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const baseRef = useRef<HTMLCanvasElement | null>(null);
  const overRef = useRef<HTMLCanvasElement | null>(null);
  const layoutRef = useRef<Layout | null>(null);
  const colorsRef = useRef<ChartColors | null>(null);
  const [gen, setGen] = useState(0);
  const [picked, setPicked] = useState<SpectrogramCell | null>(null);
  const [locked, setLocked] = useState(false);
  const [bubble, setBubble] = useState(false);

  // Új képnél a kurzor az alaphelyére áll (a rács mérete is változhat)
  useEffect(() => {
    setPicked(null);
    setLocked(false);
  }, [data]);
  const cell = data ? (picked && picked.ti < data.t_ms.length && picked.fi < data.f.length ? picked : defaultCell(data, resonances)) : null;

  const marks = useMemo(
    () => [
      ...(resonances?.noises ?? []).map((n) => ({
        hz: n.hz,
        noise: true,
        text: `${noiseHzText(n, lang)} · ${t(isMains(n) ? "noise.mains" : "noise.markNoise")}`,
      })),
      ...[...(resonances?.items ?? [])]
        .sort((a, b) => b.level_db - a.level_db)
        .map((r) => ({ hz: r.hz, noise: false, text: `${hzText(r.hz, lang)} · ${t("noise.markMode")}` })),
    ],
    [resonances, lang, t]
  );

  const stateBox = state.kind === "empty" || state.kind === "error" || state.kind === "blocked";
  const loading = state.kind === "loading";
  const shown = data !== null && !stateBox;

  useEffect(() => {
    const wrap = wrapRef.current;
    const base = baseRef.current;
    const over = overRef.current;
    if (!shown || !data || !wrap || !base || !over) return;
    const draw = () => {
      const box = chartInnerBox(wrap);
      const w = Math.floor(box.width);
      const h = Math.floor(box.height);
      if (w < 160 || h < 80) return; // rejtett vagy összecsukott: nem rajzol (R5)
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      for (const cv of [base, over]) {
        cv.width = Math.round(w * dpr);
        cv.height = Math.round(h * dpr);
      }
      const ctx = base.getContext("2d");
      const colors = readColors();
      colorsRef.current = colors;
      layoutRef.current = layoutOf(data, w, h);
      if (ctx) {
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        layoutRef.current = paint(ctx, data, marks, w, h, colors, t);
      }
      setGen((g) => g + 1);
    };
    draw();
    const ro = new ResizeObserver(draw);
    ro.observe(wrap);
    const mo = new MutationObserver(draw);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ["data-theme", "class", "style"] });
    return () => {
      ro.disconnect();
      mo.disconnect();
    };
  }, [shown, data, marks, t]);

  // Kurzorréteg: szálkereszt, hogy egérmozgásra ne kelljen a képet újrarajzolni
  useEffect(() => {
    const over = overRef.current;
    const L = layoutRef.current;
    const c = colorsRef.current;
    const ctx = over?.getContext("2d");
    if (!shown || !over || !L || !c || !ctx) return;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, over.width, over.height);
    // Amíg senki nem nyúlt hozzá, csak a szöveg mutatja a kezdőhely értékét: a szálkereszt ne húzza át a feliratokat
    if (!cell || !picked) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const [x, y] = L.center(cell);
    const left = L.silenceX ?? L.plot.l;
    for (const [color, width] of [
      [c.bg, 3],
      [c.strong, 1],
    ] as const) {
      ctx.strokeStyle = color;
      ctx.lineWidth = width;
      ctx.globalAlpha = width === 3 ? 0.5 : 1;
      ctx.setLineDash(locked || width === 3 ? [] : [4, 3]);
      ctx.beginPath();
      ctx.moveTo(Math.round(x) + 0.5, L.plot.t);
      ctx.lineTo(Math.round(x) + 0.5, L.plot.t + L.plot.h);
      ctx.moveTo(left, Math.round(y) + 0.5);
      ctx.lineTo(L.plot.l + L.plot.w, Math.round(y) + 0.5);
      ctx.stroke();
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [shown, gen, cell?.ti, cell?.fi, picked !== null, locked]);

  let cursorText = "";
  if (data && cell) {
    const v = cellValue(data, cell);
    const val = v === null ? t("noise.spec.unknown") : formatValue(v, { unit: "dB", decimals: 1 }, lang);
    const ms = data.t_ms[cell.ti];
    const when =
      cell.ti < 0
        ? t("noise.spec.silence")
        : `${formatMs(ms!, lang).replace("-", "−")}${ms! < 0 ? ` (${t("noise.spec.before")})` : ""}`;
    cursorText = `${when} · ${hzText(data.f[cell.fi]!, lang)} · ${val}`;
  }

  // Képernyőolvasó: legfeljebb 4 frissítés másodpercenként (R20)
  const [live, setLive] = useState("");
  const lastLive = useRef(0);
  useEffect(() => {
    const wait = Math.max(0, STATUS_THROTTLE_MS - (Date.now() - lastLive.current));
    const id = window.setTimeout(() => {
      lastLive.current = Date.now();
      setLive(cursorText);
    }, wait);
    return () => window.clearTimeout(id);
  }, [cursorText]);

  const pick = (e: { clientX: number; clientY: number }) => {
    const wrap = wrapRef.current;
    const L = layoutRef.current;
    if (!wrap || !L) return;
    const box = chartInnerBox(wrap);
    setPicked(L.cellAt(e.clientX - box.left, e.clientY - box.top));
    setBubble(true);
  };
  const onPointerMove = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse" ? !locked : e.buttons > 0) pick(e);
  };
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (!data || !cell) return;
    if (e.key === "Escape" && locked) {
      setLocked(false);
      e.preventDefault();
      e.stopPropagation();
      return;
    }
    const next = stepCell(data, cell, e.key, e.shiftKey);
    if (!next) return;
    e.preventDefault();
    setPicked(next);
    setLocked(true);
    setBubble(true);
  };

  const frame = "relative w-full flex-1 min-h-[220px] max-md:flex-none max-md:h-[280px] rounded-sm border border-border bg-surface-0 overflow-hidden";
  if (!shown)
    return (
      <div className={`${frame} flex items-center justify-center p-3`} data-testid={`${TEST_ID}-wrap`}>
        <div
          className="flex flex-col items-center gap-2 text-center text-[12px] text-ink-muted max-w-[44ch]"
          data-testid={`${TEST_ID}-state`}
          data-state={stateBox ? state.kind : loading ? "loading" : "empty"}
        >
          {state.kind === "error" ? (
            <>
              <span className="flex items-center gap-1.5 text-ink" role="alert">
                <AlertTriangle size={13} className="text-danger shrink-0" aria-hidden="true" />
                {state.text}
              </span>
              {state.onRetry && (
                <button type="button" className="aq-btn" onClick={state.onRetry} data-testid={`${TEST_ID}-retry`}>
                  <RotateCcw size={12} aria-hidden="true" />
                  <span>{t("chart.retry")}</span>
                </button>
              )}
            </>
          ) : loading ? (
            <span className="flex items-center gap-1.5">
              <Loader2 size={13} className="animate-spin" aria-hidden="true" />
              {t("chart.loading")}
            </span>
          ) : (
            <span>{state.kind === "blocked" || state.kind === "empty" ? state.text : t("chart.noData")}</span>
          )}
        </div>
      </div>
    );

  const L = layoutRef.current;
  const pos = L && cell ? L.center(cell) : null;
  const flip = !!L && !!pos && pos[0] > L.plot.l + L.plot.w * 0.6;
  return (
    <div className="flex flex-col gap-1.5 flex-1 min-h-0 max-md:flex-none" data-testid={`${TEST_ID}-chart`}>
      <div
        ref={wrapRef}
        className={`${frame} cursor-crosshair touch-pan-y select-none`}
        tabIndex={0}
        role="group"
        aria-label={t("noise.spec.label")}
        aria-busy={loading || undefined}
        onPointerMove={onPointerMove}
        onPointerDown={(e) => {
          if (e.pointerType !== "mouse") pick(e);
        }}
        onPointerLeave={(e) => {
          if (e.pointerType === "mouse" && !locked) setBubble(false);
        }}
        onClick={(e) => {
          pick(e);
          setLocked(!locked);
        }}
        onKeyDown={onKeyDown}
        data-testid={`${TEST_ID}-wrap`}
        data-cell={cell ? `${cell.ti},${cell.fi}` : undefined}
        data-locked={locked ? "true" : "false"}
      >
        <canvas
          ref={baseRef}
          className={`absolute inset-0 w-full h-full block ${loading ? "opacity-40" : ""}`}
          role="img"
          aria-label={t("noise.spec.label")}
          data-testid={TEST_ID}
        />
        <canvas ref={overRef} className="absolute inset-0 w-full h-full block pointer-events-none" aria-hidden="true" />
        {bubble && L && pos && (
          <div
            aria-hidden="true"
            className="pointer-events-none absolute z-10 rounded-sm border border-border bg-surface-1 px-2 py-1 text-[11px] text-ink font-mono tabular-nums whitespace-nowrap shadow-sm"
            style={{
              ...(flip ? { right: `calc(100% - ${pos[0] - 10}px)` } : { left: pos[0] + 10 }),
              top: Math.max(L.plot.t + 2, Math.min(pos[1] + 10, L.plot.t + L.plot.h - 26)),
            }}
            data-testid={`${TEST_ID}-bubble`}
          >
            {cursorText}
          </div>
        )}
      </div>
      <div className="flex flex-wrap items-baseline gap-x-3 gap-y-0.5 text-[11px] text-ink-muted shrink-0">
        <span className="font-mono tabular-nums text-ink" data-testid={`${TEST_ID}-cursor`}>
          {cursorText}
        </span>
        <span>{t(locked ? "noise.spec.hintLocked" : "noise.spec.hint")}</span>
      </div>
      <span className="sr-only" role="status" aria-live="polite" data-testid={`${TEST_ID}-live`}>
        {live}
      </span>
      <p className="m-0 text-[11px] text-ink-muted shrink-0" data-testid={`${TEST_ID}-note`}>
        {t("noise.spec.note", { ms: Math.round(data!.win_ms[0] ?? 0) })}
        {!hasSilence(data!) && ` ${t("noise.spec.noSilence")}`}
      </p>
    </div>
  );
}
