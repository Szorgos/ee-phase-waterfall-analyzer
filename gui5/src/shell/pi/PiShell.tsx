import { type CSSProperties, type PointerEvent, useCallback, useEffect, useRef, useState } from "react";
import { Disc3, Monitor, Pause, Play, Settings, SkipBack, SkipForward, Square, X } from "lucide-react";
import { PiLayoutSettings } from "@/components/PiLayoutSettings";
import { formatDuration, formatMediaFmt } from "@/components/PlayerBar";
import { ReasonButton } from "@/components/ReasonButton";
import { playerReasons } from "@/utils/playerReasons";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePiStore } from "@/store/piStore";
import { usePlayerStore } from "@/store/playerStore";
import { useQuietPaused } from "@/store/quietStore";
import { readUrlHideCursor } from "@/utils/displayMode";
import type { GfxMode } from "@/utils/hostEnv";
import { PI_MACHINES, presetOf, stepMachine } from "@/utils/piLayout";
import { seekTrackKey, useSeekDrag } from "@/utils/useSeekDrag";
import { AnalogStage } from "@/views/sound/AnalogStage";
import { QuietNotice } from "@/views/sound/QuietNotice";

/**
 * Kis kijelző (Pi, 800×480) keret (terv-pi-kis-kijelzo-2026-12-21, 1. lépés).
 *
 * - Borító + cím/előadó, az analóg gép (VU · Orsós · Lemez) és a médiavezérlők; az elemek a tulajdonos döntése
 *   szerint kapcsolhatók (utils/piLayout.ts). Felső sáv, fülek, inspektor és a „Támogatás” gomb nincs.
 * - Gépváltás: három 48 px-es gomb és oldalirányú elhúzás a gép kártyáján.
 * - Ha a vezérlősáv ki van kapcsolva, egy érintés a kártyán 6 s-ra megjeleníti (a gépválasztóval, a fogaskerékkel és
 *   az „Asztali” gombbal együtt), így a beállítás és a visszaváltás mindig elérhető.
 * - Csak meglévő üzenetek: `media` (play / pause / toggle / previous / next / stop / seek) a playerStore-on át;
 *   a borító és a szintek a meglévő `status` / `media_art` / `spectrum` adatból.
 * - Hangerő nincs rajta (a telefonról megy; streamer-célnál és fix hangerőnél a PlayerBar elágazásait kellene
 *   megismételni, ami félrevezető vezérlőt adhatna).
 * - Egérrel való rámutatástól semmi nem függ; a kurzor `?cursor=none`-ra, illetve durva mutatójú, rámutatás nélküli
 *   (érintő) eszközön rejtett (styles/pi-shell.css).
 */

/** a rejtett vezérlősáv ennyi ideig látszik egy érintés után */
export const PI_REVEAL_MS = 6000;
/** elhúzás: legalább ennyi vízszintes elmozdulás, és másfélszer több, mint a függőleges */
export const PI_SWIPE_MIN_PX = 56;
const PI_TAP_MAX_PX = 10;

export function PiShell() {
  const lang = useAppStore((s) => s.lang);
  const connection = useAppStore((s) => s.connectionPhase);
  const connected = connection === "connected";
  const occluded = useAppStore((s) => s.occluded);
  const quiet = useQuietPaused();
  const setDisplayModePref = useAppStore((s) => s.setDisplayModePref);
  const gfxMode = useAppStore((s) => s.gfxMode);
  const setGfxMode = useAppStore((s) => s.setGfxMode);

  const layout = usePiStore((s) => s.layout);
  const setMachine = usePiStore((s) => s.setMachine);

  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const cachedArt = usePlayerStore((s) => (s.media.artId ? s.artCache[s.media.artId] : undefined));
  const queueCount = usePlayerStore((s) => s.queueCount);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const mediaSwitchPos = usePlayerStore((s) => s.mediaSwitchPos);
  const togglePlay = usePlayerStore((s) => s.togglePlay);
  const mediaAction = usePlayerStore((s) => s.mediaAction);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const queueJump = usePlayerStore((s) => s.queueJump);

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);
  const why = playerReasons(t, { connected, media, queueIndex, queueCount });

  const [revealed, setRevealed] = useState(false);
  const [settingsOpen, setSettingsOpen] = useState(false);
  const revealTimer = useRef<ReturnType<typeof setTimeout> | null>(null);
  const chromeVisible = layout.controls || revealed || settingsOpen;

  const armReveal = useCallback(() => {
    if (revealTimer.current) clearTimeout(revealTimer.current);
    setRevealed(true);
    revealTimer.current = setTimeout(() => {
      revealTimer.current = null;
      setRevealed(false);
    }, PI_REVEAL_MS);
  }, []);
  useEffect(
    () => () => {
      if (revealTimer.current) clearTimeout(revealTimer.current);
    },
    []
  );

  // a gyökérelem jelzései: a Pi-nézet stílusai és a kurzor elrejtése (csak amíg a Pi-nézet látszik)
  useEffect(() => {
    const root = document.documentElement;
    root.setAttribute("data-display", "pi");
    if (readUrlHideCursor()) root.setAttribute("data-cursor", "none");
    return () => {
      root.removeAttribute("data-display");
      root.removeAttribute("data-cursor");
    };
  }, []);

  // Bejelentkezés a motornak (pi: true megjelenéskor és újracsatlakozáskor, pi: false eltűnéskor)
  useEffect(() => {
    usePiStore.getState().setPiActive(true);
    return () => {
      usePiStore.getState().setPiActive(false);
    };
  }, []);

  // Szóköz: lejátszás / szünet (billentyűzettel használt Pi-n), nem gépelés és nem gomb közben; Escape: a panel bezárása
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape") {
        setSettingsOpen(false);
        return;
      }
      if (e.code !== "Space" || e.repeat || e.ctrlKey || e.altKey || e.metaKey) return;
      const el = e.target as HTMLElement | null;
      if (el && (el.isContentEditable || /^(INPUT|TEXTAREA|SELECT|BUTTON)$/.test(el.tagName))) return;
      e.preventDefault();
      usePlayerStore.getState().togglePlay();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, []);

  // pozíció: 250 ms-os léptetés csak lejátszás közben, látható ablakban (mint a PlayerBar, R5)
  const [displayPos, setDisplayPos] = useState(media.position);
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

  const hasMedia = connected && media.available;
  const hasTrack = media.available && Boolean(media.title);
  const isExternal = Boolean(media.app) && media.app !== "Aqulify";
  const canTogglePlay =
    hasMedia && (isExternal ? media.can.play || media.can.pause : media.playing ? media.can.pause : media.can.play);
  const showResume = connected && !hasMedia && queueCount > 0;
  const canSeek = hasMedia && !media.live && media.can.seek && media.duration > 0;
  const seekDrag = useSeekDrag({ trackKey: seekTrackKey(media), enabled: canSeek, commit: seekTo });
  const rawPos = seekDrag.pos !== null ? seekDrag.pos : mediaSwitchPos !== null ? mediaSwitchPos : displayPos;
  const shownPos = media.duration > 0 ? Math.min(rawPos, media.duration) : rawPos;

  const artSrc = media.available ? mediaArtUrl || cachedArt || null : null;
  const titleText = hasTrack ? media.title : t("np.nothing");
  const subText = hasTrack ? [media.artist, media.album].filter(Boolean).join(" · ") || media.app : "Aqulify";
  const fmtText = media.live ? "LIVE" : formatMediaFmt(media.fmt);
  const connText =
    connection === "connected" ? t("ui5.connected") : connection === "connecting" ? t("ui5.connecting") : t("ui5.disconnected");

  // elhúzás és érintés a gép kártyáján
  const swipe = useRef<{ id: number; x: number; y: number } | null>(null);
  const onPointerDown = (e: PointerEvent<HTMLElement>) => {
    if ((e.target as HTMLElement).closest("button, input, select, a")) return;
    swipe.current = { id: e.pointerId, x: e.clientX, y: e.clientY };
  };
  const onPointerUp = (e: PointerEvent<HTMLElement>) => {
    const s = swipe.current;
    swipe.current = null;
    if (!s || s.id !== e.pointerId) return;
    const dx = e.clientX - s.x;
    const dy = e.clientY - s.y;
    if (Math.abs(dx) >= PI_SWIPE_MIN_PX && Math.abs(dx) > 1.5 * Math.abs(dy)) {
      // balra húzás: a következő gép (a sorrend VU → Orsós → Lemez, körbe)
      setMachine(stepMachine(usePiStore.getState().layout.machine, dx < 0 ? 1 : -1));
      return;
    }
    if (!layout.controls && Math.abs(dx) <= PI_TAP_MAX_PX && Math.abs(dy) <= PI_TAP_MAX_PX) armReveal();
  };
  const onPointerCancel = () => {
    swipe.current = null;
  };

  // a megjelenített sávon minden érintés újraindítja az időzítőt
  const keepRevealed = () => {
    if (!layout.controls && revealed) armReveal();
  };

  const titles = (
    <div className="aq-pi-titles" data-testid="pi-titles">
      <div className="aq-pi-title" title={titleText} data-testid="pi-title">
        {titleText}
      </div>
      <div className="aq-pi-sub" title={subText} data-testid="pi-subtitle">
        {subText}
      </div>
    </div>
  );

  const status = (
    <div className="aq-pi-status" data-testid="pi-status" data-conn={connection} role="status">
      <span className="aq-pi-dot" aria-hidden="true" />
      <span>{connText}</span>
      {connected && fmtText && <span>{` · ${fmtText}`}</span>}
    </div>
  );

  const preset = presetOf(layout);

  return (
    <div
      className="aq-pi"
      data-testid="pi-shell"
      data-preset={preset}
      data-cover={layout.cover ? "on" : "off"}
      data-chrome={chromeVisible ? "on" : "off"}
    >
      <div className="aq-pi-main">
        {layout.cover && (
          <section className="aq-card aq-pi-cover-card" data-testid="pi-cover-card">
            <div className="aq-pi-cover" data-testid="pi-cover">
              {artSrc ? <img src={artSrc} alt="" /> : <Disc3 size={56} aria-hidden="true" />}
            </div>
            {layout.titles && titles}
          </section>
        )}

        <section
          className="aq-card aq-pi-machine-card"
          data-testid="pi-machine-card"
          aria-label={!layout.controls && !chromeVisible ? t("pi.tapToShow") : undefined}
          onPointerDown={onPointerDown}
          onPointerUp={onPointerUp}
          onPointerCancel={onPointerCancel}
        >
          {((!layout.cover && layout.titles) || chromeVisible || (!chromeVisible && layout.status)) && (
            <div className="aq-pi-head">
              {!layout.cover && layout.titles && titles}
              {chromeVisible && (
                <div className="aq-seg aq-pi-seg" role="group" aria-label={t("analog.machineGroup")}>
                  {PI_MACHINES.map((m) => (
                    <button
                      key={m}
                      type="button"
                      aria-pressed={layout.machine === m}
                      onClick={() => {
                        setMachine(m);
                        keepRevealed();
                      }}
                      data-testid={`pi-machine-${m}`}
                    >
                      {t(`pi.machine.${m}`)}
                    </button>
                  ))}
                </div>
              )}
              {!chromeVisible && layout.status && status}
            </div>
          )}
          <div className="aq-pi-stage" data-testid="pi-stage" data-machine={layout.machine}>
            {quiet ? (
              <QuietNotice place="stage" />
            ) : (
              <AnalogStage variant="pi" machine={layout.machine} showReadout={layout.dbfs} />
            )}
          </div>
        </section>
      </div>

      {chromeVisible && (
        <footer className="aq-card aq-pi-bar" data-testid="pi-bar" onPointerDownCapture={keepRevealed}>
          {!media.live && (
            <div className="aq-pi-seekrow">
              <span className="aq-pi-time" data-testid="pi-pos">
                {formatDuration(shownPos)}
              </span>
              <div className="aq-pi-seekwrap">
                <input
                  type="range"
                  className="aq-seek-range aq-pi-seek"
                  style={{ "--seek": Math.min(1, Math.max(0, shownPos / Math.max(1, media.duration))) } as CSSProperties}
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
                  data-testid="pi-seek"
                />
              </div>
              <span className="aq-pi-time" data-testid="pi-dur">
                {formatDuration(media.duration)}
              </span>
            </div>
          )}
          <div className="aq-pi-ctlrow">
            <div className="aq-pi-ctl-side">{layout.status && status}</div>
            <div className="aq-pi-transport">
              <ReasonButton
                className="aq-btn aq-pi-ctl"
                reason={!(hasMedia && media.can.previous) ? why.prev : null}
                onClick={() => mediaAction("previous")}
                aria-label={t("np.prev")}
                data-testid="pi-prev"
              >
                <SkipBack size={20} aria-hidden="true" />
              </ReasonButton>
              <ReasonButton
                className="aq-btn aq-btn-primary aq-player-play aq-pi-ctl aq-pi-play"
                reason={!canTogglePlay && !showResume ? why.play : null}
                onClick={() => {
                  if (showResume) queueJump(Math.max(0, queueIndex));
                  else togglePlay();
                }}
                aria-label={media.playing ? t("np.pause") : t("np.play")}
                data-testid="pi-play"
              >
                {media.playing ? <Pause size={24} aria-hidden="true" /> : <Play size={24} aria-hidden="true" />}
              </ReasonButton>
              <ReasonButton
                className="aq-btn aq-pi-ctl"
                reason={!(hasMedia && media.can.next) ? why.next : null}
                onClick={() => mediaAction("next")}
                aria-label={t("np.next")}
                data-testid="pi-next"
              >
                <SkipForward size={20} aria-hidden="true" />
              </ReasonButton>
              <ReasonButton
                className="aq-btn aq-pi-ctl"
                reason={!hasMedia ? why.stop : null}
                onClick={() => mediaAction("stop")}
                aria-label={t("np.stop")}
                data-testid="pi-stop"
              >
                <Square size={16} aria-hidden="true" />
              </ReasonButton>
            </div>
            <div className="aq-pi-ctl-side aq-pi-ctl-end">
              <button
                type="button"
                className="aq-btn aq-pi-ctl"
                onClick={() => setSettingsOpen(true)}
                aria-label={t("pi.settings")}
                aria-haspopup="dialog"
                data-testid="pi-settings-btn"
              >
                <Settings size={20} aria-hidden="true" />
              </button>
              <button
                type="button"
                className="aq-btn aq-pi-ctl aq-pi-desktop"
                onClick={() => setDisplayModePref("desktop")}
                aria-label={t("pi.desktopTitle")}
                data-testid="pi-desktop-btn"
              >
                <Monitor size={18} aria-hidden="true" />
                <span>{t("pi.desktop")}</span>
              </button>
            </div>
          </div>
        </footer>
      )}

      {settingsOpen && (
        <div className="aq-pi-sheet" role="dialog" aria-modal="true" aria-labelledby="pi-settings-title" data-testid="pi-settings">
          <div className="aq-card aq-pi-sheet-card">
            <div className="aq-pi-sheet-head">
              <h2 id="pi-settings-title" className="aq-pi-sheet-title">
                {t("pi.settings")}
              </h2>
              <button
                type="button"
                className="aq-btn aq-pi-ctl"
                onClick={() => {
                  setSettingsOpen(false);
                  if (!layout.controls) armReveal();
                }}
                aria-label={t("np.close")}
                data-testid="pi-settings-close"
                autoFocus
              >
                <X size={20} aria-hidden="true" />
              </button>
            </div>
            <div className="aq-pi-sheet-body">
              <PiLayoutSettings touch />
              <div className="aq-pi-settings-row">
                <span className="aq-pi-settings-label">{t("pref.gfx")}</span>
                <SegmentedControl<GfxMode>
                  ariaLabel={t("pref.gfx")}
                  className="aq-pi-preset-seg"
                  value={gfxMode}
                  onChange={setGfxMode}
                  options={[
                    { value: "full", label: t("pref.gfxFull"), testId: "pi-gfx-full" },
                    { value: "low", label: t("pref.gfxLow"), testId: "pi-gfx-low" },
                  ]}
                />
              </div>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
