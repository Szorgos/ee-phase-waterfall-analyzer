import { useEffect, useMemo, useRef, useState } from "react";
import { Download, Headphones, X } from "lucide-react";
import { BandLabelStrip } from "@/components/charts/BandLabelStrip";
import { drawTargetBands } from "@/components/charts/TargetBandLayer";
import { Card } from "@/components/ui/Card";
import { fitDbView } from "@/dsp/eqView";
import { formatFreqTick, makeFreqAxis } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import {
  HP_SERIES_CAP,
  HP_SERIES_DASH,
  HP_SERIES_WIDTH,
  seriesColor,
  seriesToken,
  type HpCompareSeriesKind,
} from "@/theme/chartSeries";
import {
  collectUniqueTargetBands,
  computeHeadphoneSeries,
  sampleCurveAtFreq,
  yAxisLabelKeyForCompareNorm,
  type ComputedHeadphoneSeries,
} from "./compareMath";
import { useCompareStore, type CompareHeadphoneItem } from "./compareStore";

const PAD_L = 46;
const PAD_R = 16;
const PAD_T = 18;
const PAD_B = 26;

const KIND_SHORT: Readonly<Record<HpCompareSeriesKind, string>> = {
  "hp-raw": "raw",
  "hp-target": "target",
  "hp-eq": "eq",
  "hp-equalized": "equalized",
  "hp-error": "error",
};

const KIND_LABEL_KEY: Readonly<Record<HpCompareSeriesKind, string>> = {
  "hp-raw": "hpc.kindRaw",
  "hp-target": "hpc.kindTarget",
  "hp-eq": "hpc.kindEq",
  "hp-equalized": "hpc.kindEqualized",
  "hp-error": "hpc.kindError",
};

function fmtFreq(f: number): string {
  if (f >= 1000) return `${(f / 1000).toFixed(f >= 10000 ? 1 : 2)} kHz`;
  return `${Math.round(f)} Hz`;
}

function fmtDb(v: number): string {
  const r = Math.abs(v) < 0.05 ? 0 : v;
  return `${r > 0 ? "+" : ""}${r.toFixed(1)} dB`;
}

function seriesDataForKind(
  s: ComputedHeadphoneSeries,
  kind: HpCompareSeriesKind
): number[] | null {
  switch (kind) {
    case "hp-raw":
      return s.rawDb;
    case "hp-target":
      return s.targetDb;
    case "hp-eq":
      return s.eqDb;
    case "hp-equalized":
      return s.equalizedDb;
    case "hp-error":
      return s.errorDb;
  }
}

/** Kis SVG minta a jelmagyarázat minden sorához (R20: szín + vonalminta együtt). */
function LegendLineSwatch({ kind, colorToken }: { kind: HpCompareSeriesKind; colorToken: string }) {
  const dash = HP_SERIES_DASH[kind];
  const isRound = HP_SERIES_CAP[kind] === "round";
  const dashAttr = dash.length > 0 ? dash.map((d) => (d === 0 ? 0.1 : Math.max(1.5, d * 0.65))).join(" ") : undefined;
  return (
    <svg width="24" height="10" viewBox="0 0 24 10" className="shrink-0" aria-hidden="true">
      <line
        x1="1"
        y1="5"
        x2="23"
        y2="5"
        stroke={`var(${colorToken})`}
        strokeWidth={HP_SERIES_WIDTH[kind]}
        strokeDasharray={dashAttr}
        strokeLinecap={isRound ? "round" : "butt"}
      />
    </svg>
  );
}

/**
 * J5 – Összevetés színpad: 20 Hz–20 kHz log vászon (adat- + kurzorréteg), közös BandLabelStrip és
 * TargetBandLayer, mellette (keskeny ablakban alatta) görbefajtánként jelölőnégyzetes jelmagyarázat.
 */
export function CompareStage() {
  const dataCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const cursorCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const lastReadoutTsRef = useRef(0);

  const lang = useAppStore((s) => s.lang);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);

  const activeEqBands = useDspStore((s) => (s.eqSplit && s.eqActiveChannel === "R" ? s.bandsR : s.bands));
  const libItems = useTargetLibrary((s) => s.items);

  const items = useCompareStore((s) => s.items);
  const norm = useCompareStore((s) => s.norm);
  const smoothing = useCompareStore((s) => s.smoothing);
  const showBandLabels = useCompareStore((s) => s.showBandLabels);
  const tolerance = useCompareStore((s) => s.tolerance);
  const remoteTargetCurves = useCompareStore((s) => s.remoteTargetCurves);
  const toggleSeriesVisible = useCompareStore((s) => s.toggleSeriesVisible);
  const removeHeadphone = useCompareStore((s) => s.removeHeadphone);
  const retryLoadHeadphone = useCompareStore((s) => s.retryLoadHeadphone);

  const [cursorFreq, setCursorFreq] = useState<number | null>(null);
  const [cursorPinned, setCursorPinned] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const axis = useMemo(() => makeFreqAxis("20-20k"), []);

  // Minden kész fejhallgató öt görbéjének kiszámítása
  const computedById = useMemo(() => {
    const map = new Map<string, ComputedHeadphoneSeries>();
    for (const it of items) {
      if (!it.rawCurve) continue;
      const eqBands = it.useActiveEq
        ? activeEqBands.filter((b) => b.type !== 0)
        : it.fittedBands;
      const kindFallback = it.form === "in-ear" || it.form === "earbud" ? "iem" : "headphone";
      map.set(
        it.id,
        computeHeadphoneSeries({
          id: it.id,
          colorIndex: it.colorIndex,
          rawCurve: it.rawCurve,
          targetId: it.targetId,
          targetKindFallback: kindFallback,
          eqBands: eqBands && eqBands.length > 0 ? eqBands : null,
          norm,
          smoothing,
          tolerance,
          sampleRate,
          libraryItems: libItems,
          remoteTargets: remoteTargetCurves,
        })
      );
    }
    return map;
  }, [items, activeEqBands, norm, smoothing, tolerance, sampleRate, libItems, remoteTargetCurves]);

  const seriesList = useMemo(() => {
    const out: Array<{ item: CompareHeadphoneItem; series: ComputedHeadphoneSeries }> = [];
    for (const item of items) {
      const s = computedById.get(item.id);
      if (s) out.push({ item, series: s });
    }
    return out;
  }, [items, computedById]);

  const uniqueTargetBands = useMemo(
    () => collectUniqueTargetBands(seriesList.map((e) => e.series)),
    [seriesList]
  );

  // Függőleges dB-skála illesztése a látható görbékhez és célsávokhoz
  const dbView = useMemo(() => {
    let lo = Infinity;
    let hi = -Infinity;
    for (const b of uniqueTargetBands) {
      for (let i = 0; i < b.lo.length; i++) {
        if (b.lo[i]! < lo) lo = b.lo[i]!;
        if (b.hi[i]! > hi) hi = b.hi[i]!;
      }
    }
    for (const { item, series } of seriesList) {
      for (const kind of ["hp-raw", "hp-target", "hp-eq", "hp-equalized", "hp-error"] as const) {
        if (!item.visible[kind]) continue;
        const arr = seriesDataForKind(series, kind);
        if (!arr) continue;
        for (const v of arr) {
          if (Number.isFinite(v)) {
            if (v < lo) lo = v;
            if (v > hi) hi = v;
          }
        }
      }
    }
    if (!Number.isFinite(lo) || !Number.isFinite(hi)) return { range: 15, center: 0 };
    return fitDbView(Math.min(lo, -6), Math.max(hi, 6), 0.07);
  }, [seriesList, uniqueTargetBands]);

  // Statikus adatréteg újrarajzolása (adat, téma vagy méret változására; egérmozgásra NEM rajzol újra)
  useEffect(() => {
    if (document.hidden || occluded) return;
    const canvas = dataCanvasRef.current;
    if (!canvas) return;

    const paintData = () => {
      const rect = canvas.getBoundingClientRect();
      if (rect.width < 10 || rect.height < 10) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const cw = Math.round(rect.width * dpr);
      const ch = Math.round(rect.height * dpr);
      if (canvas.width !== cw || canvas.height !== ch) {
        canvas.width = cw;
        canvas.height = ch;
      }
      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

      const w = rect.width;
      const h = rect.height;
      const plotW = Math.max(10, w - PAD_L - PAD_R);
      const plotH = Math.max(10, h - PAD_T - PAD_B);
      const midY = PAD_T + plotH / 2;

      const cs = getComputedStyle(document.documentElement);
      const bgColor = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
      const gridColor = cs.getPropertyValue("--border").trim() || "#2a3340";
      const gridStrong = cs.getPropertyValue("--border-strong").trim() || "#3e4a5c";
      const inkMuted = cs.getPropertyValue("--ink-muted").trim() || "#a9b5c6";
      const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
      const monoFont = cs.getPropertyValue("--font-mono").trim() || "monospace";
      const isDark = !theme.endsWith("-light");

      const freqToX = (f: number) => PAD_L + axis.toU(f) * plotW;
      const dbToY = (db: number) => midY - ((db - dbView.center) / dbView.range) * (plotH * 0.45);

      ctx.fillStyle = bgColor;
      ctx.fillRect(0, 0, w, h);

      // dB rács (1-2-5 lépésköz)
      ctx.font = `10px ${monoFont}`;
      const dbStep = dbView.range <= 6 ? 2 : dbView.range <= 18 ? 5 : 10;
      const minTick = Math.ceil((dbView.center - dbView.range / 0.9) / dbStep) * dbStep;
      const maxTick = Math.floor((dbView.center + dbView.range / 0.9) / dbStep) * dbStep;
      for (let d = minTick; d <= maxTick; d += dbStep) {
        const y = Math.round(dbToY(d)) + 0.5;
        if (y < PAD_T - 2 || y > PAD_T + plotH + 2) continue;
        ctx.strokeStyle = d === 0 ? gridStrong : gridColor;
        ctx.globalAlpha = d === 0 ? 0.9 : 0.45;
        ctx.lineWidth = 1;
        ctx.beginPath();
        ctx.moveTo(PAD_L, y);
        ctx.lineTo(PAD_L + plotW, y);
        ctx.stroke();
        ctx.globalAlpha = 1;
        ctx.fillStyle = inkSubtle;
        ctx.textAlign = "right";
        ctx.fillText(`${d > 0 ? "+" : ""}${d}`, PAD_L - 6, y + 3.5);
      }

      // Mellékrács (20 Hz–20 kHz)
      let lastMinorX = -999;
      ctx.strokeStyle = gridColor;
      ctx.lineWidth = 1;
      ctx.globalAlpha = plotW < 420 ? 0.14 : 0.22;
      for (const f of axis.minorTicks) {
        const x = Math.round(freqToX(f)) + 0.5;
        if (x < PAD_L + 1 || x > PAD_L + plotW - 1) continue;
        if (x - lastMinorX < 5) continue;
        lastMinorX = x;
        ctx.beginPath();
        ctx.moveTo(x, PAD_T);
        ctx.lineTo(x, PAD_T + plotH);
        ctx.stroke();
      }
      ctx.globalAlpha = 1;

      // Főrács + frekvenciafeliratok
      const placed: Array<{ l: number; r: number }> = [];
      for (const f of axis.majorTicks) {
        const xr = freqToX(f);
        const x = Math.round(xr) + 0.5;
        if (x < PAD_L - 1 || x > PAD_L + plotW + 1) continue;
        ctx.strokeStyle = gridColor;
        ctx.globalAlpha = 0.48;
        ctx.beginPath();
        ctx.moveTo(x, PAD_T);
        ctx.lineTo(x, PAD_T + plotH);
        ctx.stroke();
        ctx.globalAlpha = 1;

        const label = formatFreqTick(f);
        const tw = ctx.measureText(label).width;
        const tx = Math.min(PAD_L + plotW - tw / 2, Math.max(PAD_L + tw / 2, xr));
        const l = tx - tw / 2 - 4;
        const r = tx + tw / 2 + 4;
        if (!placed.some((p) => l < p.r && r > p.l)) {
          ctx.fillStyle = inkSubtle;
          ctx.textAlign = "center";
          ctx.fillText(label, tx, h - 8);
          placed.push({ l, r });
        }
      }

      // Közös TargetBandLayer (legfeljebb 3 egyedi célsáv, semleges --ink-muted)
      if (uniqueTargetBands.length > 0) {
        drawTargetBands({
          ctx,
          plot: { x: PAD_L, y: PAD_T, w: plotW, h: plotH },
          freqToX,
          dbToY,
          bands: uniqueTargetBands,
          tokens: { inkMuted, isDark },
        });
      }

      // Fejhallgató görbék (R20: fejhallgató = --series-1..3 szín, görbefajta = HP_SERIES_DASH minta)
      ctx.save();
      ctx.beginPath();
      ctx.rect(PAD_L, PAD_T, plotW, plotH);
      ctx.clip();

      const drawOrder: HpCompareSeriesKind[] = ["hp-target", "hp-eq", "hp-error", "hp-raw", "hp-equalized"];
      for (const { item, series } of seriesList) {
        const col = seriesColor(item.colorIndex, "#60a5fa");
        for (const kind of drawOrder) {
          if (!item.visible[kind]) continue;
          const dbArr = seriesDataForKind(series, kind);
          if (!dbArr || dbArr.length < 2) continue;
          ctx.save();
          ctx.strokeStyle = col;
          ctx.lineWidth = HP_SERIES_WIDTH[kind];
          ctx.lineCap = HP_SERIES_CAP[kind];
          ctx.setLineDash([...HP_SERIES_DASH[kind]]);
          ctx.beginPath();
          for (let i = 0; i < series.freq.length; i++) {
            const x = freqToX(series.freq[i]!);
            const y = dbToY(dbArr[i]!);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.stroke();
          ctx.restore();
        }
      }

      ctx.restore();
    };

    paintData();
    const ro = typeof ResizeObserver !== "undefined" ? new ResizeObserver(paintData) : null;
    ro?.observe(canvas);
    return () => ro?.disconnect();
  }, [axis, dbView, occluded, seriesList, theme, uniqueTargetBands]);

  // Kurzor külön rétegen (R20: egérmozgásra nem rajzolja újra az adatréteget)
  useEffect(() => {
    const canvas = cursorCanvasRef.current;
    if (!canvas) return;
    const rect = canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const cw = Math.round(rect.width * dpr);
    const ch = Math.round(rect.height * dpr);
    if (canvas.width !== cw || canvas.height !== ch) {
      canvas.width = cw;
      canvas.height = ch;
    }
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, rect.width, rect.height);

    if (cursorFreq === null || seriesList.length === 0) return;

    const plotW = Math.max(10, rect.width - PAD_L - PAD_R);
    const plotH = Math.max(10, rect.height - PAD_T - PAD_B);
    const midY = PAD_T + plotH / 2;
    const freqToX = (f: number) => PAD_L + axis.toU(f) * plotW;
    const dbToY = (db: number) => midY - ((db - dbView.center) / dbView.range) * (plotH * 0.45);

    const x = Math.round(freqToX(cursorFreq)) + 0.5;
    if (x < PAD_L || x > PAD_L + plotW) return;

    const cs = getComputedStyle(document.documentElement);
    const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";

    ctx.save();
    ctx.strokeStyle = inkSubtle;
    ctx.globalAlpha = cursorPinned ? 0.85 : 0.55;
    ctx.lineWidth = 1;
    ctx.setLineDash(cursorPinned ? [] : [3, 3]);
    ctx.beginPath();
    ctx.moveTo(x, PAD_T);
    ctx.lineTo(x, PAD_T + plotH);
    ctx.stroke();
    ctx.setLineDash([]);

    // Pont minden látható görbén
    for (const { item, series } of seriesList) {
      const col = seriesColor(item.colorIndex, "#60a5fa");
      for (const kind of ["hp-raw", "hp-target", "hp-eq", "hp-equalized", "hp-error"] as const) {
        if (!item.visible[kind]) continue;
        const arr = seriesDataForKind(series, kind);
        if (!arr) continue;
        const val = sampleCurveAtFreq(series.freq, arr, cursorFreq);
        const y = dbToY(val);
        if (y < PAD_T || y > PAD_T + plotH) continue;
        ctx.fillStyle = col;
        ctx.globalAlpha = 1;
        ctx.beginPath();
        ctx.arc(x, y, 3.5, 0, Math.PI * 2);
        ctx.fill();
      }
    }
    ctx.restore();
  }, [axis, cursorFreq, cursorPinned, dbView, seriesList, theme]);

  const freqFromPointer = (clientX: number): number | null => {
    const canvas = cursorCanvasRef.current;
    if (!canvas) return null;
    const rect = canvas.getBoundingClientRect();
    const x = clientX - rect.left;
    const plotW = Math.max(10, rect.width - PAD_L - PAD_R);
    if (x < PAD_L || x > PAD_L + plotW) return null;
    const u = (x - PAD_L) / plotW;
    return axis.toF(Math.min(1, Math.max(0, u)));
  };

  const handlePointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    if (cursorPinned || seriesList.length === 0) return;
    const now = performance.now();
    if (now - lastReadoutTsRef.current < 40) return;
    lastReadoutTsRef.current = now;
    setCursorFreq(freqFromPointer(e.clientX));
  };

  const handleClick = (e: React.MouseEvent<HTMLCanvasElement>) => {
    if (seriesList.length === 0) return;
    const f = freqFromPointer(e.clientX);
    if (f === null) return;
    if (cursorPinned) {
      setCursorPinned(false);
    } else {
      setCursorFreq(f);
      setCursorPinned(true);
    }
  };

  const handleKeyDown = (e: React.KeyboardEvent<HTMLCanvasElement>) => {
    if (seriesList.length === 0) return;
    const cur = cursorFreq ?? 1000;
    if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
      e.preventDefault();
      const oct = e.shiftKey ? 1 / 3 : 1 / 48;
      const factor = Math.pow(2, oct);
      const next = e.key === "ArrowRight" ? cur * factor : cur / factor;
      setCursorFreq(Math.min(20000, Math.max(20, next)));
      setCursorPinned(true);
    } else if (e.key === "Home") {
      e.preventDefault();
      setCursorFreq(20);
      setCursorPinned(true);
    } else if (e.key === "End") {
      e.preventDefault();
      setCursorFreq(20000);
      setCursorPinned(true);
    } else if (e.key === "Escape") {
      setCursorPinned(false);
      setCursorFreq(null);
    }
  };

  const yAxisText = t(yAxisLabelKeyForCompareNorm(norm));

  return (
    <Card as="section" className="aq-sound-stage-card aq-hpc-stage-card" data-testid="hpc-stage">
      <div className="aq-hpc-layout">
        {/* A sávcsík és a vászon közös oszlopban van, így a csík pontosan a rajzterülethez igazodik
            (a jelmagyarázat nem szélesíti ki a csíkot) */}
        <div className="aq-hpc-main" data-testid="hpc-main">
        {showBandLabels && (
          <BandLabelStrip
            axis={axis}
            uMin={0}
            uMax={1}
            padL={PAD_L}
            padR={PAD_R}
            testId="hpc-band-label-strip"
          />
        )}

        {/* Nagy 20 Hz–20 kHz log vászon (mindig LTR, R20) */}
        <div dir="ltr" className="aq-hpc-canvas-wrap">
          <canvas
            ref={dataCanvasRef}
            className="block w-full h-full"
            aria-hidden="true"
            data-testid="hpc-canvas"
          />
          <canvas
            ref={cursorCanvasRef}
            tabIndex={0}
            role="img"
            aria-label={t("hpc.chartAria")}
            className="aq-hpc-cursor-canvas"
            data-testid="hpc-cursor-canvas"
            onPointerMove={handlePointerMove}
            onPointerLeave={() => {
              if (!cursorPinned) setCursorFreq(null);
            }}
            onClick={handleClick}
            onKeyDown={handleKeyDown}
          />

          {/* Függőleges tengely felirata a választott normalizálással (alterv 3b-2/9) */}
          <div
            className="aq-eq-yaxis-label"
            data-testid="hpc-yaxis-label"
            data-norm-mode={norm}
          >
            {yAxisText}
          </div>

          {/* Kurzor frekvencia-leolvasó */}
          {cursorFreq !== null && seriesList.length > 0 && (
            <div className="aq-hpc-cursor-pill" role="status" data-testid="hpc-cursor-readout">
              <span className="font-mono tabular-nums font-semibold">{fmtFreq(cursorFreq)}</span>
              {cursorPinned && <span className="text-ink-subtle">· {t("hpc.pinned")}</span>}
            </div>
          )}

          {/* Üres állapot (R17) */}
          {items.length === 0 && (
            <div className="aq-hpc-empty" data-testid="hpc-empty-state">
              <Headphones size={22} className="text-ink-subtle" aria-hidden="true" />
              <p className="m-0 text-[12.5px] text-ink-muted text-center max-w-[340px]">
                {t("hpc.emptyHint")}
              </p>
            </div>
          )}
        </div>
        </div>

        {/* Jelmagyarázat (jobb oldalt, keskeny ablakban a vászon alá kerül) */}
        <aside className="aq-hpc-legend" aria-label={t("hpc.legendTitle")} data-testid="hpc-legend">
          <div className="flex items-center justify-between gap-2 pb-1.5 border-b border-border">
            <span className="text-[11.5px] font-semibold text-ink-muted uppercase tracking-wide">
              {t("hpc.legendTitle")}
            </span>
            {cursorFreq !== null && (
              <span className="font-mono text-[11px] tabular-nums text-ink">
                {fmtFreq(cursorFreq)}
              </span>
            )}
          </div>

          {items.length === 0 ? (
            <p className="m-0 text-[11.5px] text-ink-subtle">{t("hpc.legendEmpty")}</p>
          ) : (
            <div className="aq-hpc-legend-list">
              {items.map((item, idx) => {
                const s = computedById.get(item.id) ?? null;
                const tok = seriesToken(item.colorIndex);
                const hasEq = Boolean(s?.eqDb && s?.equalizedDb);
                const hasTarget = Boolean(s?.targetDb);

                const availableKinds: HpCompareSeriesKind[] = [];
                if (s) {
                  availableKinds.push("hp-raw");
                  if (hasTarget) availableKinds.push("hp-target");
                  // Javítás nélkül nincs EQ- és kiegyenlített sor (még tiltva sem!)
                  if (hasEq) {
                    availableKinds.push("hp-eq");
                    availableKinds.push("hp-equalized");
                  }
                  // Hiba sor csak cél mellett jelenik meg, alapból KI
                  if (hasTarget) availableKinds.push("hp-error");
                }

                return (
                  <div
                    key={item.id}
                    className="aq-hpc-legend-group"
                    data-testid={`hpc-legend-group-${idx}`}
                  >
                    <div className="flex items-start justify-between gap-1.5">
                      <div className="flex items-center gap-1.5 min-w-0">
                        <span
                          className="w-2.5 h-2.5 rounded-full shrink-0"
                          style={{ backgroundColor: `var(${tok})` }}
                          aria-hidden="true"
                        />
                        <span className="text-[12px] font-semibold text-ink truncate" title={item.name}>
                          {item.name}
                        </span>
                      </div>
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost aq-eq-icon-btn h-[20px] min-h-[20px] shrink-0"
                        onClick={() => removeHeadphone(item.id)}
                        aria-label={t("hpc.removeItem", { name: item.name })}
                        title={t("hpc.removeItem", { name: item.name })}
                        data-testid={`btn-hpc-legend-remove-${idx}`}
                      >
                        <X size={12} aria-hidden="true" />
                      </button>
                    </div>

                    <div
                      className="text-[10.5px] text-ink-subtle truncate"
                      data-testid={`hpc-source-${idx}`}
                    >
                      {item.originKind === "autoeq"
                        ? t("hpc.sourceAutoEqMeasured", { source: item.source })
                        : t("hpc.sourceOwnFile", { file: item.source })}
                    </div>

                    {item.loading && (
                      <div className="text-[11px] text-ink-muted">{t("eqTarget.loading")}</div>
                    )}

                    {!item.loading && !item.rawCurve && item.originKind === "autoeq" && (
                      <button
                        type="button"
                        className="aq-btn aq-eq-ctl-sm w-full justify-center"
                        onClick={() => void retryLoadHeadphone(item.id)}
                        data-testid={`btn-hpc-retry-${idx}`}
                      >
                        <Download size={12} aria-hidden="true" />
                        <span>{item.error ? t("hpc.retryLoad") : t("eqTarget.loadHpMeas")}</span>
                      </button>
                    )}

                    {s && (
                      <div className="flex flex-col gap-1 mt-0.5">
                        {availableKinds.map((kind) => {
                          const short = KIND_SHORT[kind];
                          const checked = item.visible[kind];
                          const arr = seriesDataForKind(s, kind);
                          const valText =
                            cursorFreq !== null && checked && arr
                              ? fmtDb(sampleCurveAtFreq(s.freq, arr, cursorFreq))
                              : null;
                          return (
                            <label
                              key={kind}
                              className="flex items-center gap-1.5 text-[11.5px] text-ink cursor-pointer select-none min-w-0"
                            >
                              <input
                                type="checkbox"
                                checked={checked}
                                onChange={() => toggleSeriesVisible(item.id, kind)}
                                data-testid={`hpc-legend-${idx}-${short}`}
                                className="shrink-0 accent-[var(--accent)]"
                              />
                              <LegendLineSwatch kind={kind} colorToken={tok} />
                              <span className="truncate flex-1">{t(KIND_LABEL_KEY[kind])}</span>
                              {valText && (
                                <span className="font-mono text-[10.5px] tabular-nums text-ink-muted shrink-0">
                                  {valText}
                                </span>
                              )}
                            </label>
                          );
                        })}
                      </div>
                    )}
                  </div>
                );
              })}
            </div>
          )}
        </aside>
      </div>
    </Card>
  );
}
