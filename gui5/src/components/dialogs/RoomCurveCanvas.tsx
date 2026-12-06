import { useEffect, useRef } from "react";
import { evalMeasurementBandsDb } from "@/dsp/roomMath";
import type { RoomEqMode } from "@/store/toolsStore";
import type { MeasurementResultMessage } from "@/ws/protocol";

export interface RoomCurveCanvasProps {
  result: MeasurementResultMessage;
  eqMode: RoomEqMode;
}

const LOG_MIN = Math.log10(20);
const LOG_MAX = Math.log10(20000);
const GRID_FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] as const;
const GRID_DBS = [-24, -12, 0, 12, 24] as const;

/**
 * Szobakorrekció 2D görbe-előnézet (F-066, gui_integrated_system.html L20764–20852).
 * Kizárólag a motor `measurement_result` tömbjeiből rajzol (mért / célgörbe / korrigált,
 * L+R split módban is), saját korrekció-újraszámolás nélkül.
 */
export function RoomCurveCanvas({ result, eqMode }: RoomCurveCanvasProps) {
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  useEffect(() => {
    const wrap = wrapRef.current;
    const canvas = canvasRef.current;
    if (!wrap || !canvas) return;

    const paint = () => {
      const rect = wrap.getBoundingClientRect();
      const w = Math.max(240, Math.floor(rect.width));
      const h = Math.max(180, Math.floor(rect.height));
      if (w <= 0 || h <= 0) return;

      const dpr = Math.min(2, window.devicePixelRatio || 1);
      if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
        canvas.width = Math.round(w * dpr);
        canvas.height = Math.round(h * dpr);
      }

      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

      const padL = 34;
      const padR = 12;
      const padT = 12;
      const padB = 22;
      const plotW = w - padL - padR;
      const plotH = h - padT - padB;
      const midY = padT + plotH / 2;

      const xOf = (f: number) => {
        const lf = Math.log10(Math.max(20, Math.min(20000, f)));
        return padL + ((lf - LOG_MIN) / (LOG_MAX - LOG_MIN)) * plotW;
      };
      const yOf = (db: number) => {
        const clamped = Math.max(-24, Math.min(24, db));
        return midY - (clamped / 24) * (plotH / 2);
      };

      // Háttér
      const styles = getComputedStyle(document.documentElement);
      const bg = styles.getPropertyValue("--surface-0").trim() || "#141416";
      const gridColor = styles.getPropertyValue("--border").trim() || "rgba(255,255,255,0.1)";
      const textColor = styles.getPropertyValue("--ink-subtle").trim() || "#888";

      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, w, h);

      // Rács (dB + frekvencia)
      ctx.font = "10px monospace";
      ctx.lineWidth = 1;
      for (const db of GRID_DBS) {
        const y = Math.round(yOf(db)) + 0.5;
        ctx.strokeStyle = db === 0 ? "rgba(255,255,255,0.22)" : gridColor;
        ctx.beginPath();
        ctx.moveTo(padL, y);
        ctx.lineTo(w - padR, y);
        ctx.stroke();

        ctx.fillStyle = textColor;
        ctx.textAlign = "right";
        ctx.textBaseline = "middle";
        ctx.fillText(`${db > 0 ? "+" : ""}${db}`, padL - 5, y);
      }

      for (const f of GRID_FREQS) {
        const x = Math.round(xOf(f)) + 0.5;
        ctx.strokeStyle = gridColor;
        ctx.beginPath();
        ctx.moveTo(x, padT);
        ctx.lineTo(x, h - padB);
        ctx.stroke();

        ctx.fillStyle = textColor;
        ctx.textAlign = "center";
        ctx.textBaseline = "top";
        const label = f >= 1000 ? `${f / 1000}k` : String(f);
        ctx.fillText(label, x, h - padB + 5);
      }

      const freqs = result.freqs ?? [];
      if (freqs.length < 2) return;

      const drawCurve = (vals: readonly number[] | undefined, color: string, width: number, dash: number[] = []) => {
        if (!vals || vals.length !== freqs.length) return;
        ctx.save();
        ctx.strokeStyle = color;
        ctx.lineWidth = width;
        ctx.setLineDash(dash);
        ctx.beginPath();
        for (let i = 0; i < freqs.length; i++) {
          const x = xOf(freqs[i]!);
          const y = yOf(vals[i]!);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.stroke();
        ctx.restore();
      };

      const splitActive =
        result.channel === "both" &&
        eqMode === "split" &&
        Array.isArray(result.measured_left_dbs) &&
        Array.isArray(result.measured_right_dbs) &&
        Array.isArray(result.bands_left) &&
        Array.isArray(result.bands_right);

      if (splitActive) {
        const eqL = evalMeasurementBandsDb(result.bands_left, freqs);
        const eqR = evalMeasurementBandsDb(result.bands_right, freqs);
        const corrL = result.measured_left_dbs!.map((v, i) => v + (eqL[i] ?? 0));
        const corrR = result.measured_right_dbs!.map((v, i) => v + (eqR[i] ?? 0));

        drawCurve(result.measured_left_dbs, "#7aa7d9", 1.25, [2, 2]);
        drawCurve(result.measured_right_dbs, "#f0a368", 1.25, [2, 2]);
        drawCurve(result.target_dbs, "#00aaff", 1.5, [4, 4]);
        drawCurve(corrL, "#00ff88", 2.0);
        drawCurve(corrR, "#ffbe3b", 2.0);
      } else {
        const eq = evalMeasurementBandsDb(result.bands, freqs);
        const corr = (result.measured_dbs ?? []).map((v, i) => v + (eq[i] ?? 0));

        drawCurve(result.measured_dbs, "#888899", 1.5);
        drawCurve(result.target_dbs, "#00aaff", 1.5, [4, 4]);
        drawCurve(corr, "#00ff88", 2.0);
      }
    };

    paint();
    const ro = new ResizeObserver(paint);
    ro.observe(wrap);
    return () => ro.disconnect();
  }, [result, eqMode]);

  return (
    <div
      ref={wrapRef}
      className="w-full h-[210px] rounded-sm border border-border overflow-hidden bg-surface-0"
      data-testid="room-curve-canvas-wrap"
    >
      <canvas ref={canvasRef} className="w-full h-full block" data-testid="room-curve-canvas" />
    </div>
  );
}
