import { type PointerEvent, type ReactNode, useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { previewKey, useVideoStore } from "@/store/videoStore";

/** A csúszka fogójának fele: a húzható hely ennyivel beljebb kezdődik és végződik. */
const THUMB = 6.5;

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
export function VideoTimeline({ duration, children }: { duration: number; children: ReactNode }) {
  const film = useFilm();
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
  if (!film || duration <= 0) return <>{children}</>;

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
