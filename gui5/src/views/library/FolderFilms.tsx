import { Clapperboard, Play } from "lucide-react";
import { memo, useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate, type LangCode } from "@/i18n";
import { usePlayerStore, type FolderFilm } from "@/store/playerStore";
import { FilmThumb } from "@/views/nowplaying/VideoQueue";

/** Egyszerre ennyi film kártyája épül fel; görgetéskor jön a következő adag. */
export const FILMS_PAGE = 120;

/** Igaz lesz, amint az elem a látható rész közelébe ér (figyelő nélküli környezetben azonnal). */
function useNear<T extends HTMLElement>(margin: string) {
  const ref = useRef<T | null>(null);
  const [near, setNear] = useState(typeof IntersectionObserver === "undefined");
  useEffect(() => {
    if (near || !ref.current) return;
    const io = new IntersectionObserver((es) => { if (es.some((e) => e.isIntersecting)) setNear(true); }, { rootMargin: margin });
    io.observe(ref.current);
    return () => io.disconnect();
  }, [near, margin]);
  return [ref, near] as const;
}

const FilmCard = memo(function FilmCard({ film, lang }: { film: FolderFilm; lang: LangCode }) {
  const playFilms = usePlayerStore((s) => s.playFilms);
  // a kép csak a látható kártyához készül: egy kép elkészítése időbe telik
  const [ref, near] = useNear<HTMLButtonElement>("120px");
  const part = film.position > 0 && film.duration > 0;
  const left = Math.max(1, Math.ceil((film.duration - film.position) / 60));
  const info = part
    ? left >= 60
      ? translate(lang, "video.leftHM", { h: Math.floor(left / 60), m: left % 60 })
      : translate(lang, "video.leftM", { m: left })
    : film.duration > 0
      ? formatDuration(film.duration)
      : "";
  return (
    <button ref={ref} type="button" className="aq-zt-film" title={film.title} onClick={() => playFilms([film.id])} data-testid="folder-film">
      <span className="aq-zt-film-kep">
        {near ? <FilmThumb id={film.id} library /> : <span className="aq-vid-thumb" aria-hidden="true"><Clapperboard size={13} /></span>}
        <em aria-hidden="true"><Play size={17} /></em>
        {part && <i aria-hidden="true"><i style={{ width: `${Math.min(100, (100 * film.position) / film.duration)}%` }} /></i>}
      </span>
      <b dir="auto">{film.title}</b>
      <small>{info}</small>
    </button>
  );
});

/** A következő adag kérése, amikor a lista vége a látható rész közelébe ér. */
function More({ onNear }: { onNear: () => void }) {
  const [ref, near] = useNear<HTMLSpanElement>("600px");
  useEffect(() => { if (near) onNear(); }, [near, onNear]);
  return <span ref={ref} aria-hidden="true" />;
}

/** Egy mappa filmjei kis képpel; kattintásra a film indul, onnan, ahol abbamaradt (elfogadott rajz, 2026-12-28). */
export function FolderFilms({ films, lang }: { films: readonly FolderFilm[]; lang: LangCode }) {
  const [pages, setPages] = useState(1);
  const shown = pages * FILMS_PAGE;
  const next = useRef(() => setPages((n) => n + 1)).current;
  return (
    <section aria-label={translate(lang, "lib.filmsTitle")} data-testid="folder-films">
      <h3 className="aq-zt-resz">{translate(lang, "lib.filmsTitle")} <small>{translate(lang, "lib.films", { n: films.length })}</small></h3>
      <div className="aq-zt-filmek">
        {films.slice(0, shown).map((f) => <FilmCard key={f.id} film={f} lang={lang} />)}
        {shown < films.length && <More key={pages} onNear={next} />}
      </div>
    </section>
  );
}
