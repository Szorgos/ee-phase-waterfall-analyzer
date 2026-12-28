import { useCallback, useEffect, useRef, useState, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";
import { Maximize2, Pause, Play } from "lucide-react";
import { formatValue, freqTickLabel } from "@/components/chart/chartModel";
import { hzText } from "@/dsp/noiseRing";
import {
  LiveSpectrogram,
  SG_COLS,
  SG_DELAY_COLS,
  SG_FLOOR_DB,
  SG_SECONDS,
  SG_STEP_MS,
  sgHz,
  sgPos,
  sgRowAt,
} from "@/dsp/liveSpectrogram";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { heatColors } from "@/theme/heatRamp";
import { currentGfx } from "@/utils/hostEnv";
import type { SpectrumMessage } from "@/ws/protocol";
import { setSpectrumDetail, subscribeSpectrum } from "@/ws/session";
import { StageFullscreen } from "../StageFullscreen";
import { SG_COLOR_DB, SpectrogramTexture } from "./spectrogramTexture";

const FRAME_FULL_MS = 1000 / 60;
const FRAME_ECO_MS = 1000 / 30;
/** Csökkentett mozgásnál a kép fél másodpercenként lép, nem folyamatosan úszik. */
const FRAME_REDUCED_MS = 500;
/** A mutatónál álló érték legfeljebb ilyen sűrűn íródik át. */
const READOUT_MS = 100;
const FREQ_TICKS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const TIME_TICKS = [15, 10, 5];
const WINDOW_MS = SG_SECONDS * 1000;

interface Cursor {
  /** Ennyivel a kép jobb széle előtt (ms). */
  ageMs: number;
  /** Hely alulról fölfelé, 0..1. */
  pos: number;
}

function useReducedMotion(): boolean {
  const query = () => (typeof window.matchMedia === "function" ? window.matchMedia("(prefers-reduced-motion: reduce)") : null);
  const [on, setOn] = useState(() => query()?.matches === true);
  useEffect(() => {
    const mq = query();
    if (!mq) return;
    const update = () => setOn(mq.matches);
    mq.addEventListener?.("change", update);
    return () => mq.removeEventListener?.("change", update);
  }, []);
  return on;
}

/**
 * Élő, felülnézetes színkép: balról jobbra az utolsó 15 másodperc, lentről fölfelé a hangmagasság, a szín a szint. Az adat a
 * motor `spectrum` üzenete; a részletesebb (320 sávos) változatot csak addig kéri, amíg a nézet látszik és a kép halad.
 * Megállítva nem kér és nem rajzol; csendben a rajzolás magától leáll.
 */
export function SpectrogramStage() {
  const lang = useAppStore((s) => s.lang);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const reduced = useReducedMotion();
  const [frozen, setFrozen] = useState(false);
  const [fullscreen, setFullscreen] = useState(false);
  const [hasPicture, setHasPicture] = useState(false);
  const [spoken, setSpoken] = useState("");

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);

  // A kép és a puffere a teljes képernyőre váltáskor is megmarad
  const pictureRef = useRef<{ model: LiveSpectrogram; texture: SpectrogramTexture } | null>(null);
  pictureRef.current ??= { model: new LiveSpectrogram(), texture: new SpectrogramTexture() };
  const { model, texture } = pictureRef.current;

  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const plotRef = useRef<HTMLDivElement | null>(null);
  const cursorXRef = useRef<HTMLDivElement | null>(null);
  const cursorYRef = useRef<HTMLDivElement | null>(null);
  const bubbleRef = useRef<HTMLDivElement | null>(null);
  const fsBtnRef = useRef<HTMLButtonElement | null>(null);
  const cursorRef = useRef<Cursor | null>(null);
  const edgeRef = useRef(0);
  const wakeRef = useRef<() => void>(() => {});

  const cursorText = useCallback(
    (c: Cursor): string => {
      const db = model.dbAt(edgeRef.current, c.ageMs, sgRowAt(c.pos));
      const level =
        db === null ? t("sgram.noData") : db <= SG_FLOOR_DB ? `≤ −${-SG_FLOOR_DB} dB` : formatValue(db, { unit: "dB", decimals: 1 }, lang);
      const sec = formatValue(c.ageMs < 50 ? 0 : -c.ageMs / 1000, { unit: "", decimals: 1 }, lang);
      return `${t("vis.turnSecVal", { n: sec })} · ${hzText(sgHz(c.pos), lang)} · ${level}`;
    },
    [model, t, lang]
  );

  /** A szálkereszt és az értékdoboz közvetlenül íródik, hogy a mozgó képhez ne kelljen újrarajzolni a felületet. */
  const showCursor = useCallback(() => {
    const c = cursorRef.current;
    const [x, y, box] = [cursorXRef.current, cursorYRef.current, bubbleRef.current];
    if (!x || !y || !box) return;
    for (const el of [x, y, box]) el.hidden = c === null;
    if (!c) return;
    const right = c.ageMs / WINDOW_MS;
    x.style.left = `${(1 - right) * 100}%`;
    y.style.bottom = `${c.pos * 100}%`;
    box.style.left = right < 0.4 ? "auto" : `calc(${(1 - right) * 100}% + 10px)`;
    box.style.right = right < 0.4 ? `calc(${right * 100}% + 10px)` : "auto";
    box.style.top = c.pos > 0.5 ? `calc(${(1 - c.pos) * 100}% + 10px)` : "auto";
    box.style.bottom = c.pos > 0.5 ? "auto" : `calc(${c.pos * 100}% + 10px)`;
    box.textContent = cursorText(c);
  }, [cursorText]);

  const setCursor = useCallback(
    (c: Cursor | null) => {
      cursorRef.current = c;
      showCursor();
    },
    [showCursor]
  );

  // Adat: csak amíg a nézet látszik, és nincs megállítva
  useEffect(() => {
    if (frozen) return;
    setSpectrumDetail({ stereo: false, bands: 320 });
    const unsubscribe = subscribeSpectrum((m: SpectrumMessage) => {
      if (!m.levels?.length) return;
      const from = model.push(m.levels, m.f0, performance.now());
      texture.write(model, from, model.head);
      if (model.hasSound()) wakeRef.current();
    });
    return () => {
      unsubscribe();
      setSpectrumDetail(null);
    };
  }, [frozen, model, texture]);

  // Rajzolás
  useEffect(() => {
    const canvas = canvasRef.current;
    const ctx = canvas?.getContext("2d");
    if (!canvas || !ctx) return;
    const bg = getComputedStyle(document.documentElement).getPropertyValue("--surface-0").trim();
    texture.setTheme(bg);
    if (model.head >= 0) texture.write(model, -Infinity, model.head);

    let raf: number | null = null;
    let lastDraw = -Infinity;
    let lastReadout = -Infinity;
    const perf = { frames: 0, sumMs: 0, avgMs: 0, lastMs: 0 };
    (window as unknown as { __aqSpectrogramPerf?: typeof perf }).__aqSpectrogramPerf = perf;

    const draw = (now: number) => {
      const t0 = performance.now();
      if (!frozen) {
        const from = model.advance(now);
        if (from <= model.head) texture.write(model, from, model.head);
        edgeRef.current = now / SG_STEP_MS - SG_DELAY_COLS;
      }
      texture.draw(ctx, canvas.width, canvas.height, edgeRef.current);
      if (cursorRef.current && now - lastReadout >= READOUT_MS) {
        lastReadout = now;
        showCursor();
      }
      setHasPicture(model.hasSound());
      perf.frames++;
      perf.lastMs = performance.now() - t0;
      perf.sumMs += perf.lastMs;
      perf.avgMs = perf.sumMs / perf.frames;
    };

    const visible = () => !document.hidden && !useAppStore.getState().occluded;
    const tick = () => {
      raf = null;
      if (!visible()) return;
      const now = performance.now();
      const interval = reduced ? FRAME_REDUCED_MS : currentGfx() === "low" || !document.hasFocus() ? FRAME_ECO_MS : FRAME_FULL_MS;
      if (now - lastDraw >= interval - 2) {
        lastDraw = now;
        draw(now);
      }
      // Ha az utolsó hang is kiért a képből, nincs mit rajzolni: a következő hang ébreszt (R5)
      if (!frozen && model.hasSound()) raf = requestAnimationFrame(tick);
    };
    const wake = () => {
      if (raf === null && visible()) raf = requestAnimationFrame(tick);
    };
    wakeRef.current = wake;

    const resize = () => {
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      const w = Math.round(canvas.clientWidth * dpr);
      const h = Math.round(canvas.clientHeight * dpr);
      if (w < 1 || h < 1) return;
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
      }
      ctx.imageSmoothingEnabled = true;
      lastDraw = -Infinity;
      wake();
    };
    resize();
    const ro = new ResizeObserver(resize);
    ro.observe(canvas);
    document.addEventListener("visibilitychange", wake);
    return () => {
      if (raf !== null) cancelAnimationFrame(raf);
      wakeRef.current = () => {};
      ro.disconnect();
      document.removeEventListener("visibilitychange", wake);
    };
  }, [fullscreen, frozen, reduced, theme, occluded, model, texture, showCursor]);

  // Új vászonnál (teljes képernyő) és nyelvváltáskor a szálkereszt is újraíródik
  useEffect(showCursor, [showCursor, fullscreen]);

  const closeFullscreen = useCallback(() => {
    setFullscreen(false);
    fsBtnRef.current?.focus();
  }, []);
  useEffect(() => {
    if (fullscreen) return;
    const open = () => setFullscreen(true);
    const onKey = (e: globalThis.KeyboardEvent) => {
      if (e.key !== "F11") return;
      e.preventDefault();
      open();
    };
    window.addEventListener("keydown", onKey);
    window.addEventListener("aether-fullscreen-enter", open);
    return () => {
      window.removeEventListener("keydown", onKey);
      window.removeEventListener("aether-fullscreen-enter", open);
    };
  }, [fullscreen]);

  const pick = (e: PointerEvent<HTMLDivElement>) => {
    const r = plotRef.current?.getBoundingClientRect();
    if (!r || r.width < 1 || r.height < 1) return;
    const unit = (v: number) => Math.max(0, Math.min(1, v));
    setCursor({ ageMs: (1 - unit((e.clientX - r.left) / r.width)) * WINDOW_MS, pos: 1 - unit((e.clientY - r.top) / r.height) });
  };

  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (e.key === "Escape" && cursorRef.current) {
      e.preventDefault();
      e.stopPropagation();
      setCursor(null);
      setSpoken("");
      return;
    }
    const c = cursorRef.current ?? { ageMs: 0, pos: sgPos(1000) };
    const dt = e.shiftKey ? 1000 : 100;
    const oct = Math.log(2) / Math.log(sgHz(1) / sgHz(0));
    const dp = e.shiftKey ? oct : oct / 12;
    const next: Record<string, Cursor | undefined> = {
      ArrowLeft: { ...c, ageMs: c.ageMs + dt },
      ArrowRight: { ...c, ageMs: c.ageMs - dt },
      ArrowUp: { ...c, pos: c.pos + dp },
      ArrowDown: { ...c, pos: c.pos - dp },
      Home: { ...c, ageMs: WINDOW_MS },
      End: { ...c, ageMs: 0 },
    };
    const to = next[e.key];
    if (!to) return;
    e.preventDefault();
    e.stopPropagation();
    const at = { ageMs: Math.max(0, Math.min(WINDOW_MS, to.ageMs)), pos: Math.max(0, Math.min(1, to.pos)) };
    setCursor(at);
    // A felolvasó csak a lépésre szólal meg, a kép haladására nem
    setSpoken(cursorText(at));
  };

  const scaleCss = `linear-gradient(to right, ${heatColors("tea", { bg: readSurface() }, 9).join(", ")})`;
  const scaleDb = (db: number) => `−${-db} dB`;

  const freezeButton = (
    <ReasonButton
      className="aq-btn"
      reason={frozen || hasPicture ? null : t("why.sgram")}
      onClick={() => setFrozen((f) => !f)}
      data-testid="btn-sgram-freeze"
    >
      {frozen ? <Play size={13} aria-hidden="true" /> : <Pause size={13} aria-hidden="true" />}
      <span>{t(frozen ? "sgram.resume" : "sgram.freeze")}</span>
    </ReasonButton>
  );

  const body = (onDoubleClick: () => void, buttons: ReactNode) => (
    <>
      <div className="aq-sgram-head">
        <h2>{t("meas.view.spectrogram")}</h2>
        <div className="aq-sgram-scale" dir="ltr" data-testid="sgram-scale">
          <span>
            {t("sgram.quiet")} <small>{scaleDb(SG_COLOR_DB[0])}</small>
          </span>
          <i style={{ background: scaleCss }} aria-hidden="true" />
          <span>
            <small>{scaleDb(SG_COLOR_DB[1])}</small> {t("sgram.loud")}
          </span>
        </div>
      </div>
      <div className="aq-sgram-plot" dir="ltr">
        <div className="aq-sgram-freq" aria-hidden="true">
          {FREQ_TICKS.map((f) => (
            <span key={f} style={{ bottom: `${sgPos(f) * 100}%` }}>
              {freqTickLabel(f)}
            </span>
          ))}
        </div>
        <div
          ref={plotRef}
          className="aq-sgram-view"
          tabIndex={0}
          role="group"
          aria-label={t("sgram.label")}
          onPointerMove={(e) => {
            if (e.pointerType === "mouse" || e.buttons > 0) pick(e);
          }}
          onPointerDown={pick}
          onPointerLeave={(e) => {
            if (e.pointerType === "mouse") setCursor(null);
          }}
          onBlur={() => setCursor(null)}
          onKeyDown={onKeyDown}
          onDoubleClick={onDoubleClick}
          data-testid="sgram-view"
        >
          <canvas key={fullscreen ? "fs" : "inline"} ref={canvasRef} role="img" aria-label={t("sgram.label")} data-testid="sgram-canvas" />
          {FREQ_TICKS.slice(1, -1).map((f) => (
            <i key={f} className="aq-sgram-grid" style={{ bottom: `${sgPos(f) * 100}%` }} aria-hidden="true" />
          ))}
          <div ref={cursorXRef} className="aq-sgram-cx" hidden aria-hidden="true" />
          <div ref={cursorYRef} className="aq-sgram-cy" hidden aria-hidden="true" />
          <div ref={bubbleRef} className="aq-sgram-bubble" hidden aria-hidden="true" data-testid="sgram-bubble" />
          {!hasPicture && (
            <div className="aq-sgram-empty" role="status" data-testid="sgram-empty">
              {t(connected ? "sgram.empty" : "sgram.offline")}
            </div>
          )}
        </div>
        <span className="aq-sgram-unit" aria-hidden="true">
          Hz
        </span>
        <div className="aq-sgram-time" aria-hidden="true">
          {TIME_TICKS.map((s) => (
            <span key={s} style={{ left: `${(1 - s / SG_SECONDS) * 100}%` }}>
              {t("vis.turnSecVal", { n: `−${s}` })}
            </span>
          ))}
          <span data-testid="sgram-edge">{t(frozen ? "sgram.stopped" : "sgram.now")}</span>
        </div>
      </div>
      <div className="aq-sgram-foot">
        <p data-testid="sgram-note">{t(frozen ? "sgram.frozenNote" : "sgram.desc")}</p>
        <div>
          {freezeButton}
          {buttons}
        </div>
      </div>
      <span className="sr-only" role="status" aria-live="polite" data-testid="sgram-live">
        {spoken}
      </span>
    </>
  );

  return (
    <div className="aq-sgram" data-testid="spectrogram-stage" data-frozen={frozen} data-cols={SG_COLS}>
      {!fullscreen &&
        body(
          () => setFullscreen(true),
          <button
            ref={fsBtnRef}
            type="button"
            className="aq-btn"
            title={t("analog.fullscreen.enterTitle")}
            onClick={() => setFullscreen(true)}
            data-testid="btn-sgram-fullscreen"
          >
            <Maximize2 size={13} aria-hidden="true" />
            <span>{t("analog.fullscreen.enter")}</span>
          </button>
        )}
      {fullscreen && (
        <StageFullscreen
          dialogLabel={t("sgram.fullscreen")}
          dialogTestId="sgram-fullscreen"
          dialogClassName="aq-wf-fs"
          barTestIdPrefix="sgram-fs"
          exitBtnTestId="btn-sgram-fs-exit"
          t={t}
          onClose={closeFullscreen}
        >
          {({ exit }) => <div className="aq-sgram aq-sgram-fs">{body(exit, null)}</div>}
        </StageFullscreen>
      )}
    </div>
  );
}

function readSurface(): string {
  return getComputedStyle(document.documentElement).getPropertyValue("--surface-0").trim();
}
