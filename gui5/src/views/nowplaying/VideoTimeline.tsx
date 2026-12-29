import { type PointerEvent, type ReactNode, useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { LOOP_MIN, loopFits, previewKey, useVideoStore } from "@/store/videoStore";
import { sendEngineMessage } from "@/ws/session";

/** A csúszka fogójának fele: a húzható hely ennyivel beljebb kezdődik és végződik. */
const THUMB = 6.5;

const place = (t: number, duration: number) => `calc(${THUMB}px + (100% - ${2 * THUMB}px) * ${Math.min(1, Math.max(0, t / duration))})`;

/** Az ismételt részlet két fogantyúja: egérrel és nyilakkal (1 mp, Shifttel 5) húzható; elengedéskor megy ki az új hely. */
function LoopHandles({ duration }: { duration: number }) {
  const lang = useAppStore((s) => s.lang);
  const loop = useSystemStore((s) => s.lastStatus?.loop);
  const caps = useDspStore((s) => s.caps);
  const engine = useVideoStore((s) => s.engine);
  const can = loopFits(caps, engine);
  const [drag, setDrag] = useState<{ end: "a" | "b"; t: number } | null>(null);
  const boxRef = useRef<HTMLSpanElement | null>(null);
  if (!can || !loop) return null;
  const a = drag?.end === "a" ? drag.t : loop.a, b = drag?.end === "b" ? drag.t : loop.b;
  const clamp = (end: "a" | "b", t: number) =>
    end === "a" ? Math.min(Math.max(0, t), (loop.b ?? duration) - LOOP_MIN) : Math.max(Math.min(duration, t), loop.a + LOOP_MIN);
  const send = (end: "a" | "b", raw: number) => {
    const t = Math.round(clamp(end, raw) * 10) / 10;
    sendEngineMessage({ type: "loop_set", a: end === "a" ? t : loop.a, ...(end === "b" ? { b: t } : loop.b !== undefined ? { b: loop.b } : {}) });
  };
  const at = (clientX: number) => {
    const box = boxRef.current?.parentElement?.getBoundingClientRect();
    if (!box || box.width <= 2 * THUMB) return null;
    const f = (clientX - box.left - THUMB) / (box.width - 2 * THUMB);
    return (document.documentElement.dir === "rtl" ? 1 - f : f) * duration;
  };
  const handle = (end: "a" | "b", t: number) => (
    <button type="button" className="aq-vid-loop-end" role="slider" aria-label={translate(lang, end === "a" ? "video.loopA" : "video.loopB")}
      aria-valuemin={0} aria-valuemax={Math.round(duration)} aria-valuenow={Math.round(t)} aria-valuetext={formatDuration(t)} style={{ insetInlineStart: place(t, duration) }}
      onPointerDown={(e) => { e.preventDefault(); e.currentTarget.focus(); e.currentTarget.setPointerCapture?.(e.pointerId); setDrag({ end, t }); }}
      onPointerMove={(e) => { const to = drag?.end === end ? at(e.clientX) : null; if (to !== null) setDrag({ end, t: clamp(end, to) }); }}
      onPointerUp={() => { if (drag?.end === end && drag.t !== loop[end]) send(end, drag.t); setDrag(null); }}
      onPointerCancel={() => setDrag(null)}
      onKeyDown={(e) => {
        const dir = { ArrowLeft: -1, ArrowDown: -1, ArrowRight: 1, ArrowUp: 1 }[e.key];
        if (!dir) return;
        e.preventDefault();
        send(end, t + dir * (document.documentElement.dir === "rtl" && e.key.length > 7 ? -1 : 1) * (e.shiftKey ? 5 : 1));
      }}
      data-testid={`video-loop-${end}`}>
      {end.toUpperCase()}
    </button>
  );
  return (
    <span ref={boxRef} className="aq-vid-loop">
      {b !== undefined && <span className="aq-vid-loop-range" aria-hidden="true" style={{ insetInlineStart: place(a, duration), insetInlineEnd: `calc(100% - ${place(b, duration)})` }} />}
      {handle("a", a)}
      {b !== undefined && handle("b", b)}
    </span>
  );
}

/** A sorból most film megy (bárhol): csak ilyenkor változik a lejátszósáv idővonala; zenénél minden a régi. */
function useFilm() {
  return useVideoStore((s) => (s.engine && s.engine.status !== "idle" && s.engine.status !== "error" ? s.engine : null));
}

/** „0:38:04”, „38:04” vagy „90” -> másodperc; null: nem időpont. */
export function parseTime(text: string): number | null {
  const s = text.trim().replace(",", ".");
  if (!/^\d+(:\d{1,2}){0,2}(\.\d+)?$/.test(s)) return null;
  return s.split(":").reduce((sum, part) => sum * 60 + Number(part), 0);
}

/**
 * Az idővonal film közben: fejezetjelek, és rámutatásra kis kép az időponttal és a fejezet nevével. A kép csak abban az
 * ablakban van meg, amelyik a filmet játssza; máshol az időpont és a fejezet látszik.
 */
export function VideoTimeline({ duration, children, music = false }: { duration: number; children: ReactNode; music?: boolean }) {
  const film = useFilm();
  // zenénél csak a jelölések és az ismételt részlet jele kerül rá, és csak ha a motor tudja; kis kép és fejezet nincs
  const extras = useDspStore((s) => s.caps.includes("loop") || s.caps.includes("marks"));
  const here = useVideoStore((s) => s.hereToken !== 0 && s.hereToken === s.engine?.token);
  const boxRef = useRef<HTMLDivElement | null>(null);
  const [at, setAt] = useState<{ t: number; x: number } | null>(null);
  const src = useVideoStore((s) => (at ? (s.previews[previewKey(at.t, duration)] ?? "") : ""));
  const ask = useVideoStore((s) => s.askPreview);
  const [shown, setShown] = useState("");
  useEffect(() => {
    if (src) setShown(src);   // amíg az új kép készül, az előző marad: nem villog
  }, [src]);
  useEffect(() => { setShown(""); setAt(null); }, [film?.token]);
  const marks = useVideoStore((s) => s.marks?.items);
  if (duration <= 0 || !(film || (music && extras))) return <>{children}</>;
  const signs = (
    <>
      {marks?.map((m) => <u key={m.n} aria-hidden="true" style={{ insetInlineStart: place(m.t, duration) }} data-testid="video-mark-sign" />)}
      <LoopHandles duration={duration} />
    </>
  );
  if (!film) return <div className="aq-vid-timeline" data-testid="music-timeline">{children}{signs}</div>;

  const chapters = (film.chapters ?? []).filter((c) => c.t > 0.5 && c.t < duration - 0.5);
  const move = (e: PointerEvent) => {
    const b = boxRef.current?.getBoundingClientRect();
    if (!b || b.width <= 2 * THUMB || e.pointerType === "touch") return;
    const x = Math.min(b.width - THUMB, Math.max(THUMB, e.clientX - b.left));
    const f = (x - THUMB) / (b.width - 2 * THUMB);
    const t = (document.documentElement.dir === "rtl" ? 1 - f : f) * duration;
    setAt({ t, x });
    if (here) ask(t, duration);
  };
  const name = at ? (film.chapters ?? []).reduce((n, c) => (c.t <= at.t ? c.title : n), "") : "";
  return (
    <div ref={boxRef} className="aq-vid-timeline" onPointerMove={move} onPointerLeave={() => setAt(null)} data-testid="video-timeline">
      {children}
      {chapters.map((c) => (
        <i key={c.t} aria-hidden="true" style={{ insetInlineStart: `calc(${THUMB}px + (100% - ${2 * THUMB}px) * ${c.t / duration})` }} data-testid="video-chapter-mark" />
      ))}
      {signs}
      {at && (
        <div className="aq-vid-preview" style={{ left: `clamp(124px, ${at.x}px, calc(100% - 124px))` }} aria-hidden="true" data-testid="video-preview">
          {here && (shown ? <img src={shown} alt="" /> : <span className="aq-vid-preview-empty" />)}
          <span className="aq-vid-preview-text">
            <b>{formatDuration(at.t)}</b>
            {name && <span dir="auto">{name}</span>}
          </span>
        </div>
      )}
    </div>
  );
}

/** Az eltelt idő a lejátszósávban; film közben kattintásra átírható: Enter odaugrik, Esc visszalép. */
export function TimeField({ pos, className, testId, canSeek }: { pos: number; className: string; testId: string; canSeek: boolean }) {
  const film = useFilm();
  const lang = useAppStore((s) => s.lang);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const [text, setText] = useState<string | null>(null);
  const [bad, setBad] = useState(false);
  const label = translate(lang, "video.jump");
  if (!film || !canSeek) return <span className={className} data-testid={testId}>{formatDuration(pos)}</span>;
  if (text === null) {
    return (
      <button type="button" className={`${className} aq-vid-timebtn`} aria-label={`${label}: ${formatDuration(pos)}`} title={label}
        onClick={() => { setBad(false); setText(formatDuration(pos)); }} data-testid={testId}>
        {formatDuration(pos)}
      </button>
    );
  }
  return (
    <input
      className={`${className} aq-vid-timeinput`}
      value={text}
      autoFocus
      inputMode="numeric"
      aria-label={label}
      aria-invalid={bad}
      data-stage-panel=""
      onFocus={(e) => e.target.select()}
      onChange={(e) => { setBad(false); setText(e.target.value); }}
      onBlur={() => setText(null)}
      onKeyDown={(e) => {
        e.stopPropagation();
        if (e.key === "Escape") setText(null);
        if (e.key !== "Enter") return;
        const t = parseTime(text);
        if (t === null) { setBad(true); return; }
        seekTo(t);
        setText(null);
      }}
      data-testid={`${testId}-input`}
    />
  );
}
