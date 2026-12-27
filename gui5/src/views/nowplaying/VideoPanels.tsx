import { AudioLines, Camera, Captions, Check, ChevronLeft, ChevronRight, Image, Info, List, Loader2, Minus, MoreHorizontal, Plus, RotateCcw, RotateCw, SlidersVertical, X } from "lucide-react";
import { type ComponentType, type ReactNode, useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { AV_TOGETHER_MS, channelsName, codecName, tracksOf, useVideoStore } from "@/store/videoStore";
import type { VideoStateMessage, VideoTrack } from "@/ws/protocol";

/** A videó saját gombjai és lapjai. Ablakban a képen, teljes képernyőn a közös sávban állnak; egyszerre egy lap van nyitva. */
export type VideoPanelId = "subs" | "audio" | "picture" | "chapters" | "dsp" | "more";
export type T = (key: string, vars?: Record<string, string | number>) => string;

/** A megnyitott film elején ennyi ideig látszik a „Folytatás innen” kártya. */
export const RESUME_CARD_MS = 6000;
const TOAST_MS = 6000;
const SPEEDS = [0.5, 0.75, 1, 1.25, 1.5, 2] as const;
const SUB_SIZES = [["s", 0.8], ["m", 1], ["l", 1.3]] as const;
export const SUB_TOP = 8;

const setting = (e: VideoStateMessage | null, key: string, fallback: number) => {
  const v = e?.settings?.[key];
  return typeof v === "number" ? v : fallback;
};
export const subScale = (e: VideoStateMessage | null) => setting(e, "subScale", 1);
export const subAtTop = (e: VideoStateMessage | null) => setting(e, "subPos", 100) < 50;

function local(n: number, lang: string, digits: number): string {
  return n.toLocaleString(lang, { minimumFractionDigits: digits, maximumFractionDigits: digits });
}
const signed = (n: number, lang: string, digits: number) => (n > 0 ? "+" : n < 0 ? "−" : "") + local(Math.abs(n), lang, digits);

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

/** A lánc A/B váltója film közben: ugyanaz a művelet, mint a Hangzás nézetben (ListenSwitch). */
function useListen() {
  const eq = useDspStore((s) => s.modules.eq);
  const conv = useDspStore((s) => s.modules.convolver);
  const abEq = useDspStore((s) => s.ab.eq);
  const abConv = useDspStore((s) => s.ab.conv);
  const compare = useDspStore((s) => s.setModuleCompare);
  const active = eq || conv;
  return {
    active,
    original: active && (!eq || abEq) && (!conv || abConv),
    choose: (original: boolean) => {
      if (eq) compare("eq", original);
      if (conv) compare("conv", original);
    },
  };
}

interface PanelProps {
  t: T;
  panel: VideoPanelId | null;
  setPanel: (p: VideoPanelId | null) => void;
}

export function VideoButtons({ t, panel, setPanel }: PanelProps) {
  const engine = useVideoStore((s) => s.engine);
  const listen = useListen();
  const masterBypass = useAppStore((s) => s.masterBypass);
  const btn = (id: VideoPanelId, label: string, Icon: ComponentType<{ size?: number }>, on = false, disabled = false) => (
    <button
      type="button"
      className="aq-vid-btn"
      aria-haspopup="true"
      aria-expanded={panel === id}
      aria-label={label}
      title={label}
      data-active={on || panel === id}
      disabled={disabled}
      onClick={() => setPanel(panel === id ? null : id)}
      data-testid={`btn-video-${id}`}
    >
      <Icon size={15} aria-hidden="true" />
      <span>{label}</span>
    </button>
  );
  return (
    <div className="aq-vid-btns" data-vid-buttons="">
      {btn("subs", t("video.subtitles"), Captions, (engine?.sid ?? 0) > 0)}
      {btn("audio", t("video.audio"), AudioLines, false, tracksOf(engine, "audio").length === 0)}
      {btn("picture", t("video.pic"), Image)}
      {btn("chapters", t("video.chapters"), List, false, !engine?.chapters?.length)}
      {btn("dsp", t("sig.dsp"), SlidersVertical, listen.active && !listen.original && !masterBypass)}
      {btn("more", t("video.more"), MoreHorizontal)}
    </div>
  );
}

function Row({ selected, onClick, children, testId }: { selected: boolean; onClick: () => void; children: ReactNode; testId: string }) {
  return (
    <button type="button" role="radio" aria-checked={selected} className="aq-vid-row" onClick={onClick} data-testid={testId}>
      {children}
      {selected && <Check size={14} aria-hidden="true" />}
    </button>
  );
}

function Seg<V extends string | number>({ label, value, options, onChange, testId, cols }: {
  label: string; value: V | null; options: ReadonlyArray<readonly [V, string]>; onChange: (v: V) => void; testId: string; cols?: number;
}) {
  return (
    <div className="aq-vid-seg" role="radiogroup" aria-label={label} style={cols ? { display: "grid", gridTemplateColumns: `repeat(${cols}, 1fr)` } : undefined}>
      {options.map(([v, text]) => (
        <button key={v} type="button" role="radio" aria-checked={v === value} className="aq-vid-chip" onClick={() => onChange(v)} data-testid={`${testId}-${v}`}>
          {text}
        </button>
      ))}
    </div>
  );
}

function Stepper({ label, text, onStep, testId }: { label: string; text: string; onStep: (dir: -1 | 1) => void; testId: string }) {
  return (
    <div className="aq-vid-stepper" role="group" aria-label={label}>
      <button type="button" className="aq-vid-chip" aria-label={`${label}: −`} onClick={() => onStep(-1)} data-testid={`${testId}-minus`}>
        <Minus size={12} aria-hidden="true" />
      </button>
      <output data-testid={`${testId}-value`}>{text}</output>
      <button type="button" className="aq-vid-chip" aria-label={`${label}: +`} onClick={() => onStep(1)} data-testid={`${testId}-plus`}>
        <Plus size={12} aria-hidden="true" />
      </button>
    </div>
  );
}

function SubsPanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const openFile = useVideoStore((s) => s.openSubtitleFile);
  const tracks = tracksOf(engine, "sub");
  const sid = engine.sid ?? 0;
  const size = SUB_SIZES.find(([, v]) => Math.abs(v - subScale(engine)) < 0.01)?.[0] ?? null;
  const delay = setting(engine, "subDelayMs", 0);
  return (
    <>
      <div role="radiogroup" aria-label={t("video.subtitles")} className="aq-vid-list">
        <Row selected={sid <= 0} onClick={() => set("sid", -1)} testId="video-sub--1">{t("video.subOff")}</Row>
        {tracks.map((tr, i) => (
          <Row key={tr.id} selected={tr.id === sid} onClick={() => set("sid", tr.id)} testId={`video-sub-${tr.id}`}>
            <span dir="auto">{trackLabel(tr, i, lang, t)}</span>
          </Row>
        ))}
      </div>
      <hr />
      <button type="button" className="aq-vid-chip aq-vid-wide" onClick={openFile} data-testid="btn-video-subfile">{t("video.subFile")}</button>
      <hr />
      <div className="aq-vid-line">
        <span>{t("video.subSize")}</span>
        <Seg label={t("video.subSize")} value={size} testId="video-subsize" onChange={(v) => set("subScale", SUB_SIZES.find(([k]) => k === v)![1])}
          options={SUB_SIZES.map(([k]) => [k, t(`video.size.${k}`)] as const)} />
      </div>
      <div className="aq-vid-line">
        <span>{t("video.subPos")}</span>
        <Seg label={t("video.subPos")} value={subAtTop(engine) ? "top" : "bottom"} testId="video-subpos" onChange={(v) => set("subPos", v === "top" ? SUB_TOP : 100)}
          options={[["bottom", t("video.pos.bottom")], ["top", t("video.pos.top")]]} />
      </div>
      <div className="aq-vid-line">
        <span>{t("video.subDelay")}</span>
        <Stepper label={t("video.subDelay")} text={t("video.sec", { n: signed(delay / 1000, lang, 1) })} testId="video-subdelay" onStep={(d) => set("subDelayMs", delay + d * 100)} />
      </div>
    </>
  );
}

function AudioPanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const tracks = tracksOf(engine, "audio");
  const now = tracks.find((x) => x.id === engine.aid);
  const delay = setting(engine, "audioDelayMs", 0);
  return (
    <>
      <div role="radiogroup" aria-label={t("video.audio")} className="aq-vid-list">
        {tracks.map((tr, i) => (
          <Row key={tr.id} selected={tr.id === engine.aid} onClick={() => set("aid", tr.id)} testId={`video-audio-${tr.id}`}>
            <span dir="auto">{`${trackLabel(tr, i, lang, t)} ${channelsName(tr.channels)}`.trim()}</span>
          </Row>
        ))}
      </div>
      {(now?.channels ?? 0) > 2 && <p className="aq-vid-hint" data-testid="video-downmix">{t("video.downmix")}</p>}
      <hr />
      <div className="aq-vid-line">
        <strong>{t("video.audioDelay")}</strong>
        <button type="button" className="aq-vid-chip" disabled={delay === 0} onClick={() => set("audioDelayMs", 0)} data-testid="video-audiodelay-reset">{t("way.reset")}</button>
      </div>
      <Stepper label={t("video.audioDelay")} text={t("video.sec", { n: signed(delay / 1000, lang, 2) })} testId="video-audiodelay" onStep={(d) => set("audioDelayMs", delay + d * 50)} />
      <p className="aq-vid-hint">{t("video.audioDelayHint")}</p>
    </>
  );
}

function PicturePanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const aspect = typeof engine.settings?.aspect === "string" ? engine.settings.aspect : "original";
  const rotate = setting(engine, "rotate", 0);
  const mirror = engine.settings?.mirror === true;
  return (
    <>
      <span className="aq-vid-k">{t("video.aspect")}</span>
      <Seg cols={3} label={t("video.aspect")} value={aspect} testId="video-aspect" onChange={(v) => set("aspect", v)}
        options={(["original", "fill", "stretch"] as const).map((k) => [k as string, t(`video.aspect.${k}`)] as const)} />
      <span className="aq-vid-k">{t("vis.speed")}</span>
      <Seg cols={3} label={t("vis.speed")} value={setting(engine, "speed", 1)} testId="video-speed" onChange={(v) => set("speed", v)}
        options={SPEEDS.map((v) => [v as number, `${v.toLocaleString(lang)}×`] as const)} />
      <hr />
      <div className="aq-vid-line">
        <span className="aq-vid-k">{t("video.rotate")}</span>
        <button type="button" className="aq-vid-chip" disabled={rotate === 0 && !mirror} onClick={() => { set("rotate", 0); set("mirror", false); }} data-testid="video-rotate-reset">
          {t("way.reset")}
        </button>
      </div>
      <div className="aq-vid-seg" style={{ display: "grid", gridTemplateColumns: "repeat(3, 1fr)" }}>
        <button type="button" className="aq-vid-chip" onClick={() => set("rotate", (rotate + 270) % 360)} data-testid="video-rotate-left"><RotateCcw size={13} aria-hidden="true" />{t("dock.left")}</button>
        <button type="button" className="aq-vid-chip" onClick={() => set("rotate", (rotate + 90) % 360)} data-testid="video-rotate-right"><RotateCw size={13} aria-hidden="true" />{t("dock.right")}</button>
        <button type="button" className="aq-vid-chip" aria-pressed={mirror} onClick={() => set("mirror", !mirror)} data-testid="video-mirror">{t("video.mirror")}</button>
      </div>
    </>
  );
}

function ChaptersPanel({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const pos = useMediaPos();
  const list = engine.chapters ?? [];
  const now = list.reduce((k, c, i) => (c.t <= pos + 0.25 ? i : k), 0);
  return (
    <div className="aq-vid-list" role="radiogroup" aria-label={t("video.chapters")}>
      {list.map((c, i) => (
        <Row key={i} selected={i === now} onClick={() => set("chapter", i)} testId={`video-chapter-${i}`}>
          <span className="aq-vid-time">{formatDuration(c.t)}</span>
          <span className="aq-vid-grow" dir="auto">{c.title || t("video.chapterN", { n: i + 1 })}</span>
        </Row>
      ))}
    </div>
  );
}

function DspPanel({ t }: { t: T }) {
  const listen = useListen();
  const profile = useDspStore((s) => s.presetsDoc.active);
  return (
    <>
      {listen.active ? (
        <Seg cols={2} label={t("mt.abTitle")} value={listen.original ? "original" : "processed"} testId="btn-video-ab" onChange={(v) => listen.choose(v === "original")}
          options={[["original", t("ab.original")], ["processed", t("ab.processed")]]} />
      ) : (
        <p className="aq-vid-hint">{t("ab.needAny")}</p>
      )}
      {profile && (
        <div className="aq-vid-line">
          <span>{t("st.profile")}</span>
          <strong data-testid="video-profile">{profile}</strong>
        </div>
      )}
    </>
  );
}

/** Egy lap a kép jobb oldalán, a gombok fölött. Esc és mellé kattintás zárja; a felirat balra tér ki előle. */
export function VideoPanel({ t, panel, setPanel, onDetails }: PanelProps & { onDetails: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const engine = useVideoStore((s) => s.engine);
  const set = useVideoStore((s) => s.set);
  const ref = useRef<HTMLDivElement | null>(null);

  useEffect(() => {
    if (!panel) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== "Escape") return;
      e.preventDefault();
      e.stopImmediatePropagation();   // ne a teljes képernyő záródjon be
      setPanel(null);
      document.querySelector<HTMLElement>(`[data-testid="btn-video-${panel}"]`)?.focus();
    };
    const onDown = (e: PointerEvent) => {
      const el = e.target as HTMLElement;
      if (!ref.current?.contains(el) && !el.closest?.("[data-vid-buttons]")) setPanel(null);
    };
    window.addEventListener("keydown", onKey, true);
    document.addEventListener("pointerdown", onDown);
    return () => {
      window.removeEventListener("keydown", onKey, true);
      document.removeEventListener("pointerdown", onDown);
    };
  }, [panel, setPanel]);

  if (!panel || !engine) return null;
  const title = { subs: "video.subtitles", audio: "video.audio", picture: "video.pic", chapters: "video.chapters", dsp: "sig.dsp", more: "video.more" }[panel];
  return (
    <div ref={ref} className="aq-vid-panel" role="group" aria-label={t(title)} data-stage-panel="" data-testid={`video-panel-${panel}`}>
      <span className="aq-vid-k aq-vid-title">{t(title)}</span>
      {panel === "subs" && <SubsPanel t={t} lang={lang} engine={engine} />}
      {panel === "audio" && <AudioPanel t={t} lang={lang} engine={engine} />}
      {panel === "picture" && <PicturePanel t={t} lang={lang} engine={engine} />}
      {panel === "chapters" && <ChaptersPanel t={t} engine={engine} />}
      {panel === "dsp" && <DspPanel t={t} />}
      {panel === "more" && (
        <div className="aq-vid-list">
          <button type="button" className="aq-vid-row" onClick={() => { set("snapshot", true); setPanel(null); }} data-testid="btn-video-snapshot">
            <Camera size={14} aria-hidden="true" /><span className="aq-vid-grow">{t("video.snapshot")}</span><kbd>S</kbd>
          </button>
          <button type="button" className="aq-vid-row" onClick={() => { onDetails(); setPanel(null); }} data-testid="btn-video-details">
            <Info size={14} aria-hidden="true" /><span className="aq-vid-grow">{t("meas.details")}</span>
          </button>
        </div>
      )}
    </div>
  );
}

/** A film helye most (s), a lejátszósávéval azonos becsléssel; a motor állapotüzenetei között nem frissül. */
export function mediaPos(): number {
  const m = usePlayerStore.getState().media;
  return m.playing ? m.position + Math.max(0, Date.now() - m.positionAtMs) / 1000 : m.position;
}
function useMediaPos(): number {
  usePlayerStore((s) => s.media.position);
  return mediaPos();
}

function fileSize(bytes: number, lang: string): string {
  if (bytes <= 0) return "";
  return bytes >= 1e9 ? `${local(bytes / 1e9, lang, 1)} GB` : `${local(bytes / 1e6, lang, 0)} MB`;
}

/** „Kép és hang együtt”, vagy a mért eltérés; mérés nélkül semmi. */
export function SyncState({ t }: { t: T }) {
  const ms = useVideoStore((s) => s.live.avsyncMs);
  if (ms === null) return null;
  const together = Math.abs(ms) < AV_TOGETHER_MS;
  return (
    <span className="aq-vid-sync" data-together={together} data-testid="video-sync">
      {together && <Check size={13} aria-hidden="true" />}
      {together ? t("video.sync") : t("video.syncOff", { ms: Math.round(Math.abs(ms)) })}
    </span>
  );
}

export function specParts(engine: VideoStateMessage, t: T): string[] {
  const parts: string[] = [];
  if (engine.width && engine.height) parts.push(`${engine.width} × ${engine.height}`);
  if (engine.vcodec) parts.push(codecName(engine.vcodec));
  if (engine.hdr) parts.push("HDR");
  if (engine.fps) parts.push(t("video.fps", { n: String(Math.round(engine.fps * 100) / 100) }));
  return parts;
}

/** Részletek a kép bal felső sarkában; lejátszás közben is nyitva maradhat. */
export function DetailsCard({ t, onClose }: { t: T; onClose: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const engine = useVideoStore((s) => s.engine);
  const live = useVideoStore((s) => s.live);
  const file = useVideoStore((s) => s.file);
  const dspMs = useSystemStore((s) => s.lastStatus?.path?.dspMs);
  const rate = useSystemStore((s) => s.lastStatus?.sr);
  if (!engine) return null;
  const audio = tracksOf(engine, "audio").find((x) => x.id === engine.aid);
  const ch = audio?.channels ?? 0;
  const together = live.avsyncMs !== null && Math.abs(live.avsyncMs) < AV_TOGETHER_MS;
  const slow = live.dropped >= 24;
  const rows: Array<[string, string, boolean?]> = [
    [t("video.d.file"), [file.container.split(",")[0]!.toUpperCase(), fileSize(file.bytes, lang)].filter(Boolean).join(" · ")],
    [t("video.pic"), specParts(engine, t).join(" · ")],
    [t("video.d.decoding"), engine.hwdec ? t("video.hw") : t("video.sw")],
    [t("video.d.sound"), audio ? `${codecName(audio.codec)} ${channelsName(ch)}${ch > 2 ? ` → ${t("video.d.stereo")}` : ""}${rate ? ` · ${local(rate / 1000, lang, rate % 1000 ? 1 : 0)} kHz` : ""}` : ""],
    [t("video.d.dspDelay"), typeof dspMs === "number" ? (together ? t("video.d.compensated", { ms: Math.round(dspMs) }) : `${Math.round(dspMs)} ms`) : ""],
    [t("video.d.avOffset"), live.avsyncMs === null ? "" : `${Math.round(live.avsyncMs)} ms`],
    [t("video.d.dropped"), String(live.dropped), slow],
  ];
  return (
    <section className="aq-vid-details" aria-label={t("meas.details")} data-testid="video-details">
      <header>
        <strong>{t("meas.details")}</strong>
        <button type="button" className="aq-vid-x" aria-label={t("common.close")} title={t("common.close")} onClick={onClose} data-testid="btn-video-details-close">
          <X size={14} aria-hidden="true" />
        </button>
      </header>
      <dl>
        {rows.filter(([, v]) => v).map(([k, v, warn]) => (
          <div key={k}>
            <dt>{k}</dt>
            <dd data-warn={warn || undefined}><bdi>{v}</bdi></dd>
          </div>
        ))}
      </dl>
      {slow && <p className="aq-vid-hint" data-warn="true">{t("video.d.slow")}</p>}
    </section>
  );
}

/** Ha a kép fél másodpercnél tovább áll: a hosszú hanglánc még telik, vagy az adat késik. Így nem tűnik lefagyásnak. */
export function WaitPill({ t }: { t: T }) {
  const wait = useVideoStore((s) => s.live.wait);
  return (
    <div className="aq-vid-wait" role="status">
      {wait && (
        <span className="aq-vid-note" data-testid="video-wait">
          <Loader2 size={15} aria-hidden="true" />
          {t(wait === "audio" ? "video.preparingSound" : "np.loading")}
        </span>
      )}
    </div>
  );
}

/** Képkockánkénti léptetés: csak szünetben. */
export function StepCard({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const frame = useVideoStore((s) => s.live.frame);
  const set = useVideoStore((s) => s.set);
  return (
    <div className="aq-vid-step" role="group" aria-label={t("video.frameStep")} data-testid="video-step">
      <button type="button" className="aq-vid-btn" aria-label={t("video.framePrev")} title={`${t("video.framePrev")} ( , )`} onClick={() => set("step", -1)} data-testid="btn-video-step-prev">
        <ChevronLeft size={14} aria-hidden="true" /><b>{t("video.frameStep")}</b>
      </button>
      <output className="aq-vid-time" data-testid="video-frame">{t("video.frameN", { n: frame.toLocaleString(lang) })}</output>
      <button type="button" className="aq-vid-btn" aria-label={t("video.frameNext")} title={`${t("video.frameNext")} ( . )`} onClick={() => set("step", 1)} data-testid="btn-video-step-next">
        <b>{t("video.frameStep")}</b><ChevronRight size={14} aria-hidden="true" />
      </button>
    </div>
  );
}

/** A kép jobb felső sarka: „Folytatás innen” az első másodpercekben, és a rövid visszajelzések. */
export function CornerCards({ t }: { t: T }) {
  const token = useVideoStore((s) => s.hereToken);
  const resumedAt = useVideoStore((s) => (s.engine?.token === s.hereToken ? (s.engine?.resumedAt ?? 0) : 0));
  const toast = useVideoStore((s) => s.toast);
  const shot = useVideoStore((s) => s.shot);
  const copy = useVideoStore((s) => s.copySnapshot);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const [resumeDone, setResumeDone] = useState(resumeSeen === token);
  useEffect(() => {
    setResumeDone(resumeSeen === token);
    if (resumedAt <= 0 || resumeSeen === token) return;
    const id = setTimeout(() => { resumeSeen = token; setResumeDone(true); }, RESUME_CARD_MS);
    return () => clearTimeout(id);
  }, [token, resumedAt]);
  useEffect(() => {
    if (!toast) return;
    const id = setTimeout(() => useVideoStore.setState((s) => (s.toast?.id === toast.id ? { toast: null } : {})), TOAST_MS);
    return () => clearTimeout(id);
  }, [toast]);
  const text = toast && { pictures: "video.snapshotPictures", home: "video.snapshotHome", snapshotFailed: "video.snapshotFailed", subFileFailed: "video.subFileFailed" }[toast.kind];
  return (
    <div className="aq-vid-corner" role="status">
      {resumedAt > 0 && !resumeDone && (
        <div className="aq-vid-note" data-testid="video-resume">
          <span>{t("video.resumed", { time: formatDuration(resumedAt) })}</span>
          <button type="button" className="aq-vid-chip" onClick={() => { resumeSeen = token; setResumeDone(true); seekTo(0); }} data-testid="btn-video-from-start">{t("video.fromStart")}</button>
        </div>
      )}
      {text && (
        <div className="aq-vid-note" data-testid="video-toast">
          {shot.src && <img src={shot.src} alt="" />}
          <span>{shot.copied ? t("video.copied") : t(text)}</span>
          {shot.src && !shot.copied && (
            <button type="button" className="aq-vid-chip" onClick={copy} data-testid="btn-video-copy">{t("upd.copy")}</button>
          )}
        </div>
      )}
    </div>
  );
}
/** Melyik filmnél járt már le a „Folytatás innen” (az ablakból teljes képernyőre váltás ne indítsa újra). */
let resumeSeen = -1;
