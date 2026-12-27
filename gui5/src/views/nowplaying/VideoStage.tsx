import { Captions, Check, Maximize2 } from "lucide-react";
import { type ReactNode, useCallback, useEffect, useLayoutEffect, useRef, useState } from "react";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { codecName, subtitleTracks, useVideoStore } from "@/store/videoStore";
import { DspCard } from "@/views/nowplaying/DspCard";
import { StageFullscreen } from "@/views/sound/StageFullscreen";
import { nativeVideoCall } from "@/ws/nativeBridge";
import type { VideoStateMessage, VideoTrack } from "@/ws/protocol";
import "@/styles/views/video.css";

/** A képen lévő vezérlők ennyi mozdulatlanság után tűnnek el (lejátszás közben). */
export const VIDEO_IDLE_MS = 3000;
const RADIUS = 16;

type T = (key: string, vars?: Record<string, string | number>) => string;

/**
 * A kép helye. A natív ablak a webes felület ALATT rajzol; itt a felület háttere kap egy lekerekített lyukat (`--aq-hole`,
 * video.css), és a natív rész megtudja, hová rajzoljon. Egyszerre egy ilyen lehet a lapon.
 */
function VideoSurface({ radius, children }: { radius: number; children?: ReactNode }) {
  const ref = useRef<HTMLDivElement | null>(null);
  useLayoutEffect(() => {
    const root = document.documentElement;
    let last = "";
    const measure = () => {
      const el = ref.current;
      if (!el) return;
      const b = el.getBoundingClientRect();
      const x = Math.round(b.left), y = Math.round(b.top), w = Math.round(b.width), h = Math.round(b.height);
      const key = `${x} ${y} ${w} ${h} ${window.innerWidth} ${window.innerHeight}`;
      if (key === last || w <= 0 || h <= 0) return;
      last = key;
      const r = Math.min(radius, w / 2, h / 2);
      const arc = (dx: number, dy: number) => `a${r} ${r} 0 0 1 ${dx} ${dy}`;
      const hole =
        `M${x + r} ${y}h${w - 2 * r}${arc(r, r)}v${h - 2 * r}${arc(-r, r)}h${-(w - 2 * r)}${arc(-r, -r)}v${-(h - 2 * r)}${arc(r, -r)}z`;
      root.style.setProperty("--aq-hole", `path(evenodd, "M0 0h${window.innerWidth}v${window.innerHeight}h${-window.innerWidth}z${hole}")`);
      void nativeVideoCall({ op: "rect", x, y, w, h, shown: true });
    };
    root.setAttribute("data-video", radius > 0 ? "window" : "full");
    measure();
    const ro = typeof ResizeObserver !== "undefined" ? new ResizeObserver(measure) : null;
    if (ref.current) ro?.observe(ref.current);
    ro?.observe(root);
    window.addEventListener("resize", measure);
    document.addEventListener("scroll", measure, true);
    // a szomszéd kártyák (pl. a DSP-sáv) nyitása a kép helyét méretváltozás nélkül is elmozdíthatja
    const timer = window.setInterval(measure, 250);
    return () => {
      ro?.disconnect();
      window.removeEventListener("resize", measure);
      document.removeEventListener("scroll", measure, true);
      window.clearInterval(timer);
      root.removeAttribute("data-video");
      root.style.removeProperty("--aq-hole");
      void nativeVideoCall({ op: "rect", x: 0, y: 0, w: 0, h: 0, shown: false });
    };
  }, [radius]);
  return (
    <div ref={ref} className="aq-vid-surface" data-testid="video-surface">
      {children}
    </div>
  );
}

function Subtitle({ raised }: { raised: boolean }) {
  const text = useVideoStore((s) => s.subtitle);
  // a formázott és a képes feliratot a natív rész rajzolja: az is feljebb kerül, amíg a gombok látszanak
  useEffect(() => {
    void nativeVideoCall({ op: "lift", on: raised });
  }, [raised]);
  if (!text) return null;
  return (
    <p className="aq-vid-sub" data-raised={raised} dir="auto" data-testid="video-subtitle">
      {text}
    </p>
  );
}

export function trackLabel(track: VideoTrack, index: number, lang: string, t: T): string {
  let name = "";
  if (track.lang && track.lang !== "und") {
    try {
      name = new Intl.DisplayNames([lang], { type: "language" }).of(track.lang) ?? "";
    } catch {
      name = track.lang;
    }
  }
  if (name) name = name.charAt(0).toLocaleUpperCase(lang) + name.slice(1);
  if (track.title) name = name ? `${name} (${track.title})` : track.title;
  return name || t("video.track", { n: index + 1 });
}

function SubtitleButton({ t, open, setOpen }: { t: T; open: boolean; setOpen: (v: boolean) => void }) {
  const lang = useAppStore((s) => s.lang);
  const engine = useVideoStore((s) => s.engine);
  const choose = useVideoStore((s) => s.setSubtitleTrack);
  const tracks = subtitleTracks(engine);
  const current = engine?.sid ?? 0;
  const boxRef = useRef<HTMLDivElement | null>(null);
  const btnRef = useRef<HTMLButtonElement | null>(null);

  useEffect(() => {
    if (!open) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== "Escape") return;
      e.preventDefault();
      e.stopImmediatePropagation();   // ne a teljes képernyő záródjon be
      setOpen(false);
      btnRef.current?.focus();
    };
    const onDown = (e: PointerEvent) => {
      if (!boxRef.current?.contains(e.target as Node)) setOpen(false);
    };
    window.addEventListener("keydown", onKey, true);
    document.addEventListener("pointerdown", onDown);
    return () => {
      window.removeEventListener("keydown", onKey, true);
      document.removeEventListener("pointerdown", onDown);
    };
  }, [open, setOpen]);

  const row = (id: number, label: string, selected: boolean) => (
    <button
      key={id}
      type="button"
      role="menuitemradio"
      aria-checked={selected}
      className="aq-vid-menu-row"
      onClick={() => choose(id)}
      data-testid={`video-sub-${id}`}
    >
      <span dir="auto">{label}</span>
      {selected && <Check size={14} aria-hidden="true" />}
    </button>
  );

  return (
    <div ref={boxRef} className="aq-vid-menu-anchor">
      <button
        ref={btnRef}
        type="button"
        className="aq-vid-btn"
        aria-haspopup="menu"
        aria-expanded={open}
        data-active={current > 0}
        disabled={tracks.length === 0}
        onClick={() => setOpen(!open)}
        data-testid="btn-video-subtitles"
      >
        <Captions size={15} aria-hidden="true" />
        <span>{t("video.subtitles")}</span>
      </button>
      {open && (
        <div className="aq-vid-menu" role="menu" aria-label={t("video.subtitles")} data-testid="video-sub-menu">
          {row(-1, t("video.subOff"), current <= 0)}
          {tracks.map((tr, i) => row(tr.id, trackLabel(tr, i, lang, t), tr.id === current))}
        </div>
      )}
    </div>
  );
}

export function videoErrorText(error: string, codec: string | undefined, t: T): string {
  switch (error) {
    case "not_found":
    case "file":
      return t("video.err.notFound");
    case "not_media":
    case "not_video":
      return t("video.err.notMedia");
    case "no_decoder":
      return t("video.err.noDecoder", { codec: codecName(codec) || "?" });
    case "no_player":
      return t("video.err.noPlayer");
    case "no_host":
    case "no_video":
      return t("video.err.noHost");
    case "host_lost":
      return t("video.err.hostLost");
    default:
      return t("video.err.failed");
  }
}

/** A film adatai egy sorban; a dekódolás módja a tényleges állapot. */
function InfoLine({ engine, t }: { engine: VideoStateMessage; t: T }) {
  const parts: string[] = [];
  if (engine.width && engine.height) parts.push(`${engine.width} × ${engine.height}`);
  if (engine.vcodec) parts.push(codecName(engine.vcodec));
  if (engine.hdr) parts.push("HDR");
  if (engine.fps) parts.push(t("video.fps", { n: String(Math.round(engine.fps * 100) / 100) }));
  return (
    <Card as="div" className="aq-vid-info">
      <h2 title={engine.title} data-testid="np-title">{engine.title}</h2>
      {parts.length > 0 && (
        <span className="aq-vid-specs" data-testid="video-specs">
          <bdi>{parts.join(" · ")}</bdi>
          {" · "}
          <strong>{engine.hwdec ? t("video.hw") : t("video.sw")}</strong>
        </span>
      )}
    </Card>
  );
}

/**
 * Videó a Most szól nézetben: a borító helyén a kép, alatta a film adatai és a megszokott jelút. A lejátszás, a tekerés és
 * a hangerő a közös lejátszósávban van; a képen csak a videó saját gombjai.
 */
export function VideoStage() {
  const lang = useAppStore((s) => s.lang);
  const t = useCallback<T>((key, vars) => translate(lang, key, vars), [lang]);
  const engine = useVideoStore((s) => s.engine)!;
  const here = useVideoStore((s) => s.hereToken !== 0 && s.hereToken === s.engine?.token);
  const fullscreen = useVideoStore((s) => s.fullscreen);
  const setFullscreen = useVideoStore((s) => s.setFullscreen);
  const canNext = usePlayerStore((s) => s.queueIndex >= 0 && s.queueIndex + 1 < s.queueCount);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const queueJump = usePlayerStore((s) => s.queueJump);

  const [idle, setIdle] = useState(false);
  const [menu, setMenu] = useState(false);
  const timer = useRef<ReturnType<typeof setTimeout> | null>(null);
  const playing = engine.playing === true;
  const wake = useCallback(() => {
    setIdle(false);
    if (timer.current) clearTimeout(timer.current);
    timer.current = setTimeout(() => setIdle(true), VIDEO_IDLE_MS);
  }, []);
  useEffect(() => {
    wake();
    return () => {
      if (timer.current) clearTimeout(timer.current);
    };
  }, [wake, playing]);

  const ready = here && ["playing", "paused", "ended"].includes(engine.status);
  const controls = ready && (!playing || !idle || menu);
  const closeFullscreen = useCallback(() => setFullscreen(false), [setFullscreen]);

  // F: teljes képernyő (szövegmezőben és nyitott párbeszédben nem)
  useEffect(() => {
    if (!ready || fullscreen) return;
    const onKey = (e: KeyboardEvent) => {
      const tag = (e.target as HTMLElement | null)?.tagName;
      if (e.key.toLowerCase() !== "f" || e.ctrlKey || e.altKey || e.metaKey || tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") return;
      if (document.querySelector('[role="dialog"], [role="alertdialog"]')) return;
      e.preventDefault();
      setFullscreen(true);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [ready, fullscreen, setFullscreen]);

  const failed = engine.status === "error" || (engine.status === "idle" && Boolean(engine.error));

  return (
    <div className="aq-np aq-vid" data-testid="now-playing-stage">
      <section
        className="aq-vid-card"
        aria-label={t("video.picture")}
        data-idle={ready && !controls}
        onPointerMove={wake}
        onPointerLeave={() => !menu && setIdle(true)}
        onFocusCapture={wake}
        onDoubleClick={(e) => {
          if (ready && !(e.target as HTMLElement).closest("button")) setFullscreen(true);
        }}
        data-testid="video-card"
      >
        {ready && !fullscreen ? (
          <VideoSurface radius={RADIUS}>
            <Subtitle raised={controls} />
            <div className="aq-vid-controls" data-hidden={!controls} data-testid="video-controls">
              <SubtitleButton t={t} open={menu} setOpen={setMenu} />
              <span className="aq-vid-sep" aria-hidden="true" />
              <button type="button" className="aq-vid-btn" onClick={() => setFullscreen(true)} data-testid="btn-video-fullscreen">
                <Maximize2 size={15} aria-hidden="true" />
                <span>{t("analog.fullscreen.enter")}</span>
              </button>
            </div>
          </VideoSurface>
        ) : (
          <div className="aq-vid-message" role="status" data-testid="video-message">
            {failed ? (
              <>
                <p>{videoErrorText(engine.error ?? "", engine.codec, t)}</p>
                {engine.status === "error" && canNext && (
                  <button type="button" className="aq-btn" onClick={() => queueJump(queueIndex + 1)} data-testid="btn-video-next">
                    {t("video.next")}
                  </button>
                )}
              </>
            ) : fullscreen ? null : here || engine.status === "opening" ? (
              <>
                <p className="aq-vid-loading-title">{engine.title}</p>
                <p>{t("np.loading")}</p>
              </>
            ) : (
              <>
                <p className="aq-vid-loading-title">{engine.title}</p>
                <p>{t("video.elsewhere")}</p>
              </>
            )}
          </div>
        )}
      </section>
      {engine.title && <InfoLine engine={engine} t={t} />}
      <Card as="div" className="aq-vid-path">
        <DspCard />
      </Card>
      {ready && fullscreen && <VideoFullscreen t={t} onClose={closeFullscreen} />}
    </div>
  );
}

/** Teljes képernyőn: a közös keret (vezérlősáv, Esc / F11 / Kilépés, elhalványulás), mögötte csak a kép. */
function VideoFullscreen({ t, onClose }: { t: T; onClose: () => void }) {
  const [menu, setMenu] = useState(false);
  const [raised, setRaised] = useState(true);
  const ref = useRef<HTMLDivElement | null>(null);
  // a keret a vezérlősáv eltűnését a párbeszéd data-idle jelzésével mutatja
  useEffect(() => {
    const dlg = ref.current?.closest('[role="dialog"]');
    if (!dlg) return;
    const read = () => setRaised(dlg.getAttribute("data-idle") !== "true");
    read();
    const mo = new MutationObserver(read);
    mo.observe(dlg, { attributes: true, attributeFilter: ["data-idle"] });
    return () => mo.disconnect();
  }, []);
  return (
    <StageFullscreen
      dialogLabel={t("video.dialogLabel")}
      dialogTestId="video-fullscreen"
      dialogClassName="aq-vid-fs"
      barTestIdPrefix="video-fs"
      exitBtnTestId="btn-video-fs-exit"
      t={t}
      onClose={onClose}
    >
      {({ exit }) => (
        <div
          ref={ref}
          className="aq-vid-fs-stage"
          onDoubleClick={(e) => {
            if (!(e.target as HTMLElement).closest("button")) exit();
          }}
        >
          <VideoSurface radius={0}>
            <Subtitle raised={raised || menu} />
            <div className="aq-vid-controls" data-hidden={!raised && !menu}>
              <SubtitleButton t={t} open={menu} setOpen={setMenu} />
            </div>
          </VideoSurface>
        </div>
      )}
    </StageFullscreen>
  );
}
