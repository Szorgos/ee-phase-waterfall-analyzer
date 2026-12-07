import { useEffect, useState } from "react";

function isDiagFpsEnabled(): boolean {
  if (typeof window === "undefined") return false;
  try {
    return new URLSearchParams(window.location.search).get("ui5fps") === "1";
  } catch {
    return false;
  }
}

/**
 * Diagnosztikai FPS-kijelző kizárólag `?ui5fps=1` URL-paraméter esetén.
 * Alapból kikapcsolva (nulla DOM, nulla rAF). Valódi GPU-n történő méréshez készült.
 * R5: rejtett ablakban (`document.hidden`) megállítja a `requestAnimationFrame` ciklust.
 */
export function DiagFpsBadge() {
  const enabled = isDiagFpsEnabled();
  const [stats, setStats] = useState<{ fps: number; ms: number; minFps: number }>({
    fps: 0,
    ms: 0,
    minFps: 0,
  });

  useEffect(() => {
    if (!enabled) return;

    let rafId = 0;
    let frames = 0;
    let windowStart = performance.now();
    let prev = windowStart;
    let maxFrameMs = 0;

    const tick = (now: number) => {
      if (document.hidden) {
        rafId = 0;
        return;
      }
      const dt = now - prev;
      prev = now;
      if (dt > 0 && dt < 1000 && dt > maxFrameMs) {
        maxFrameMs = dt;
      }
      frames++;
      const elapsed = now - windowStart;
      if (elapsed >= 500) {
        const fps = Math.round((frames * 1000) / elapsed);
        const avgMs = elapsed / Math.max(1, frames);
        const minFps = maxFrameMs > 0 ? Math.round(1000 / maxFrameMs) : fps;
        setStats({ fps, ms: avgMs, minFps });
        frames = 0;
        maxFrameMs = 0;
        windowStart = now;
      }
      rafId = window.requestAnimationFrame(tick);
    };

    const start = () => {
      if (!rafId && !document.hidden) {
        windowStart = performance.now();
        prev = windowStart;
        frames = 0;
        maxFrameMs = 0;
        rafId = window.requestAnimationFrame(tick);
      }
    };

    const stop = () => {
      if (rafId) {
        window.cancelAnimationFrame(rafId);
        rafId = 0;
      }
    };

    const onVis = () => {
      if (document.hidden) stop();
      else start();
    };

    start();
    document.addEventListener("visibilitychange", onVis);
    return () => {
      stop();
      document.removeEventListener("visibilitychange", onVis);
    };
  }, [enabled]);

  if (!enabled) return null;

  return (
    <div
      data-testid="diag-fps-badge"
      role="status"
      aria-live="off"
      className="fixed bottom-[72px] end-3 pointer-events-none select-none rounded-sm border border-border-strong bg-surface-0/90 px-2.5 py-1 font-mono text-[11px] text-ink tabular-nums shadow-md"
      style={{ zIndex: "var(--z-toast)" }}
    >
      FPS: {stats.fps} · min {stats.minFps} · {stats.ms.toFixed(1)} ms
    </div>
  );
}
