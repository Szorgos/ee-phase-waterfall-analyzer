import { useEffect, useRef, useState } from "react";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { readCompressorLive } from "@/dsp/compressor";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { subscribeSpectrum } from "@/ws/session";
import type { SpectrumMessage } from "@/ws/protocol";
import { useNumbers, useT } from "../harmonics/parts";

export const SPAN_SEC = 20;
const DB_HI = 0;
const DB_LO = -54;
const TICKS = [-6, -12, -20, -30, -40, -50];
const PAD = { l: 44, r: 134, t: 14, b: 24 };
/** Ennyi dB alatt a változás „semleges”: a kiírás ne ugráljon a nullánál. */
const NEUTRAL_DB = 0.75;

/** Egy pillanat: eredeti és kiegyenlített szint, és a felvétel átlaga (dBFS). `ref`: null, ha a modul nem fut. */
export interface Moment {
  t: number;
  in: number;
  out: number;
  ref: number | null;
}

/** A kép egy pontja az üzenetből. Kikapcsolt modulnál a két szint azonos; elhallgatott jelnél a kép alja. */
export function momentOf(m: SpectrumMessage, t: number): Moment {
  const live = readCompressorLive(m.cx);
  const rms = [m.rms_l, m.rms_r].map((v) => (typeof v === "number" && Number.isFinite(v) ? v : -120));
  const level = 10 * Math.log10((10 ** (rms[0]! / 10) + 10 ** (rms[1]! / 10)) / 2 + 1e-12);
  if (level < -100) return { t, in: -120, out: -120, ref: live?.ref ?? null };   // a motor a leállt jel utolsó értékét tartja
  return live ? { t, in: live.in, out: live.out, ref: live.ref } : { t, in: level, out: level, ref: null };
}

/** A pillanatnyi hatás az utolsó 0,4 s átlagából (dB). */
export function effectNow(hist: readonly Moment[]): number {
  const last = hist[hist.length - 1];
  if (!last || last.ref === null || last.in < -100) return 0;
  const w = hist.filter((m) => m.ref !== null && m.in > -100 && last.t - m.t <= 0.4);
  return w.reduce((a, m) => a + m.out - m.in, 0) / w.length;
}

/**
 * A rajzolt szakaszok: a csend megszakítja a vonalat, a szinteket pedig 0,5 s-os csúszó átlag simítja (csak a képen), hogy a
 * hangerő menete látsszon, ne az egyes hangok rezgése.
 */
export function segments(hist: readonly Moment[]): Moment[][] {
  const out: Moment[][] = [];
  for (const m of hist) {
    if (m.in < -100) out.push([]);
    else (out[out.length - 1] ?? (out.push([]), out[0]!)).push(m);
  }
  return out
    .filter((s) => s.length > 1)
    .map((s) => {
      let a = 0, b = 0, sumIn = 0, sumOut = 0;
      return s.map((m) => {
        while (b < s.length && s[b]!.t <= m.t + 0.25) (sumIn += s[b]!.in), (sumOut += s[b]!.out), b++;
        while (s[a]!.t < m.t - 0.25) (sumIn -= s[a]!.in), (sumOut -= s[a]!.out), a++;
        return { ...m, in: sumIn / (b - a), out: sumOut / (b - a) };
      });
    });
}

/** A Kompresszor színpada: az utolsó 20 s hangereje; az eredeti és a kiegyenlített vonal közét a változás színe tölti ki. */
export function TimeStage() {
  const t = useT();
  const { num } = useNumbers();
  const on = useDspStore((s) => s.modules.compressor);
  const compare = useDspStore((s) => s.compressor.compare);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const calm = useReducedMotion();
  const canvas = useRef<HTMLCanvasElement | null>(null);
  const hist = useRef<Moment[]>([]);
  const raf = useRef<number | null>(null);
  const [now, setNow] = useState<{ v: number; at: number; ref: number | null }>({ v: 0, at: DB_LO, ref: null });

  const frac = (db: number) => (DB_HI - Math.min(DB_HI, Math.max(DB_LO, db))) / (DB_HI - DB_LO);
  const paint = () => {
    raf.current = null;
    const el = canvas.current;
    if (!el || document.hidden || useAppStore.getState().occluded) return;
    const { width: w, height: h } = el.getBoundingClientRect();
    const ctx = w > 200 && h > 80 ? el.getContext("2d") : null;
    if (!ctx) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    if (el.width !== Math.round(w * dpr) || el.height !== Math.round(h * dpr)) {
      el.width = Math.round(w * dpr);
      el.height = Math.round(h * dpr);
    }
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(document.documentElement);
    const c = (name: string) => css.getPropertyValue(name).trim();
    const down = c("--series-2"), up = c("--series-4"), ink = c("--ink"), soft = c("--ink-subtle"), grid = c("--border");
    const pw = w - PAD.l - PAD.r, ph = h - PAD.t - PAD.b;
    const pts = hist.current, end = pts.length ? pts[pts.length - 1]!.t : 0;
    const x = (at: number) => PAD.l + pw * (1 - (end - at) / SPAN_SEC);
    const y = (db: number) => PAD.t + ph * frac(db);
    ctx.clearRect(0, 0, w, h);

    ctx.font = `10px ${c("--font-mono") || "monospace"}`;
    ctx.lineWidth = 1;
    ctx.strokeStyle = grid;
    ctx.fillStyle = soft;
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const db of TICKS) {
      const yy = Math.round(y(db)) + 0.5;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      ctx.moveTo(PAD.l, yy);
      ctx.lineTo(PAD.l + pw, yy);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillText(`${db}`.replace("-", "−") + " dB", PAD.l - 6, yy);
    }
    ctx.textAlign = "center";
    ctx.textBaseline = "alphabetic";
    for (let s = SPAN_SEC; s >= 0; s -= 5) {
      const xx = Math.round(PAD.l + pw * (1 - s / SPAN_SEC)) + 0.5;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      ctx.moveTo(xx, PAD.t);
      ctx.lineTo(xx, PAD.t + ph);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = s === 0 ? ink : soft;
      ctx.fillText(s === 0 ? t("comp.nowTick") : t("comp.sec", { n: `−${s}` }), xx, h - 8);
    }
    if (pts.length < 2) return;

    ctx.save();
    ctx.beginPath();
    ctx.rect(PAD.l, PAD.t, pw, ph);
    ctx.clip();
    const line = (s: readonly Moment[], key: "in" | "out", back = false) => {
      for (let j = 0; j < s.length; j++) {
        const m = s[back ? s.length - 1 - j : j]!;
        if (j === 0 && !back) ctx.moveTo(x(m.t), y(m[key]));
        else ctx.lineTo(x(m.t), y(m[key]));
      }
    };
    // A két vonal köze kétszer: egyszer az emelés, egyszer a visszavétel felére vágva
    const between = (s: readonly Moment[], raise: boolean) => {
      ctx.save();
      ctx.beginPath();
      // az a tartomány, ahol a kiegyenlített az eredeti fölött (emel) vagy alatt (visszavesz) van
      line(s, "in");
      ctx.lineTo(x(s[s.length - 1]!.t), raise ? 0 : h);
      ctx.lineTo(x(s[0]!.t), raise ? 0 : h);
      ctx.closePath();
      ctx.clip();
      ctx.beginPath();
      line(s, "in");
      line(s, "out", true);
      ctx.closePath();
      ctx.clip();
      ctx.fillStyle = ctx.strokeStyle = raise ? up : down;
      ctx.globalAlpha = 0.3;
      ctx.fillRect(0, 0, w, h);
      ctx.globalAlpha = 0.8;
      if (raise) {
        ctx.lineWidth = 1.2;
        ctx.beginPath();
        for (let q = -h; q < w; q += 7) {
          ctx.moveTo(q, h);
          ctx.lineTo(q + h, 0);
        }
        ctx.stroke();
      } else {
        ctx.beginPath();
        for (let gy = 4; gy < h; gy += 7)
          for (let gx = 4 + (Math.round(gy / 7) % 2) * 3.5; gx < w; gx += 7) {
            ctx.moveTo(gx + 1.2, gy);
            ctx.arc(gx, gy, 1.2, 0, 2 * Math.PI);
          }
        ctx.fill();
      }
      ctx.restore();
    };
    const segs = segments(pts);
    for (const s of segs) {
      between(s, true);
      between(s, false);
    }
    ctx.beginPath();
    for (const s of segs) line(s, "in");
    ctx.strokeStyle = soft;
    ctx.globalAlpha = 0.9;
    ctx.lineWidth = 1.2;
    ctx.stroke();
    ctx.globalAlpha = 1;
    const ref = pts[pts.length - 1]!.ref;
    if (ref !== null) {
      ctx.beginPath();
      ctx.setLineDash([5, 4]);
      ctx.moveTo(PAD.l, y(ref));
      ctx.lineTo(PAD.l + pw, y(ref));
      ctx.strokeStyle = soft;
      ctx.lineWidth = 1;
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.beginPath();
      for (const s of segs) line(s, "out");
      ctx.strokeStyle = ink;
      ctx.lineWidth = 2;
      ctx.stroke();
    }
    ctx.restore();
    const tip = segs[segs.length - 1]?.at(-1);
    if (ref !== null && tip && end - tip.t < 0.1) {
      ctx.fillStyle = ink;
      ctx.beginPath();
      ctx.arc(PAD.l + pw, y(tip.out), 4, 0, 2 * Math.PI);
      ctx.fill();
    }
  };
  const paintRef = useRef(paint);
  paintRef.current = paint;
  const request = () => {
    if (raf.current === null && !document.hidden) raf.current = requestAnimationFrame(() => paintRef.current());
  };

  useEffect(() => {
    let drawn = 0, said = 0;
    const unsub = subscribeSpectrum((m) => {
      const at = performance.now() / 1000, h = hist.current;
      const prev = h[h.length - 1];
      // Csendben nem jön üzenet: a kimaradás a kép alján látszik, nem ferde vonalként
      if (prev && at - prev.t > 0.5) for (const g of [prev.t + 0.03, at - 0.03]) h.push({ t: g, in: -120, out: -120, ref: prev.ref });
      h.push(momentOf(m, at));
      while (h.length > 2 && at - h[1]!.t > SPAN_SEC) h.shift();
      // Csökkentett mozgásnál a kép nem folyik, csak másodpercenként kétszer frissül; a szám legfeljebb ötször
      if (at - said >= (calm ? 0.5 : 0.2)) {
        said = at;
        const last = h[h.length - 1]!;
        const recent = h.filter((q) => q.in > -100 && at - q.t <= 0.5);
        setNow({ v: effectNow(h), at: recent.length ? recent.reduce((a, q) => a + q.out, 0) / recent.length : last.out, ref: last.ref });
      }
      if (calm && at - drawn < 0.5) return;
      drawn = at;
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
  useEffect(request, [on, compare, theme, occluded]);

  const dir = Math.abs(now.v) < NEUTRAL_DB ? 0 : Math.sign(now.v);
  const top = (db: number, lo: string, hi: string) => `clamp(${lo}, calc(${PAD.t}px + ${frac(db)} * (100% - ${PAD.t + PAD.b}px)), calc(100% - ${hi}))`;
  return (
    <div className="aq-comp-time" dir="ltr" role="group" aria-label={t("comp.plotLabel")} data-testid="comp-time">
      <canvas ref={canvas} aria-hidden="true" />
      {on && now.ref !== null && (
        <>
          <span className="aq-comp-ref" style={{ top: top(now.ref, "18px", "30px"), left: PAD.l + 8 }}>
            {t("comp.ref")}
          </span>
          <div className="aq-comp-now" style={{ top: top(now.at, "34px", "54px") }} data-dir={dir} data-testid="comp-now">
            <strong>{dir === 0 ? t("comp.nowZero") : t(dir > 0 ? "comp.nowUp" : "comp.nowDown", { v: `${dir > 0 ? "+" : "−"}${num(Math.round(Math.abs(now.v)))}` })}</strong>
            <span>{t("comp.now")}</span>
          </div>
        </>
      )}
      {!on && <p className="aq-harm-off">{t("comp.hintOff")}</p>}
    </div>
  );
}
