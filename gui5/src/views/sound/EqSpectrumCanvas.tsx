import { useEffect, useRef } from "react";
import {
  bandHasGain,
  compileBands,
  evalCompiledAt,
  evalEngineResponseAt,
  evalLocalGroupDelayMs,
  sampleSpectrumAtFreq,
} from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_PALETTE, EQ_BAND_UNDO_TOAST_TAG, effectiveEqMode, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { EqResponseMessage, SpectrumMessage } from "@/ws/protocol";
import { getLastEqResponse, getLastSpectrum, subscribeEqResponse, subscribeSpectrum } from "@/ws/session";

const LOG_MIN = Math.log10(20);
const LOG_MAX = Math.log10(20000);
const FREQ_TICKS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] as const;

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

/**
 * Interaktív 2D EQ-grafikon az élő spektrum fölött, közös log10 frekvenciatengelyen (F-031).
 * - RTL-ben is balról jobbra fut a frekvenciatengely (DESIGN.md 8. pont).
 * - R5: nincs végtelen 60 Hz-es üresjárati rAF; kizárólag adat/állapot/átméretezés hatására rajzol.
 */
export function EqSpectrumCanvas() {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const focusedRef = useRef(false);
  const dragRef = useRef<
    | { kind: "node"; idx: number }
    | { kind: "pan"; startX: number; startY: number; origCenterLog: number; origDbCenter: number }
    | null
  >(null);
  const specRef = useRef<SpectrumMessage | null>(getLastSpectrum());
  const eqRespRef = useRef<EqResponseMessage | null>(getLastEqResponse());
  const rafRef = useRef<number | null>(null);

  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);

  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const eqOn = useDspStore((s) => s.modules.eq);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const preamp = useDspStore((s) => s.preamp);
  const selectedBandIndex = useDspStore((s) => s.selectedBandIndex);
  const showEqCurve = useDspStore((s) => s.showEqCurve);
  const showDelay = useDspStore((s) => s.showDelay);
  const showPhase = useDspStore((s) => s.showPhase);
  const eqDbRange = useDspStore((s) => s.eqDbRange);
  const eqDbCenter = useDspStore((s) => s.eqDbCenter);
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  const eqPanCenterLog = useDspStore((s) => s.eqPanCenterLog);
  const eqExpanded = useDspStore((s) => s.eqExpanded);

  const t = (key: string) => translate(lang, key);

  // Koordináta-átváltók a mindenkori állapotból
  const getAxisBounds = () => {
    const s = useDspStore.getState();
    const totalSpan = LOG_MAX - LOG_MIN;
    const visSpan = totalSpan / Math.max(1, s.eqZoomX);
    const half = visSpan / 2;
    const center = clamp(s.eqPanCenterLog, LOG_MIN + half, LOG_MAX - half);
    return {
      minLog: center - half,
      maxLog: center + half,
      visSpan,
      center,
      dbRange: s.eqDbRange,
      dbCenter: s.eqDbCenter,
    };
  };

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
    const padL = 44;
    const padR = 46;
    const padT = 14;
    const padB = 22;
    const plotW = Math.max(10, w - padL - padR);
    const plotH = Math.max(10, h - padT - padB);
    const midY = padT + plotH / 2;

    const st = useDspStore.getState();
    const sr = useAppStore.getState().sampleRate ?? 48000;
    const cs = getComputedStyle(document.documentElement);
    const bgColor = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
    const gridColor = cs.getPropertyValue("--border").trim() || "#2a3340";
    const gridStrong = cs.getPropertyValue("--border-strong").trim() || "#3e4a5c";
    const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
    const accentColor = cs.getPropertyValue("--accent-text").trim() || "#7cb0ff";
    const okColor = cs.getPropertyValue("--ok-text").trim() || "#4ade80";
    const warnColor = cs.getPropertyValue("--warn-text").trim() || "#fbbf24";
    const monoFont = cs.getPropertyValue("--font-mono").trim() || "monospace";

    const { minLog, maxLog, dbRange, dbCenter } = getAxisBounds();
    const freqToX = (f: number) =>
      padL + ((Math.log10(Math.max(10, f)) - minLog) / (maxLog - minLog)) * plotW;
    const xToFreq = (x: number) =>
      Math.pow(10, minLog + ((x - padL) / plotW) * (maxLog - minLog));
    const dbToY = (db: number) => midY - ((db - dbCenter) / dbRange) * (plotH * 0.45);

    // Háttér
    ctx.fillStyle = bgColor;
    ctx.fillRect(0, 0, w, h);

    // 1. Élő spektrum a görbe alatt, közös frekvenciatengelyen
    const spec = specRef.current;
    if (spec && Array.isArray(spec.levels) && spec.levels.length > 0) {
      ctx.save();
      ctx.beginPath();
      ctx.rect(padL, padT, plotW, plotH);
      ctx.clip();

      const steps = Math.min(260, Math.max(80, Math.floor(plotW / 2)));
      ctx.beginPath();
      ctx.moveTo(padL, padT + plotH);
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const f = xToFreq(x);
        const lv = clamp(sampleSpectrumAtFreq(f, spec.levels, spec.f0), 0, 1);
        const y = padT + plotH - lv * plotH * 0.88;
        ctx.lineTo(x, y);
      }
      ctx.lineTo(padL + plotW, padT + plotH);
      ctx.closePath();

      const grad = ctx.createLinearGradient(0, padT, 0, padT + plotH);
      grad.addColorStop(0, "rgba(96, 165, 250, 0.34)");
      grad.addColorStop(0.65, "rgba(56, 189, 248, 0.14)");
      grad.addColorStop(1, "rgba(56, 189, 248, 0.02)");
      ctx.fillStyle = grad;
      ctx.fill();

      ctx.strokeStyle = "rgba(96, 165, 250, 0.55)";
      ctx.lineWidth = 1;
      ctx.stroke();
      ctx.restore();
    }

    // 2. Rácsvonalak (dB és Hz)
    ctx.font = `10px ${monoFont}`;
    const dbStep = dbRange <= 3 ? 1 : dbRange <= 6 ? 2 : dbRange <= 18 ? 6 : 12;
    const minDbTick = Math.ceil((dbCenter - dbRange) / dbStep) * dbStep;
    const maxDbTick = Math.floor((dbCenter + dbRange) / dbStep) * dbStep;
    for (let d = minDbTick; d <= maxDbTick; d += dbStep) {
      const y = Math.round(dbToY(d)) + 0.5;
      if (y < padT - 2 || y > padT + plotH + 2) continue;
      ctx.strokeStyle = d === 0 ? gridStrong : gridColor;
      ctx.globalAlpha = d === 0 ? 0.9 : 0.45;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(padL, y);
      ctx.lineTo(padL + plotW, y);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = inkSubtle;
      ctx.textAlign = "right";
      ctx.fillText(`${d > 0 ? "+" : ""}${d}`, padL - 6, y + 3.5);
    }

    for (const f of FREQ_TICKS) {
      const x = Math.round(freqToX(f)) + 0.5;
      if (x < padL - 1 || x > padL + plotW + 1) continue;
      ctx.strokeStyle = gridColor;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = inkSubtle;
      ctx.textAlign = "center";
      ctx.fillText(f >= 1000 ? `${f / 1000}k` : String(f), x, h - 6);
    }

    // 3. EQ görbe / csoportkésleltetés / fázis
    const activeBands = st.eqSplit && st.eqActiveChannel === "R" ? st.bandsR : st.bands;
    const compiledActive = compileBands(activeBands, sr);
    const compiledOther = st.eqSplit
      ? compileBands(st.eqActiveChannel === "R" ? st.bands : st.bandsR, sr)
      : null;
    const resp = eqRespRef.current;

    const samplePoint = (f: number, ch: "L" | "R", comp: ReturnType<typeof compileBands>) => {
      if (comp.length === 0) {
        return { magDb: 0, phaseDeg: 0, delayMs: 0 };
      }
      // A motor a hatásos (a „Legjobb minőség” által felülírt) móddal számol
      const runMode = effectiveEqMode(st);
      if (resp && resp.mode === runMode) {
        const eng = evalEngineResponseAt(resp, f, ch);
        if (eng && Number.isFinite(eng.magDb) && eng.magDb > -90) return eng;
      }
      const loc = evalCompiledAt(comp, f, sr);
      return {
        magDb: loc.magDb,
        phaseDeg: runMode === 0 ? loc.phaseDeg : 0,
        delayMs: runMode === 0 ? evalLocalGroupDelayMs(comp, f, sr) : 0,
      };
    };

    const steps = Math.max(120, Math.floor(plotW / 2));
    const ptsMag: Array<[number, number]> = [];
    const ptsPhase: Array<[number, number]> = [];
    const rawDelays: number[] = [];

    for (let i = 0; i <= steps; i++) {
      const x = padL + (plotW * i) / steps;
      const f = xToFreq(x);
      const res = samplePoint(f, st.eqActiveChannel, compiledActive);
      ptsMag.push([x, dbToY(res.magDb + st.preamp)]);
      ptsPhase.push([x, midY - (res.phaseDeg / 180) * (plotH * 0.45)]);
      rawDelays.push(res.delayMs);
    }

    ctx.save();
    ctx.beginPath();
    ctx.rect(padL, padT, plotW, plotH);
    ctx.clip();

    // Split másik csatorna halványan
    if (st.showEqCurve && st.eqSplit && compiledOther) {
      const otherCh = st.eqActiveChannel === "R" ? "L" : "R";
      ctx.beginPath();
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const f = xToFreq(x);
        const res = samplePoint(f, otherCh, compiledOther);
        const y = dbToY(res.magDb + st.preamp);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = inkSubtle;
      ctx.globalAlpha = 0.45;
      ctx.lineWidth = 1.5;
      ctx.setLineDash([4, 4]);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.globalAlpha = 1;
    }

    // Fázis görbe
    if (st.showPhase) {
      ctx.beginPath();
      for (let i = 0; i < ptsPhase.length; i++) {
        const [x, y] = ptsPhase[i]!;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = okColor;
      ctx.lineWidth = 1.4;
      ctx.setLineDash([5, 4]);
      ctx.stroke();
      ctx.setLineDash([]);
    }

    // Csoportkésleltetés görbe
    if (st.showDelay) {
      const sortedAbs = rawDelays.map((v) => Math.abs(v)).sort((a, b) => a - b);
      const ref98 = sortedAbs[Math.floor(sortedAbs.length * 0.98)] ?? 1;
      const delayScale = [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000].find((v) => v >= ref98 * 0.98) ?? 1000;
      ctx.beginPath();
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const y = midY - (rawDelays[i]! / delayScale) * (plotH * 0.45);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = warnColor;
      ctx.lineWidth = 1.5;
      ctx.stroke();

      ctx.restore();
      ctx.fillStyle = warnColor;
      ctx.textAlign = "left";
      ctx.fillText(`+${delayScale}ms`, padL + plotW + 4, padT + 10);
      ctx.fillText(`-${delayScale}ms`, padL + plotW + 4, padT + plotH - 2);
      ctx.save();
      ctx.beginPath();
      ctx.rect(padL, padT, plotW, plotH);
      ctx.clip();
    }

    // Fő EQ görbe + kitöltés (4b #5: kikapcsolt EQ-nál halványított, szaggatott görbe)
    const eqBypassed = !st.modules.eq;
    if (st.showEqCurve && ptsMag.length > 1) {
      const zeroY = dbToY(0);
      ctx.beginPath();
      ctx.moveTo(ptsMag[0]![0], zeroY);
      for (const [x, y] of ptsMag) ctx.lineTo(x, y);
      ctx.lineTo(ptsMag[ptsMag.length - 1]![0], zeroY);
      ctx.closePath();
      ctx.fillStyle = accentColor;
      ctx.globalAlpha = eqBypassed ? 0.05 : 0.14;
      ctx.fill();
      ctx.globalAlpha = 1;

      ctx.save();
      ctx.beginPath();
      for (let i = 0; i < ptsMag.length; i++) {
        const [x, y] = ptsMag[i]!;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = accentColor;
      ctx.lineWidth = eqBypassed ? 1.8 : 2.2;
      if (eqBypassed) {
        ctx.globalAlpha = 0.42;
        ctx.setLineDash([6, 4]);
      }
      ctx.stroke();
      ctx.restore();
    }

    // 4. Interaktív sáv-csomópontok
    ctx.save();
    if (eqBypassed) ctx.globalAlpha = 0.45;
    activeBands.forEach((b, idx) => {
      const px = freqToX(b.freq);
      if (px < padL - 12 || px > padL + plotW + 12) return;
      const pyRaw = dbToY(bandHasGain(b.type) ? b.gain : 0);
      const py = clamp(pyRaw, padT + 10, padT + plotH - 10);
      const isSel = idx === st.selectedBandIndex;
      const col = EQ_BAND_PALETTE[idx % EQ_BAND_PALETTE.length]!;

      ctx.beginPath();
      ctx.arc(px, py, isSel ? 9 : 7, 0, Math.PI * 2);
      ctx.fillStyle = isSel ? col : bgColor;
      ctx.fill();
      ctx.lineWidth = isSel ? 2.5 : 2;
      ctx.strokeStyle = col;
      ctx.stroke();

      ctx.fillStyle = isSel ? "#0c0f13" : col;
      ctx.font = `700 9px ${monoFont}`;
      ctx.textAlign = "center";
      ctx.fillText(String(idx + 1), px, py + 3);
    });
    ctx.restore();

    ctx.restore();
  };

  const requestPaint = () => {
    if (rafRef.current !== null) return;
    if (document.hidden || useAppStore.getState().occluded) return;
    rafRef.current = window.requestAnimationFrame(paint);
  };

  // Spektrum, eq_response, ResizeObserver és láthatóság feliratkozások (R5 + B-09)
  useEffect(() => {
    const unsubSpec = subscribeSpectrum((m) => {
      specRef.current = m;
      requestPaint();
    });
    const unsubEq = subscribeEqResponse((m) => {
      eqRespRef.current = m;
      requestPaint();
    });

    const onVis = () => {
      if (!document.hidden) requestPaint();
    };
    document.addEventListener("visibilitychange", onVis);

    const canvas = canvasRef.current;
    const ro =
      canvas && typeof ResizeObserver !== "undefined"
        ? new ResizeObserver(() => requestPaint())
        : null;
    if (canvas && ro) ro.observe(canvas);

    requestPaint();

    return () => {
      unsubSpec();
      unsubEq();
      document.removeEventListener("visibilitychange", onVis);
      ro?.disconnect();
      if (rafRef.current !== null) {
        window.cancelAnimationFrame(rafRef.current);
        rafRef.current = null;
      }
    };
  }, []);

  // Reaktív állapotváltozásra újrarajzolás
  useEffect(() => {
    requestPaint();
  }, [
    theme,
    occluded,
    sampleRate,
    bands,
    bandsR,
    eqOn,
    eqSplit,
    eqActiveChannel,
    preamp,
    selectedBandIndex,
    showEqCurve,
    showDelay,
    showPhase,
    eqDbRange,
    eqDbCenter,
    eqZoomX,
    eqPanCenterLog,
    eqExpanded,
  ]);

  const toCanvasCoords = (clientX: number, clientY: number) => {
    const canvas = canvasRef.current!;
    const rect = canvas.getBoundingClientRect();
    const x = clientX - rect.left;
    const y = clientY - rect.top;
    const padL = 44;
    const padR = 46;
    const padT = 14;
    const padB = 22;
    const plotW = Math.max(10, rect.width - padL - padR);
    const plotH = Math.max(10, rect.height - padT - padB);
    const midY = padT + plotH / 2;
    const { minLog, maxLog, dbRange, dbCenter } = getAxisBounds();
    const freq = Math.pow(10, minLog + ((x - padL) / plotW) * (maxLog - minLog));
    const db = dbCenter - ((y - midY) / (plotH * 0.45)) * dbRange;
    const freqToX = (f: number) =>
      padL + ((Math.log10(Math.max(10, f)) - minLog) / (maxLog - minLog)) * plotW;
    const dbToY = (d: number) => midY - ((d - dbCenter) / dbRange) * (plotH * 0.45);
    return { x, y, padL, padT, plotW, plotH, freq, db, freqToX, dbToY };
  };

  const findHitNode = (x: number, y: number, freqToX: (f: number) => number, dbToY: (d: number) => number) => {
    const st = useDspStore.getState();
    const list = st.eqSplit && st.eqActiveChannel === "R" ? st.bandsR : st.bands;
    let best = -1;
    let bestDist = 16;
    list.forEach((b, idx) => {
      const px = freqToX(b.freq);
      const py = dbToY(bandHasGain(b.type) ? b.gain : 0);
      const dist = Math.hypot(x - px, y - py);
      if (dist < bestDist) {
        bestDist = dist;
        best = idx;
      }
    });
    return best;
  };

  const handlePointerDown = (e: React.PointerEvent<HTMLCanvasElement>) => {
    focusedRef.current = true;
    const canvas = canvasRef.current;
    if (!canvas) return;
    canvas.focus({ preventScroll: true });
    const c = toCanvasCoords(e.clientX, e.clientY);

    if (e.button === 2) {
      const st = useDspStore.getState();
      dragRef.current = {
        kind: "pan",
        startX: e.clientX,
        startY: e.clientY,
        origCenterLog: st.eqPanCenterLog,
        origDbCenter: st.eqDbCenter,
      };
      canvas.setPointerCapture(e.pointerId);
      return;
    }

    const hit = findHitNode(c.x, c.y, c.freqToX, c.dbToY);
    if (hit >= 0) {
      useDspStore.getState().setSelectedBandIndex(hit);
      if (useAppStore.getState().connectionPhase === "connected") {
        dragRef.current = { kind: "node", idx: hit };
        canvas.setPointerCapture(e.pointerId);
      }
      return;
    }

    const st = useDspStore.getState();
    if (st.eqZoomX > 1.01 || Math.abs(st.eqDbCenter) > 0.05) {
      dragRef.current = {
        kind: "pan",
        startX: e.clientX,
        startY: e.clientY,
        origCenterLog: st.eqPanCenterLog,
        origDbCenter: st.eqDbCenter,
      };
      canvas.setPointerCapture(e.pointerId);
    }
  };

  const handlePointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    const drag = dragRef.current;
    if (!drag) return;
    const c = toCanvasCoords(e.clientX, e.clientY);

    if (drag.kind === "node") {
      const nextFreq = Math.round(clamp(c.freq, 10, 24000));
      const nextGain = Number(clamp(c.db, -36, 36).toFixed(1));
      useDspStore.getState().updateActiveBands((prev) =>
        prev.map((b, i) =>
          i === drag.idx
            ? { ...b, freq: nextFreq, gain: bandHasGain(b.type) ? nextGain : b.gain }
            : b
        )
      );
      return;
    }

    const dx = e.clientX - drag.startX;
    const dy = e.clientY - drag.startY;
    const { visSpan, dbRange } = getAxisBounds();
    const dLog = -(dx / c.plotW) * visSpan;
    const dDb = (dy / (c.plotH * 0.45)) * dbRange;
    useDspStore.getState().setEqGraphOption({
      eqPanCenterLog: clamp(drag.origCenterLog + dLog, LOG_MIN + visSpan / 2, LOG_MAX - visSpan / 2),
      eqDbCenter: clamp(drag.origDbCenter + dDb, -36, 36),
      eqAutoFit: false,
    });
  };

  const handlePointerUp = (e: React.PointerEvent<HTMLCanvasElement>) => {
    if (dragRef.current) {
      dragRef.current = null;
      canvasRef.current?.releasePointerCapture?.(e.pointerId);
    }
  };

  const handleDoubleClick = (e: React.MouseEvent<HTMLCanvasElement>) => {
    if (useAppStore.getState().connectionPhase !== "connected") return;
    const c = toCanvasCoords(e.clientX, e.clientY);
    if (c.x < c.padL || c.x > c.padL + c.plotW || c.y < c.padT || c.y > c.padT + c.plotH) return;
    const hit = findHitNode(c.x, c.y, c.freqToX, c.dbToY);
    if (hit < 0) {
      useDspStore.getState().addEqBand(Math.round(clamp(c.freq, 20, 20000)), Number(clamp(c.db, -24, 24).toFixed(1)));
    }
  };

  const handleWheel = (e: React.WheelEvent<HTMLCanvasElement>) => {
    const dir = (Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX) > 0 ? 1 : -1;
    const st = useDspStore.getState();

    if (e.ctrlKey && e.shiftKey) {
      e.preventDefault();
      const nextRange = clamp(Number((st.eqDbRange * (dir > 0 ? 1.25 : 0.8)).toFixed(1)), 1, 48);
      st.setEqGraphOption({ eqDbRange: nextRange, eqAutoFit: false });
      return;
    }
    if (e.ctrlKey) {
      e.preventDefault();
      st.setEqGraphOption({
        eqZoomX: clamp(Number((st.eqZoomX + (dir > 0 ? -0.2 : 0.2)).toFixed(2)), 1, 5),
      });
      return;
    }
    if (e.shiftKey) {
      e.preventDefault();
      const { visSpan } = getAxisBounds();
      st.setEqGraphOption({
        eqPanCenterLog: clamp(
          st.eqPanCenterLog + dir * visSpan * 0.08,
          LOG_MIN + visSpan / 2,
          LOG_MAX - visSpan / 2
        ),
      });
      return;
    }
    if (e.altKey) {
      e.preventDefault();
      st.setEqGraphOption({
        eqDbCenter: clamp(st.eqDbCenter - dir * ((2 * st.eqDbRange) / 0.9) * 0.08, -36, 36),
        eqAutoFit: false,
      });
      return;
    }
    if (!focusedRef.current) return;
    if (useAppStore.getState().connectionPhase !== "connected") return;
    if (st.selectedBandIndex < 0) return;

    e.preventDefault();
    st.updateActiveBands((prev) =>
      prev.map((b, i) =>
        i === st.selectedBandIndex
          ? { ...b, q: Number(clamp(b.q + (dir > 0 ? -0.15 : 0.15), 0.1, 100).toFixed(2)) }
          : b
      )
    );
  };

  const handleKeyDown = (e: React.KeyboardEvent<HTMLCanvasElement>) => {
    const st = useDspStore.getState();
    const idx = st.selectedBandIndex;
    if (e.key === "Home") {
      e.preventDefault();
      st.setEqGraphOption({
        eqZoomX: 1,
        eqPanCenterLog: 0.5 * (LOG_MIN + LOG_MAX),
        eqDbRange: 12,
        eqDbCenter: 0,
        eqAutoFit: true,
      });
      return;
    }
    if (idx < 0) return;
    if (useAppStore.getState().connectionPhase !== "connected") return;
    if (e.key === "Delete" || e.key === "Backspace") {
      e.preventDefault();
      const undo = st.deleteSelectedBand();
      if (undo) {
        const f = undo.deletedBand.freq;
        const freqTxt =
          f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(f)} Hz`;
        const curLang = useAppStore.getState().lang;
        useSystemStore.getState().showToast(
          translate(curLang, "band.deletedUndo", {
            n: undo.deletedIndex + 1,
            freq: freqTxt,
          }),
          "info",
          6500,
          {
            label: translate(curLang, "ui5.undo"),
            onClick: () => {
              const res = useDspStore.getState().restoreDeletedBand(undo);
              if (res === "full") {
                useSystemStore.getState().showToast(
                  translate(useAppStore.getState().lang, "band.max", { n: 32 }),
                  "warn",
                  4000
                );
              }
            },
          },
          EQ_BAND_UNDO_TOAST_TAG
        );
      }
      return;
    }
    if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
      e.preventDefault();
      const factor = e.shiftKey ? 1.05 : 1.015;
      st.updateActiveBands((prev) =>
        prev.map((b, i) =>
          i === idx
            ? {
                ...b,
                freq: Math.round(
                  clamp(e.key === "ArrowRight" ? b.freq * factor : b.freq / factor, 10, 24000)
                ),
              }
            : b
        )
      );
      return;
    }
    if (e.key === "ArrowUp" || e.key === "ArrowDown") {
      e.preventDefault();
      const sign = e.key === "ArrowUp" ? 1 : -1;
      st.updateActiveBands((prev) =>
        prev.map((b, i) => {
          if (i !== idx) return b;
          if (e.shiftKey) {
            return { ...b, q: Number(clamp(b.q + sign * 0.1, 0.1, 100).toFixed(2)) };
          }
          if (!bandHasGain(b.type)) return b;
          return { ...b, gain: Number(clamp(b.gain + sign * 0.5, -36, 36).toFixed(1)) };
        })
      );
    }
  };

  return (
    <div
      dir="ltr"
      className={`relative w-full rounded-md border border-border bg-surface-0 overflow-hidden ${
        eqExpanded ? "min-h-[460px] flex-1" : "min-h-[300px] flex-1"
      }`}
    >
      <canvas
        ref={canvasRef}
        tabIndex={0}
        role="img"
        aria-label={t("mod.eq")}
        className="block w-full h-full cursor-crosshair"
        data-testid="eq-spectrum-canvas"
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerLeave={() => {
          focusedRef.current = false;
        }}
        onDoubleClick={handleDoubleClick}
        onWheel={handleWheel}
        onKeyDown={handleKeyDown}
        onContextMenu={(e) => e.preventDefault()}
      />
      {!hasEngineState && (
        <div
          className="pointer-events-none absolute inset-0 flex items-center justify-center bg-surface-0/45"
          role="status"
          data-testid="eq-canvas-state-overlay"
        >
          <span className="px-3 py-1.5 rounded-sm border border-border-strong bg-surface-1/95 text-[12px] font-medium text-ink-muted shadow-[var(--shadow-sm)]">
            {phase === "disconnected" ? t("ui5.stateUnavailable") : t("ui5.stateLoading")}
          </span>
        </div>
      )}
      {hasEngineState && !eqOn && (
        <div
          className="pointer-events-none absolute top-2.5 right-14 px-2.5 py-1 rounded-sm border border-border-strong bg-surface-1/90 font-mono text-[11px] font-medium text-ink-muted"
          role="status"
          data-testid="eq-bypass-badge"
        >
          {t("ui5.eqBypassed")}
        </div>
      )}
    </div>
  );
}
