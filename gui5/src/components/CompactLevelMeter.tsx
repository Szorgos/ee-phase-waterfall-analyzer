import { useEffect, useId, useRef, useState } from "react";
import { AnalogFeedModel } from "@/analog/analogFeed";
import { dbToCompactFraction } from "@/analog/analogMath";
import { isStageVisible, ledNeedsFrames, shouldDrawFrame } from "@/analog/useAnalogFeed";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useQuietPaused } from "@/store/quietStore";
import { subscribeSpectrum } from "@/ws/session";

/**
 * Kompakt sztereó szintcsík a lejátszósávba (V3 3c – C változat).
 * - Alapból ki van kapcsolva; a `PlayerBar` csak akkor mountolja, ha `playerLevelMeter === true`,
 *   így kikapcsolt állapotban nem iratkozik fel a `spectrum` folyamra és nem kér képkockát (R5).
 * - Láthatóság- és mozgásalapú képkockahurok: rejtett / eltakart / inaktív állapotban 0 `requestAnimationFrame`.
 * - Alacsony grafikánál (`gfxMode === "low"`) ~15 fps korlát; teljes grafikánál max. 30 fps.
 * - Képkockánként csak a jobb szélről záródó takaró `scaleX` (`compactRms0/1`), a csúcsjelző `translateX`
 *   (`compactPeak0/1`) és a 0 dBFS clip-pont (`compactClip0/1`) frissül, React-újrarenderelés nélkül.
 */

const BAR_X = 18;
const BAR_W = 186;
const BAR_H = 8;
const CLIP_X = BAR_X + BAR_W + 6;
const CLIP_W = 10;
const YS = [4, 20] as const;
const MARKS = [-48, -24, -18, -6, 0] as const;
const GRID_TICKS = Array.from({ length: 15 }, (_, i) => i + 1);

const f1 = (n: number) => Math.round(n * 10) / 10;

export function CompactLevelMeter() {
  const lang = useAppStore((s) => s.lang);
  const idp = `aqclm${useId().replace(/[^a-zA-Z0-9]/g, "")}`;
  const hostRef = useRef<HTMLDivElement | null>(null);
  const rmsRef = useRef<[SVGRectElement | null, SVGRectElement | null]>([null, null]);
  const peakRef = useRef<[SVGRectElement | null, SVGRectElement | null]>([null, null]);
  const clipRef = useRef<[SVGRectElement | null, SVGRectElement | null]>([null, null]);
  const [legacy, setLegacy] = useState(false);
  const quiet = useQuietPaused();

  const t = (key: string, vars?: Record<string, string>) => translate(lang, key, vars);
  const label = quiet ? t("quiet.paused", { name: t("quiet.name") }) : t("player.levelMeterAria");

  useEffect(() => {
    const model = new AnalogFeedModel();
    let raf: number | null = null;
    let lastT: number | null = null;
    let intersecting = true;
    const lastFrac: [number, number] = [-1, -1];
    const lastPkX: [number, number] = [-1, -1];
    const lastClip: [boolean, boolean] = [false, false];
    let lastLegacy = false;

    const visible = () =>
      isStageVisible(typeof document !== "undefined" && document.hidden, useAppStore.getState().occluded, intersecting);

    const draw = (now: number) => {
      const lv = model.levelsAt(now);
      const isLegacy = lv.perChannelKnown && !lv.perChannel;
      if (isLegacy !== lastLegacy) {
        lastLegacy = isLegacy;
        setLegacy(isLegacy);
      }

      const rmsArr = lv.perChannel ? [lv.rmsL, lv.rmsR] : [-120, -120];
      const pkArr = lv.perChannel ? [lv.peakHoldL, lv.peakHoldR] : [-120, -120];
      const clipArr = lv.perChannel ? [lv.clipL, lv.clipR] : [false, false];

      for (let ch = 0; ch < 2; ch++) {
        const frac = Math.round(dbToCompactFraction(rmsArr[ch]!) * 200) / 200;
        if (frac !== lastFrac[ch]) {
          const hide = Math.round((1 - frac) * 200) / 200;
          rmsRef.current[ch]?.setAttribute("transform", `scale(${hide} 1)`);
          lastFrac[ch] = frac;
        }
        const pkFrac = dbToCompactFraction(pkArr[ch]!);
        const pkX = pkFrac > 0.005 ? f1(BAR_X + pkFrac * (BAR_W - 2.5)) : -1;
        if (pkX !== lastPkX[ch]) {
          const el = peakRef.current[ch];
          if (el) {
            if (pkX < 0) {
              el.setAttribute("opacity", "0");
            } else {
              el.setAttribute("transform", `translate(${pkX} 0)`);
              el.setAttribute("opacity", "1");
            }
          }
          lastPkX[ch] = pkX;
        }
        const clipOn = clipArr[ch]!;
        if (clipOn !== lastClip[ch]) {
          lastClip[ch] = clipOn;
          const cEl = clipRef.current[ch];
          if (cEl) cEl.style.fill = clipOn ? "var(--led-clip-bg)" : "var(--led-off-seg)";
        }
      }
      return lv;
    };

    const frame = () => {
      raf = null;
      if (!visible()) {
        lastT = null;
        return;
      }
      const now = performance.now();
      const lowGfx = useAppStore.getState().gfxMode === "low";
      if (!shouldDrawFrame(lastT, now, lowGfx)) {
        raf = window.requestAnimationFrame(frame);
        return;
      }
      lastT = now;
      const lv = draw(now);
      if (lv.perChannel && ledNeedsFrames(lv)) {
        raf = window.requestAnimationFrame(frame);
      } else {
        lastT = null;
      }
    };

    const kick = () => {
      if (raf !== null || !visible()) return;
      raf = window.requestAnimationFrame(frame);
    };

    const unsubSpec = subscribeSpectrum((msg) => {
      model.ingestSpectrum(msg, performance.now());
      kick();
    });
    const unsubApp = useAppStore.subscribe((s, prev) => {
      if (s.connectionPhase !== prev.connectionPhase && s.connectionPhase !== "connected") {
        model.reset();
        kick();
      }
      if (s.occluded !== prev.occluded && !s.occluded) kick();
    });
    const onVis = () => {
      if (!document.hidden) kick();
    };
    document.addEventListener("visibilitychange", onVis);

    const host = hostRef.current;
    const io =
      host && typeof IntersectionObserver !== "undefined"
        ? new IntersectionObserver((entries) => {
            const e = entries[entries.length - 1];
            if (!e) return;
            intersecting = e.isIntersecting;
            if (intersecting) kick();
          })
        : null;
    if (host && io) io.observe(host);

    // Kezdő statikus állapot kirajzolása
    draw(performance.now());

    return () => {
      unsubSpec();
      unsubApp();
      document.removeEventListener("visibilitychange", onVis);
      io?.disconnect();
      if (raf !== null) window.cancelAnimationFrame(raf);
    };
  }, []);

  const gradId = `${idp}grad`;

  return (
    <div
      ref={hostRef}
      className={`flex items-center shrink-0 w-[132px] xl:w-[172px] h-[30px] px-1.5 rounded-[var(--r-md)] border border-border bg-surface-0 ${
        legacy || quiet ? "opacity-55" : ""
      }`}
      dir="ltr"
      title={legacy && !quiet ? t("analog.cap.noChannel") : label}
      data-testid="player-level-meter"
      data-legacy={legacy ? "1" : "0"}
    >
      <svg
        viewBox="0 0 226 32"
        className="w-full h-full block"
        role="img"
        aria-label={label}
      >
        <defs>
          <linearGradient id={gradId} x1="0" y1="0" x2="1" y2="0">
            <stop offset="0%" style={{ stopColor: "var(--led-lo)" }} />
            <stop offset="41.5%" style={{ stopColor: "var(--led-lo)" }} />
            <stop offset="42.5%" style={{ stopColor: "var(--led-mid)" }} />
            <stop offset="89.8%" style={{ stopColor: "var(--led-mid)" }} />
            <stop offset="90.8%" style={{ stopColor: "var(--led-hi)" }} />
            <stop offset="100%" style={{ stopColor: "var(--led-hi)" }} />
          </linearGradient>
          {YS.map((y, ch) => (
            <clipPath key={ch} id={`${idp}clip${ch}`}>
              <rect x={BAR_X} y={y} width={BAR_W} height={BAR_H} rx={3} />
            </clipPath>
          ))}
        </defs>

        {/* Skálajelek a két sáv között (−48, −24, −18, −6, 0) */}
        {MARKS.map((m) => {
          const mx = f1(BAR_X + dbToCompactFraction(m) * BAR_W);
          return (
            <line
              key={m}
              x1={mx}
              y1={14}
              x2={mx}
              y2={18}
              style={{ stroke: m === -18 ? "var(--accent-text)" : "var(--vu-scale-sub)", strokeWidth: 1 }}
            />
          );
        })}

        {YS.map((y, ch) => (
          <g key={ch}>
            <text
              x={7}
              y={y + 7}
              textAnchor="middle"
              style={{ fontFamily: "var(--font-mono)", fontSize: 9, fontWeight: 700, fill: "var(--ink-muted)" }}
            >
              {ch === 0 ? "L" : "R"}
            </text>

            {/* Statikus dBFS-zónás színátmenet + jobb szélről záródó takaró (csak scaleX animálódik) */}
            <g clipPath={`url(#${idp}clip${ch})`}>
              <rect x={BAR_X} y={y} width={BAR_W} height={BAR_H} fill={`url(#${gradId})`} />
              <g transform={`translate(${BAR_X + BAR_W} ${y})`}>
                <rect
                  ref={(el) => {
                    rmsRef.current[ch] = el;
                  }}
                  x={-BAR_W}
                  y={0}
                  width={BAR_W}
                  height={BAR_H}
                  data-part={`compactRms${ch}`}
                  transform="scale(1 1)"
                  style={{ fill: "var(--led-off-seg)" }}
                />
              </g>
            </g>

            {/* Finom statikus osztásrács */}
            {GRID_TICKS.map((step) => {
              const gx = f1(BAR_X + (BAR_W * step) / 16);
              return (
                <line
                  key={step}
                  x1={gx}
                  y1={y}
                  x2={gx}
                  y2={y + BAR_H}
                  style={{ stroke: "var(--card-bg)", strokeWidth: 1, opacity: 0.45 }}
                />
              );
            })}

            {/* Csúcstartó jelző (csak translateX változik) */}
            <rect
              ref={(el) => {
                peakRef.current[ch] = el;
              }}
              x={0}
              y={y - 0.5}
              width={2.5}
              height={BAR_H + 1}
              rx={1}
              data-part={`compactPeak${ch}`}
              opacity={0}
              transform={`translate(${BAR_X} 0)`}
              style={{ fill: "var(--led-peak-mk)" }}
            />

            {/* 0 dBFS clip jelzőpont */}
            <rect
              ref={(el) => {
                clipRef.current[ch] = el;
              }}
              x={CLIP_X}
              y={y}
              width={CLIP_W}
              height={BAR_H}
              rx={2.5}
              data-part={`compactClip${ch}`}
              style={{ fill: "var(--led-off-seg)" }}
            />
          </g>
        ))}
      </svg>
    </div>
  );
}
