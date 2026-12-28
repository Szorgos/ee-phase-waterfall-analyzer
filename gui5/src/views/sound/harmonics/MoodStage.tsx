import { useEffect, useRef, useState, type KeyboardEvent, type PointerEvent } from "react";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { sampleSpectrumAtFreq } from "@/dsp/eqMath";
import { DEFAULT_XOVER, addedRatio, audiblePct, bandAt, bandEdges, magnify, moveXover, type HarmonicsParams } from "@/dsp/harmonics";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { SpectrumMessage } from "@/ws/protocol";
import { getLastSpectrum, subscribeSpectrum } from "@/ws/session";
import { bandKey, kindKey, ORDERS, useNumbers, useT } from "./parts";

const F_LO = 20;
const F_HI = 22000;
const SPAN = Math.log(F_HI / F_LO);
const TICKS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const PAD = { l: 14, r: 14, t: 26, b: 22 };
const toU = (f: number) => Math.log(Math.min(F_HI, Math.max(F_LO, f)) / F_LO) / SPAN;
const toF = (u: number) => F_LO * Math.exp(Math.min(1, Math.max(0, u)) * SPAN);

/** Az eredeti szint magassága (−77 … −23 dB), és fölötte a páros, majd a páratlan hozzáadott rész (0 … 1, nagyítva). */
export function stageColumn(p: HarmonicsParams, on: boolean, f: number, spec: SpectrumMessage | null) {
  const levels = spec?.levels ?? [];
  const base = Math.min(1, Math.max(0, (sampleSpectrumAtFreq(f, levels, spec?.f0) - 0.15) / 0.6)) * 0.62;
  if (!on || base <= 0) return { base, even: base, odd: base };
  const r = addedRatio(p, f, levels, spec?.f0);
  const even = base + 0.2 * magnify(r.even);
  return { base, even, odd: even + 0.16 * magnify(r.odd) };
}

/** A Hangulatok színpada: élő spektrum, fölötte a hozzáadott rész; húzható sávhatárok, és egy alaphang ívei. */
export function MoodStage() {
  const t = useT();
  const { hz } = useNumbers();
  const p = useDspStore((s) => s.harmonics);
  const on = useDspStore((s) => s.modules.harmonics) && !p.compare;
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const calm = useReducedMotion();
  const canvas = useRef<HTMLCanvasElement | null>(null);
  const spec = useRef<SpectrumMessage | null>(getLastSpectrum());
  const raf = useRef<number | null>(null);
  const [probe, setProbe] = useState<number | null>(null);
  const [dragging, setDragging] = useState<number | null>(null);

  const paint = () => {
    raf.current = null;
    const el = canvas.current;
    if (!el || document.hidden || useAppStore.getState().occluded) return;
    const { width: w, height: h } = el.getBoundingClientRect();
    const ctx = w > 40 && h > 60 ? el.getContext("2d") : null;
    if (!ctx) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    if (el.width !== Math.round(w * dpr) || el.height !== Math.round(h * dpr)) {
      el.width = Math.round(w * dpr);
      el.height = Math.round(h * dpr);
    }
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(document.documentElement);
    const c = (name: string) => css.getPropertyValue(name).trim();
    const even = c("--series-2"), odd = c("--series-4"), ink = c("--ink-subtle"), grid = c("--border");
    const pw = w - PAD.l - PAD.r, ph = h - PAD.t - PAD.b, y0 = PAD.t + ph;
    const x = (f: number) => PAD.l + toU(f) * pw;
    const y = (v: number) => y0 - v * ph;
    ctx.clearRect(0, 0, w, h);

    ctx.font = `10px ${c("--font-mono") || "monospace"}`;
    ctx.textAlign = "center";
    ctx.lineWidth = 1;
    for (const f of TICKS) {
      ctx.strokeStyle = grid;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      ctx.moveTo(Math.round(x(f)) + 0.5, PAD.t);
      ctx.lineTo(Math.round(x(f)) + 0.5, y0);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = ink;
      const label = f >= 1000 ? `${f / 1000}k` : String(f);
      ctx.fillText(label, Math.min(w - 12, Math.max(12, x(f))), h - 7);
    }

    const n = Math.max(80, Math.min(320, Math.floor(pw / 2)));
    const col = Array.from({ length: n + 1 }, (_, i) => stageColumn(p, on, toF(i / n), spec.current));
    const line = (key: "base" | "even" | "odd", back = false) => {
      for (let j = 0; j <= n; j++) {
        const i = back ? n - j : j;
        const px = PAD.l + (pw * i) / n;
        if (j === 0 && !back) ctx.moveTo(px, y(col[i]![key]));
        else ctx.lineTo(px, y(col[i]![key]));
      }
    };
    ctx.beginPath();
    line("base");
    ctx.lineTo(PAD.l + pw, y0);
    ctx.lineTo(PAD.l, y0);
    ctx.closePath();
    ctx.fillStyle = ink;
    ctx.globalAlpha = 0.22;
    ctx.fill();
    ctx.globalAlpha = 0.6;
    ctx.beginPath();
    line("base");
    ctx.strokeStyle = ink;
    ctx.stroke();
    ctx.globalAlpha = 1;
    if (on) {
      const layer = (lo: "base" | "even", hi: "even" | "odd", color: string, hatch: boolean) => {
        ctx.save();
        ctx.beginPath();
        line(hi);
        line(lo, true);
        ctx.closePath();
        ctx.clip();
        ctx.fillStyle = color;
        ctx.globalAlpha = hatch ? 0.22 : 0.42;
        ctx.fillRect(0, 0, w, h);
        if (hatch) {   // a páratlan mintája: a szín nélkül is megkülönböztethető
          ctx.globalAlpha = 0.75;
          ctx.strokeStyle = color;
          ctx.lineWidth = 1.2;
          ctx.beginPath();
          for (let s = -h; s < w; s += 7) {
            ctx.moveTo(s, h);
            ctx.lineTo(s + h, 0);
          }
          ctx.stroke();
        }
        ctx.restore();
        ctx.beginPath();
        line(hi);
        ctx.strokeStyle = color;
        ctx.lineWidth = 1.6;
        ctx.setLineDash(hatch ? [4, 3] : []);
        ctx.stroke();
        ctx.setLineDash([]);
      };
      layer("base", "even", even, false);
      layer("even", "odd", odd, true);
    }

    if (probe !== null && on) {
      const h4 = audiblePct(p, bandAt(p, probe));
      const top = (f: number) => y(stageColumn(p, on, f, spec.current).odd);
      ORDERS.forEach(({ k, even: isEven }, i) => {
        if (!(h4[i]! > 0) || probe * k > F_HI) return;
        const x1 = x(probe), x2 = x(probe * k), y1 = top(probe), y2 = top(probe * k);
        ctx.strokeStyle = isEven ? even : odd;
        ctx.lineWidth = 1 + h4[i]! * 22;
        ctx.setLineDash(isEven ? [] : [5, 3]);
        ctx.beginPath();
        ctx.moveTo(x1, y1);
        ctx.quadraticCurveTo((x1 + x2) / 2, Math.max(4, Math.min(y1, y2) - 14 - 9 * k), x2, y2);
        ctx.stroke();
        ctx.setLineDash([]);
        ctx.fillStyle = ctx.strokeStyle;
        ctx.beginPath();
        if (isEven) ctx.arc(x2, y2, 4, 0, 2 * Math.PI);
        else [[0, -5], [5, 0], [0, 5], [-5, 0]].forEach(([dx, dy]) => ctx.lineTo(x2 + dx!, y2 + dy!));
        ctx.fill();
      });
      ctx.fillStyle = c("--ink");
      ctx.beginPath();
      ctx.arc(x(probe), top(probe), 4.5, 0, 2 * Math.PI);
      ctx.fill();
    }
  };
  const paintRef = useRef(paint);
  paintRef.current = paint;
  const request = () => {
    if (raf.current === null && !document.hidden) raf.current = requestAnimationFrame(() => paintRef.current());
  };

  useEffect(() => {
    let last = 0;
    const unsub = subscribeSpectrum((m) => {
      spec.current = m;
      // Csökkentett mozgásnál a kép nem folyik, csak másodpercenként kétszer frissül
      if (calm && performance.now() - last < 500) return;
      last = performance.now();
      request();
    });
    const ro = typeof ResizeObserver !== "undefined" ? new ResizeObserver(request) : null;
    if (canvas.current) ro?.observe(canvas.current);
    document.addEventListener("visibilitychange", request);
    return () => {
      unsub();
      ro?.disconnect();
      document.removeEventListener("visibilitychange", request);
      if (raf.current !== null) cancelAnimationFrame(raf.current);
      raf.current = null;
    };
  }, [calm]);
  useEffect(request, [p, on, probe, theme, occluded]);

  const freqAt = (e: PointerEvent, el: HTMLElement) => {
    const r = el.getBoundingClientRect();
    return toF((e.clientX - r.left - PAD.l) / Math.max(1, r.width - PAD.l - PAD.r));
  };
  const probeKey = (e: KeyboardEvent) => {
    const step = { ArrowRight: 1, ArrowLeft: -1 }[e.key];
    if (step) {
      e.preventDefault();
      setProbe((f) => Math.min(20000, Math.max(20, (f ?? 440) * 2 ** ((step * (e.shiftKey ? 12 : 1)) / 12))));
    } else if (e.key === "Escape") setProbe(null);
  };
  const xoverKey = (i: number) => (e: KeyboardEvent) => {
    const step = { ArrowRight: 1, ArrowUp: 1, ArrowLeft: -1, ArrowDown: -1 }[e.key];
    if (!step || offline) return;
    e.preventDefault();
    e.stopPropagation();
    setHarmonics({ xover: moveXover(p, i, p.xover[i]! * 2 ** ((step * (e.shiftKey ? 4 : 1)) / 24)) });
  };

  const edges = bandEdges(p);
  const shown = probe !== null && on ? audiblePct(p, bandAt(p, probe)) : null;
  const heard = shown ? ORDERS.filter((o, i) => shown[i]! > 0 && probe! * o.k <= F_HI) : [];
  const pos = (f: number) => `calc(${PAD.l}px + ${toU(f)} * (100% - ${PAD.l + PAD.r}px))`;

  return (
    <div
      className="aq-harm-plot"
      dir="ltr"
      tabIndex={0}
      role="group"
      aria-label={t("harm.plotLabel")}
      onKeyDown={probeKey}
      onPointerMove={(e) => dragging === null && setProbe(freqAt(e, e.currentTarget))}
      onPointerLeave={() => dragging === null && setProbe(null)}
      onBlur={(e) => !e.currentTarget.contains(e.relatedTarget) && setProbe(null)}
      data-testid="harm-plot"
    >
      <canvas ref={canvas} aria-hidden="true" />
      {edges.slice(0, -1).map((f, b) => (
        <span
          key={b}
          className="aq-harm-band"
          data-off={!p.on[b] || (p.solo !== 0 && p.solo !== b + 1)}
          style={{ left: pos(f), width: `calc(${toU(edges[b + 1]!) - toU(f)} * (100% - ${PAD.l + PAD.r}px))` }}
        >
          {t(bandKey(p.bands, b))}
        </span>
      ))}
      {p.xover.slice(0, p.bands - 1).map((f, i) => (
        <span
          key={i}
          role="slider"
          tabIndex={offline ? -1 : 0}
          className="aq-harm-xover"
          style={{ left: pos(f) }}
          data-active={dragging === i}
          aria-label={t("harm.xoverBetween", { a: t(bandKey(p.bands, i)), b: t(bandKey(p.bands, i + 1)) })}
          aria-valuemin={40}
          aria-valuemax={14000}
          aria-valuenow={Math.round(f)}
          aria-valuetext={hz(f)}
          aria-disabled={offline || undefined}
          onKeyDown={xoverKey(i)}
          {...sliderReset(t, hz(DEFAULT_XOVER[p.bands]![i]!), () => setHarmonics({ xover: moveXover(p, i, DEFAULT_XOVER[p.bands]![i]!) }))}
          onPointerDown={(e) => {
            if (offline) return;
            e.currentTarget.setPointerCapture(e.pointerId);
            setDragging(i);
            setProbe(null);
          }}
          onPointerMove={(e) => {
            if (dragging !== i) return;
            e.stopPropagation();
            setHarmonics({ xover: moveXover(p, i, freqAt(e, e.currentTarget.parentElement!)) });
          }}
          onPointerUp={() => setDragging(null)}
          onPointerCancel={() => setDragging(null)}
          data-testid={`harm-xover-${i}`}
        >
          <i aria-hidden="true" />
          {dragging === i && <b>{Math.round(f)} Hz</b>}
        </span>
      ))}
      {probe !== null && heard.length > 0 && (
        <div className="aq-harm-tip" style={{ left: `clamp(8px, ${pos(probe)}, calc(100% - 210px))` }} aria-hidden="true">
          {heard.map((o) => (
            <span key={o.k} data-kind={o.even ? "even" : "odd"}>
              {t("harm.probe", { a: hz(probe), b: hz(probe * o.k), n: t(o.key), kind: t(kindKey(o.even)) })}
            </span>
          ))}
        </div>
      )}
      <p className="sr-only" role="status">
        {probe !== null ? heard.map((o) => t("harm.probe", { a: hz(probe), b: hz(probe * o.k), n: t(o.key), kind: t(kindKey(o.even)) })).join("; ") : ""}
      </p>
      {!on && !p.compare && <p className="aq-harm-off">{t("harm.hintOff")}</p>}
    </div>
  );
}
