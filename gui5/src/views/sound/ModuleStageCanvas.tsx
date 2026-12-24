import { useEffect, useRef, useState } from "react";
import { sampleSpectrumAtFreq } from "@/dsp/eqMath";
import { formatFreqTick, makeFreqAxis } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { SpectrumMessage } from "@/ws/protocol";
import { getLastSpectrum, subscribeSpectrum } from "@/ws/session";

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

/**
 * Könnyű, 2D élő spektrum-vászon azon modulokhoz, amelyeknek nincs saját 2D görbéjük.
 * - RTL-ben is balról jobbra fut a frekvenciatengely.
 * - Szigorú R5: csak spektrum/téma/átméretezés hatására ütemez 1 db koaleszkált rAF-et.
 */
export function LiveSpectrumCanvas({ compact = false }: { compact?: boolean }) {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const specRef = useRef<SpectrumMessage | null>(getLastSpectrum());
  const rafRef = useRef<number | null>(null);

  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const eqFreqRange = useDspStore((s) => s.eqFreqRange);

  const paint = () => {
    rafRef.current = null;
    if (document.hidden || useAppStore.getState().occluded) return;
    const canvas = canvasRef.current;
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

    const w = rect.width;
    const h = rect.height;
    const padL = 32;
    const padR = 16;
    const padT = 12;
    const padB = 22;
    const plotW = Math.max(10, w - padL - padR);
    const plotH = Math.max(10, h - padT - padB);

    const cs = getComputedStyle(document.documentElement);
    const bgColor = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
    const gridColor = cs.getPropertyValue("--border").trim() || "#2a3340";
    const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
    const accentColor = cs.getPropertyValue("--accent-text").trim() || "#60a5fa";
    const monoFont = cs.getPropertyValue("--font-mono").trim() || "monospace";

    const axis = makeFreqAxis(useDspStore.getState().eqFreqRange);
    const freqToX = (f: number) => padL + axis.toU(f) * plotW;
    const xToFreq = (x: number) => axis.toF(clamp((x - padL) / plotW, 0, 1));

    ctx.fillStyle = bgColor;
    ctx.fillRect(0, 0, w, h);

    // Vízszintes dB vonalak
    ctx.strokeStyle = gridColor;
    ctx.globalAlpha = 0.4;
    ctx.lineWidth = 1;
    for (let i = 0; i <= 4; i++) {
      const y = Math.round(padT + (plotH * i) / 4) + 0.5;
      ctx.beginPath();
      ctx.moveTo(padL, y);
      ctx.lineTo(padL + plotW, y);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;

    // Mellékrács (évtizedenként 1–9)
    let lastMinorX = -999;
    ctx.strokeStyle = gridColor;
    ctx.globalAlpha = 0.2;
    for (const f of axis.minorTicks) {
      const x = Math.round(freqToX(f)) + 0.5;
      if (x < padL + 1 || x > padL + plotW - 1 || x - lastMinorX < 5) continue;
      lastMinorX = x;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;

    // Frekvenciarács + ütközésmentes feliratok
    ctx.font = `10px ${monoFont}`;
    ctx.textAlign = "center";
    const placed: Array<{ l: number; r: number }> = [];
    for (const f of axis.majorTicks) {
      const xr = freqToX(f);
      const x = Math.round(xr) + 0.5;
      ctx.strokeStyle = gridColor;
      ctx.globalAlpha = 0.4;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
      ctx.globalAlpha = 1;
      const label = formatFreqTick(f);
      const tw = ctx.measureText(label).width;
      const tx = clamp(xr, padL + tw / 2, padL + plotW - tw / 2);
      const l = tx - tw / 2 - 4;
      const r = tx + tw / 2 + 4;
      if (!placed.some((p) => l < p.r && r > p.l)) {
        ctx.fillStyle = inkSubtle;
        ctx.fillText(label, tx, h - 6);
        placed.push({ l, r });
      }
    }

    // Élő spektrum görbe
    const spec = specRef.current;
    if (spec && Array.isArray(spec.levels) && spec.levels.length > 0) {
      const steps = Math.min(260, Math.max(80, Math.floor(plotW / 2)));
      ctx.beginPath();
      ctx.moveTo(padL, padT + plotH);
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const f = xToFreq(x);
        const lv = clamp(sampleSpectrumAtFreq(f, spec.levels, spec.f0), 0, 1);
        ctx.lineTo(x, padT + plotH - lv * plotH * 0.92);
      }
      ctx.lineTo(padL + plotW, padT + plotH);
      ctx.closePath();

      const grad = ctx.createLinearGradient(0, padT, 0, padT + plotH);
      grad.addColorStop(0, "rgba(96, 165, 250, 0.36)");
      grad.addColorStop(1, "rgba(56, 189, 248, 0.04)");
      ctx.fillStyle = grad;
      ctx.fill();

      ctx.strokeStyle = accentColor;
      ctx.lineWidth = 1.6;
      ctx.stroke();
    }
  };

  const requestPaint = () => {
    if (rafRef.current !== null || document.hidden || useAppStore.getState().occluded) return;
    rafRef.current = window.requestAnimationFrame(paint);
  };

  useEffect(() => {
    const unsub = subscribeSpectrum((m) => {
      specRef.current = m;
      requestPaint();
    });
    const onVis = () => {
      if (!document.hidden) requestPaint();
    };
    document.addEventListener("visibilitychange", onVis);
    const canvas = canvasRef.current;
    const ro = canvas && typeof ResizeObserver !== "undefined" ? new ResizeObserver(requestPaint) : null;
    if (canvas && ro) ro.observe(canvas);
    requestPaint();
    return () => {
      unsub();
      document.removeEventListener("visibilitychange", onVis);
      ro?.disconnect();
      if (rafRef.current !== null) {
        window.cancelAnimationFrame(rafRef.current);
        rafRef.current = null;
      }
    };
  }, []);

  useEffect(() => {
    requestPaint();
  }, [theme, occluded, eqFreqRange]);

  return (
    <div
      dir="ltr"
      className={`relative w-full rounded-md border border-border bg-surface-0 overflow-hidden ${
        compact ? "flex-1 min-h-[180px]" : "flex-1 min-h-[300px]"
      }`}
    >
      <canvas
        ref={canvasRef}
        className="block w-full h-full"
        data-testid="live-spectrum-canvas"
      />
    </div>
  );
}

/**
 * Az impulzusválasz előnézetének megjelenített szakasza (mintasorszámok, mindkét vége beleértve). Nagyítva a legnagyobb
 * csúcs környéke: előtte a szakasz ötöde, utána a négyötöde; a szakasz az előnézet 6%-a, de legalább 32 pont.
 */
export function irPreviewWindow(preview: ArrayLike<number> | null, full: boolean): { from: number; to: number } {
  const n = preview?.length ?? 0;
  if (!preview || n < 2) return { from: 0, to: Math.max(0, n - 1) };
  if (full) return { from: 0, to: n - 1 };
  let peak = 0;
  let peakAbs = -1;
  for (let i = 0; i < n; i++) {
    const a = Math.abs(preview[i]!);
    if (a > peakAbs) {
      peakAbs = a;
      peak = i;
    }
  }
  const span = Math.min(n - 1, Math.max(32, Math.round(n * 0.06)));
  let from = Math.max(0, peak - Math.round(span * 0.2));
  const to = Math.min(n - 1, from + span);
  from = Math.max(0, to - span);
  return { from, to };
}

/**
 * Convolver IR hullámforma vászon a színpadon (F-035).
 */
export function ConvolverIrCanvas() {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const lang = useAppStore((s) => s.lang);
  const theme = useAppStore((s) => s.resolvedTheme);
  const ir = useDspStore((s) => s.ir);
  // P11: a kép a tüske környékére nagyítva indul (egy 683 ms-os szűrőn a teljes hossz csak egy vonal és egy tüske)
  const [full, setFull] = useState(false);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const win = irPreviewWindow(ir?.preview ?? null, full);
  const totalMs = ir ? (ir.frames / Math.max(1, ir.sr)) * 1000 : 0;
  const nPrev = ir?.preview?.length ?? 0;
  const msAt = (i: number) => (nPrev > 1 ? (totalMs * i) / (nPrev - 1) : 0);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const draw = () => {
      const rect = canvas.getBoundingClientRect();
      if (rect.width < 10 || rect.height < 10) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      canvas.width = Math.round(rect.width * dpr);
      canvas.height = Math.round(rect.height * dpr);
      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

      const w = rect.width;
      const h = rect.height;
      const cs = getComputedStyle(document.documentElement);
      const bg = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
      const border = cs.getPropertyValue("--border").trim() || "#2a3340";
      const accent = cs.getPropertyValue("--accent-text").trim() || "#60a5fa";

      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, w, h);

      const midY = h / 2;
      ctx.strokeStyle = border;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(0, midY + 0.5);
      ctx.lineTo(w, midY + 0.5);
      ctx.stroke();

      const whole = ir?.preview;
      if (!whole || whole.length === 0) return;
      const w0 = irPreviewWindow(whole, full);
      const preview = Array.from(whole).slice(w0.from, w0.to + 1);

      const n = preview.length;
      const maxAmp = preview.reduce((acc, v) => Math.max(acc, Math.abs(v)), 0.0001);
      const padX = 16;
      const plotW = Math.max(10, w - padX * 2);
      const halfH = h * 0.42;

      ctx.fillStyle = accent;
      ctx.globalAlpha = 0.25;
      ctx.beginPath();
      ctx.moveTo(padX, midY);
      for (let i = 0; i < n; i++) {
        const x = padX + (plotW * i) / Math.max(1, n - 1);
        const amp = (Math.abs(preview[i]!) / maxAmp) * halfH;
        ctx.lineTo(x, midY - amp);
      }
      for (let i = n - 1; i >= 0; i--) {
        const x = padX + (plotW * i) / Math.max(1, n - 1);
        const amp = (Math.abs(preview[i]!) / maxAmp) * halfH;
        ctx.lineTo(x, midY + amp);
      }
      ctx.closePath();
      ctx.fill();
      ctx.globalAlpha = 1;

      ctx.strokeStyle = accent;
      ctx.lineWidth = 1.4;
      ctx.beginPath();
      for (let i = 0; i < n; i++) {
        const x = padX + (plotW * i) / Math.max(1, n - 1);
        const y = midY - (preview[i]! / maxAmp) * halfH;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.stroke();
    };

    draw();
    const ro = typeof ResizeObserver !== "undefined" ? new ResizeObserver(draw) : null;
    ro?.observe(canvas);
    return () => ro?.disconnect();
  }, [ir, theme, full]);

  return (
    <div className="flex flex-col gap-2 flex-1 min-h-0" data-testid="convolver-impulse">
      {ir && nPrev > 1 && (
        <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] text-ink-muted">
          <span className="font-mono tabular-nums" data-testid="conv-impulse-range">
            {t("cv.stage.impulseRange", { from: msAt(win.from).toFixed(1), to: msAt(win.to).toFixed(1) })}
          </span>
          <span className="aq-seg" role="group" aria-label={t("cv.stage.zoomLabel")}>
            <button type="button" aria-pressed={!full} onClick={() => setFull(false)} data-testid="btn-conv-impulse-peak">
              {t("cv.stage.zoomPeak")}
            </button>
            <button type="button" aria-pressed={full} onClick={() => setFull(true)} data-testid="btn-conv-impulse-full">
              {t("cv.stage.zoomFull")}
            </button>
          </span>
        </div>
      )}

      <div
        dir="ltr"
        className="relative flex-1 min-h-[260px] rounded-md border border-border bg-surface-0 overflow-hidden"
      >
        <canvas ref={canvasRef} className="block w-full h-full" data-testid="convolver-ir-canvas" />
        {!ir && (
          <div className="absolute inset-0 flex items-center justify-center p-4 text-center text-[13px] text-ink-muted">
            {t("cv.none")}
          </div>
        )}
      </div>
    </div>
  );
}

/**
 * Limiter élő csúcs- és Gain Reduction mérősávok + élő spektrum (F-036, R2 scaleX).
 */
export function LimiterMetersCanvas() {
  const lang = useAppStore((s) => s.lang);
  const threshold = useDspStore((s) => s.limiter.threshold);
  const statusGr = useDspStore((s) => s.limiterGr);
  const [live, setLive] = useState({ peak: -90, gr: 0 });
  const t = (key: string) => translate(lang, key);

  useEffect(() => {
    const apply = (m: SpectrumMessage) => {
      setLive({
        peak: typeof m.peak === "number" ? m.peak : -90,
        gr: typeof m.gr === "number" ? m.gr : 0,
      });
    };
    const last = getLastSpectrum();
    if (last) apply(last);
    return subscribeSpectrum(apply);
  }, []);

  const peakNorm =
    live.peak <= -60
      ? 0
      : live.peak <= 0
        ? ((live.peak + 60) / 60) * 0.95
        : 0.95 + (Math.min(3, live.peak) / 3) * 0.05;
  const threshPct = clamp(((threshold + 60) / 60) * 95, 0, 100);
  const grVal = Math.abs(live.gr !== 0 ? live.gr : statusGr);
  const grNorm = clamp(grVal / 10, 0, 1);

  return (
    <div className="flex flex-col gap-3 h-full min-h-0" data-testid="limiter-stage">
      <div className="rounded-md border border-border bg-surface-1 p-3 flex flex-col gap-2.5">
        <div className="text-[12px] font-medium text-ink">{t("lim.meterTitle")}</div>

        {/* Peak mérő küszöbjelölővel */}
        <div className="flex flex-col gap-1">
          <div className="flex items-center justify-between text-[11px] font-mono text-ink-muted tabular-nums">
            <span>Peak</span>
            <span>{live.peak <= -89 ? "−∞ dBFS" : `${live.peak.toFixed(1)} dBFS`}</span>
          </div>
          <div dir="ltr" className="relative">
            <div className="aq-meter-track">
              <div
                className="aq-meter-fill"
                style={{
                  transform: `scaleX(${clamp(peakNorm, 0, 1).toFixed(4)})`,
                  background: live.peak > threshold ? "var(--danger)" : "var(--ok)",
                }}
              />
            </div>
            <div
              className="pointer-events-none absolute top-[-3px] bottom-[-3px] w-[2px] bg-warn-text"
              style={{ left: `${threshPct.toFixed(1)}%` }}
              title={`${t("lim.thresholdMark")}: ${threshold.toFixed(1)} dB`}
            />
          </div>
        </div>

        {/* Gain Reduction mérő */}
        <div className="flex flex-col gap-1">
          <div className="flex items-center justify-between text-[11px] font-mono text-ink-muted tabular-nums">
            <span>Gain Reduction</span>
            <span>{grVal < 0.05 ? "0.0 dB" : `−${grVal.toFixed(1)} dB`}</span>
          </div>
          <div dir="ltr" className="aq-meter-track">
            <div
              className="aq-meter-fill"
              style={{
                transform: `scaleX(${grNorm.toFixed(4)})`,
                background: "var(--warn)",
              }}
            />
          </div>
        </div>
      </div>

      <LiveSpectrumCanvas compact />
    </div>
  );
}

/**
 * Bass Enhancer felharmonikusok élő szintmérője + élő spektrum (F-038, R2 scaleX).
 */
export function BassMetersCanvas() {
  const lang = useAppStore((s) => s.lang);
  const [bhDb, setBhDb] = useState(-100);
  const t = (key: string) => translate(lang, key);

  useEffect(() => {
    const apply = (m: SpectrumMessage) => {
      if (typeof m.bh === "number") setBhDb(m.bh);
    };
    const last = getLastSpectrum();
    if (last) apply(last);
    return subscribeSpectrum(apply);
  }, []);

  const norm = clamp((clamp(bhDb, -100, 10) + 100) / 110, 0, 1);

  return (
    <div className="flex flex-col gap-3 h-full min-h-0" data-testid="bass-stage">
      <div className="rounded-md border border-border bg-surface-1 p-3 flex flex-col gap-2">
        <div className="flex items-center justify-between text-[12px]">
          <span className="font-medium text-ink">{t("bass.meterTitle")}</span>
          <span className="font-mono text-[11px] text-ink-muted tabular-nums">
            {bhDb <= -99 ? "−∞ dB" : `${bhDb.toFixed(1)} dB`}
          </span>
        </div>
        <div dir="ltr" className="aq-meter-track">
          <div
            className="aq-meter-fill"
            style={{
              transform: `scaleX(${norm.toFixed(4)})`,
              background: "var(--accent)",
            }}
          />
        </div>
      </div>

      <LiveSpectrumCanvas compact />
    </div>
  );
}
