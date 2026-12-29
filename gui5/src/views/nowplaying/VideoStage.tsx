import { ArrowRight, Maximize2 } from "lucide-react";
import { type CSSProperties, Fragment, type ReactNode, useCallback, useEffect, useLayoutEffect, useRef, useState } from "react";
import { useSignalPath } from "@/components/SignalPathCard";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useDspStore } from "@/store/dspStore";
import { codecName, hasCap, isStyledSub, loopFits, miniOn, stepLoop, tracksOf, useVideoStore, whenVideoReady } from "@/store/videoStore";
import { CodecGuide, guideFits } from "@/views/nowplaying/CodecGuide";
import { useActiveDspNames } from "@/views/nowplaying/DspCard";
import {
  CompareLine, CornerCards, DetailsCard, hasFeature, mediaPos, specParts, StepCard, subAtTop, subLook, subScale, SyncState, type T, VideoButtons, VideoPanel, type VideoPanelId, WaitPill,
} from "@/views/nowplaying/VideoPanels";
import { CrossoverStop } from "@/views/nowplaying/CrossoverStop";
import { VideoPackageNeed } from "@/views/nowplaying/VideoPackage";
import { StageFullscreen } from "@/views/sound/StageFullscreen";
import { MiniCard, ScreenCard } from "@/views/nowplaying/VideoScreen";
import { nativeVideoCall, setKeepDisplayAwake } from "@/ws/nativeBridge";
import type { VideoStateMessage } from "@/ws/protocol";
import "@/styles/views/video.css";
import { type KeyAction, keyActionOf } from "@/store/keysStore";

/** A képen lévő vezérlők ennyi mozdulatlanság után tűnnek el (lejátszás közben). */
export const VIDEO_IDLE_MS = 3000;
const RADIUS = 16;
/** Ennyi képpontot foglalnak el alul a vezérlők: [semmi, gombsor, gombsor és léptető]; ugyanez a video.css-ben */
const LIFT = { window: [0, 60, 112], full: [0, 128, 180] } as const;
type Raise = 0 | 1 | 2;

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

function Subtitle({ raise, full, beside }: { raise: Raise; full: boolean; beside: boolean }) {
  const text = useVideoStore((s) => s.subtitle);
  const second = useVideoStore((s) => s.subtitle2);
  const engine = useVideoStore((s) => s.engine);
  const look = subLook(engine);
  const scale = useVideoStore((s) => subScale(s.engine));
  const top = useVideoStore((s) => subAtTop(s.engine));
  // a formázott és a képes feliratot a natív rész rajzolja: az is feljebb kerül, amíg a gombok látszanak
  const px = LIFT[full ? "full" : "window"][raise];
  useEffect(() => {
    void nativeVideoCall({ op: "lift", px });
  }, [px]);
  if (!text && !second) return null;
  // Az első feliratot az ablak rajzolja (formázott vagy képes): a második felülre kerül, hogy ne takarják egymást
  const alone = !text && isStyledSub(tracksOf(engine, "sub").find((x) => x.id === engine?.sid));
  return (
    <p
      className="aq-vid-sub"
      data-raised={raise}
      data-top={top || alone}
      data-beside={beside}
      data-font={look?.font}
      data-edge={look?.edge}
      data-back={look?.back}
      style={{ "--sub-scale": scale, ...(look && { "--sub-color": look.color }) } as CSSProperties}
      dir="auto"
      data-testid="video-subtitle"
    >
      {text}
      {second && <span className="aq-vid-sub2" dir="auto" data-testid="video-subtitle2">{second}</span>}
    </p>
  );
}

/** Nyomva tartva ismétlődő műveletek */
const HELD: ReadonlySet<KeyAction> = new Set<KeyAction>(["seekBack", "seekForward", "volumeUp", "volumeDown", "framePrev", "frameNext"]);

/**
 * A videó billentyűi ablakban és teljes képernyőn (átírhatók, keysStore): ugrás 5 mp-et, hangerő, felirat, némítás,
 * pillanatkép, szünetben képkockánkénti léptetés. Szövegmezőben, csúszkán, nyitott lapon és párbeszédben nem élnek.
 */
function useVideoKeys(on: boolean, onCompare: () => void, onRead: () => void) {
  useEffect(() => {
    if (!on) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.defaultPrevented) return;
      const el = e.target as HTMLElement | null;
      if (el?.closest?.('input, textarea, select, [contenteditable="true"], [role="slider"], [role="tab"], [data-stage-panel]')) return;
      if (document.querySelector('[role="dialog"]:not(.aq-vid-fs), [role="alertdialog"]')) return;
      const { engine, set } = useVideoStore.getState();
      const p = usePlayerStore.getState();
      const paused = engine?.status === "paused" && !useVideoStore.getState().compare;
      const act: Partial<Record<KeyAction, () => void>> = {
        seekBack: () => p.seekTo(mediaPos() - 5),
        seekForward: () => p.seekTo(mediaPos() + 5),
        volumeUp: p.volumeAvailable ? () => p.setVolumeLevel(p.volumeLevel + 0.05) : undefined,
        volumeDown: p.volumeAvailable ? () => p.setVolumeLevel(p.volumeLevel - 0.05) : undefined,
        subtitles: tracksOf(engine, "sub").length ? () => set("sid", (engine?.sid ?? 0) > 0 ? -1 : 0) : undefined,
        mute: p.volumeAvailable ? () => p.toggleMute() : undefined,
        snapshot: () => set("snapshot", true),
        framePrev: paused ? () => set("step", -1) : undefined,
        frameNext: paused ? () => set("step", 1) : undefined,
        sub2: hasFeature(engine, "sub2") ? () => useVideoStore.getState().toggleSub2() : undefined,
        read: hasFeature(engine, "substext") && (engine?.sid ?? 0) > 0 ? onRead : undefined,
        mark: hasCap("marks") && engine?.id ? () => useVideoStore.getState().addMark() : undefined,
        loop: loopFits(useDspStore.getState().caps, engine) ? stepLoop : undefined,
        night: hasFeature(engine, "night") ? () => set("night", engine?.prefs?.night !== true) : undefined,
        compare: hasFeature(engine, "compare") ? onCompare : undefined,
        mini: hasFeature(engine, "mini") ? () => set("mini", !miniOn(engine)) : undefined,
      };
      const action = keyActionOf(e, true);
      const f = action && act[action];
      if (!f || (e.repeat && !HELD.has(action))) return;
      e.preventDefault();
      f();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [on, onCompare, onRead]);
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
    case "network":
      return t("video.err.network");
    case "bad_url":
      return t("video.urlBad");
    case "no_player":
      return t("video.err.noPlayer");
    case "no_host":
    case "no_video":
      return t("video.err.noHost");
    case "measuring":
      return t("video.err.measuring");
    case "host_lost":
    case "read":
      return t("video.err.hostLost");
    default:
      return t("video.err.failed");
  }
}

/** A film adatai és alatta a jelút, egy kártyában; a dekódolás módja, a modulok és a szinkron a tényleges állapot. */
function InfoCard({ engine }: { engine: VideoStateMessage }) {
  const { t, masterBypass, sourceText, outputText } = useSignalPath();
  const night = engine.prefs?.night === true && engine.status !== "ended" && engine.status !== "error";   // a film végén kikapcsol
  const active = useActiveDspNames(t, night ? { limiter: engine.nightLimiter === true } : undefined);
  const parts = specParts(engine, t);
  const names = masterBypass ? [t("sig.dspOff")] : active;
  const steps = [sourceText, ...(names.length ? names : [t("sig.noActiveDsp")]), outputText];
  return (
    <Card as="div" className="aq-vid-info">
      <div className="aq-vid-film">
        <h2 title={engine.title} data-testid="np-title">{engine.title}</h2>
        {parts.length > 0 && (
          <span className="aq-vid-specs" data-testid="video-specs">
            <bdi>{parts.join(" · ")}</bdi>
            {" · "}
            <strong>{engine.hwdec ? t("video.hw") : t("video.sw")}</strong>
          </span>
        )}
      </div>
      <div className="aq-vid-path">
        <span className="aq-vid-steps" role="group" aria-label={t("sig.pathAria")} data-testid="video-path">
          {steps.map((x, i) => (
            <Fragment key={i}>
              {i > 0 && <ArrowRight size={12} className="rtl:rotate-180" aria-hidden="true" />}
              <span data-on={i > 0 && i <= names.length && !masterBypass}>{x}</span>
            </Fragment>
          ))}
        </span>
        <SyncState t={t} />
      </div>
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
  const [panel, setPanel] = useState<VideoPanelId | null>(null);
  const [details, setDetails] = useState(false);
  const token = engine.token;
  const mini = miniOn(engine);
  useEffect(() => setPanel(null), [token, fullscreen, mini]);   // másik film, másik keret: a nyitott lap az előzőé volt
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
  const outside = useVideoStore((s) => s.screen.id !== "");   // a kép másik kijelzőn megy
  const live = useVideoStore((s) => s.screen.live);
  const controls = ready && (outside || !playing || !idle || panel !== null);
  // az Előtte / Utána vonal alatt a kép áll, de nem léptethető
  const comparing = useVideoStore((s) => s.compare !== null);
  const stepping = engine.status === "paused" && !comparing;
  const closeFullscreen = useCallback(() => setFullscreen(false), [setFullscreen]);

  // Teljes képernyő (szövegmezőben és nyitott párbeszédben nem)
  useEffect(() => {
    if (!ready || fullscreen) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.defaultPrevented || keyActionOf(e, true) !== "fullscreen") return;
      if (document.querySelector('[role="dialog"], [role="alertdialog"]')) return;
      e.preventDefault();
      setFullscreen(true);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [ready, fullscreen, setFullscreen]);

  // a vonal a „Kép finomítása” laphoz tartozik: a billentyű a lapot is nyitja
  const toggleCompare = useCallback(() => {
    const v = useVideoStore.getState();
    if (v.compare) v.stopCompare();
    else if (!v.screen.id && !miniOn(v.engine)) { setPanel("fine"); v.startCompare(); }
  }, []);
  const toggleRead = useCallback(() => setPanel((p) => (p === "read" ? null : "read")), []);
  useVideoKeys(ready, toggleCompare, toggleRead);
  // a lejátszósáv ebben a nézetben különálló, kerek kártya (video.css)
  useEffect(() => {
    document.documentElement.setAttribute("data-video-view", "");
    return () => document.documentElement.removeAttribute("data-video-view");
  }, []);

  // másik kijelzőn a film nem az ablak teljes képernyője, de az a kijelző sem sötétülhet el
  useEffect(() => {
    if (!ready || !outside) return;
    setKeepDisplayAwake(playing);
    return () => setKeepDisplayAwake(false);
  }, [ready, outside, playing]);

  const justStopped = useVideoStore((s) => s.stoppedToken !== 0 && s.stoppedToken === s.engine?.token);
  const failed = engine.status === "error" || (engine.status === "idle" && Boolean(engine.error));
  const codecGuide = useVideoStore((s) => s.codecGuide);
  const [guideFor, setGuideFor] = useState(0);   // annak a megnyitásnak a jele, amelyiknél a kodeklapot kinyitották
  const fillable = failed && guideFits(codecGuide, engine.error, engine.codec);

  return (
    <div className="aq-np aq-vid" data-testid="now-playing-stage">
      <section
        className="aq-vid-card"
        aria-label={t("video.picture")}
        data-idle={ready && !controls}
        onPointerMove={wake}
        onPointerLeave={() => panel === null && setIdle(true)}
        onFocusCapture={wake}
        onDoubleClick={(e) => {
          if (ready && !outside && !mini && !(e.target as HTMLElement).closest(NOT_PICTURE)) setFullscreen(true);
        }}
        data-testid="video-card"
      >
        {ready && outside ? (
          <div className="aq-vid-outside">
            <ScreenCard>{live && <VideoSurface radius={12} />}</ScreenCard>
            {details && <DetailsCard t={t} onClose={() => setDetails(false)} />}
            <CornerCards t={t} />
            <VideoPanel t={t} panel={panel} setPanel={setPanel} onDetails={() => setDetails(true)} />
            <div className="aq-vid-controls" data-testid="video-controls">
              <VideoButtons t={t} panel={panel} setPanel={setPanel} />
            </div>
          </div>
        ) : ready && mini ? (
          <MiniCard engine={engine} t={t}><CornerCards t={t} /></MiniCard>
        ) : ready && !fullscreen ? (
          <VideoSurface radius={RADIUS}>
            <CompareLine t={t} />
            <Subtitle raise={controls ? (stepping ? 2 : 1) : 0} full={false} beside={panel !== null} />
            {details && <DetailsCard t={t} onClose={() => setDetails(false)} />}
            <CornerCards t={t} />
            <WaitPill t={t} />
            {stepping && <StepCard t={t} />}
            <VideoPanel t={t} panel={panel} setPanel={setPanel} onDetails={() => setDetails(true)} />
            <div className="aq-vid-controls" data-hidden={!controls} data-testid="video-controls">
              <VideoButtons t={t} panel={panel} setPanel={setPanel} />
              <span className="aq-vid-sep" aria-hidden="true" />
              <button
                type="button"
                className="aq-vid-btn"
                aria-label={t("analog.fullscreen.enter")}
                title={t("analog.fullscreen.enter")}
                onClick={() => { setPanel(null); setFullscreen(true); }}
                data-testid="btn-video-fullscreen"
              >
                <Maximize2 size={15} aria-hidden="true" />
                <span>{t("analog.fullscreen.enter")}</span>
              </button>
            </div>
          </VideoSurface>
        ) : (
          <div className="aq-vid-message" role="status" data-testid="video-message">
            {fillable && guideFor === (engine.token || -1) ? (
              <CodecGuide codec={codecName(engine.codec)} t={t} onBack={() => setGuideFor(0)} />
            ) : failed ? (
              <>
                {engine.error === "no_player" ? (
                  <VideoPackageNeed
                    fallback={videoErrorText("no_player", undefined, t)}
                    resume={queueIndex >= 0 ? () => whenVideoReady(() => queueJump(queueIndex)) : undefined}
                  />
                ) : engine.error === "crossover" ? (
                  <CrossoverStop t={t} stopped={engine.status === "idle"} />
                ) : (
                  <p>{videoErrorText(engine.error ?? "", engine.codec, t)}</p>
                )}
                {fillable && (
                  <button type="button" className="aq-btn aq-btn-primary" onClick={() => setGuideFor(engine.token || -1)} data-testid="btn-codec-guide">
                    {t("video.fed.help", { codec: codecName(engine.codec) })}
                  </button>
                )}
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
                {!justStopped && <p>{t("video.elsewhere")}</p>}
              </>
            )}
          </div>
        )}
      </section>
      {engine.title && <InfoCard engine={engine} />}
      {ready && fullscreen && !mini && (
        <VideoFullscreen t={t} panel={panel} setPanel={setPanel} title={engine.title ?? ""} stepping={stepping} details={details} setDetails={setDetails} onClose={closeFullscreen} />
      )}
    </div>
  );
}

/** Dupla kattintás itt nem a képnek szól */
const NOT_PICTURE = "button, [data-stage-panel], .aq-vid-details, .aq-vid-controls, .aq-vid-step, .aq-vid-compare";

/** Teljes képernyőn: a közös keret (vezérlősáv, Esc / F11 / Kilépés, elhalványulás), mögötte csak a kép. */
function VideoFullscreen({ t, panel, setPanel, title, stepping, details, setDetails, onClose }: {
  t: T; panel: VideoPanelId | null; setPanel: (p: VideoPanelId | null) => void; title: string; stepping: boolean; details: boolean; setDetails: (v: boolean) => void; onClose: () => void;
}) {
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
      hold={panel !== null}
      barExtra={<VideoButtons t={t} panel={panel} setPanel={setPanel} />}
    >
      {({ exit }) => (
        <div
          ref={ref}
          className="aq-vid-fs-stage"
          onDoubleClick={(e) => {
            if (!(e.target as HTMLElement).closest(NOT_PICTURE)) exit();
          }}
        >
          <VideoSurface radius={0}>
            <div className="aq-vid-fs-title" data-hidden={!raised} data-testid="video-fs-title"><bdi>{title}</bdi></div>
            <CompareLine t={t} />
            <Subtitle raise={raised ? (stepping ? 2 : 1) : 0} full beside={panel !== null} />
            {details && <DetailsCard t={t} onClose={() => setDetails(false)} />}
            <CornerCards t={t} />
            <WaitPill t={t} />
            {stepping && raised && <StepCard t={t} />}
            <VideoPanel t={t} panel={panel} setPanel={setPanel} onDetails={() => setDetails(true)} />
          </VideoSurface>
        </div>
      )}
    </StageFullscreen>
  );
}
