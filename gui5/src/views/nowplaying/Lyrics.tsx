import { comboOf, ownerOf } from "@/store/keysStore";
import { LocateFixed } from "lucide-react";
import { type KeyboardEvent, memo, useCallback, useEffect, useLayoutEffect, useRef, useState } from "react";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { type LyricsDoc, lineAt, useLyricsStore } from "@/store/lyricsStore";
import { usePlayerStore } from "@/store/playerStore";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** A szóló sor közepe a látható rész ennyied részénél áll. */
const ANCHOR = 0.4;
const SCROLL_MS = 200;
/** Számváltáskor eddig várunk az új szám szövegére, mielőtt visszaállna a nagy borító (különben egy pillanatra ugrana). */
export const LYRICS_GRACE_MS = 1800;

/**
 * A megjeleníthető szöveg. `doc`: a mostani számé (null: nincs, vagy még nem jött meg); `waiting`: az előző számnak volt
 * szövege, és a mostanira még várunk.
 */
export function useCurrentLyrics(): { doc: LyricsDoc | null; waiting: boolean } {
  const stored = useLyricsStore((s) => s.doc);
  const available = usePlayerStore((s) => s.media.available);
  const doc = available && stored && stored.lines.length > 0 ? stored : null;
  const has = doc !== null;
  // Már a renderben, nem effektben: különben a gombok egy pillanatra kikerülnének a lapról, és a fókusz elveszne
  const [had, setHad] = useState(has);
  const [waiting, setWaiting] = useState(false);
  if (had !== has) {
    setHad(has);
    setWaiting(!has && available);
  }
  useEffect(() => {
    if (!waiting) return;
    const id = setTimeout(() => setWaiting(false), LYRICS_GRACE_MS);
    return () => clearTimeout(id);
  }, [waiting]);
  return { doc, waiting: waiting && !has && available };
}

/**
 * A szóló sor indexe a motor által küldött helyből; a következő sor kezdetére időzít, nem folyamatosan számol. A
 * tárolóra közvetlenül figyel, így csak sorváltáskor van újrarajzolás, nem minden állapotüzenetnél.
 */
function useActiveLine(doc: LyricsDoc): number {
  const occluded = useAppStore((s) => s.occluded);
  const [active, setActive] = useState(-1);
  const prevRef = useRef<{ id: string; line: number }>({ id: "", line: -1 });

  useLayoutEffect(() => {
    let timer: ReturnType<typeof setTimeout> | undefined;
    const update = () => {
      clearTimeout(timer);
      const { media, mediaSwitchPos: switchPos } = usePlayerStore.getState();
      const running = media.playing && switchPos === null;
      const pos = switchPos ?? media.position + (running ? Math.max(0, (Date.now() - media.positionAtMs) / 1000) : 0);
      const line = lineAt(doc.lines, pos, prevRef.current.id === doc.id ? prevRef.current.line : -1);
      prevRef.current = { id: doc.id, line };
      setActive(line);
      const next = doc.lines[line + 1]?.t;
      if (running && !occluded && next !== undefined) {
        timer = setTimeout(update, Math.min(60000, Math.max(5, (next - pos) * 1000 + 2)));
      }
    };
    update();
    const unsubscribe = usePlayerStore.subscribe((s, p) => {
      if (s.media !== p.media || s.mediaSwitchPos !== p.mediaSwitchPos) update();
    });
    return () => {
      unsubscribe();
      clearTimeout(timer);
    };
  }, [doc, occluded]);

  return active;
}

/**
 * Egy sor szövege; a második sortól (pl. fordítás) kisebb betűvel, saját írásiránnyal. Az első rész iránya a gombé
 * (dir="auto"): saját dir mellett a gomb nem venné figyelembe a szövegét, és a jelölője a rossz oldalra kerülne.
 */
function LineText({ text }: { text: string }) {
  return text.split("\n").map((part, i) => (
    <span key={i} className={i ? "aq-ly-sub" : undefined} dir={i ? "auto" : undefined}>
      {part}
    </span>
  ));
}

interface RowProps {
  index: number;
  text: string;
  active: boolean;
  tabStop: boolean;
  canSeek: boolean;
  pauseLabel: string;
  seekHint: string;
  onPick: (i: number) => void;
  onEnter: (i: number) => void;
}

/** Egy sor gombja. Memoizált: sorváltáskor csak az érintett sorok rajzolódnak újra, nem az egész szöveg. */
const LyricRow = memo(function LyricRow({ index, text, active, tabStop, canSeek, pauseLabel, seekHint, onPick, onEnter }: RowProps) {
  return (
    <li>
      <button
        type="button"
        className="aq-ly-line"
        dir="auto"
        data-active={active || undefined}
        data-pause={text ? undefined : "true"}
        aria-current={active ? "true" : undefined}
        aria-label={text ? undefined : pauseLabel}
        aria-disabled={!canSeek || undefined}
        tabIndex={tabStop ? 0 : -1}
        onFocus={() => onEnter(index)}
        onClick={() => onPick(index)}
        title={canSeek ? seekHint : undefined}
        data-testid={`lyrics-line-${index}`}
      >
        {text ? <LineText text={text} /> : <span aria-hidden="true">♪</span>}
      </button>
    </li>
  );
});

const isSpace = (e: KeyboardEvent) => e.key === " " || e.code === "Space";

/**
 * Időzített szöveg: a szóló sor kiemelve, a lista vele együtt mozog. Ha a felhasználó görget vagy a billentyűkkel
 * lépked, a követés megáll, amíg a „Vissza a szóló sorhoz” gombbal vagy egy sor kiválasztásával vissza nem kapcsolja.
 * Az egész lista egyetlen Tab-megálló (↑ ↓ Home End, Enter: odateker). A Szóköz itt is lejátszás / szünet, mint a lapon
 * máshol. A felolvasó a sorokat nem mondja magától, mert a zenére beszélne.
 */
const SyncedLyrics = memo(function SyncedLyrics({ doc }: { doc: LyricsDoc }) {
  const lang = useAppStore((s) => s.lang);
  const active = useActiveLine(doc);
  const canSeek = usePlayerStore((s) => s.media.can.seek && s.media.duration > 0);
  const seekTo = usePlayerStore((s) => s.seekTo);
  const togglePlay = usePlayerStore((s) => s.togglePlay);
  const reduced = useReducedMotion();
  const lowGfx = useAppStore((s) => s.gfxMode) === "low";
  const windowRef = useRef<HTMLDivElement | null>(null);
  const listRef = useRef<HTMLUListElement | null>(null);
  const [following, setFollowing] = useState(true);
  const [cursor, setCursor] = useState<number | null>(null);

  const align = useCallback((line: number, animate: boolean) => {
    const win = windowRef.current;
    const list = listRef.current;
    if (!win || !list) return;
    const el = list.children[Math.max(0, line)] as HTMLElement | undefined;
    if (!el) return;
    const before = win.scrollTop;
    win.scrollTop = list.offsetTop + el.offsetTop + el.offsetHeight / 2 - win.clientHeight * ANCHOR;
    const delta = win.scrollTop - before;
    // Csak a transform mozog (R2). Nagy ugrásnál (tekerés) nincs mozgás: végigfutna az egész szövegen.
    if (animate && delta !== 0 && Math.abs(delta) < win.clientHeight && typeof list.animate === "function") {
      list.animate([{ transform: `translateY(${delta}px)` }, { transform: "none" }], {
        duration: SCROLL_MS,
        easing: "cubic-bezier(0.2, 0, 0, 1)",
      });
    }
  }, []);

  // Új szöveg: elölről, követéssel
  const [shownId, setShownId] = useState(doc.id);
  if (shownId !== doc.id) {
    setShownId(doc.id);
    setFollowing(true);
    setCursor(null);
  }

  const still = reduced || lowGfx;
  const alignedRef = useRef("");
  useLayoutEffect(() => {
    if (!following) return;
    align(active, alignedRef.current === doc.id && !still);
    alignedRef.current = doc.id;
  }, [active, following, doc.id, still, align]);

  // Átméretezéskor (ablak, DSP-sáv) a sorok másképp törnek: a szóló sor a helyén marad
  const followRef = useRef({ following, active });
  followRef.current = { following, active };
  useEffect(() => {
    const win = windowRef.current;
    if (!win || typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(() => {
      if (followRef.current.following) align(followRef.current.active, false);
    });
    ro.observe(win);
    return () => ro.disconnect();
  }, [align]);

  const browse = () => setFollowing(false);
  const pick = useCallback(
    (i: number) => {
      const at = doc.lines[i]?.t;
      if (at !== undefined && canSeek) seekTo(at);
      setCursor(null);
      setFollowing(true);
    },
    [doc, canSeek, seekTo],
  );

  const focusLine = (i: number) => {
    browse();
    setCursor(i);
    const btn = listRef.current?.children[i]?.querySelector<HTMLElement>("button");
    btn?.focus({ preventScroll: true });
    align(i, !still);
  };
  const onKeyDown = (e: KeyboardEvent<HTMLUListElement>) => {
    if (isSpace(e)) {
      // A gomb a Szóközre kattintana, vagyis egérkattintás után szünet helyett visszatekerne
      e.preventDefault();
      if (!e.repeat && ownerOf(comboOf(e.nativeEvent) ?? "") === "play") togglePlay();
      return;
    }
    const from = cursor ?? Math.max(0, active);
    const to =
      e.key === "ArrowDown" ? Math.min(doc.lines.length - 1, from + 1)
      : e.key === "ArrowUp" ? Math.max(0, from - 1)
      : e.key === "Home" ? 0
      : e.key === "End" ? doc.lines.length - 1
      : null;
    if (to !== null) {
      e.preventDefault();
      focusLine(to);
    } else if (e.key === "PageDown" || e.key === "PageUp") browse();
  };

  const tabStop = cursor ?? Math.max(0, active);
  const pauseLabel = translate(lang, "lyrics.instrumental");
  const seekHint = translate(lang, "lyrics.seekHint");
  return (
    <>
      <div
        ref={windowRef}
        className="aq-ly-window"
        onWheel={(e) => {
          if (e.deltaY !== 0 && !e.ctrlKey) browse();
        }}
        onTouchMove={browse}
        // A görgetősáv húzása: ilyenkor maga az ablak a célpont, nem egy sor
        onPointerDown={(e) => {
          if (e.target === e.currentTarget) browse();
        }}
        data-testid="lyrics-window"
      >
        <ul
          ref={listRef}
          className="aq-ly-lines"
          aria-label={translate(lang, "lyrics.title")}
          onKeyDown={onKeyDown}
          // Van böngésző, amely a gombot a Szóköz felengedésekor nyomja meg
          onKeyUp={(e) => {
            if (isSpace(e)) e.preventDefault();
          }}
          onBlur={(e) => {
            if (!e.currentTarget.contains(e.relatedTarget as Node | null)) setCursor(null);
          }}
        >
          {doc.lines.map((l, i) => (
            <LyricRow
              key={i}
              index={i}
              text={l.text}
              active={i === active}
              tabStop={i === tabStop}
              canSeek={canSeek}
              pauseLabel={pauseLabel}
              seekHint={seekHint}
              onPick={pick}
              onEnter={setCursor}
            />
          ))}
        </ul>
      </div>
      {!following && (
        <button
          type="button"
          className="aq-btn aq-ly-back"
          onClick={() => {
            setCursor(null);
            setFollowing(true);
          }}
          data-testid="btn-lyrics-follow"
        >
          <LocateFixed size={14} aria-hidden="true" />
          <span>{translate(lang, "lyrics.back")}</span>
        </button>
      )}
    </>
  );
});

/** Időzítés nélküli szöveg: görgethető, kiemelés nélkül. */
const PlainLyrics = memo(function PlainLyrics({ doc }: { doc: LyricsDoc }) {
  const lang = useAppStore((s) => s.lang);
  const ref = useRef<HTMLDivElement | null>(null);
  useLayoutEffect(() => {
    if (ref.current) ref.current.scrollTop = 0;
  }, [doc.id]);
  return (
    <div
      ref={ref}
      className="aq-ly-window aq-ly-plain"
      role="region"
      aria-label={translate(lang, "lyrics.title")}
      tabIndex={0}
      data-testid="lyrics-plain"
    >
      {doc.lines.map((l, i) => (
        <p key={i} dir="auto">
          {l.text || "\u00a0"}
        </p>
      ))}
    </div>
  );
});

/** A szöveg a mostani számhoz; `null` alatt üres (számváltás), illetve a `none` felirat látszik. */
export function LyricsText({ doc, t, none }: { doc: LyricsDoc | null; t: T; none?: boolean }) {
  if (!doc) {
    return (
      <div className="aq-ly-window aq-ly-empty" data-testid="lyrics-empty">
        {none ? t("lyrics.none") : null}
      </div>
    );
  }
  return doc.synced ? <SyncedLyrics doc={doc} /> : <PlainLyrics doc={doc} />;
}

/** „LRC-fájlból · időzített” – honnan jön a szöveg, és követi-e a zenét. */
export function lyricsSourceText(doc: LyricsDoc, t: T): string {
  const from = doc.source === "lrc" ? t("lyrics.srcLrc") : doc.source === "txt" ? t("lyrics.srcTxt") : t("lyrics.srcTag");
  return `${from} · ${doc.synced ? t("lyrics.synced") : t("lyrics.unsynced")}`;
}
