import { type CSSProperties, useEffect, useRef, useState } from "react";
import {
  Disc3,
  ListMusic,
  Pause,
  Play,
  Repeat,
  Repeat1,
  Shuffle,
  SkipBack,
  SkipForward,
  Square,
  Volume2,
  VolumeX,
} from "lucide-react";
import { CompactLevelMeter } from "@/components/CompactLevelMeter";
import { OutputPicker } from "@/components/OutputPicker";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, streamerStatusKey, useStreamerStore } from "@/store/streamerStore";
import { formatDsdName } from "@/utils/dsdName";
import { seekTrackKey, useSeekDrag } from "@/utils/useSeekDrag";

export function formatDuration(sec: number): string {
  if (!Number.isFinite(sec) || sec <= 0) return "0:00";
  const total = Math.floor(sec);
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = total % 60;
  if (h > 0) {
    return `${h}:${m < 10 ? "0" : ""}${m}:${s < 10 ? "0" : ""}${s}`;
  }
  return `${m}:${s < 10 ? "0" : ""}${s}`;
}

export function formatMediaFmt(fmt: { rate?: number; bits?: number; dsd?: number } | null): string | null {
  if (!fmt) return null;
  const dsdName = formatDsdName(fmt.dsd);
  if (dsdName) return dsdName;
  const parts: string[] = [];
  if (fmt.bits && fmt.bits > 0) parts.push(`${fmt.bits} bit`);
  if (fmt.rate && fmt.rate > 0) {
    const khz = fmt.rate / 1000;
    parts.push(`${khz % 1 === 0 ? khz.toFixed(0) : khz.toFixed(1)} kHz`);
  }
  return parts.length > 0 ? parts.join(" / ") : null;
}

/**
 * Fix alsó lejátszósáv (F-046, F-047, F-048, DESIGN.md 2. pont, 64px).
 * - Bal: kattintható borító → Most szól, cím/előadó, formátumcímke / LIVE jelvény
 * - Közép: szállításvezérlők, keverés/ismétlés, sor gomb (F-048), interaktív tekerősáv (R5)
 * - Jobb: némítás + hangerőcsúszka (144 px, 60 ms throttle + görgő ±1%)
 */
export const VOLUME_WHEEL_STEP_PCT = 1;
export function PlayerBar() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const activeView = useAppStore((s) => s.activeView);
  const setActiveView = useAppStore((s) => s.setActiveView);
  const setInspectorOpen = useAppStore((s) => s.setInspectorOpen);
  const occluded = useAppStore((s) => s.occluded);
  const playerLevelMeter = useAppStore((s) => s.playerLevelMeter);

  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const artCache = usePlayerStore((s) => s.artCache);
  const volumeAvailable = usePlayerStore((s) => s.volumeAvailable);
  const volumeLevel = usePlayerStore((s) => s.volumeLevel);
  const volumeMuted = usePlayerStore((s) => s.volumeMuted);
  const queueRepeat = usePlayerStore((s) => s.queueRepeat);
  const queueShuffle = usePlayerStore((s) => s.queueShuffle);
  const queueCount = usePlayerStore((s) => s.queueCount);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const queuePanelInSound = usePlayerStore((s) => s.queuePanelInSound);
  const mediaSwitchPos = usePlayerStore((s) => s.mediaSwitchPos);

  const togglePlay = usePlayerStore((s) => s.togglePlay);
  const mediaAction = usePlayerStore((s) => s.mediaAction);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const setVolumeLevel = usePlayerStore((s) => s.setVolumeLevel);
  const toggleMute = usePlayerStore((s) => s.toggleMute);
  const cycleRepeat = usePlayerStore((s) => s.cycleRepeat);
  const toggleShuffle = usePlayerStore((s) => s.toggleShuffle);
  const queueJump = usePlayerStore((s) => s.queueJump);
  const setQueuePanelInSound = usePlayerStore((s) => s.setQueuePanelInSound);

  // Streamer-célnál a hangerő és a némítás a lejátszóé, nem ezé a gépé.
  const target = useStreamerStore((s) => s.target);
  const volumeHold = useStreamerStore((s) => s.volumeHold);
  const muteHold = useStreamerStore((s) => s.muteHold);
  const setStreamerVolume = useStreamerStore((s) => s.setVolume);
  const toggleStreamerMute = useStreamerStore((s) => s.toggleMute);
  const retryStreamer = useStreamerStore((s) => s.retry);
  const streaming = isStreaming(target);
  const fixedVolume = streaming && target.fixedVolume;
  const volAvailable = streaming ? !target.fixedVolume && target.volume !== null : volumeAvailable;
  const volLevel = streaming ? (volumeHold ?? target.volume ?? 0) : volumeLevel;
  const muted = streaming ? (muteHold ?? target.muted) === true : volumeMuted;
  const showMute = !streaming || target.muted !== null;
  const applyVolume = streaming ? setStreamerVolume : setVolumeLevel;
  const applyMute = streaming ? toggleStreamerMute : toggleMute;

  const [displayPos, setDisplayPos] = useState(media.position);
  const [dragVolPct, setDragVolPct] = useState<number | null>(null);
  const volThrottleRef = useRef<number>(0);
  const volTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  const volReleaseTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  // A felhasználó utoljára beállított értéke (%), amíg a helyi húzás-zár él. A görgő ebből lép tovább, mert gyors
  // görgetésnél a következő esemény a React újrarajzolása előtt is megérkezhet.
  const volPctRef = useRef<number | null>(null);
  const volBoxRef = useRef<HTMLDivElement | null>(null);
  const wheelRef = useRef<(e: WheelEvent) => void>(() => {});

  useEffect(() => {
    return () => {
      if (volTimerRef.current) clearTimeout(volTimerRef.current);
      if (volReleaseTimerRef.current) clearTimeout(volReleaseTimerRef.current);
    };
  }, []);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // R5: 250 ms sima időmérő kizárólag lejátszás közben, látható és nem takart ablakban
  useEffect(() => {
    setDisplayPos(media.position);
    if (!media.playing || media.live || occluded || media.duration <= 0) {
      return;
    }
    const tick = () => {
      if (typeof document !== "undefined" && document.hidden) return;
      const elapsed = Math.max(0, (Date.now() - media.positionAtMs) / 1000);
      setDisplayPos(Math.min(media.duration, media.position + elapsed));
    };
    tick();
    const id = window.setInterval(tick, 250);
    return () => window.clearInterval(id);
  }, [media.playing, media.live, media.position, media.positionAtMs, media.duration, occluded]);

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
  const fmtBadge = media.live ? "LIVE" : formatMediaFmt(media.fmt);
  const dupInCover = activeView === "cover" && hasTrack;
  // Léptetés közben (amíg az új dal el nem indul) a csúszka és a számláló áll.
  const shownVolPct = dragVolPct !== null ? dragVolPct : muted ? 0 : Math.round(volLevel * 100);
  // A húzás magától elengedődik letiltáskor, számváltáskor és megszakított húzáskor (#114, utils/useSeekDrag.ts)
  const seekDrag = useSeekDrag({ trackKey: seekTrackKey(media), enabled: canSeek, commit: seekTo });
  const rawPos = seekDrag.pos !== null ? seekDrag.pos : mediaSwitchPos !== null ? mediaSwitchPos : displayPos;
  const shownPos = media.duration > 0 ? Math.min(rawPos, media.duration) : rawPos;

  const handleQueueClick = () => {
    if (activeView === "sound") {
      const next = !queuePanelInSound;
      setQueuePanelInSound(next);
      if (next) setInspectorOpen(true);
    } else if (activeView === "cover") {
      setInspectorOpen(true);
    } else {
      setActiveView("cover");
    }
  };

  const handleVolumeChange = (pct: number) => {
    const clamped = Math.max(0, Math.min(100, pct));
    volPctRef.current = clamped;
    setDragVolPct(clamped);
    // Ha egérfelengedés nélküli input/change érkezik, 300 ms után engedje el a helyi húzás-zárat,
    // hogy a külső rendszer-hangerőváltozások (pl. OS mixer / pactl) mindig látszódjanak.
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
        // a várakozás alatt érkezett legutolsó érték menjen ki, ne az, amelyik az időzítőt elindította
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

  // Görgő a hangerő dobozán (némítás + csúszka + százalék): lépésenként 1 %, ugyanazon a 60 ms-os ritkított úton,
  // mint a húzás, így gyors görgetésnél sem áradnak a set_volume üzenetek; az utolsó érték mindig elmegy.
  wheelRef.current = (e: WheelEvent) => {
    if (!connected || !volAvailable || e.deltaY === 0) return;
    e.preventDefault();
    const base = volPctRef.current ?? Math.round(volLevel * 100);
    handleVolumeChange(base + (e.deltaY < 0 ? VOLUME_WHEEL_STEP_PCT : -VOLUME_WHEEL_STEP_PCT));
  };

  // Natív, nem passzív figyelő: a React onWheel passzív, abban a preventDefault nem akadályozza meg a görgetést.
  useEffect(() => {
    const el = volBoxRef.current;
    if (!el) return;
    const onWheel = (e: WheelEvent) => wheelRef.current(e);
    el.addEventListener("wheel", onWheel, { passive: false });
    return () => el.removeEventListener("wheel", onWheel);
  }, []);

  const repeatLabel =
    queueRepeat === "one"
      ? t("np.repeatOne")
      : queueRepeat === "all"
        ? t("np.repeatAll")
        : t("np.repeatOff");

  const streamerLine = streaming
    ? t("streamer.line", { name: target.name || target.id, status: t(streamerStatusKey(target, media.available)) })
    : "";

  return (
    <>
      {/* Bal: Borító + cím + előadó + formátumcímke */}
      <div className="flex items-center gap-3 min-w-0 flex-1 max-w-[340px]">
        {/* A Most szól nézetben a borító, a cím, az előadó és a formátum a színpadon van nagyban (egy adat egyszer):
            itt csak akkor marad, ha nincs szám (a „Folytatás a sorból” miatt). A streamer sora mindig itt van. */}
        {!dupInCover && (
        <button
          type="button"
          className="relative flex items-center justify-center w-11 h-11 rounded-[var(--r-md)] border border-border bg-surface-2 text-ink-muted shrink-0 overflow-hidden cursor-pointer hover:border-border-strong p-0"
          onClick={() => setActiveView("cover")}
          title={t("cover.artTitle")}
          aria-label={t("nav.cover")}
          data-testid="player-art-btn"
        >
          {artSrc ? (
            <img src={artSrc} alt="" className="w-full h-full object-cover" />
          ) : (
            <Disc3 size={18} aria-hidden="true" />
          )}
        </button>
        )}

        <div className="min-w-0 flex-1">
          {!dupInCover && (
          <>
          <div className="flex items-center gap-1.5 min-w-0">
            <span
              className="text-[13px] font-medium text-ink truncate"
              data-testid="player-title"
            >
              {hasTrack ? media.title : t("np.nothing")}
            </span>
            {fmtBadge && (
              <span
                className={`shrink-0 px-1.5 py-0.5 rounded-sm font-mono text-[10px] leading-none border ${
                  media.live
                    ? "border-danger/60 bg-danger/15 text-ink"
                    : "border-border bg-surface-2 text-ink-muted"
                }`}
                data-testid="player-fmt-badge"
              >
                {fmtBadge}
              </span>
            )}
          </div>
          <div className="text-[11px] text-ink-muted truncate" data-testid="player-subtitle">
            {hasTrack ? (
              media.artist || media.album || media.app
            ) : showResume ? (
              <button
                type="button"
                className="text-accent hover:underline bg-transparent border-0 p-0 cursor-pointer text-[11px]"
                onClick={() => queueJump(Math.max(0, queueIndex))}
              >
                {t("np.resume", { n: queueCount })}
              </button>
            ) : (
              "Aqulify"
            )}
          </div>
          </>
          )}
          {streaming && (
            <div className="flex items-center gap-1.5 min-w-0 text-[11px]" data-testid="player-streamer">
              <span
                className={`truncate ${target.status === "error" ? "text-danger" : "text-accent"}`}
                title={streamerLine}
                role="status"
              >
                {streamerLine}
              </span>
              {target.status === "error" && (
                <button
                  type="button"
                  className="shrink-0 text-accent underline bg-transparent border-0 p-0 cursor-pointer text-[11px]"
                  onClick={retryStreamer}
                  data-testid="player-streamer-retry"
                >
                  {t("streamer.retry")}
                </button>
              )}
            </div>
          )}
        </div>
      </div>

      {/* Közép: Szállításvezérlők + tekerősáv */}
      <div className="flex flex-col items-center justify-center gap-1 flex-1 max-w-[520px] min-w-[240px]">
        <div className="flex items-center gap-1.5">
          <button
            type="button"
            className={`aq-btn h-[28px] px-2 ${queueShuffle ? "aq-btn-active" : "aq-btn-ghost"}`}
            disabled={!connected}
            onClick={toggleShuffle}
            aria-pressed={queueShuffle}
            aria-label={t("np.shuffle")}
            title={t("np.shuffle")}
            data-testid="player-shuffle"
          >
            <Shuffle size={13} aria-hidden="true" />
          </button>

          <button
            type="button"
            className="aq-btn aq-player-quiet h-[28px] px-2"
            disabled={!canPrev}
            onClick={() => mediaAction("previous")}
            aria-label={t("np.prev")}
            title={t("np.prev")}
            data-testid="player-prev"
          >
            <SkipBack size={13} aria-hidden="true" />
          </button>

          <button
            type="button"
            className="aq-btn aq-btn-primary aq-player-play h-[32px] px-3"
            disabled={!canTogglePlay && !showResume}
            onClick={() => {
              if (showResume) queueJump(Math.max(0, queueIndex));
              else togglePlay();
            }}
            aria-label={media.playing ? t("np.pause") : t("np.play")}
            title={media.playing ? t("np.pause") : t("np.play")}
            data-testid="player-play"
          >
            {media.playing ? (
              <Pause size={14} aria-hidden="true" />
            ) : (
              <Play size={14} aria-hidden="true" />
            )}
          </button>

          <button
            type="button"
            className="aq-btn aq-player-quiet h-[28px] px-2"
            disabled={!canNext}
            onClick={() => mediaAction("next")}
            aria-label={t("np.next")}
            title={t("np.next")}
            data-testid="player-next"
          >
            <SkipForward size={13} aria-hidden="true" />
          </button>

          <button
            type="button"
            className="aq-btn aq-player-quiet h-[28px] px-2"
            disabled={!hasMedia}
            onClick={() => mediaAction("stop")}
            aria-label={t("np.stop")}
            title={t("np.stop")}
            data-testid="player-stop"
          >
            <Square size={11} aria-hidden="true" />
          </button>

          <button
            type="button"
            className={`aq-btn h-[28px] px-2 ${queueRepeat !== "off" ? "aq-btn-active" : "aq-btn-ghost"}`}
            disabled={!connected}
            onClick={cycleRepeat}
            aria-label={repeatLabel}
            title={repeatLabel}
            data-testid="player-repeat"
          >
            {queueRepeat === "one" ? (
              <Repeat1 size={13} aria-hidden="true" />
            ) : (
              <Repeat size={13} aria-hidden="true" />
            )}
          </button>

          <button
            type="button"
            className={`aq-btn h-[28px] px-2 ${
              activeView === "sound" && queuePanelInSound ? "aq-btn-active" : "aq-btn-ghost"
            }`}
            onClick={handleQueueClick}
            aria-pressed={activeView === "sound" ? queuePanelInSound : activeView === "cover"}
            aria-label={t("np.queue")}
            title={t("np.queue")}
            data-testid="player-queue-btn"
          >
            <ListMusic size={13} aria-hidden="true" />
            {queueCount > 0 && (
              <span className="font-mono text-[10px] tabular-nums">{queueCount}</span>
            )}
          </button>
        </div>

        {/* Tekerősáv (élő rádió esetén elrejtve) */}
        {!media.live && (
          <div className="flex items-center gap-2 w-full">
            <span
              className="font-mono text-[10px] text-ink-muted tabular-nums w-9 text-end shrink-0"
              data-testid="player-pos"
            >
              {formatDuration(shownPos)}
            </span>
            <input
              type="range"
              className="aq-seek-range flex-1 cursor-pointer disabled:opacity-40"
              style={
                {
                  "--seek": Math.min(1, Math.max(0, shownPos / Math.max(1, media.duration))),
                } as CSSProperties
              }
              min={0}
              max={Math.max(1, media.duration)}
              step={0.5}
              value={Math.min(Math.max(0, shownPos), Math.max(1, media.duration))}
              disabled={!canSeek}
              aria-label={t("np.seek")}
              onChange={(e) => seekDrag.move(Number(e.target.value))}
              onMouseUp={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              onTouchEnd={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              onKeyUp={(e) => seekDrag.release(Number((e.target as HTMLInputElement).value))}
              data-testid="player-seek"
            />
            <span
              className="font-mono text-[10px] text-ink-muted tabular-nums w-9 shrink-0"
              data-testid="player-dur"
            >
              {formatDuration(media.duration)}
            </span>
          </div>
        )}
      </div>

      {/* Jobb: opcionális kompakt szintcsík (C, alapból ki, R5) + kimenetválasztó + hangerő (F-047). A választó
          a görgős hangerő dobozán kívül van, mert a felugró listájának görgetése a dobozhoz buborékolna. */}
      <div
        className={`flex items-center justify-end gap-2 flex-1 min-w-0 ${
          playerLevelMeter ? "max-w-[500px]" : "max-w-[320px]"
        }`}
      >
      {playerLevelMeter && <CompactLevelMeter />}
      <OutputPicker />
      <div
        ref={volBoxRef}
        className="flex items-center justify-end gap-2 min-w-0"
        data-testid="player-volume-box"
      >
        {volAvailable ? (
          <>
            {showMute && (
              <button
                type="button"
                className="aq-btn aq-btn-ghost h-[28px] px-1.5 shrink-0"
                disabled={!connected}
                onClick={() => {
                  volPctRef.current = null;
                  setDragVolPct(null);
                  applyMute();
                }}
                aria-label={muted ? t("np.unmute") : t("np.mute")}
                title={muted ? t("np.unmute") : t("np.mute")}
                data-testid="player-mute"
              >
                {muted || volLevel <= 0.001 ? (
                  <VolumeX size={15} className="text-ink-muted" aria-hidden="true" />
                ) : (
                  <Volume2 size={15} className="text-ink-muted" aria-hidden="true" />
                )}
              </button>
            )}
            <input
              type="range"
              className="aq-volume-range w-[144px] min-w-[96px] shrink"
              style={{ "--vol": shownVolPct / 100 } as CSSProperties}
              min={0}
              max={100}
              step={1}
              value={shownVolPct}
              disabled={!connected}
              aria-label={t("np.volume")}
              onChange={(e) => handleVolumeChange(Number(e.target.value))}
              onMouseUp={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
              onTouchEnd={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
              onKeyUp={(e) => handleVolumeCommit(Number((e.target as HTMLInputElement).value))}
              data-testid="player-volume-slider"
            />
            <span
              className="font-mono text-[11px] text-ink-muted tabular-nums w-8 text-end shrink-0"
              data-testid="player-volume-pct"
            >
              {`${shownVolPct}%`}
            </span>
          </>
        ) : fixedVolume ? (
          <span className="text-[11px] text-ink-muted" data-testid="player-volume-fixed">
            {t("streamer.fixedVolume")}
          </span>
        ) : (
          <span className="font-mono text-[11px] text-ink-subtle">—</span>
        )}
      </div>
      </div>
    </>
  );
}
