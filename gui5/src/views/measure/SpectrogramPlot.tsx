import { useEffect, useMemo, useRef, useState, type KeyboardEvent, type PointerEvent } from "react";
import { AlertTriangle, Loader2, RotateCcw } from "lucide-react";
import { ChartImageDialog, type ChartImageSource } from "@/components/chart/ChartImageDialog";
import { outlinedPath } from "@/components/chart/heatParts";
import { chartInnerBox, readColors, type ChartColors, type ChartState } from "@/components/chart/MeasureChart";
import { formatMs, formatValue } from "@/components/chart/chartModel";
import {
  cellValue,
  clampCell,
  cleanSpectrogram,
  defaultCell,
  hasSilence,
  hzText,
  isMains,
  noiseHzText,
  peakTimes,
  spectrogramMarks,
  spectrogramOk,
  stepCell,
  type SpectrogramCell,
} from "@/dsp/noiseRing";
import type { HeatScale } from "@/theme/heatRamp";
import type { AnalysisResonancesResult, AnalysisSpectrogramResult } from "@/ws/protocol";
import { layoutOf, paintSpectrogram, type SpectrogramLayout, type SpectrogramMark, type SpectrogramPaintOptions } from "@/views/measure/spectrogramPaint";
import type { SpectrogramWindow } from "@/views/measure/spectrogramRange";
import type { T } from "@/views/measure/useMeasureModel";

const STATUS_THROTTLE_MS = 250;

/**
 * Az idő–frekvencia kép (a motor `spectrogram` válasza): balról jobbra a frekvencia, lefelé az idő, a szín a szint. A
 * Spektrogram nézet és a „Zaj vagy zengés” kisebb képe ugyanígy áll. A hang megérkezése előtti rész és a mérés előtti
 * csend külön jelölt. A kurzor helye és értéke szövegként is kiíródik (egér: követ,
 * kattintás: rögzít; billentyűzet: nyilak). Csak a kapott adatból rajzol (`spectrogramPaint.ts`).
 */
export function SpectrogramPlot({
  result,
  resonances,
  state,
  scale,
  win,
  showPeaks = false,
  testId = "room-spectrogram",
  imageTitle,
  exportName,
  lang,
  t,
}: {
  result: AnalysisSpectrogramResult | null;
  resonances: AnalysisResonancesResult | null;
  state: ChartState;
  scale: HeatScale;
  /** A beállított tartomány; nélküle az egész adat látszik. */
  win?: SpectrogramWindow;
  /** „Hol a legerősebb”: frekvenciánként a legnagyobb szint ideje, vonallal és a kurzor szövegében. */
  showPeaks?: boolean;
  testId?: string;
  imageTitle?: string;
  /** Ha meg van adva, van „Kép” gomb (a fájl neve kiterjesztés nélkül). */
  exportName?: string;
  lang: string;
  t: T;
}) {
  const data = useMemo(() => (spectrogramOk(result) ? cleanSpectrogram(result) : null), [result]);
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const baseRef = useRef<HTMLCanvasElement | null>(null);
  const overRef = useRef<HTMLCanvasElement | null>(null);
  const layoutRef = useRef<SpectrogramLayout | null>(null);
  const colorsRef = useRef<ChartColors | null>(null);
  const [gen, setGen] = useState(0);
  const [picked, setPicked] = useState<SpectrogramCell | null>(null);
  const [locked, setLocked] = useState(false);
  const [bubble, setBubble] = useState(false);
  const [imageOpen, setImageOpen] = useState(false);

  // Új képnél a kurzor az alaphelyére áll (a rács mérete is változhat)
  useEffect(() => {
    setPicked(null);
    setLocked(false);
  }, [data]);
  // A látható cellák a mérettől függetlenek: a kurzor a beállított tartományon belül marad
  const cells = useMemo(() => (data ? layoutOf(data, 600, 400, win).cells : null), [data, win]);
  const cell =
    data && cells
      ? clampCell(picked && picked.ti < data.t_ms.length && picked.fi < data.f.length ? picked : defaultCell(data, resonances), cells)
      : null;

  const marks = useMemo<SpectrogramMark[]>(
    () =>
      spectrogramMarks(resonances).map((m) => ({
        hz: m.hz,
        noise: m.noise !== null,
        text: m.noise
          ? `${noiseHzText(m.noise, lang)} · ${t(isMains(m.noise) ? "noise.mains" : "noise.markNoise")}`
          : `${hzText(m.hz, lang)}${m.sure ? "" : "?"}`,
      })),
    [resonances, lang, t]
  );
  const peaks = useMemo(() => (data && showPeaks ? peakTimes(data) : null), [data, showPeaks]);
  const opt = useMemo<SpectrogramPaintOptions>(() => ({ marks, scale, win, peaks, t }), [marks, scale, win, peaks, t]);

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
      layoutRef.current = layoutOf(data, w, h, opt.win);
      if (ctx) {
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        paintSpectrogram(ctx, data, w, h, colors, opt);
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
  }, [shown, data, opt]);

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
    outlinedPath(ctx, c, 1, locked ? [] : [4, 3], () => {
      ctx.moveTo(Math.round(x) + 0.5, L.silence ? L.silence.y : L.plot.t);
      ctx.lineTo(Math.round(x) + 0.5, L.plot.t + L.plot.h);
      ctx.moveTo(L.plot.l, Math.round(y) + 0.5);
      ctx.lineTo(L.plot.l + L.plot.w, Math.round(y) + 0.5);
    });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [shown, gen, cell?.ti, cell?.fi, picked !== null, locked]);

  const msText = (v: number) => formatMs(v, lang).replace("-", "−");
  let cursorText = "";
  if (data && cell) {
    const v = cellValue(data, cell);
    const val = v === null ? t("noise.spec.unknown") : formatValue(v, { unit: "dB", decimals: 1 }, lang);
    const at = data.t_ms[cell.ti];
    const when = cell.ti < 0 ? t("noise.spec.silence") : `${msText(at!)}${at! < 0 ? ` (${t("noise.spec.before")})` : ""}`;
    const hz = hzText(data.f[cell.fi]!, lang);
    cursorText = `${hz} · ${when} · ${val}`;
    if (peaks) {
      const p = peaks[cell.fi];
      cursorText += ` · ${typeof p === "number" ? t("spec.peakAt", { ms: msText(p) }) : t("spec.peakNone")}`;
    }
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
    const next = stepCell(data, cell, e.key, e.shiftKey, cells ?? undefined);
    if (!next) return;
    e.preventDefault();
    setPicked(next);
    setLocked(true);
    setBubble(true);
  };

  const label = t("spec.label");
  const frame = "relative w-full flex-1 min-h-[260px] max-md:flex-none max-md:h-[280px] rounded-md border border-border bg-surface-0 overflow-hidden";
  if (!shown)
    return (
      <div className={`${frame} flex items-center justify-center p-3`} data-testid={`${testId}-wrap`}>
        <div
          className="flex flex-col items-center gap-2 text-center text-[12px] text-ink-muted max-w-[44ch]"
          data-testid={`${testId}-state`}
          data-state={stateBox ? state.kind : loading ? "loading" : "empty"}
        >
          {state.kind === "error" ? (
            <>
              <span className="flex items-center gap-1.5 text-ink" role="alert">
                <AlertTriangle size={13} className="text-danger shrink-0" aria-hidden="true" />
                {state.text}
              </span>
              {state.onRetry && (
                <button type="button" className="aq-btn" onClick={state.onRetry} data-testid={`${testId}-retry`}>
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
  const imageSource = (): ChartImageSource => ({
    painter: (ctx, w, h, colors) => {
      const p = paintSpectrogram(ctx, data!, w, h, colors, opt);
      return { plot: p.plot, xOf: p.posF, invX: (x) => x, point: () => null };
    },
    series: [],
    domain: win?.x ?? [data!.f[0]!, data!.f[data!.f.length - 1]!],
    axisKind: "logFreq",
    yRange: [0, 1],
    bandLabel: null,
    title: imageTitle ?? label,
    legend: null,
    cursor: null,
    exportNote: locked ? cursorText : null,
  });
  return (
    <div className="flex flex-col gap-1.5 flex-1 min-h-0 max-md:flex-none" data-testid={`${testId}-chart`}>
      <div
        ref={wrapRef}
        className={`${frame} cursor-crosshair touch-pan-y select-none`}
        tabIndex={0}
        role="group"
        aria-label={label}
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
        data-testid={`${testId}-wrap`}
        data-cell={cell ? `${cell.ti},${cell.fi}` : undefined}
        data-locked={locked ? "true" : "false"}
      >
        <canvas
          ref={baseRef}
          className={`absolute inset-0 w-full h-full block ${loading ? "opacity-40" : ""}`}
          role="img"
          aria-label={label}
          data-testid={testId}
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
            data-testid={`${testId}-bubble`}
          >
            {cursorText}
          </div>
        )}
        {loading && (
          <div className="absolute inset-0 flex items-center justify-center pointer-events-none">
            <span className="flex items-center gap-1.5 px-2.5 py-1 rounded-sm bg-surface-1 border border-border text-ink-muted text-[11px]">
              <Loader2 size={13} className="animate-spin" aria-hidden="true" />
              {t("chart.loading")}
            </span>
          </div>
        )}
      </div>
      <div className="flex flex-wrap items-center gap-x-3 gap-y-0.5 text-[11px] text-ink-muted shrink-0">
        <span className="font-mono tabular-nums text-ink" data-testid={`${testId}-cursor`}>
          {cursorText}
        </span>
        <span>{t(locked ? "noise.spec.hintLocked" : "spec.hint")}</span>
        {marks.some((m) => !m.noise) && (
          <span className="flex items-center gap-1.5" data-testid={`${testId}-mode-key`}>
            <svg width="3" height="13" aria-hidden="true" className="shrink-0 text-ink">
              <line x1="1.5" y1="0" x2="1.5" y2="13" stroke="currentColor" strokeWidth="1" strokeDasharray="3 2" />
            </svg>
            {t("noise.markMode")}
          </span>
        )}
        {exportName && (
          <button type="button" className="aq-btn aq-btn-ghost ms-auto" onClick={() => setImageOpen(true)} data-testid={`${testId}-image`}>
            {t("chart.image")}
          </button>
        )}
      </div>
      <span className="sr-only" role="status" aria-live="polite" data-testid={`${testId}-live`}>
        {live}
      </span>
      <p className="m-0 text-[11px] text-ink-muted shrink-0" data-testid={`${testId}-note`}>
        {t("noise.spec.note", { ms: Math.round(data!.win_ms[0] ?? 0) })}
        {!hasSilence(data!) && ` ${t("noise.spec.noSilence")}`}
      </p>
      {exportName && imageOpen && (
        <ChartImageDialog
          open={imageOpen}
          onOpenChange={setImageOpen}
          source={imageSource}
          fileName={`${exportName}.png`}
          allowDbDecade={false}
          lang={lang}
          t={t}
          testId={testId}
        />
      )}
    </div>
  );
}
