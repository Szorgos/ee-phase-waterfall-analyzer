import { Dialog } from "@base-ui/react/dialog";
import { AudioLines, Bookmark, Camera, Captions, Check, ChevronDown, ChevronLeft, ChevronRight, ChevronUp, Image, Info, Keyboard, List, Loader2, Minus, MoreHorizontal, MoveHorizontal, Pencil, PictureInPicture2, Plus, Repeat, RotateCcw, RotateCw, Search, SlidersVertical, Trash2, X } from "lucide-react";
import { type ComponentType, type CSSProperties, type ReactNode, useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { AV_TOGETHER_MS, channelsName, codecName, filmPos, hasSound, isPictureSub, isStyledSub, loopFits, previewKey, sid2Of, stepLoop, tracksOf, useVideoStore, type VideoMark } from "@/store/videoStore";
import { requestSettingsTab } from "@/views/settings/settingsTabRequest";
import { CodecGuide, GUIDE_TITLE, soundFillable } from "@/views/nowplaying/CodecGuide";
import type { VideoStateMessage, VideoTrack } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";
import { keyLabel, useKeysStore } from "@/store/keysStore";

/** A videó saját gombjai és lapjai. Ablakban a képen, teljes képernyőn a közös sávban állnak; egyszerre egy lap van nyitva. */
export type VideoPanelId = "subs" | "audio" | "picture" | "chapters" | "dsp" | "more" | "align" | "fine" | "style" | "read";
/** Egy lappal beljebb: melyik gomb alá tartozik */
const PARENT: Partial<Record<VideoPanelId, VideoPanelId>> = { align: "subs", style: "subs", read: "subs", fine: "picture" };
const buttonOf = (p: VideoPanelId | null) => (p && PARENT[p]) ?? p;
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
  const marks = useDspStore((s) => s.caps.includes("marks"));
  const btn = (id: VideoPanelId, label: string, Icon: ComponentType<{ size?: number }>, on = false, disabled = false) => (
    <button
      type="button"
      className="aq-vid-btn"
      aria-haspopup="true"
      aria-expanded={buttonOf(panel) === id}
      aria-label={label}
      title={label}
      data-active={on || buttonOf(panel) === id}
      disabled={disabled}
      onClick={() => setPanel(buttonOf(panel) === id ? null : id)}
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
      {btn("chapters", t("video.chapters"), List, false, !engine?.chapters?.length && !(marks && engine?.id))}
      {btn("dsp", t("sig.dsp"), SlidersVertical, listen.active && !listen.original && !masterBypass)}
      {btn("more", t("video.more"), MoreHorizontal)}
    </div>
  );
}

function Row({ selected, disabled, onClick, children, testId }: { selected: boolean; disabled?: boolean; onClick: () => void; children: ReactNode; testId: string }) {
  return (
    <button type="button" role="radio" aria-checked={selected} disabled={disabled} className="aq-vid-row" onClick={onClick} data-testid={testId}>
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

/** A felirat kinézete: a kész stílusok és a saját részletei; hiányzó `prefs` (régi motor): null, minden a mai. */
export interface SubLook {
  style: string;
  font: string;
  color: string;
  edge: string;
  back: string;
}
const CUSTOM_DEFAULT = { subFont: "sans", subColor: "#FFFFFF", subOutline: "none", subBox: "solid" } as const;
export function subLook(e: VideoStateMessage | null): SubLook | null {
  if (!hasFeature(e, "substyle") || !e?.prefs) return null;
  const p = (k: string, d: string) => (typeof e.prefs![k] === "string" ? (e.prefs![k] as string) : d);
  const style = p("subStyle", "box");
  if (style === "outline") return { style, font: "sans", color: "#FFFFFF", edge: "thick", back: "none" };
  if (style === "yellow") return { style, font: "sans", color: "#FFC44D", edge: "thick", back: "none" };
  if (style !== "custom") return { style: "box", font: "sans", color: "#FFFFFF", edge: "none", back: "box" };
  const color = p("subColor", CUSTOM_DEFAULT.subColor);
  return { style, font: p("subFont", CUSTOM_DEFAULT.subFont), color: /^#[0-9a-f]{6}$/i.test(color) ? color.toUpperCase() : "#FFFFFF", edge: p("subOutline", CUSTOM_DEFAULT.subOutline), back: p("subBox", CUSTOM_DEFAULT.subBox) };
}

const SUB_STYLES = ["box", "outline", "yellow", "custom"] as const;
const SUB_COLORS = [["#FFFFFF", "white"], ["#F0D3AE", "cream"], ["#FFC44D", "yellow"], ["#7CB0FF", "blue"], ["#4ADE80", "green"]] as const;

function StylePanel({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const look = subLook(engine);
  if (!look) return null;
  return (
    <>
      <span className="aq-vid-k">{t("video.st.font")}</span>
      <Seg cols={3} label={t("video.st.font")} value={look.font} testId="video-sub-font" onChange={(v) => set("subFont", v)} options={(["sans", "serif", "mono"] as const).map((k) => [k as string, t(`video.st.${k}`)] as const)} />
      <span className="aq-vid-k">{t("video.st.color")}</span>
      <div className="aq-vid-colors" role="radiogroup" aria-label={t("video.st.color")}>
        {SUB_COLORS.map(([hex, name]) => (
          <button key={hex} type="button" role="radio" aria-checked={look.color === hex} aria-label={t(`video.c.${name}`)} title={t(`video.c.${name}`)} style={{ backgroundColor: hex }} onClick={() => set("subColor", hex)} data-testid={`video-sub-color-${name}`} />
        ))}
      </div>
      <span className="aq-vid-k">{t("video.st.edge")}</span>
      <Seg cols={3} label={t("video.st.edge")} value={look.edge} testId="video-sub-edge" onChange={(v) => set("subOutline", v)} options={(["none", "thin", "thick"] as const).map((k) => [k as string, t(`video.st.${k}`)] as const)} />
      <span className="aq-vid-k">{t("video.st.back")}</span>
      <Seg cols={3} label={t("video.st.back")} value={look.back} testId="video-sub-back" onChange={(v) => set("subBox", v)} options={(["none", "half", "solid"] as const).map((k) => [k as string, t(`video.st.${k}`)] as const)} />
      <p className="aq-vid-hint">{t("video.st.hint")}</p>
    </>
  );
}

function StyleReset({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const changed = Object.entries(CUSTOM_DEFAULT).filter(([k, d]) => typeof engine.prefs?.[k] === "string" && String(engine.prefs[k]).toUpperCase() !== d.toUpperCase());
  return <button type="button" className="aq-vid-chip" disabled={changed.length === 0} onClick={() => changed.forEach(([k, d]) => set(k, d))} data-testid="btn-video-style-reset">{t("way.reset")}</button>;
}

/** „Felirat olvasása”: a film szövege görgethetően és kereshetően; kattintásra a film odaugrik. Darabonként töltődik. */
function ReadPanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const text = useVideoStore((s) => s.text);
  const ask = useVideoStore((s) => s.askText);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const pos = useMediaPos();
  const delay = setting(engine, "subDelayMs", 0) / 1000;
  const [query, setQuery] = useState("");
  const [following, setFollowing] = useState(true);
  const box = useRef<HTMLDivElement | null>(null);
  const sid = engine.sid ?? 0, sid2 = sid2Of(engine);
  useEffect(() => ask(), [ask, sid, sid2]);
  const list = text?.list ?? [];
  const now = list.reduce((k, l, i) => (l.t + delay <= pos + 0.05 ? i : k), -1);
  const needle = query.trim().toLocaleLowerCase(lang);
  const shown = needle ? list.filter((l) => `${l.text}\n${l.text2 ?? ""}`.toLocaleLowerCase(lang).includes(needle)) : list;
  useEffect(() => {
    const b = box.current, row = b?.children[Math.max(0, now)] as HTMLElement | undefined;
    if (b && row && following && !needle) b.scrollTop = row.offsetTop - b.clientHeight / 2 + row.clientHeight / 2;
  }, [now, following, needle, list.length]);
  if (sid <= 0) return <p className="aq-vid-hint" data-testid="video-read-none">{t("video.alignNone")}</p>;
  if (text?.picture) return <p className="aq-vid-hint" data-testid="video-read-none">{t("video.readPicture")}</p>;
  // egyetlen darab sem jött, de vége: az ablak nem tudja olvasni (hálózati film, eltűnt fájl)
  if (text?.done && text.read === 0 && text.list.length === 0) return <p className="aq-vid-hint" data-testid="video-read-none">{t("video.readNone")}</p>;
  const dur = engine.duration ?? 0;
  const percent = text && dur > 0 ? Math.min(99, Math.max(0, Math.round((text.read / dur) * 100))) : 0;
  return (
    <>
      <label className="aq-vid-search">
        <Search size={14} aria-hidden="true" />
        <input type="text" spellCheck={false} value={query} onChange={(e) => setQuery(e.target.value)} placeholder={t("video.readSearch")} aria-label={t("video.readSearch")} data-testid="video-read-search" />
        {query && (
          <button type="button" className="aq-vid-x" aria-label={t("keys.clear")} title={t("keys.clear")} onClick={(e) => { e.currentTarget.parentElement?.querySelector("input")?.focus(); setQuery(""); }} data-testid="video-read-clear">
            <X size={14} aria-hidden="true" />
          </button>
        )}
      </label>
      <div ref={box} className="aq-vid-lines" onWheel={() => setFollowing(false)} onPointerDown={(e) => { if (e.target === e.currentTarget) setFollowing(false); }} data-testid="video-read-lines">
        {shown.map((l) => (
          <button key={`${l.t}|${l.text}`} type="button" className="aq-vid-row" aria-current={list[now] === l} onClick={() => { seekTo(Math.max(0, l.t + delay)); setFollowing(true); }}>
            <span className="aq-vid-time">{formatDuration(l.t)}</span>
            <span className="aq-vid-grow" dir="auto">{l.text}{l.text2 && <small dir="auto">{l.text2}</small>}</span>
          </button>
        ))}
      </div>
      <div className="aq-vid-line">
        <span className="aq-vid-hint" role="status" data-testid="video-read-state">
          {[needle && t("keys.found", { n: shown.length }), !text?.done && (text?.stalled ? t("video.readStopped") : t("video.readProgress", { p: percent })), text?.done && !needle && list.length > 0 && t("video.readHint")].filter(Boolean).join(" · ")}
        </span>
        {text?.stalled && <button type="button" className="aq-vid-chip" onClick={() => ask(true)} data-testid="btn-video-read-again">{t("chart.retry")}</button>}
        {!following && !needle && <button type="button" className="aq-vid-chip" onClick={() => setFollowing(true)} data-testid="btn-video-read-now">{t("lyrics.back")}</button>}
      </div>
    </>
  );
}

function SubsPanel({ t, lang, engine, onAlign, onStyle, onRead }: { t: T; lang: string; engine: VideoStateMessage; onAlign: () => void; onStyle: () => void; onRead: () => void }) {
  const set = useVideoStore((s) => s.set);
  const openFile = useVideoStore((s) => s.openSubtitleFile);
  const tracks = tracksOf(engine, "sub");
  const sid = engine.sid ?? 0;
  const size = SUB_SIZES.find(([, v]) => Math.abs(v - subScale(engine)) < 0.01)?.[0] ?? null;
  const delay = setting(engine, "subDelayMs", 0);
  const look = subLook(engine);
  const two = hasFeature(engine, "sub2"), read = hasFeature(engine, "substext");
  const folded = look !== null || two || read;   // régi motorral vagy ablakkal minden a megszokott helyén marad
  const [more, setMore] = useState(false);
  const box = useRef<HTMLDivElement | null>(null);
  // a kiválasztott sáv a lap nyitásakor akkor is látszik, ha a lista görgethető
  useEffect(() => {
    const b = box.current, row = b?.querySelector<HTMLElement>('[aria-checked="true"]');
    if (b && row) b.scrollTop = row.offsetTop - b.offsetTop - b.clientHeight / 2 + row.clientHeight / 2;
  }, []);
  const second = tracks.filter((x) => x.id !== sid && !isPictureSub(x));
  const sid2 = second.some((x) => x.id === sid2Of(engine)) ? sid2Of(engine) : -1;
  const place = (
    <>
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
  const sizes = (
    <div className="aq-vid-line">
      <span>{t("video.subSize")}</span>
      <Seg label={t("video.subSize")} value={size} testId="video-subsize" onChange={(v) => set("subScale", SUB_SIZES.find(([k]) => k === v)![1])}
        options={SUB_SIZES.map(([k]) => [k, t(`video.size.${k}`)] as const)} />
    </div>
  );
  return (
    <>
      <div ref={box} role="radiogroup" aria-label={t("video.subtitles")} className="aq-vid-list aq-vid-subs">
        <Row selected={sid <= 0} onClick={() => set("sid", -1)} testId="video-sub--1">{t("video.subOff")}</Row>
        {tracks.map((tr, i) => (
          <Row key={tr.id} selected={tr.id === sid} onClick={() => set("sid", tr.id)} testId={`video-sub-${tr.id}`}>
            <span dir="auto">{trackLabel(tr, i, lang, t)}</span>
          </Row>
        ))}
      </div>
      {two && second.length > 0 && (
        <>
          <label className="aq-vid-line">
            <span className="aq-vid-grow">{t("video.sub2")}</span>
            <select className="aq-select aq-vid-select" disabled={sid <= 0} value={sid2} onChange={(e) => set("sid2", Number(e.target.value))} data-testid="video-sub2">
              <option value={-1}>{t("video.subOff")}</option>
              {second.map((x) => <option key={x.id} value={x.id}>{trackLabel(x, tracks.indexOf(x), lang, t)}</option>)}
            </select>
          </label>
          {sid > 0 && sid2 > 0 && isStyledSub(tracks.find((x) => x.id === sid)) && <p className="aq-vid-hint" data-testid="video-sub2-top">{t("video.sub2Top")}</p>}
        </>
      )}
      {!folded && <hr />}
      <button type="button" className="aq-vid-chip aq-vid-wide" onClick={openFile} data-testid="btn-video-subfile">{t("video.subFile")}</button>
      {folded && (
        <>
          <hr />
          {sizes}
          {look && (
            <div className="aq-vid-seg aq-vid-styles" role="radiogroup" aria-label={t("video.st.title")}>
              {SUB_STYLES.map((k) => (
                <button key={k} type="button" role="radio" aria-checked={look.style === k} className="aq-vid-chip" onClick={() => { if (look.style !== k) set("subStyle", k); if (k === "custom") onStyle(); }} data-testid={`video-sub-style-${k}`}>
                  <i aria-hidden="true" data-style={k}><b>Aa</b></i>{t(`video.st.${k}`)}
                </button>
              ))}
            </div>
          )}
          <hr />
          {read && (
            <button type="button" className="aq-vid-chip aq-vid-wide" disabled={sid <= 0} onClick={onRead} data-testid="btn-video-read">
              <span className="aq-vid-grow">{t("video.read")}</span>
              <ChevronRight size={14} className="rtl:rotate-180" aria-hidden="true" />
            </button>
          )}
        </>
      )}
      <button type="button" className="aq-vid-chip aq-vid-wide aq-vid-align-btn" disabled={sid <= 0} onClick={onAlign} data-testid="btn-video-align">
        <span className="aq-vid-grow">{t("video.align")}</span>
        <ChevronRight size={14} className="rtl:rotate-180" aria-hidden="true" />
      </button>
      {folded ? (
        <>
          <MoreButton t={t} open={more} onToggle={() => setMore((v) => !v)} testId="btn-video-subs-more" />
          {more && place}
        </>
      ) : (
        <>
          <hr />
          {sizes}
          {place}
        </>
      )}
    </>
  );
}

function AudioPanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const tracks = tracksOf(engine, "audio");
  // külön hangfájl mellett a film saját sávja nem szól: a csatornái sem érdekesek
  const now = hasFeature(engine, "audiofile") && engine.audioFile && !engine.audioFile.missing ? undefined : tracks.find((x) => x.id === engine.aid);
  const limiter = useDspStore((s) => s.modules.limiter);
  const delay = setting(engine, "audioDelayMs", 0);
  // a 2. kör ablakánál a ritkán kellő sorok a „További beállítások” alatt vannak; a régebbinél minden a megszokott helyén marad
  const night = hasFeature(engine, "night"), channels = hasFeature(engine, "channels");
  const folded = night || channels || hasFeature(engine, "audiofile");
  const [more, setMore] = useState(false);
  const wide = (now?.channels ?? 0) > 2;
  const downmix = wide && <p className="aq-vid-hint" data-testid="video-downmix">{t("video.downmix")}</p>;
  const file = hasFeature(engine, "audiofile") ? engine.audioFile : undefined;
  const fileOn = file !== undefined && !file.missing;
  const openAudio = useVideoStore((s) => s.openAudioFile), clearAudio = useVideoStore((s) => s.clearAudioFile);
  const mode = typeof engine.settings?.channels === "string" ? engine.settings.channels : "stereo";
  const modes = (keys: readonly string[], cols: number) => (
    <Seg cols={cols} label={t("os.tab")} value={mode} testId="video-channels" onChange={(v) => set("channels", v)} options={keys.map((k) => [k, t(`video.ch.${k}`)] as const)} />
  );
  return (
    <>
      <div role="radiogroup" aria-label={t("video.audio")} className="aq-vid-list">
        {tracks.map((tr, i) => (
          <Row key={tr.id} selected={!fileOn && tr.id === engine.aid} disabled={tr.playable === false} onClick={() => { if (fileOn) clearAudio(); set("aid", tr.id); }} testId={`video-audio-${tr.id}`}>
            <span dir="auto">{`${trackLabel(tr, i, lang, t)} ${channelsName(tr.channels)}`.trim()}</span>
            {tr.playable === false && <small>{t("video.noDecoder", { codec: codecName(tr.codec) })}</small>}
          </Row>
        ))}
      </div>
      {hasFeature(engine, "audiofile") && (
        <>
          {fileOn && (
            <div className="aq-vid-file">
              <Row selected onClick={() => {}} testId="video-audio-file"><span className="aq-vid-grow" title={file.name}><bdi>{file.name}</bdi> <small>{t("video.audioFrom")}</small></span></Row>
              <button type="button" className="aq-vid-x" aria-label={t("video.audioBack")} title={t("video.audioBack")} onClick={clearAudio} data-testid="btn-video-audio-clear"><X size={14} aria-hidden="true" /></button>
            </div>
          )}
          {file?.missing && <p className="aq-vid-hint" data-warn="true" data-testid="video-audio-missing">{t("video.audioMissing")}</p>}
          <button type="button" className="aq-vid-chip aq-vid-wide" onClick={openAudio} data-testid="btn-video-audiofile">{t(file ? "video.audioOther" : "video.audioFile")}</button>
        </>
      )}
      {!folded && downmix}
      {wide && !limiter && engine.tooLoud && (
        <div data-testid="video-too-loud">
          <p className="aq-vid-hint" data-warn="true">{t("video.tooLoud")}</p>
          <button type="button" className="aq-vid-chip aq-vid-wide" onClick={() => useDspStore.getState().setModuleEnabled("limiter", true)} data-testid="btn-video-limiter">{t("video.limiterOn")}</button>
        </div>
      )}
      {night && (
        <>
          <hr />
          <PanelSwitch t={t} label={t("video.night")} on={engine.prefs?.night === true} onChange={(on) => set("night", on)} testId="video-night" />
          <p className="aq-vid-hint">{t("video.nightHint")}</p>
        </>
      )}
      {[6, 8].includes(now?.channels ?? 0) && (
        <>
          <hr />
          <MixSlider t={t} lang={lang} label={t("video.speech")} value={setting(engine, "centerDb", 0)} min={-6} max={9} onCommit={(v) => set("centerDb", v)} testId="video-speech" />
          <MixSlider t={t} lang={lang} label={t("video.lfe")} value={setting(engine, "lfeDb", LFE_OFF)} min={-12} max={6} off={LFE_OFF} onCommit={(v) => set("lfeDb", v)} testId="video-lfe" />
          {!limiter && !engine.tooLoud && (setting(engine, "centerDb", 0) > 0 || setting(engine, "lfeDb", LFE_OFF) > LFE_OFF) && <p className="aq-vid-hint" data-testid="video-boost">{t("video.boostHint")}</p>}
        </>
      )}
      <hr />
      {folded && <MoreButton t={t} open={more} onToggle={() => setMore((v) => !v)} testId="btn-video-audio-more" />}
      {folded && more && (
        <>
          {channels && (fileOn || (now && !wide)) && (
            <>
              <span className="aq-vid-k">{t("os.tab")}</span>
              {modes(["stereo", "mono", "swap"], 3)}
              {modes(["left", "right"], 2)}
            </>
          )}
          <div className="aq-vid-line aq-vid-delay" title={t("video.audioDelayHint")}>
            <span className="aq-vid-grow">{t("video.audioDelay")}</span>
            <button type="button" className="aq-vid-chip" disabled={delay === 0} aria-label={t("way.reset")} title={t("way.reset")} onClick={() => set("audioDelayMs", 0)} data-testid="video-audiodelay-reset"><RotateCcw size={12} aria-hidden="true" /></button>
            <Stepper label={t("video.audioDelay")} text={signed(delay / 1000, lang, 2)} testId="video-audiodelay" onStep={(d) => set("audioDelayMs", delay + d * 50)} />
          </div>
          {downmix}
        </>
      )}
      {!folded && <><div className="aq-vid-line">
        <strong>{t("video.audioDelay")}</strong>
        <button type="button" className="aq-vid-chip" disabled={delay === 0} onClick={() => set("audioDelayMs", 0)} data-testid="video-audiodelay-reset">{t("way.reset")}</button>
      </div>
      <Stepper label={t("video.audioDelay")} text={t("video.sec", { n: signed(delay / 1000, lang, 2) })} testId="video-audiodelay" onStep={(d) => set("audioDelayMs", delay + d * 50)} />
      <p className="aq-vid-hint">{t("video.audioDelayHint")}</p></>}
    </>
  );
}

/**
 * „Igazítás hallás után”: a sorok a film mostani helye körül. A kattintott sor ahhoz a pillanathoz kerül, amikor hallatszott;
 * a kattintásig eltelt idő (REACTION_S) le van vonva.
 */
export const REACTION_S = 0.4;
function AlignPanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const lines = useVideoStore((s) => s.lines);
  const ask = useVideoStore((s) => s.askLines);
  const pos = useMediaPos();
  const delay = setting(engine, "subDelayMs", 0);
  const [before, setBefore] = useState<number | null>(null);
  const listRef = useRef<HTMLDivElement | null>(null);
  const sid = engine.sid;
  useEffect(() => ask(), [ask, sid]);
  const stale = lines !== null && lines.to > 0 && (pos > lines.to - 15 || pos < lines.from);
  useEffect(() => { if (stale) ask(); }, [stale, ask]);
  const now = (lines?.list ?? []).reduce((k, l, i) => (l.t + delay / 1000 <= pos + 0.05 ? i : k), -1);
  useEffect(() => {
    const row = listRef.current?.children[Math.max(0, now)] as HTMLElement | undefined;
    const box = listRef.current;
    if (row && box) box.scrollTop = row.offsetTop - box.clientHeight / 2 + row.clientHeight / 2;
  }, [now, lines]);
  const pick = (at: number) => {
    setBefore(delay);
    set("subDelayMs", Math.round((mediaPos() - REACTION_S - at) * 10) * 100);
  };
  return (
    <>
      <p className="aq-vid-hint">{t("video.alignHint")}</p>
      {before !== null && (
        <div className="aq-vid-line" role="status" data-testid="video-aligned">
          <strong>{t("video.aligned", { s: t("video.sec", { n: signed(delay / 1000, lang, 1) }) })}</strong>
          <button type="button" className="aq-vid-chip" onClick={() => { set("subDelayMs", before); setBefore(null); }} data-testid="btn-video-align-undo">{t("tgt.undo")}</button>
        </div>
      )}
      {!lines ? (
        <p className="aq-vid-hint" role="status">{t("video.alignLoading")}</p>
      ) : lines.list.length === 0 ? (
        <p className="aq-vid-hint" data-testid="video-align-none">{t("video.alignNone")}</p>
      ) : (
        <div ref={listRef} className="aq-vid-lines" data-testid="video-lines">
          {lines.list.map((l, i) => (
            <button key={`${l.t}-${i}`} type="button" className="aq-vid-row" aria-current={i === now} onClick={() => pick(l.t)} data-testid={`video-line-${i}`}>
              <span className="aq-vid-time">{formatDuration(l.t)}</span>
              <span className="aq-vid-grow" dir="auto">{l.text}</span>
            </button>
          ))}
        </div>
      )}
    </>
  );
}

/** Csúszka, ami csak elengedéskor küld: a lekeverés minden váltása egy pillanatra újraindítja a hangszűrőt. */
function MixSlider({ label, value, min, max, off, onCommit, testId, lang, t }: {
  label: string; value: number; min: number; max: number; off?: number; onCommit: (v: number) => void; testId: string; lang: string; t: T;
}) {
  const [drag, setDrag] = useState<number | null>(null);
  const lo = off === undefined ? min : min - 1;   // a bal szélső állás: „Ki”
  const shown = drag ?? (off !== undefined && value <= off ? lo : value);
  const text = off !== undefined && shown < min ? t("video.subOff") : `${signed(shown, lang, 0)} dB`;
  const commit = () => {
    if (drag === null) return;
    const v = off !== undefined && drag < min ? off : drag;
    setDrag(null);
    if (v !== value) onCommit(v);
  };
  const def = off ?? 0;   // dupla kattintásra ide áll vissza
  const reset = sliderReset(t, off === undefined ? `${signed(def, lang, 0)} dB` : t("video.subOff"), () => {
    setDrag(null);
    onCommit(def);
  });
  return (
    <label className="aq-vid-mix">
      <span>{label}<output data-testid={`${testId}-value`}>{text}</output></span>
      <input type="range" className="aq-seek-range" min={lo} max={max} step={1} value={shown} aria-valuetext={text}
        style={{ "--seek": (shown - lo) / (max - lo) } as CSSProperties} {...reset}
        onChange={(e) => setDrag(Number(e.target.value))} onPointerUp={commit} onKeyUp={commit} onBlur={commit} data-testid={testId} />
    </label>
  );
}
const LFE_OFF = -100;

function PicturePanel({ t, lang, engine, onScreen, onFine }: { t: T; lang: string; engine: VideoStateMessage; onScreen: () => void; onFine: () => void }) {
  const screens = useVideoStore((s) => s.screens);
  const screen = useVideoStore((s) => s.screen);
  const set = useVideoStore((s) => s.set);
  const aspect = typeof engine.settings?.aspect === "string" ? engine.settings.aspect : "original";
  const rotate = setting(engine, "rotate", 0);
  const mirror = engine.settings?.mirror === true;
  return (
    <>
      <span className="aq-vid-k">{t("video.aspect")}</span>
      <Seg cols={3} label={t("video.aspect")} value={aspect} testId="video-aspect" onChange={(v) => set("aspect", v)}
        options={(["original", "fill", "stretch"] as const).map((k) => [k as string, t(`video.aspect.${k}`)] as const)} />
      {hasFeature(engine, "crop") && (
        <>
          <PanelSwitch t={t} label={t("video.crop")} on={engine.settings?.crop === "auto"} onChange={(on) => set("crop", on ? "auto" : "off")} testId="video-crop" />
          {engine.settings?.crop === "auto" && (!engine.crop || engine.crop.w <= 0) && (
            <p className="aq-vid-hint" role="status" data-testid="video-crop-state">{t(engine.crop ? "video.cropNone" : "video.cropSearch")}</p>
          )}
        </>
      )}
      <span className="aq-vid-k">{t("vis.speed")}</span>
      <Seg cols={3} label={t("vis.speed")} value={setting(engine, "speed", 1)} testId="video-speed" onChange={(v) => set("speed", v)}
        options={SPEEDS.map((v) => [v as number, `${v.toLocaleString(lang)}×`] as const)} />
      <hr />
      {(hasFeature(engine, "picture") || hasFeature(engine, "repair")) && (
        <>
          <button type="button" className="aq-vid-chip aq-vid-wide" onClick={onFine} data-testid="btn-video-fine">
            <span className="aq-vid-grow">{t("video.fine")}</span>
            <ChevronRight size={14} className="rtl:rotate-180" aria-hidden="true" />
          </button>
          <hr />
        </>
      )}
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
      {screens.length > 1 && (
        <>
          <hr />
          <div className="aq-vid-line">
            <span>{t("video.scr.label")}</span>
            <strong dir="auto" className="aq-vid-grow" data-testid="video-screen-now">{screen.id ? screen.name || t("video.scr.n", { n: screens.findIndex((s) => s.id === screen.id) + 1 }) : t("video.scr.window")}</strong>
            <button type="button" className="aq-vid-chip" onClick={onScreen} data-testid="btn-video-screen">{t("video.scr.change")}</button>
          </div>
        </>
      )}
    </>
  );
}

export const hasFeature = (e: VideoStateMessage | null, f: string): boolean => e?.features?.includes(f) === true;

function PanelSwitch({ t, label, on, onChange, disabled, testId }: { t: T; label: string; on: boolean; onChange: (on: boolean) => void; disabled?: boolean; testId: string }) {
  return (
    <button type="button" role="switch" aria-checked={on} disabled={disabled} className="aq-vid-switch" onClick={() => onChange(!on)} data-testid={testId}>
      <span className="aq-vid-grow">{label}</span>
      <i aria-hidden="true">{t(on ? "mod.btnOn" : "mod.btnOff")}</i>
    </button>
  );
}

/** „További beállítások”: a lap ritkán kellő sorai alapból csukva. */
function MoreButton({ t, open, onToggle, testId }: { t: T; open: boolean; onToggle: () => void; testId: string }) {
  return (
    <button type="button" className="aq-vid-more" aria-expanded={open} onClick={onToggle} data-testid={testId}>
      <span className="aq-vid-grow">{t("eq.moreMenu")}</span>
      {open ? <ChevronUp size={14} aria-hidden="true" /> : <ChevronDown size={14} aria-hidden="true" />}
    </button>
  );
}

/** Húzás közben legfeljebb ennyi időnként megy ki új érték (ms). */
const LIVE_MS = 80;
/** Elengedés után ennyi ideig várjuk a visszajelzett értéket; utána mindenképp az látszik, amit a motor mond. */
const ECHO_MS = 1000;
/** Csúszka, ami húzás közben is küld: a kép azonnal követi. Elengedve a motor visszajelzett értékét mutatja. */
function LiveSlider({ t, label, value, min, max, step = 1, def, text, onSend, wide = false, testId }: {
  t: T; label: string; value: number; min: number; max: number; step?: number; def: number; text: (v: number) => string; onSend: (v: number) => void; wide?: boolean; testId: string;
}) {
  const [drag, setDrag] = useState<number | null>(null);
  const [held, setHeld] = useState(false);
  const timer = useRef(0);
  const next = useRef<number | null>(null);
  const flush = () => {
    window.clearTimeout(timer.current);
    timer.current = 0;
    if (next.current !== null) onSend(next.current);
    next.current = null;
  };
  const flushRef = useRef(flush);
  flushRef.current = flush;
  useEffect(() => () => flushRef.current(), []);   // a lap bezárásakor az utolsó érték sem vész el
  useEffect(() => {
    if (held || drag === null) return;
    if (Math.abs(drag - value) < step / 2) { setDrag(null); return; }
    const id = window.setTimeout(() => setDrag(null), ECHO_MS);
    return () => window.clearTimeout(id);
  }, [held, drag, value, step]);
  const send = (v: number) => {
    setDrag(v);
    next.current = v;
    if (!timer.current) {
      flush();
      timer.current = window.setTimeout(() => { timer.current = 0; flushRef.current(); }, LIVE_MS);
    }
  };
  const release = () => { setHeld(false); flush(); };
  const shown = drag ?? value;
  const reset = sliderReset(t, text(def), () => { send(def); release(); });
  return (
    <label className="aq-vid-tune" data-wide={wide || undefined}>
      <span>{label}</span>
      <input type="range" className="aq-seek-range" min={min} max={max} step={step} value={shown} aria-valuetext={text(shown)}
        style={{ "--seek": (shown - min) / (max - min) } as CSSProperties} {...reset}
        onPointerDown={() => setHeld(true)} onChange={(e) => send(Number(e.target.value))} onPointerUp={release} onPointerCancel={release} onKeyUp={release} onBlur={release} data-testid={testId} />
      <output data-testid={`${testId}-value`}>{text(shown)}</output>
    </label>
  );
}

/** A kép kulcsai és alapértékük: a „Visszaállítás” ezeket küldi. */
const PICTURE_KEYS = { brightness: 0, contrast: 0, saturation: 0, gamma: 1 } as const;
const REPAIR_KEYS = { sharpness: 0, denoise: 0, deband: 0 } as const;

/** „Kép finomítása”: színek, és ha az ablak tudja, a régi felvétel javítása és az Előtte / Utána vonal. */
function FinePanel({ t, lang, engine }: { t: T; lang: string; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const compare = useVideoStore((s) => s.compare);
  const startCompare = useVideoStore((s) => s.startCompare);
  const stopCompare = useVideoStore((s) => s.stopCompare);
  const outside = useVideoStore((s) => s.screen.id !== "");
  const [more, setMore] = useState(false);
  useEffect(() => () => useVideoStore.getState().stopCompare(), []);   // a lap bezárásával a vonal is eltűnik, a film folytatódik
  const color = hasFeature(engine, "picture"), repair = hasFeature(engine, "repair");
  const plain = (v: number) => signed(v, lang, 0), pct = (v: number) => `${local(v, lang, 0)} %`;
  const tune = (key: keyof typeof PICTURE_KEYS, name: string) => (
    <LiveSlider t={t} label={name} value={setting(engine, key, 0)} min={-50} max={50} def={0} text={plain} onSend={(v) => set(key, v)} testId={`video-${key}`} />
  );
  // a gamma szorzó: a csúszka közepe az 1,00, balra a fele, jobbra a kétszerese
  const gammaOf = (p: number) => Math.round(2 ** p * 100) / 100;
  const gamma = color && (
    <LiveSlider t={t} label={t("video.gamma")} value={Math.log2(Math.min(2, Math.max(0.5, setting(engine, "gamma", 1))))} min={-1} max={1} step={0.05} def={0}
      text={(p) => local(gammaOf(p), lang, 2)} onSend={(p) => set("gamma", gammaOf(p))} testId="video-gamma" />
  );
  const amount = (key: keyof typeof REPAIR_KEYS, name: string) => (
    <LiveSlider t={t} label={name} value={setting(engine, key, 0)} min={0} max={100} def={0} text={pct} onSend={(v) => set(key, v)} testId={`video-${key}`} />
  );
  return (
    <>
      {color && <>{tune("brightness", t("video.brightness"))}{tune("contrast", t("video.contrast"))}{tune("saturation", t("video.saturation"))}</>}
      {!repair && gamma}
      {repair && (
        <>
          <LiveSlider t={t} wide label={t("video.repair")} value={Math.round((setting(engine, "denoise", 0) + setting(engine, "deband", 0)) / 2)} min={0} max={100} def={0} text={pct}
            onSend={(v) => { set("denoise", v); set("deband", v); }} testId="video-repair" />
          <p className="aq-vid-hint" data-warn={engine.repairOff || undefined}>{t(engine.repairOff ? "video.repairOff" : "video.repairHint")}</p>
        </>
      )}
      <hr />
      {hasFeature(engine, "compare") && !outside && (
        <>
          <PanelSwitch t={t} label={t("video.compareLine")} on={compare?.state === "on"} onChange={() => (compare ? stopCompare() : startCompare())} testId="video-compare" />
          <p className="aq-vid-hint">{t("video.compareHint")}</p>
        </>
      )}
      <PanelSwitch t={t} label={t("video.keepPicture")} on={engine.settings?.keepPicture === true} onChange={(on) => set("keepPicture", on)} testId="video-keep-picture" />
      {repair && (
        <>
          <hr />
          <MoreButton t={t} open={more} onToggle={() => setMore((v) => !v)} testId="btn-video-fine-more" />
          {more && <>{gamma}{amount("sharpness", t("video.sharpness"))}{amount("denoise", t("video.denoise"))}{amount("deband", t("video.deband"))}</>}
        </>
      )}
    </>
  );
}

/** Vissza az alapértékekre; csak azt küldi, ami eltér. */
function FineReset({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const set = useVideoStore((s) => s.set);
  const all = Object.entries({ ...(hasFeature(engine, "picture") && PICTURE_KEYS), ...(hasFeature(engine, "repair") && REPAIR_KEYS) }) as Array<[string, number]>;
  const changed = all.filter(([k, d]) => Math.abs(setting(engine, k, d) - d) > 1e-6);
  return (
    <button type="button" className="aq-vid-chip" disabled={changed.length === 0} onClick={() => changed.forEach(([k, d]) => set(k, d))} data-testid="btn-video-fine-reset">{t("way.reset")}</button>
  );
}

/** Az Előtte / Utána vonal a megállt képen: egérrel és nyilakkal húzható. A két képet az ablak rajzolja, itt csak a vonal van. */
export function CompareLine({ t }: { t: T }) {
  const compare = useVideoStore((s) => s.compare);
  const move = useVideoStore((s) => s.moveCompare);
  const ref = useRef<HTMLDivElement | null>(null);
  if (compare?.state !== "on") return null;
  const at = (clientX: number) => {
    const b = ref.current?.parentElement?.getBoundingClientRect();
    if (b && b.width > 0) move((clientX - b.left) / b.width);
  };
  const pct = Math.round(compare.x * 100);
  return (
    <div ref={ref} className="aq-vid-compare" style={{ left: `${compare.x * 100}%` }} role="slider" tabIndex={0} aria-label={t("video.compare")} aria-valuemin={0} aria-valuemax={100} aria-valuenow={pct}
      onPointerDown={(e) => { e.preventDefault(); e.currentTarget.focus(); e.currentTarget.setPointerCapture?.(e.pointerId); }}
      onPointerMove={(e) => { if (e.buttons & 1) at(e.clientX); }}
      onKeyDown={(e) => {
        const to = { ArrowLeft: compare.x - 0.02, ArrowRight: compare.x + 0.02, Home: 0, End: 1 }[e.key];
        if (to === undefined) return;
        e.preventDefault();
        move(to);
      }}
      data-testid="video-compare-line">
      <span>{t("res.before")}</span>
      <b aria-hidden="true"><MoveHorizontal size={19} /></b>
      <span>{t("shape.after")}</span>
    </div>
  );
}

/** Egy saját jelölés sora; `plain`: kép nélkül (a lejátszósáv menüjében) */
export function MarkRow({ t, mark, index, duration, here, plain = false }: { t: T; mark: VideoMark; index: number; duration: number; here: boolean; plain?: boolean }) {
  const seekTo = usePlayerStore((s) => s.seekTo);
  const rename = useVideoStore((s) => s.renameMark);
  const remove = useVideoStore((s) => s.removeMark);
  const src = useVideoStore((s) => s.previews[previewKey(mark.t, duration)] ?? "");
  const ask = useVideoStore((s) => s.askPreview);
  const [text, setText] = useState<string | null>(null);
  useEffect(() => { if (here && duration > 0) ask(mark.t, duration); }, [here, ask, mark.t, duration]);
  const name = mark.title || t("video.markN", { n: index + 1 });
  const save = () => {
    if (text !== null && text.trim() !== mark.title) rename(mark.n, text);
    setText(null);
  };
  return (
    <li className="aq-vid-mark" data-testid={`video-mark-${mark.n}`}>
      <button type="button" className="aq-vid-mark-go" aria-label={`${name}, ${formatDuration(mark.t)}`} onClick={() => seekTo(mark.t)} data-testid={`btn-video-mark-${mark.n}`}>
        {!plain && (src ? <img src={src} alt="" /> : <i aria-hidden="true"><Bookmark size={14} /></i>)}
        {text === null && <span className="aq-vid-grow"><b dir="auto">{name}</b><small>{formatDuration(mark.t)}</small></span>}
      </button>
      {text !== null && (
        <input className="aq-vid-mark-name" value={text} maxLength={80} autoFocus aria-label={t("video.markName")} placeholder={name} onChange={(e) => setText(e.target.value)} onBlur={save}
          onKeyDown={(e) => {
            if (e.key === "Enter") save();
            if (e.key === "Escape") { e.preventDefault(); e.nativeEvent.stopImmediatePropagation(); setText(null); }
          }}
          data-testid={`video-mark-name-${mark.n}`} />
      )}
      <button type="button" className="aq-vid-x" aria-label={`${t("video.markRename")}: ${name}`} title={t("video.markRename")} onClick={() => setText(mark.title)} data-testid={`btn-video-mark-rename-${mark.n}`}><Pencil size={14} aria-hidden="true" /></button>
      <button type="button" className="aq-vid-x" aria-label={`${t("video.markDelete")}: ${name}`} title={t("video.markDelete")} onClick={() => remove(mark.n)} data-testid={`btn-video-mark-remove-${mark.n}`}><Trash2 size={14} aria-hidden="true" /></button>
    </li>
  );
}

/** Saját jelölések: kis kép, név és időpont; kattintásra odaugrik. */
function MarksList({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const items = useVideoStore((s) => s.marks?.items);
  const addMark = useVideoStore((s) => s.addMark);
  const here = useVideoStore((s) => s.hereToken !== 0 && s.hereToken === s.engine?.token);
  const combo = useKeysStore((s) => s.keys.mark);
  return (
    <>
      {items?.length ? (
        <ul className="aq-vid-marks">{items.map((m, i) => <MarkRow key={m.n} t={t} mark={m} index={i} duration={engine.duration ?? 0} here={here} />)}</ul>
      ) : (
        <p className="aq-vid-hint" data-testid="video-no-marks">{t("video.noMarks")}</p>
      )}
      <button type="button" className="aq-vid-chip aq-vid-wide" onClick={addMark} data-testid="btn-video-mark-add">
        <Bookmark size={14} aria-hidden="true" /><span className="aq-vid-grow">{t("video.markHere")}</span>{combo && <kbd>{keyLabel(combo, t("key.space"))}</kbd>}
      </button>
    </>
  );
}

function ChaptersPanel({ t, engine }: { t: T; engine: VideoStateMessage }) {
  const marks = useDspStore((s) => s.caps.includes("marks")) && Boolean(engine.id);
  const count = useVideoStore((s) => s.marks?.items.length ?? 0);
  const [tab, setTab] = useState<"chapters" | "marks">(engine.chapters?.length ? "chapters" : "marks");
  if (!marks) return <ChapterList t={t} engine={engine} />;
  if (!engine.chapters?.length) return <MarksList t={t} engine={engine} />;
  return (
    <>
      <Seg cols={2} label={t("video.chapters")} value={tab} testId="video-chapter-tab" onChange={setTab} options={[["chapters", t("video.chapters")], ["marks", `${t("video.myMarks")}${count ? ` · ${count}` : ""}`]]} />
      {tab === "chapters" ? <ChapterList t={t} engine={engine} /> : <MarksList t={t} engine={engine} />}
    </>
  );
}

function ChapterList({ t, engine }: { t: T; engine: VideoStateMessage }) {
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

export const SLEEP_MINUTES = [15, 30, 45, 60, 90] as const;
export const minutesLeft = (left: number | undefined) => Math.max(1, Math.ceil((left ?? 0) / 60));

function MorePanel({ t, engine, onDetails, close }: { t: T; engine: VideoStateMessage; onDetails: () => void; close: () => void }) {
  const set = useVideoStore((s) => s.set);
  const addMark = useVideoStore((s) => s.addMark);
  const keys = useKeysStore((s) => s.keys);
  const caps = useDspStore((s) => s.caps);
  const stop = useSystemStore((s) => s.lastStatus?.stopAfter);
  const timed = stop?.mode === "time";
  const row = (id: string, Icon: ComponentType<{ size?: number }>, name: string, run: () => void, combo = "") => (
    <button type="button" className="aq-vid-row" onClick={() => { run(); close(); }} data-testid={`btn-video-${id}`}>
      <Icon size={14} aria-hidden="true" /><span className="aq-vid-grow">{name}</span>{combo && <kbd>{keyLabel(combo, t("key.space"))}</kbd>}
    </button>
  );
  return (
    <>
      <div className="aq-vid-list">
        {row("snapshot", Camera, t("video.snapshot"), () => set("snapshot", true), keys.snapshot)}
        {caps.includes("marks") && engine.id && row("mark", Bookmark, t("video.markHere"), addMark, keys.mark)}
        {loopFits(caps, engine) && row("loop", Repeat, t("video.loop"), stepLoop, keys.loop)}
        {hasFeature(engine, "mini") && row("mini", PictureInPicture2, t("video.mini"), () => set("mini", true), keys.mini)}
      </div>
      {caps.includes("stop_after") && (
        <>
          <hr />
          <label className="aq-vid-line">
            <span className="aq-vid-grow">{t("video.sleep")}</span>
            <select className="aq-select aq-vid-select" value={timed ? "on" : "off"}
              onChange={(e) => sendEngineMessage(e.target.value === "off" ? { type: "stop_after", mode: "off" } : { type: "stop_after", mode: "time", minutes: Number(e.target.value) })} data-testid="video-sleep">
              <option value="off">{t("video.subOff")}</option>
              {timed && <option value="on">{t("video.sleepLeft", { n: minutesLeft(stop.left) })}</option>}
              {SLEEP_MINUTES.map((n) => <option key={n} value={n}>{t("video.sleepMin", { n })}</option>)}
            </select>
          </label>
          <PanelSwitch t={t} label={t("video.stopAtEnd")} on={stop?.mode === "item"} onChange={(on) => sendEngineMessage({ type: "stop_after", mode: on ? "item" : "off" })} testId="video-stop-end" />
        </>
      )}
      <hr />
      <div className="aq-vid-list">
        {row("details", Info, t("meas.details"), onDetails)}
        {row("keys", Keyboard, t("video.keysRow"), () => { requestSettingsTab("keys"); useAppStore.getState().setActiveView("settings"); })}
      </div>
    </>
  );
}

/** Egy lap a kép jobb oldalán, a gombok fölött. Esc és mellé kattintás zárja; a felirat balra tér ki előle. */
export function VideoPanel({ t, panel, setPanel, onDetails }: PanelProps & { onDetails: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const engine = useVideoStore((s) => s.engine);
  const changeScreen = useVideoStore((s) => s.changeScreen);
  const ref = useRef<HTMLDivElement | null>(null);

  useEffect(() => {
    if (!panel) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== "Escape" || (e.target as HTMLElement).tagName === "INPUT" && ref.current?.contains(e.target as Node) && (e.target as HTMLInputElement).type === "text") return;   // az átnevezés mezőjéből az Esc csak a mezőt hagyja el
      e.preventDefault();
      e.stopImmediatePropagation();   // ne a teljes képernyő záródjon be
      setPanel(null);
      document.querySelector<HTMLElement>(`[data-testid="btn-video-${buttonOf(panel)}"]`)?.focus();
    };
    const onDown = (e: PointerEvent) => {
      const el = e.target as HTMLElement;
      if (!ref.current?.contains(el) && !el.closest?.("[data-vid-buttons], .aq-vid-compare")) setPanel(null);
    };
    window.addEventListener("keydown", onKey, true);
    document.addEventListener("pointerdown", onDown);
    return () => {
      window.removeEventListener("keydown", onKey, true);
      document.removeEventListener("pointerdown", onDown);
    };
  }, [panel, setPanel]);

  if (!panel || !engine) return null;
  const title = { subs: "video.subtitles", audio: "video.audio", picture: "video.pic", chapters: "video.chapters", dsp: "sig.dsp", more: "video.more", align: "video.alignTitle", fine: "video.fine", style: "video.st.title", read: "video.read" }[panel];
  return (
    <div ref={ref} className="aq-vid-panel" role="group" aria-label={t(title)} data-stage-panel="" data-panel={panel} data-testid={`video-panel-${panel}`}>
      {PARENT[panel] ? (
        <div className="aq-vid-head">
          <button type="button" className="aq-vid-x" aria-label={t("rw.navBack")} title={t("rw.navBack")} onClick={() => setPanel(PARENT[panel]!)} data-testid="btn-video-back"><ChevronLeft size={16} className="rtl:rotate-180" aria-hidden="true" /></button>
          <strong className="aq-vid-grow">{t(title)}</strong>
          {panel === "fine" && <FineReset t={t} engine={engine} />}
          {panel === "style" && <StyleReset t={t} engine={engine} />}
        </div>
      ) : (
        <span className="aq-vid-k aq-vid-title">{t(title)}</span>
      )}
      {panel === "subs" && <SubsPanel t={t} lang={lang} engine={engine} onAlign={() => setPanel("align")} onStyle={() => setPanel("style")} onRead={() => setPanel("read")} />}
      {panel === "style" && <StylePanel t={t} engine={engine} />}
      {panel === "read" && <ReadPanel t={t} lang={lang} engine={engine} />}
      {panel === "align" && <AlignPanel t={t} lang={lang} engine={engine} />}
      {panel === "audio" && <AudioPanel t={t} lang={lang} engine={engine} />}
      {panel === "picture" && <PicturePanel t={t} lang={lang} engine={engine} onScreen={() => { setPanel(null); changeScreen(); }} onFine={() => setPanel("fine")} />}
      {panel === "fine" && <FinePanel t={t} lang={lang} engine={engine} />}
      {panel === "chapters" && <ChaptersPanel t={t} engine={engine} />}
      {panel === "dsp" && <DspPanel t={t} />}
      {panel === "more" && <MorePanel t={t} engine={engine} onDetails={onDetails} close={() => setPanel(null)} />}
    </div>
  );
}

/** A film helye most (s), a lejátszósávéval azonos becsléssel; a motor állapotüzenetei között nem frissül. */
export const mediaPos = filmPos;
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
  const sound = useVideoStore((s) => hasSound(s.engine));
  if (ms === null || !sound) return null;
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

/** „nincs dekóder: E-AC-3”, ha a filmnek van hangja, de egyik sávja sem játszható le; különben "" */
function soundless(engine: VideoStateMessage, t: T): string {
  const all = tracksOf(engine, "audio");
  if (hasSound(engine) || all.length === 0 || all.some((x) => x.playable !== false)) return "";
  return t("video.noDecoder", { codec: [...new Set(all.map((x) => codecName(x.codec)))].join(", ") });
}

/** Részletek a kép bal felső sarkában; lejátszás közben is nyitva maradhat. */
export function DetailsCard({ t, onClose }: { t: T; onClose: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const engine = useVideoStore((s) => s.engine);
  const live = useVideoStore((s) => s.live);
  const file = useVideoStore((s) => s.file);
  const dspMs = useSystemStore((s) => s.lastStatus?.path?.dspMs);
  const rate = useSystemStore((s) => s.lastStatus?.sr);
  const experimental = useSystemStore((s) => s.lastStatus?.platform === "macos");
  if (!engine) return null;
  const audio = tracksOf(engine, "audio").find((x) => x.id === engine.aid);
  const ch = audio?.channels ?? 0;
  const together = live.avsyncMs !== null && Math.abs(live.avsyncMs) < AV_TOGETHER_MS;
  const slow = live.slow;
  const rows: Array<[string, string, boolean?]> = [
    [t("video.d.file"), [file.container.split(",")[0]!.toUpperCase(), fileSize(file.bytes, lang)].filter(Boolean).join(" · ")],
    [t("video.pic"), specParts(engine, t).join(" · ")],
    [t("video.d.decoding"), engine.hwdec ? [t("video.hw"), engine.gpu].filter(Boolean).join(" · ") : t("video.sw")],
    [t("video.d.sound"), audio ? `${codecName(audio.codec)} ${channelsName(ch)}${ch > 2 ? ` → ${t("video.d.stereo")}` : ""}${rate ? ` · ${local(rate / 1000, lang, rate % 1000 ? 1 : 0)} kHz` : ""}` : soundless(engine, t)],
    [t("video.d.dspDelay"), typeof dspMs === "number" && audio ? (together ? t("video.d.compensated", { ms: Math.round(dspMs) }) : `${Math.round(dspMs)} ms`) : ""],
    [t("video.d.avOffset"), live.avsyncMs === null || !audio ? "" : `${Math.round(live.avsyncMs)} ms`],
    [t("video.d.dropped"), String(live.dropped), slow],
  ];
  return (
    <section className="aq-vid-details" aria-label={t("meas.details")} data-testid="video-details">
      <header>
        <strong>{t("meas.details")}</strong>
        {experimental && <span className="aq-vid-exp" data-testid="video-experimental">{t("rmic.experimental")}</span>}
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
      {slow && <p className="aq-vid-hint" data-warn="true">{t(file.slowDecoder ? "video.d.slowDecoder" : "video.d.slow")}</p>}
      {experimental && <p className="aq-vid-hint">{t("video.expText")}</p>}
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
  const keys = useKeysStore((s) => s.keys);
  const withKey = (name: string, combo: string) => (combo ? `${name} ( ${keyLabel(combo, t("key.space"))} )` : name);
  const set = useVideoStore((s) => s.set);
  return (
    <div className="aq-vid-step" role="group" aria-label={t("video.frameStep")} data-testid="video-step">
      <button type="button" className="aq-vid-btn" aria-label={t("video.framePrev")} title={withKey(t("video.framePrev"), keys.framePrev)} onClick={() => set("step", -1)} data-testid="btn-video-step-prev">
        <ChevronLeft size={14} aria-hidden="true" /><b>{t("video.frameStep")}</b>
      </button>
      <output className="aq-vid-time" data-testid="video-frame">{t("video.frameN", { n: frame.toLocaleString(lang) })}</output>
      <button type="button" className="aq-vid-btn" aria-label={t("video.frameNext")} title={withKey(t("video.frameNext"), keys.frameNext)} onClick={() => set("step", 1)} data-testid="btn-video-step-next">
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
  const lost = useVideoStore((s) => s.lostScreen);
  const engine = useVideoStore((s) => (s.engine?.token === s.hereToken ? s.engine : null));
  // melyik kodek miatt nincs hang; "" = van, vagy a film eleve néma
  const silent = engine && soundless(engine, (_k, v) => String(v?.codec ?? ""));
  const [silentClosed, setSilentClosed] = useState(0);
  const codecGuide = useVideoStore((s) => s.codecGuide);
  // melyik megnyitásnál és miért nyitották ki a kodeklapot
  const [guide, setGuide] = useState<{ token: number; reason: "sound" | "slow" } | null>(null);
  const guideCodec = guide?.reason === "slow" ? "H.264" : codecName("eac3");
  const canFill = Boolean(silent) && engine !== null && soundFillable(codecGuide, tracksOf(engine, "audio").map((x) => x.codec ?? ""));
  const slow = useVideoStore((s) => s.live.slow);
  const slowDecoder = useVideoStore((s) => s.file.slowDecoder);
  const [slowClosed, setSlowClosed] = useState(0);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const loop = useSystemStore((s) => s.lastStatus?.loop);
  const stop = useSystemStore((s) => s.lastStatus?.stopAfter);
  const canLoop = loopFits(useDspStore((s) => s.caps), engine), canStop = useDspStore((s) => s.caps.includes("stop_after"));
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
  const text = toast && { pictures: "video.snapshotPictures", home: "video.snapshotHome", snapshotFailed: "video.snapshotFailed", subFileFailed: "video.subFileFailed", marked: "video.marked", audioFailed: "video.audioFailed" }[toast.kind];
  return (
    <div className="aq-vid-corner" role="status">
      {resumedAt > 0 && !resumeDone && (
        <div className="aq-vid-note" data-testid="video-resume">
          <span>{t("video.resumed", { time: formatDuration(resumedAt) })}</span>
          <button type="button" className="aq-vid-chip" onClick={() => { resumeSeen = token; setResumeDone(true); seekTo(0); }} data-testid="btn-video-from-start">{t("video.fromStart")}</button>
        </div>
      )}
      {canStop && stop?.mode === "time" && typeof stop.left === "number" && stop.left <= 60 && (
        <div className="aq-vid-note" data-testid="video-sleep-soon">
          <span>{t("video.sleepSoon")}</span>
          <button type="button" className="aq-vid-chip" onClick={() => sendEngineMessage({ type: "stop_after", mode: "time", minutes: minutesLeft(stop.left) + 15 })} data-testid="btn-video-sleep-more">{t("video.sleepMore")}</button>
        </div>
      )}
      {canLoop && loop && (
        <div className="aq-vid-note" data-quiet="" data-testid="video-loop-note">
          <span>{loop.b === undefined ? t("video.loopFrom", { a: formatDuration(loop.a) }) : t("video.loopRange", { a: formatDuration(loop.a), b: formatDuration(loop.b) })}</span>
          {loop.b === undefined && <button type="button" className="aq-vid-chip" onClick={stepLoop} data-testid="btn-video-loop-end">{t("video.loopEndHere")}</button>}
          <button type="button" className="aq-vid-chip" onClick={() => sendEngineMessage({ type: "loop_set", a: -1 })} data-testid="btn-video-loop-stop">{t("video.loopStop")}</button>
        </div>
      )}
      {slow && slowClosed !== token && (
        <div className="aq-vid-note" data-testid="video-slow">
          <span>{t(slowDecoder ? "video.d.slowDecoder" : "video.d.slow")}</span>
          {slowDecoder && codecGuide === "fedora" && (
            <button type="button" className="aq-vid-chip" onClick={() => setGuide({ token, reason: "slow" })} data-testid="btn-codec-guide-slow">{t("video.fed.help", { codec: "H.264" })}</button>
          )}
          <button type="button" className="aq-vid-x" aria-label={t("common.close")} title={t("common.close")} onClick={() => setSlowClosed(token)}>
            <X size={14} aria-hidden="true" />
          </button>
        </div>
      )}
      {silent && silentClosed !== token && (
        <div className="aq-vid-note" data-testid="video-no-audio">
          <span>{t("video.noSound", { codec: silent })}</span>
          {canFill && (
            <button type="button" className="aq-vid-chip" onClick={() => setGuide({ token, reason: "sound" })} data-testid="btn-codec-guide-sound">{t("video.fed.help", { codec: codecName("eac3") })}</button>
          )}
          <button type="button" className="aq-vid-x" aria-label={t("common.close")} title={t("common.close")} onClick={() => setSilentClosed(token)}>
            <X size={14} aria-hidden="true" />
          </button>
        </div>
      )}
      <Dialog.Root open={guide?.token === token} onOpenChange={(open) => { if (!open) setGuide(null); }}>
        <Dialog.Portal>
          <Dialog.Backdrop className="aq-dialog-backdrop" />
          <Dialog.Popup className="aq-dialog-popup" aria-label={t(GUIDE_TITLE[guide?.reason ?? "sound"], { codec: guideCodec })} data-testid="dialog-codec-guide">
            <CodecGuide reason={guide?.reason ?? "sound"} codec={guideCodec} t={t} onBack={() => setGuide(null)} />
          </Dialog.Popup>
        </Dialog.Portal>
      </Dialog.Root>
      {lost && (
        <div className="aq-vid-note" data-testid="video-screen-lost">
          <span>{t("video.scr.lost", { name: lost.startsWith("#") ? t("video.scr.n", { n: lost.slice(1) }) : lost })}</span>
          <button type="button" className="aq-vid-x" aria-label={t("common.close")} title={t("common.close")} onClick={() => useVideoStore.setState({ lostScreen: "" })}>
            <X size={14} aria-hidden="true" />
          </button>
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
