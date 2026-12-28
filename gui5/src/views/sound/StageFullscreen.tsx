import { type CSSProperties, type ReactNode, useCallback, useEffect, useRef, useState } from "react";
import { createPortal } from "react-dom";
import { Disc3, Minimize2, Pause, Play, SkipBack, SkipForward, Volume2, VolumeX } from "lucide-react";
import { formatDuration, VOLUME_WHEEL_STEP_PCT } from "@/components/PlayerBar";
import { ReasonButton } from "@/components/ReasonButton";
import { playerReasons } from "@/utils/playerReasons";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useQuietStore } from "@/store/quietStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { seekTrackKey, useSeekDrag } from "@/utils/useSeekDrag";
import { TimeField, VideoTimeline } from "@/views/nowplaying/VideoTimeline";
import { setKeepDisplayAwake, setWindowFullscreen } from "@/ws/nativeBridge";

/** Ennyi tétlenség (ms) után halványul el a vezérlősáv és az egérmutató lejátszás közben. */
export const FULLSCREEN_IDLE_MS = 3000;

// A tabindex="-1" elem (pl. a dalszöveg többi sora) nem Tab-megálló, akkor sem, ha gomb
const FOCUSABLE_SELECTOR = ["button:not([disabled])", "input:not([disabled])", "[href]", "select:not([disabled])", "textarea:not([disabled])", "[tabindex]"]
  .map((s) => `${s}:not([tabindex="-1"])`)
  .join(", ");

/** Billentyűzetes fókusz-e. Egérkattintás után a gomb is fókuszban marad, attól a sáv még elhalványulhat. */
function isKeyboardFocus(el: Element): boolean {
  try {
    return el.matches(":focus-visible");
  } catch {
    return true;
  }
}

export interface StageFullscreenProps {
  /** Dialógus képernyőolvasó-címkéje (`aria-label`). */
  dialogLabel: string;
  /** Külső dialógus `data-testid` attribútuma. */
  dialogTestId: string;
  /** Kiegészítő CSS-osztályok a külső dialóguson (a közös `aq-analog-fs` mellé). */
  dialogClassName?: string;
  /** Opcionális `data-style` attribútum (pl. az Analóg nézet stílusa). */
  dataStyle?: string;
  /** A vezérlősáv elemeinek `data-testid` előtagja (pl. `"analog-fs"` → `"analog-fs-bar"`). */
  barTestIdPrefix?: string;
  /** A Kilépés gomb `data-testid` értéke (pl. `"btn-analog-fs-exit"`). */
  exitBtnTestId?: string;
  /** Élő grafikon van-e benne: amíg nyitva van, a szüneteltetés nem veszi el (a dalszöveg nem az). */
  live?: boolean;
  t: (key: string, vars?: Record<string, string | number>) => string;
  onClose: () => void;
  /** További gombok a sávban, a Kilépés előtt (a videó saját vezérlői). */
  barExtra?: ReactNode;
  /** Igaz: a sáv nem halványul el (pl. nyitott lap mellett). */
  hold?: boolean;
  /** A teljes képernyős színpad tartalma; az `exit` függvénnyel (pl. dupla kattintásra) kiléphet. */
  children: ReactNode | ((helpers: { exit: () => void }) => ReactNode);
}

/**
 * Közös teljes képernyős keret az Analóg és a 3D/2D Vízesés nézetekhez:
 * - tömör alsó vezérlősáv (`backdrop-filter` nélkül),
 * - 3 s tétlenség után elhalványulás lejátszás közben (szünetben és billentyűzetes sávfókuszban marad),
 * - Esc / F11 / Kilépés / rendszer `fullscreenchange` / natív `aether-fullscreen-exit` kilépés,
 * - Szóköz lejátszás/szünet, Tab fókuszcsapda,
 * - natív teljes képernyő híd (`setWindowFullscreen`) és kijelző ébren tartása (`setKeepDisplayAwake`).
 */
export function StageFullscreen({
  dialogLabel,
  dialogTestId,
  dialogClassName,
  dataStyle,
  barTestIdPrefix = "stage-fs",
  exitBtnTestId = "btn-stage-fs-exit",
  live = true,
  t,
  onClose,
  barExtra,
  hold = false,
  children,
}: StageFullscreenProps) {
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

  const exitFullscreen = useCallback(
    (fromSystem: boolean) => {
      if (closedRef.current) return;
      closedRef.current = true;
      if (!fromSystem) setWindowFullscreen(false);
      onClose();
    },
    [onClose]
  );

  const exitFromUi = useCallback(() => exitFullscreen(false), [exitFullscreen]);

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

  useEffect(() => (live ? useQuietStore.getState().hold() : undefined), [live]);

  // Lejátszás közben a kijelző ne sötétüljön el; szünetben és kilépéskor igen
  useEffect(() => {
    setKeepDisplayAwake(media.playing);
  }, [media.playing]);
  useEffect(() => () => setKeepDisplayAwake(false), []);

  // Elhalványulás időzítője: 3 s tétlenség után csak lejátszás közben, ha nincs fókusz a vezérlősávon
  const shouldAutoHide = media.playing && !barFocused && !hold;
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
  const why = playerReasons(t, { connected, media, queueIndex, queueCount });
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
      // a képen nyitott lapot az Esc előbb bezárja (a lap maga kezeli), csak a következő lép ki
      if (e.key === "Escape" && dialogRef.current?.querySelector("[data-stage-panel]")) return;
      if (e.key === "Escape" || e.key === "F11") {
        e.preventDefault();
        e.stopPropagation();
        exitFullscreen(false);
        return;
      }
      if (e.key === " " || e.code === "Space") {
        const el = e.target as HTMLElement | null;
        // A nem nyomható gomb (ReasonButton) nem veszi el a szóközt
        const tag = el?.getAttribute?.("aria-disabled") === "true" ? "" : el?.tagName;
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

  const body = typeof children === "function" ? children({ exit: exitFromUi }) : children;

  const content = (
    <div
      ref={dialogRef}
      className={dialogClassName ? `aq-analog-fs ${dialogClassName}` : "aq-analog-fs"}
      role="dialog"
      aria-modal="true"
      aria-label={dialogLabel}
      tabIndex={-1}
      data-testid={dialogTestId}
      data-style={dataStyle}
      data-idle={idle ? "true" : undefined}
      onMouseMove={resetIdle}
      onPointerDown={resetIdle}
    >
      {body}

      {/* Tömör vezérlősáv, backdrop-filter nélkül */}
      <div
        ref={barRef}
        className="aq-analog-fs-bar"
        data-testid={`${barTestIdPrefix}-bar`}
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
            <span
              className="aq-analog-fs-title"
              title={hasTrack ? media.title : undefined}
              data-testid={`${barTestIdPrefix}-title`}
            >
              {hasTrack ? media.title : t("np.nothing")}
            </span>
            <span className="aq-analog-fs-artist" title={hasTrack ? media.artist || media.album || media.app : undefined}>
              {hasTrack ? media.artist || media.album || media.app : "Aqulify"}
            </span>
          </div>
        </div>

        <div className="aq-analog-fs-transport">
          <ReasonButton
            className="aq-analog-fs-iconbtn"
            reason={why.prev}
            onClick={() => mediaAction("previous")}
            aria-label={t("np.prev")}
            title={t("np.prev")}
            data-testid={`${barTestIdPrefix}-prev`}
          >
            <SkipBack size={16} aria-hidden="true" />
          </ReasonButton>

          <ReasonButton
            className="aq-analog-fs-playbtn"
            reason={why.play}
            onClick={handlePlayToggle}
            aria-label={media.playing ? t("np.pause") : t("np.play")}
            title={media.playing ? t("np.pause") : t("np.play")}
            data-testid={`${barTestIdPrefix}-play`}
          >
            {media.playing ? <Pause size={17} aria-hidden="true" /> : <Play size={17} aria-hidden="true" />}
          </ReasonButton>

          <ReasonButton
            className="aq-analog-fs-iconbtn"
            reason={why.next}
            onClick={() => mediaAction("next")}
            aria-label={t("np.next")}
            title={t("np.next")}
            data-testid={`${barTestIdPrefix}-next`}
          >
            <SkipForward size={16} aria-hidden="true" />
          </ReasonButton>
        </div>

        {!media.live && (
          <div className="aq-analog-fs-seek">
            <TimeField pos={shownPos} canSeek={canSeek} className="aq-analog-fs-time" testId={`${barTestIdPrefix}-pos`} />
            <VideoTimeline duration={media.duration}>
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
              data-testid={`${barTestIdPrefix}-seek`}
            />
            </VideoTimeline>
            <span className="aq-analog-fs-time" data-testid={`${barTestIdPrefix}-dur`}>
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
                  data-testid={`${barTestIdPrefix}-mute`}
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
                data-testid={`${barTestIdPrefix}-volume`}
              />
              <span className="aq-analog-fs-time" data-testid={`${barTestIdPrefix}-pct`}>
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

        {barExtra}

        <button
          type="button"
          className="aq-analog-fs-exit"
          onClick={exitFromUi}
          data-testid={exitBtnTestId}
        >
          <Minimize2 size={14} aria-hidden="true" />
          <span>{t("analog.fullscreen.exit")}</span>
        </button>
      </div>
    </div>
  );

  return typeof document !== "undefined" ? createPortal(content, document.body) : content;
}
