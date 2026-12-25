import { type CSSProperties, useCallback, useEffect, useId, useRef, useState } from "react";
import { createPortal } from "react-dom";
import { Disc3, Minimize2, Pause, Play, SkipBack, SkipForward, Volume2, VolumeX } from "lucide-react";
import type { AnalogMotionState } from "@/analog/analogMotion";
import type { AnalogMachine, AnalogStyle } from "@/analog/analogSettings";
import { ledNeedsFrames, useAnalogAnimation, type AnalogFeed, type AnalogSample } from "@/analog/useAnalogFeed";
import { formatDuration, VOLUME_WHEEL_STEP_PCT } from "@/components/PlayerBar";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { seekTrackKey, useSeekDrag } from "@/utils/useSeekDrag";
import { setKeepDisplayAwake, setWindowFullscreen } from "@/ws/nativeBridge";
import type { PartEl, PartMap } from "./common";
import { LedBarDrawing } from "./LedBarDrawing";
import { PhotoReelDrawing } from "./PhotoReelDrawing";
import { PhotoTurntableDrawing } from "./PhotoTurntableDrawing";
import { PhotoVuDrawing } from "./PhotoVuDrawing";
import type { FitStageOptions } from "./photoStage";
import { ReelDrawing } from "./ReelDrawing";
import { TurntableDrawing, type TurntableLabel } from "./TurntableDrawing";
import { VuDrawing } from "./VuDrawing";

/** Ennyi tétlenség (ms) után halványul el a vezérlősáv és az egérmutató lejátszás közben. */
export const FULLSCREEN_IDLE_MS = 3000;

/** 1920×1080 és nagyobb kijelzőn legfeljebb 1,2× nagyítás (1600×900 alaplap), alul hely a vezérlősávnak. */
export const FULLSCREEN_PHOTO_FIT: FitStageOptions = { maxScale: 1.2, padY: 42 };

const FOCUSABLE_SELECTOR =
  'button:not([disabled]), input:not([disabled]), [href], select:not([disabled]), textarea:not([disabled]), [tabindex]:not([tabindex="-1"])';

/** Billentyűzetes fókusz-e. Egérkattintás után a gomb is fókuszban marad, attól a sáv még elhalványulhat. */
function isKeyboardFocus(el: Element): boolean {
  try {
    return el.matches(":focus-visible");
  } catch {
    return true;
  }
}

export interface AnalogFullscreenProps {
  machine: AnalogMachine;
  look: AnalogStyle;
  vuRef: number;
  label: TurntableLabel;
  speedLabels: readonly [string, string];
  drawingLabel: string;
  feed: AnalogFeed;
  reducedMotion: boolean;
  t: (key: string, vars?: Record<string, string | number>) => string;
  applyFrame: (
    machine: AnalogMachine,
    look: AnalogStyle,
    parts: PartMap,
    motion: AnalogMotionState,
    sample: AnalogSample
  ) => void;
  onClose: () => void;
}

/**
 * Teljes képernyős analóg nézet: a gép nagyban (fotós stílusnál legfeljebb 1,2×), alul tömör vezérlősávval
 * (`backdrop-filter` nélkül). 3 s tétlenség után a sáv és az egérmutató elhalványul, szünetben és a sávon lévő
 * fókusznál marad. A közös `useAnalogAnimation` hurkot futtatja, miközben a rendes nézet gépe áll.
 */
export function AnalogFullscreen({
  machine,
  look,
  vuRef,
  label,
  speedLabels,
  drawingLabel,
  feed,
  reducedMotion,
  t,
  applyFrame,
  onClose,
}: AnalogFullscreenProps) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const occluded = useAppStore((s) => s.occluded);

  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const artCache = usePlayerStore((s) => s.artCache);
  const volumeAvailable = usePlayerStore((s) => s.volumeAvailable);
  const volumeLevel = usePlayerStore((s) => s.volumeLevel);
  const volumeMuted = usePlayerStore((s) => s.volumeMuted);
  const queueCount = usePlayerStore((s) => s.queueCount);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const mediaSwitchPos = usePlayerStore((s) => s.mediaSwitchPos);
  const togglePlay = usePlayerStore((s) => s.togglePlay);
  const mediaAction = usePlayerStore((s) => s.mediaAction);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const setVolumeLevel = usePlayerStore((s) => s.setVolumeLevel);
  const toggleMute = usePlayerStore((s) => s.toggleMute);
  const queueJump = usePlayerStore((s) => s.queueJump);

  const target = useStreamerStore((s) => s.target);
  const volumeHold = useStreamerStore((s) => s.volumeHold);
  const muteHold = useStreamerStore((s) => s.muteHold);
  const setStreamerVolume = useStreamerStore((s) => s.setVolume);
  const toggleStreamerMute = useStreamerStore((s) => s.toggleMute);
  const streaming = isStreaming(target);
  const fixedVolume = streaming && target.fixedVolume;
  const volAvailable = streaming ? !target.fixedVolume && target.volume !== null : volumeAvailable;
  const volLevel = streaming ? (volumeHold ?? target.volume ?? 0) : volumeLevel;
  const muted = streaming ? (muteHold ?? target.muted) === true : volumeMuted;
  const showMute = !streaming || target.muted !== null;
  const applyVolume = streaming ? setStreamerVolume : setVolumeLevel;
  const applyMute = streaming ? toggleStreamerMute : toggleMute;

  const dialogRef = useRef<HTMLDivElement | null>(null);
  const stageHostRef = useRef<HTMLDivElement | null>(null);
  const barRef = useRef<HTMLDivElement | null>(null);
  const volBoxRef = useRef<HTMLDivElement | null>(null);
  const closedRef = useRef(false);

  const [idle, setIdle] = useState(false);
  const [barFocused, setBarFocused] = useState(false);
  const idleTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);

  const [displayPos, setDisplayPos] = useState(media.position);
  const [dragVolPct, setDragVolPct] = useState<number | null>(null);
  const volThrottleRef = useRef<number>(0);
  const volTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  const volReleaseTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  const volPctRef = useRef<number | null>(null);
  const wheelRef = useRef<(e: WheelEvent) => void>(() => {});

  const idp = `aqanfs${useId().replace(/[^a-zA-Z0-9]/g, "")}`;
  const partsRef = useRef<PartMap>({});
  const regCache = useRef(new Map<string, (el: PartEl | null) => void>());
  const reg = useCallback((name: string) => {
    let cb = regCache.current.get(name);
    if (!cb) {
      cb = (el) => {
        partsRef.current[name] = el;
      };
      regCache.current.set(name, cb);
    }
    return cb;
  }, []);

  const machineRef = useRef(machine);
  machineRef.current = machine;
  const lookRef = useRef(look);
  lookRef.current = look;
  const applyFrameRef = useRef(applyFrame);
  applyFrameRef.current = applyFrame;

  useAnalogAnimation(
    stageHostRef,
    feed,
    reducedMotion,
    `fs|${machine}|${look}|${lang}|${vuRef}`,
    (motion, sample) => {
      applyFrameRef.current(machineRef.current, lookRef.current, partsRef.current, motion, sample);
    },
    (sample) => {
      if (machineRef.current === "led") return ledNeedsFrames(sample.levels);
      if (machineRef.current === "vu") return sample.levels.peakLampL || sample.levels.peakLampR;
      return false;
    }
  );

  const exitFullscreen = useCallback(
    (fromSystem: boolean) => {
      if (closedRef.current) return;
      closedRef.current = true;
      if (!fromSystem) setWindowFullscreen(false);
      onClose();
    },
    [onClose]
  );

  // Natív / böngészős teljes képernyő belépése és rendszer-kilépés figyelése
  useEffect(() => {
    setWindowFullscreen(true);
    dialogRef.current?.focus();

    const onFsChange = () => {
      if (typeof document !== "undefined" && !document.fullscreenElement) {
        exitFullscreen(true);
      }
    };
    const onNativeExit = () => {
      exitFullscreen(true);
    };
    document.addEventListener("fullscreenchange", onFsChange);
    window.addEventListener("aether-fullscreen-exit", onNativeExit);
    return () => {
      document.removeEventListener("fullscreenchange", onFsChange);
      window.removeEventListener("aether-fullscreen-exit", onNativeExit);
      if (!closedRef.current) setWindowFullscreen(false);
    };
  }, [exitFullscreen]);

  // Lejátszás közben a kijelző ne sötétüljön el; szünetben és kilépéskor igen
  useEffect(() => {
    setKeepDisplayAwake(media.playing);
  }, [media.playing]);
  useEffect(() => () => setKeepDisplayAwake(false), []);

  // Elhalványulás időzítője: 3 s tétlenség után csak lejátszás közben, ha nincs fókusz a vezérlősávon
  const shouldAutoHide = media.playing && !barFocused;
  const resetIdle = useCallback(() => {
    setIdle(false);
    if (idleTimerRef.current) {
      clearTimeout(idleTimerRef.current);
      idleTimerRef.current = null;
    }
    if (shouldAutoHide) {
      idleTimerRef.current = setTimeout(() => {
        idleTimerRef.current = null;
        setIdle(true);
      }, FULLSCREEN_IDLE_MS);
    }
  }, [shouldAutoHide]);

  useEffect(() => {
    resetIdle();
    return () => {
      if (idleTimerRef.current) {
        clearTimeout(idleTimerRef.current);
        idleTimerRef.current = null;
      }
    };
  }, [resetIdle]);

  // Pozíció-időmérő (azonos a PlayerBar-ral)
  useEffect(() => {
    setDisplayPos(media.position);
    if (!media.playing || media.live || occluded || media.duration <= 0) return;
    const tick = () => {
      if (typeof document !== "undefined" && document.hidden) return;
      const elapsed = Math.max(0, (Date.now() - media.positionAtMs) / 1000);
      setDisplayPos(Math.min(media.duration, media.position + elapsed));
    };
    tick();
    const id = window.setInterval(tick, 250);
    return () => window.clearInterval(id);
  }, [media.playing, media.live, media.position, media.positionAtMs, media.duration, occluded]);

  useEffect(() => {
    return () => {
      if (volTimerRef.current) clearTimeout(volTimerRef.current);
      if (volReleaseTimerRef.current) clearTimeout(volReleaseTimerRef.current);
    };
  }, []);

  const hasMedia = connected && media.available;
  const hasTrack = media.available && Boolean(media.title);
  const isExternal = Boolean(media.app) && media.app !== "Aqulify";
  const canTogglePlay =
    hasMedia &&
    (isExternal ? media.can.play || media.can.pause : media.playing ? media.can.pause : media.can.play);
  const canPrev = hasMedia && media.can.previous;
  const canNext = hasMedia && media.can.next;
  const canSeek = hasMedia && !media.live && media.can.seek && media.duration > 0;
  const showResume = connected && !hasMedia && queueCount > 0;

  const artSrc = mediaArtUrl || (media.artId ? artCache[media.artId] : null);
  const shownVolPct = dragVolPct !== null ? dragVolPct : muted ? 0 : Math.round(volLevel * 100);
  const seekDrag = useSeekDrag({ trackKey: seekTrackKey(media), enabled: canSeek, commit: seekTo });
  const rawPos = seekDrag.pos !== null ? seekDrag.pos : mediaSwitchPos !== null ? mediaSwitchPos : displayPos;
  const shownPos = media.duration > 0 ? Math.min(rawPos, media.duration) : rawPos;

  const handlePlayToggle = useCallback(() => {
    if (showResume) queueJump(Math.max(0, queueIndex));
    else if (canTogglePlay) togglePlay();
  }, [showResume, queueJump, queueIndex, canTogglePlay, togglePlay]);

  // Billentyűkezelés és fókuszcsapda
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      resetIdle();
      if (e.key === "Escape" || e.key === "F11") {
        e.preventDefault();
        e.stopPropagation();
        exitFullscreen(false);
        return;
      }
      if (e.key === " " || e.code === "Space") {
        const tag = (e.target as HTMLElement | null)?.tagName;
        if (tag !== "BUTTON" && tag !== "INPUT" && tag !== "SELECT" && tag !== "TEXTAREA") {
          e.preventDefault();
          handlePlayToggle();
        }
        return;
      }
      if (e.key === "Tab") {
        const dlg = dialogRef.current;
        if (!dlg) return;
        const focusables = [...dlg.querySelectorAll<HTMLElement>(FOCUSABLE_SELECTOR)];
        if (focusables.length === 0) {
          e.preventDefault();
          dlg.focus();
          return;
        }
        const first = focusables[0]!;
        const last = focusables[focusables.length - 1]!;
        const active = document.activeElement as HTMLElement | null;
        if (e.shiftKey) {
          if (!active || active === first || active === dlg || !dlg.contains(active)) {
            e.preventDefault();
            last.focus();
          }
        } else if (!active || active === last || !dlg.contains(active)) {
          e.preventDefault();
          first.focus();
        }
      }
    };
    window.addEventListener("keydown", onKeyDown, true);
    return () => window.removeEventListener("keydown", onKeyDown, true);
  }, [exitFullscreen, handlePlayToggle, resetIdle]);

  const handleVolumeChange = (pct: number) => {
    const clamped = Math.max(0, Math.min(100, pct));
    volPctRef.current = clamped;
    setDragVolPct(clamped);
    if (volReleaseTimerRef.current) clearTimeout(volReleaseTimerRef.current);
    volReleaseTimerRef.current = setTimeout(() => {
      volReleaseTimerRef.current = null;
      volPctRef.current = null;
      setDragVolPct(null);
    }, 300);
    const now = Date.now();
    const wait = 60 - (now - volThrottleRef.current);
    if (wait <= 0) {
      volThrottleRef.current = now;
      if (volTimerRef.current) {
        clearTimeout(volTimerRef.current);
        volTimerRef.current = null;
      }
      applyVolume(clamped / 100);
    } else if (!volTimerRef.current) {
      volTimerRef.current = setTimeout(() => {
        volTimerRef.current = null;
        volThrottleRef.current = Date.now();
        applyVolume((volPctRef.current ?? clamped) / 100);
      }, wait);
    }
  };

  const handleVolumeCommit = (pct: number) => {
    if (volTimerRef.current) {
      clearTimeout(volTimerRef.current);
      volTimerRef.current = null;
    }
    if (volReleaseTimerRef.current) {
      clearTimeout(volReleaseTimerRef.current);
      volReleaseTimerRef.current = null;
    }
    const clamped = Math.max(0, Math.min(100, pct));
    volPctRef.current = null;
    setDragVolPct(null);
    volThrottleRef.current = Date.now();
    applyVolume(clamped / 100);
  };

  wheelRef.current = (e: WheelEvent) => {
    if (!connected || !volAvailable || e.deltaY === 0) return;
    e.preventDefault();
    resetIdle();
    const base = volPctRef.current ?? Math.round(volLevel * 100);
    handleVolumeChange(base + (e.deltaY < 0 ? VOLUME_WHEEL_STEP_PCT : -VOLUME_WHEEL_STEP_PCT));
  };

  useEffect(() => {
    const el = volBoxRef.current;
    if (!el) return;
    const onWheel = (e: WheelEvent) => wheelRef.current(e);
    el.addEventListener("wheel", onWheel, { passive: false });
    return () => el.removeEventListener("wheel", onWheel);
  }, []);

  const drawingProps = { look, idp, reg, t };
  const isPhoto = look === "photo";

  const content = (
    <div
      ref={dialogRef}
      className={`aq-analog aq-analog-fs ${isPhoto ? `aq-analog-fs-photo aq-analog-stage-photo-${machine}` : "aq-analog-fs-vector"}`}
      role="dialog"
      aria-modal="true"
      aria-label={t("analog.fullscreen.dialogLabel")}
      tabIndex={-1}
      data-testid="analog-fullscreen"
      data-style={look}
      data-idle={idle ? "true" : undefined}
      onMouseMove={resetIdle}
      onPointerDown={resetIdle}
    >
      <div
        ref={stageHostRef}
        className={`aq-analog-fs-stage ${isPhoto ? "" : "aq-analog-fs-stage-vector"}`}
        dir="ltr"
        role="img"
        aria-label={drawingLabel}
        data-testid="analog-fs-drawing"
        data-machine={machine}
        data-look={look}
        onDoubleClick={() => exitFullscreen(false)}
      >
        {machine === "vu" && look === "photo" ? (
          <PhotoVuDrawing key="fs-vu-photo" {...drawingProps} vuRef={vuRef} fitOptions={FULLSCREEN_PHOTO_FIT} />
        ) : machine === "vu" ? (
          <VuDrawing key={`fs-vu-${look}`} {...drawingProps} vuRef={vuRef} />
        ) : machine === "led" ? (
          <LedBarDrawing key="fs-led-card" {...drawingProps} />
        ) : machine === "reel" && look === "photo" ? (
          <PhotoReelDrawing key="fs-reel-photo" {...drawingProps} fitOptions={FULLSCREEN_PHOTO_FIT} />
        ) : machine === "reel" ? (
          <ReelDrawing key={`fs-reel-${look}`} {...drawingProps} speedLabels={speedLabels} />
        ) : look === "photo" ? (
          <PhotoTurntableDrawing key="fs-tt-photo" {...drawingProps} label={label} fitOptions={FULLSCREEN_PHOTO_FIT} />
        ) : (
          <TurntableDrawing key={`fs-tt-${look}`} {...drawingProps} label={label} rpmLabel={t("analog.rpm")} />
        )}
      </div>

      {/* Tömör vezérlősáv, backdrop-filter nélkül */}
      <div
        ref={barRef}
        className="aq-analog-fs-bar"
        data-testid="analog-fs-bar"
        data-hidden={idle ? "true" : undefined}
        onFocusCapture={(e) => {
          setBarFocused(isKeyboardFocus(e.target));
          setIdle(false);
        }}
        onBlurCapture={(e) => {
          if (!barRef.current?.contains(e.relatedTarget as Node | null)) {
            setBarFocused(false);
          }
        }}
      >
        <div className="aq-analog-fs-track">
          <div className="aq-analog-fs-art" aria-hidden="true">
            {artSrc ? <img src={artSrc} alt="" /> : <Disc3 size={18} />}
          </div>
          <div className="aq-analog-fs-meta">
            <span className="aq-analog-fs-title" title={hasTrack ? media.title : undefined} data-testid="analog-fs-title">
              {hasTrack ? media.title : t("np.nothing")}
            </span>
            <span className="aq-analog-fs-artist" title={hasTrack ? media.artist || media.album || media.app : undefined}>
              {hasTrack ? media.artist || media.album || media.app : "Aqulify"}
            </span>
          </div>
        </div>

        <div className="aq-analog-fs-transport">
          <button
            type="button"
            className="aq-analog-fs-iconbtn"
            disabled={!canPrev}
            onClick={() => mediaAction("previous")}
            aria-label={t("np.prev")}
            title={t("np.prev")}
            data-testid="analog-fs-prev"
          >
            <SkipBack size={16} aria-hidden="true" />
          </button>

          <button
            type="button"
            className="aq-analog-fs-playbtn"
            disabled={!canTogglePlay && !showResume}
            onClick={handlePlayToggle}
            aria-label={media.playing ? t("np.pause") : t("np.play")}
            title={media.playing ? t("np.pause") : t("np.play")}
            data-testid="analog-fs-play"
          >
            {media.playing ? <Pause size={17} aria-hidden="true" /> : <Play size={17} aria-hidden="true" />}
          </button>

          <button
            type="button"
            className="aq-analog-fs-iconbtn"
            disabled={!canNext}
            onClick={() => mediaAction("next")}
            aria-label={t("np.next")}
            title={t("np.next")}
            data-testid="analog-fs-next"
          >
            <SkipForward size={16} aria-hidden="true" />
          </button>
        </div>

        {!media.live && (
          <div className="aq-analog-fs-seek">
            <span className="aq-analog-fs-time" data-testid="analog-fs-pos">
              {formatDuration(shownPos)}
            </span>
            <input
              type="range"
              className="aq-seek-range aq-analog-fs-range"
              style={{ "--seek": Math.min(1, Math.max(0, shownPos / Math.max(1, media.duration))) } as CSSProperties}
              min={0}
              max={Math.max(1, media.duration)}
              step={0.5}
              value={Math.min(Math.max(0, shownPos), Math.max(1, media.duration))}
              disabled={!canSeek}
              aria-label={t("np.seek")}
              title={t("np.seek")}
              onChange={(e) => seekDrag.move(Number(e.target.value))}
              onMouseUp={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              onTouchEnd={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              onKeyUp={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              data-testid="analog-fs-seek"
            />
            <span className="aq-analog-fs-time" data-testid="analog-fs-dur">
              {formatDuration(media.duration)}
            </span>
          </div>
        )}

        <span className="aq-analog-fs-sep" aria-hidden="true" />

        <div ref={volBoxRef} className="aq-analog-fs-vol">
          {volAvailable ? (
            <>
              {showMute && (
                <button
                  type="button"
                  className="aq-analog-fs-iconbtn"
                  disabled={!connected}
                  onClick={() => {
                    volPctRef.current = null;
                    setDragVolPct(null);
                    applyMute();
                  }}
                  aria-label={muted ? t("np.unmute") : t("np.mute")}
                  title={muted ? t("np.unmute") : t("np.mute")}
                  data-testid="analog-fs-mute"
                >
                  {muted || volLevel <= 0.001 ? <VolumeX size={16} aria-hidden="true" /> : <Volume2 size={16} aria-hidden="true" />}
                </button>
              )}
              <input
                type="range"
                className="aq-volume-range aq-analog-fs-volrange"
                style={{ "--vol": shownVolPct / 100 } as CSSProperties}
                min={0}
                max={100}
                step={1}
                value={shownVolPct}
                disabled={!connected}
                aria-label={t("np.volume")}
                title={t("np.volume")}
                onChange={(e) => handleVolumeChange(Number(e.target.value))}
                onMouseUp={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
                onTouchEnd={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
                onKeyUp={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
                data-testid="analog-fs-volume"
              />
              <span className="aq-analog-fs-time" data-testid="analog-fs-pct">
                {`${shownVolPct}%`}
              </span>
            </>
          ) : fixedVolume ? (
            <span className="text-[11px] opacity-75">{t("streamer.fixedVolume")}</span>
          ) : (
            <span className="aq-analog-fs-time">—</span>
          )}
        </div>

        <span className="aq-analog-fs-sep" aria-hidden="true" />

        <button
          type="button"
          className="aq-analog-fs-exit"
          onClick={() => exitFullscreen(false)}
          data-testid="btn-analog-fs-exit"
        >
          <Minimize2 size={14} aria-hidden="true" />
          <span>{t("analog.fullscreen.exit")}</span>
        </button>
      </div>
    </div>
  );

  return typeof document !== "undefined" ? createPortal(content, document.body) : content;
}
