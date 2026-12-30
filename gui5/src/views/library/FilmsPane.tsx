import { useCallback, useEffect, useLayoutEffect, useMemo, useRef, useState, type ReactNode } from "react";
import { ArrowLeft, Check, ChevronRight, Eye, EyeOff, Folder, FolderCog, ListPlus, Play, RotateCcw, Search } from "lucide-react";
import { Menu } from "@base-ui/react/menu";
import { ActionItems, ActionMenu, contextMenuProps, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import {
  dropFilmPaging,
  episodeName,
  episodesOf,
  filmTarget,
  markWatched,
  playEpisodes,
  seriesTarget,
  useFilmStore,
  type FilmsMode,
  type LibraryFilm,
  type LibrarySeries,
} from "@/store/filmStore";
import { targetKey, type LibraryTarget } from "@/store/libraryTargets";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { filmLeftText } from "@/utils/filmLeft";
import { FILMS_PAGE, LibraryThumb, More } from "./FolderFilms";
import { listEntries, menuTargets, SelectBox, SelectionBar, targetEntries, useMenuCtx, useSelection, type Selection } from "./libraryMenu";

type T = (key: string, vars?: Record<string, string | number>) => string;
const MODES: ReadonlyArray<{ id: FilmsMode; key: string }> = [
  { id: "shelves", key: "lib.viewShelves" },
  { id: "list", key: "lib.viewList" },
  { id: "folders", key: "lib.viewFolders" },
];
/** A polcok nagy kártyájának legkisebb szélessége és a rés (px), a zenetar.css szerint (.aq-zt-fnagy). */
const CARD_W = 236;
const CARD_GAP = 10;

/** A Filmek fül eszközei a nézet felső sorában: kereső és a három elrendezés váltója (a választás megmarad). */
export function FilmTools() {
  const lang = useAppStore((s) => s.lang);
  const { query, mode, setQuery, setMode } = useFilmStore();
  const t: T = (key, vars) => translate(lang, key, vars);
  return (
    <>
      <label className="aq-zt-kereso aq-zt-kereso-film">
        <Search size={14} aria-hidden="true" />
        <input type="search" value={query} onChange={(e) => setQuery(e.target.value)} placeholder={t("lib.filmsSearch")} aria-label={t("lib.filmsSearch")} data-testid="lib-film-search" />
      </label>
      <div className="aq-seg" role="group" aria-label={t("lib.viewLabel")}>
        {MODES.map((m) => (
          <button key={m.id} type="button" aria-pressed={mode === m.id} onClick={() => setMode(m.id)} data-testid={`btn-films-view-${m.id}`}>
            {t(m.key)}
          </button>
        ))}
      </div>
    </>
  );
}

const percent = (f: LibraryFilm) => (f.position > 0 && f.duration > 0 ? Math.min(100, (100 * f.position) / f.duration) : 0);

/** „1. évad 5. rész”; egyetlen évadnál csak „5. rész”; sorszám nélküli résznél a címe. */
export function episodeText(t: T, f: LibraryFilm, s: LibrarySeries): string {
  if (!f.episode) return f.title;
  return f.season && s.seasons.length > 1 ? t("lib.epSeason", { s: f.season, e: f.episode }) : t("lib.ep", { e: f.episode });
}

/** A rész neve a sorozatán belül: „5. A fagyott kötél”, saját cím nélkül „5. rész”. */
function partTitle(t: T, f: LibraryFilm, s: LibrarySeries): string {
  const own = episodeName(f.title, s.name);
  if (!f.episode) return own || f.title;
  return own ? (/^\d/.test(own) ? own : `${f.episode}. ${own}`) : t("lib.ep", { e: f.episode });
}

/** Film adatsora: hátralévő idő, vagy a hossza; megnézettnél ez is ott áll. */
function filmInfo(lang: LangCode, t: T, f: LibraryFilm): string {
  if (f.position > 0) return f.duration > 0 ? filmLeftText(lang, f.duration, f.position) : formatDuration(f.position);
  return [f.duration > 0 ? formatDuration(f.duration) : "", f.watched ? t("lib.watched") : ""].filter(Boolean).join(" · ");
}

/** Minden, amit egy film vagy sorozat tud: a kártyák, a lista sorai és a részletek közös adata. */
interface Entry {
  key: string;
  target: LibraryTarget;
  /** Ennek a filmnek a képe látszik */
  image: string;
  title: string;
  info: string;
  /** Második sor (sorozatnál: mi következik) */
  next?: string;
  percent: number;
  play: () => void;
  menu: () => ActionMenuEntry[];
  series?: LibrarySeries;
  film?: LibraryFilm;
}

function useEntries(sel: { current: Selection | null }) {
  const lang = useAppStore((s) => s.lang);
  const ctx = useMenuCtx();
  const films = useFilmStore((s) => s.films);
  const series = useFilmStore((s) => s.series);
  const playFilms = usePlayerStore((s) => s.playFilms);

  return useMemo(() => {
    const t: T = (key, vars) => translate(lang, key, vars);
    const parts = new Map(series.map((s) => [s.id, episodesOf(films, s.id)]));
    const seriesById = new Map(series.map((s) => [s.id, s]));

    const byId = new Map(films.map((f) => [f.id, f]));
    /** Megnézettnek jelölés, illetve a levétele; részben megnézett sorozatnál és kijelölésnél mindkettő választható */
    const watch = (targets: readonly LibraryTarget[]): ActionMenuEntry[] => {
      const ids = [...new Set(targets.flatMap((x) => x.ids ?? [x.id]))].filter((id) => byId.has(id));
      const seen = ids.filter((id) => byId.get(id)!.watched), rest = ids.filter((id) => !byId.get(id)!.watched);
      return [
        ...(rest.length > 0 ? [{ id: "watched", label: t("lib.markWatched"), icon: <Eye size={13} />, separatorBefore: true, onSelect: () => markWatched(rest, true) }] : []),
        ...(seen.length > 0 ? [{ id: "unwatched", label: t("lib.markUnwatched"), icon: <EyeOff size={13} />, separatorBefore: rest.length === 0, onSelect: () => markWatched(seen, false) }] : []),
      ];
    };

    const menu = (target: LibraryTarget, play: () => void, x: { label?: string; again?: () => void }) => (): ActionMenuEntry[] => {
      const many = sel.current ? menuTargets(sel.current, target) : [target];
      const one = many.length === 1;
      const out = targetEntries(many, ctx, { play: one ? play : undefined, onSelect: () => sel.current?.toggle(target) });
      out.splice(out.length - 1, 0, ...watch(many));   // a „Kijelölés” elé
      if (!one) return out;
      if (x.label) out[0] = { ...out[0]!, label: x.label };
      if (x.again) out.splice(1, 0, { id: "again", label: t("video.fromStart"), icon: <RotateCcw size={13} />, onSelect: x.again });
      return out;
    };

    /** `inSeries`: a sorozat részei közt áll (csak a saját címe kell), egyébként a sorozat neve a cím */
    const ofFilm = (f: LibraryFilm, inSeries = false): Entry => {
      const s = f.series ? seriesById.get(f.series) : undefined;
      const all = s ? parts.get(s.id)! : [];
      const target = filmTarget(f);
      const play = () => (s ? playEpisodes(all, f.id) : playFilms([f.id]));
      const again = f.position > 0 ? () => playEpisodes(s ? all : [f], f.id, true) : undefined;
      const own = s ? episodeName(f.title, s.name) : "";
      return {
        key: targetKey(target),
        target,
        image: f.id,
        title: !s ? f.title : inSeries ? own || (f.episode ? t("lib.ep", { e: f.episode }) : f.title) : s.name,
        info: s && !inSeries ? [episodeText(t, f, s), filmInfo(lang, t, f)].filter(Boolean).join(" · ") : filmInfo(lang, t, f),
        percent: percent(f),
        play,
        menu: menu(target, play, { label: f.position > 0 ? `${t("video.resumeRow")} · ${formatDuration(f.position)}` : undefined, again }),
        film: f,
        series: s,
      };
    };

    const ofSeries = (s: LibrarySeries): Entry => {
      const all = parts.get(s.id) ?? [];
      const next = all.find((f) => f.id === s.next);
      const begun = s.watched > 0 || all.some((f) => f.position > 0);
      const target = seriesTarget(s, all);
      const play = () => playEpisodes(all, next?.id ?? all[0]?.id);
      return {
        key: targetKey(target),
        target,
        image: (next ?? all[0])?.id ?? "",
        title: s.name,
        info: [s.seasons.some((x) => x.season > 0) ? t("lib.seasonsN", { n: s.seasons.length }) : "", t("lib.partsN", { n: s.count })].filter(Boolean).join(" · "),
        next: !next ? t("lib.allWatched") : begun ? t("lib.nextUp", { ep: episodeText(t, next, s) }) : t("lib.notStarted"),
        percent: s.count > 0 ? (100 * s.watched) / s.count : 0,
        play,
        menu: menu(target, play, { label: next && begun ? t("lib.resumeEp", { ep: episodeText(t, next, s) }) : undefined, again: begun ? () => playEpisodes(all, all[0]?.id, true) : undefined }),
        series: s,
      };
    };
    return { t, lang, ctx, films, series, parts, ofFilm, ofSeries, watch };
  }, [lang, ctx, films, series, playFilms, sel]);
}
type Entries = ReturnType<typeof useEntries>;

/** Film vagy sorozat kártyája. A sorozat képe mögött két lap látszik, és a részleteit nyitja; a film elindul. */
function Card({ e, selection, stacked, selected, onOpen, testId }: { e: Entry; selection: Selection; stacked?: boolean; selected?: boolean; onOpen?: () => void; testId?: string }) {
  const lang = useAppStore((s) => s.lang);
  const more = translate(lang, "lib.more");
  return (
    <div className="aq-zt-fkartya aq-zt-jelolheto aq-zt-ramutato" data-picked={selection.has(e.target) || undefined} data-selected={selected ? "true" : undefined} {...contextMenuProps(more, e.menu)}>
      <button
        type="button"
        className="aq-zt-film"
        title={e.film?.title ?? e.title}
        aria-current={selected ? "true" : undefined}
        onClick={(ev) => { if (!selection.click(ev, e.target)) (onOpen ?? e.play)(); }}
        data-testid={testId ?? (stacked ? "films-series" : "films-film")}
      >
        <span className="aq-zt-fkoteg" data-stacked={stacked || undefined}>
          <span className="aq-zt-film-kep">
            <LibraryThumb id={e.image} />
            {!onOpen && <em aria-hidden="true"><Play size={17} /></em>}
            {e.percent > 0 && <i aria-hidden="true"><i style={{ width: `${e.percent}%` }} /></i>}
          </span>
        </span>
        <b dir="auto">{e.title}</b>
        <small>{e.info}</small>
        {e.next && <small className="aq-zt-fkov">{e.next}</small>}
      </button>
      <SelectBox selection={selection} target={e.target} />
      <span className="aq-zt-fkartya-menu aq-zt-rejtett"><ActionMenu ariaLabel={more} entries={e.menu} /></span>
    </div>
  );
}

/** Hány nagy kártya fér egy sorba; mérés nélküli környezetben az összes. */
function useColumns() {
  const ref = useRef<HTMLDivElement | null>(null);
  const [cols, setCols] = useState(Infinity);
  useLayoutEffect(() => {
    const el = ref.current;
    if (!el || typeof ResizeObserver === "undefined") return;
    const measure = () => { if (el.clientWidth > 0) setCols(Math.max(1, Math.floor((el.clientWidth + CARD_GAP) / (CARD_W + CARD_GAP)))); };
    measure();
    const ro = new ResizeObserver(measure);
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  return [ref, cols] as const;
}

/** Egy polc: egy sornyi kártya, a „Mind” gombbal az összes. Kereséskor minden találat látszik. */
function Shelf({ title, entries, all, t, children }: { title: string; entries: Entry[]; all: boolean; t: T; children: (e: Entry) => ReactNode }) {
  const [ref, cols] = useColumns();
  const [open, setOpen] = useState(false);
  if (entries.length === 0) return null;
  const shown = open || all ? entries : entries.slice(0, cols);
  return (
    <section aria-label={title}>
      <h3 className="aq-zt-resz">
        {title} <small>{entries.length}</small>
        {!all && entries.length > cols && (
          <button type="button" className="aq-btn aq-btn-ghost aq-zt-resz-jobb" aria-expanded={open} onClick={() => setOpen(!open)}>
            <span>{open ? t("lib.showLess") : t("lib.showAll", { n: entries.length })}</span>
          </button>
        )}
      </h3>
      <div ref={ref} className="aq-zt-filmek aq-zt-fnagy">{shown.map(children)}</div>
    </section>
  );
}

/** Sok filmnél adagokban felépülő rács. */
function Grid({ entries, children, className = "aq-zt-filmek" }: { entries: Entry[]; children: (e: Entry) => ReactNode; className?: string }) {
  const [pages, setPages] = useState(1);
  const next = useRef(() => setPages((n) => n + 1)).current;
  const shown = pages * FILMS_PAGE;
  return (
    <div className={className}>
      {entries.slice(0, shown).map(children)}
      {shown < entries.length && <More key={pages} onNear={next} />}
    </div>
  );
}

function SeasonTabs({ s, season, onPick, t }: { s: LibrarySeries; season: number; onPick: (n: number) => void; t: T }) {
  if (s.seasons.length < 2) return null;
  return (
    <div className="aq-seg aq-zt-evadok" role="group" aria-label={t("lib.seasonsN", { n: s.seasons.length })}>
      {s.seasons.map((x) => (
        <button key={x.season} type="button" aria-pressed={x.season === season} onClick={() => onPick(x.season)}>
          {x.season > 0 ? t("lib.season", { n: x.season }) : t("lib.seasonNone")}
        </button>
      ))}
    </div>
  );
}

/** A megnyitott sorozat adatai: a választott évad (alapból az, ahol tartanak) részei. */
function useSeason(s: LibrarySeries, d: Entries) {
  const all = d.parts.get(s.id) ?? [];
  const now = all.find((f) => f.id === s.next)?.season ?? s.seasons[0]?.season ?? 0;
  const [picked, setPicked] = useState<number | null>(null);
  const season = picked !== null && s.seasons.some((x) => x.season === picked) ? picked : now;
  return { season, setSeason: setPicked, list: s.seasons.length < 2 ? all : all.filter((f) => (f.season ?? 0) === season) };
}

const seriesMeta = (s: LibrarySeries, e: Entry, t: T) => [e.info, s.watched > 0 && t("lib.watchedN", { n: s.watched })].filter(Boolean).join(" · ");

/** A megnyitott sorozat kártyája a polcok mellett: kép, összegzés, Folytatás, évadok, részek. */
function SeriesCard({ s, d, onClose }: { s: LibrarySeries; d: Entries; onClose: () => void }) {
  const { t } = d;
  const e = d.ofSeries(s);
  const { season, setSeason, list } = useSeason(s, d);
  const next = d.films.find((f) => f.id === s.next);
  return (
    <section className="aq-zt-kartya aq-zt-album" aria-label={s.name} data-testid="films-series-card">
      <div className="aq-zt-album-fej">
        <button type="button" className="aq-btn aq-btn-ghost aq-zt-vissza" onClick={onClose} data-testid="btn-films-back">
          <ArrowLeft size={13} aria-hidden="true" />
          <span>{t("lib.back")}</span>
        </button>
      </div>
      <span className="aq-zt-film-kep aq-zt-fkep-nagy"><LibraryThumb id={e.image} />{next && percent(next) > 0 && <i aria-hidden="true"><i style={{ width: `${percent(next)}%` }} /></i>}</span>
      <h2 className="aq-zt-album-cim">{s.name}</h2>
      <div className="aq-zt-album-adat">{seriesMeta(s, e, t)}</div>
      <div className="aq-zt-album-gombok">
        <button type="button" className="aq-btn aq-btn-primary aq-zt-lejatszas" onClick={e.play} data-testid="btn-series-play">
          <Play size={13} aria-hidden="true" />
          <span>{e.menu()[0]!.label}</span>
        </button>
        <ActionMenu ariaLabel={t("lib.more")} entries={e.menu} triggerClassName="aq-btn" />
      </div>
      <SeasonTabs s={s} season={season} onPick={setSeason} t={t} />
      <div className="aq-zt-szamlista aq-zt-reszek">
        {list.map((f, i) => {
          const x = d.ofFilm(f, true), now = f.id === s.next && f.position > 0;
          return (
            <div key={f.id} className="aq-zt-szam aq-zt-szam-nagy" data-playing={now ? "true" : undefined} {...contextMenuProps(t("lib.more"), x.menu)}>
              <button type="button" className="aq-zt-szam-fo" title={f.title} onClick={x.play}>
                <span className="aq-zt-szam-n">{f.episode ?? i + 1}</span>
                <span className="aq-zt-szam-cim"><span>{x.title}</span><small>{x.info}</small></span>
              </button>
              {f.watched && <Check size={13} aria-hidden="true" className="aq-zt-megnezve" />}
              <ActionMenu ariaLabel={t("lib.more")} entries={x.menu} />
            </div>
          );
        })}
      </div>
    </section>
  );
}

/** Lista állás: a kiválasztott film vagy sorozat nagy képpel, sorozatnál alatta a részek kártyái. */
function BigDetail({ e, d, selection, onBack }: { e: Entry; d: Entries; selection: Selection; onBack: () => void }) {
  const { t } = d;
  const s = e.film ? undefined : e.series;
  const next = s ? d.films.find((f) => f.id === s.next) : e.film;
  return (
    <section className="aq-zt-kartya aq-zt-freszlet" aria-label={e.title} data-testid="films-detail">
      <button type="button" className="aq-btn aq-btn-ghost aq-zt-vissza aq-zt-fvissza" onClick={onBack}>
        <ArrowLeft size={13} aria-hidden="true" />
        <span>{t("lib.back")}</span>
      </button>
      <div className="aq-zt-ffej">
        <span className="aq-zt-film-kep"><LibraryThumb id={e.image} />{next && percent(next) > 0 && <i aria-hidden="true"><i style={{ width: `${percent(next)}%` }} /></i>}</span>
        <div>
          <h2>{e.title}</h2>
          <p>{s ? seriesMeta(s, e, t) : e.info}</p>
          {s && next && (
            <p className="aq-zt-fkovetkezo">
              <b>{[episodeText(t, next, s), episodeName(next.title, s.name)].filter((x, i, a) => x && a.indexOf(x) === i).join(": ")}</b>
              {next.position > 0 && next.duration > 0 && <span>{filmLeftText(d.lang, next.duration, next.position)}</span>}
            </p>
          )}
          <div className="aq-zt-fgombok">
            <button type="button" className="aq-btn aq-btn-primary aq-zt-lejatszas" onClick={e.play} data-testid="btn-film-play">
              <Play size={13} aria-hidden="true" />
              <span>{next && next.position > 0 ? t("video.resumeRow") : t("lib.play")}</span>
            </button>
            <Menu.Root>
              <Menu.Trigger className="aq-btn"><ListPlus size={13} aria-hidden="true" /><span>{t("lib.addTo")}</span></Menu.Trigger>
              <Menu.Portal>
                <Menu.Positioner className="aq-popover-positioner" sideOffset={4} align="start">
                  <Menu.Popup className="aq-menu-popup aq-menu-hosszu"><ActionItems entries={() => listEntries([e.target], d.ctx)} /></Menu.Popup>
                </Menu.Positioner>
              </Menu.Portal>
            </Menu.Root>
            <ActionMenu ariaLabel={t("lib.more")} entries={e.menu} triggerClassName="aq-btn" />
          </div>
        </div>
      </div>
      {s && <BigSeasons s={s} d={d} selection={selection} />}
    </section>
  );
}

function BigSeasons({ s, d, selection }: { s: LibrarySeries; d: Entries; selection: Selection }) {
  const { season, setSeason, list } = useSeason(s, d);
  return (
    <>
      <div className="aq-zt-fevad">
        <SeasonTabs s={s} season={season} onPick={setSeason} t={d.t} />
        <small>{d.t("lib.partsN", { n: list.length })}</small>
      </div>
      <Grid key={`${s.id}-${season}`} entries={list.map((f) => ({ ...d.ofFilm(f, true), title: partTitle(d.t, f, s) }))} className="aq-zt-filmek aq-zt-freszek">
        {(x) => <Card key={x.key} e={x} selection={selection} selected={x.film!.id === s.next && x.film!.position > 0} testId="films-episode" />}
      </Grid>
    </>
  );
}

/** A lista állás bal oldalának egy sora. */
function RailRow({ e, selected, selection, onOpen }: { e: Entry; selected: boolean; selection: Selection; onOpen: () => void }) {
  const lang = useAppStore((s) => s.lang);
  return (
    <div className="aq-zt-lsor aq-zt-fsor aq-zt-jelolheto aq-zt-ramutato" data-selected={selected ? "true" : undefined} data-picked={selection.has(e.target) || undefined} {...contextMenuProps(translate(lang, "lib.more"), e.menu)}>
      <button type="button" className="aq-zt-lsor-fo" title={e.title} aria-current={selected ? "true" : undefined} onClick={(ev) => { if (!selection.click(ev, e.target)) onOpen(); }}>
        <span className="aq-zt-film-kep"><LibraryThumb id={e.image} />{e.percent > 0 && <i aria-hidden="true"><i style={{ width: `${e.percent}%` }} /></i>}</span>
        <span className="aq-zt-fsor-szoveg"><span className="aq-zt-lsor-nev">{e.title}</span><small>{e.info}</small></span>
      </button>
      <SelectBox selection={selection} target={e.target} />
    </div>
  );
}

/** Lista: a sorra kattintva megnyíló elem kulcsa; félbehagyott résznél a sorozaté */
const listKey = (e: Entry) => (e.film && e.series ? `series:${e.series.id}` : e.key);

/**
 * Zenetár → Filmek (elfogadott rajz: filmek-listak-580, 2026-12-30; a tulajdonos: „Legyen választható”): Polcok, Lista és
 * Mappák szerint. Mindhárom ugyanazt a menüt és kijelölést használja, mint a többi fül.
 */
export function FilmsPane() {
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const openModal = useSystemStore((s) => s.openModal);
  const filmsRev = usePlayerStore((s) => s.libraryInfo.films);
  const libRev = usePlayerStore((s) => s.libraryInfo.rev);
  const { loaded, error, folders, mode, sort, query, load, setQuery, setSort } = useFilmStore();
  /** A megnyitott sorozat (Polcok), illetve a kiválasztott elem kulcsa (Lista) */
  const [openKey, setOpenKey] = useState<string | null>(null);
  const selRef = useRef<Selection | null>(null);
  const d = useEntries(selRef);
  const { t, lang, films, series } = d;

  // Megnyitáskor, és ha a motor számlálója szerint változott valami (hossz, megnézett film, új bejárás)
  useEffect(() => { if (connected) load(); else dropFilmPaging(); }, [connected, filmsRev, libRev, load]);
  useEffect(() => () => setQuery(""), [setQuery]);

  const needle = query.trim().toLocaleLowerCase(lang);
  const view = useMemo(() => {
    const hit = (s: string) => !needle || s.toLocaleLowerCase(lang).includes(needle);
    const names = new Map(series.map((s) => [s.id, s.name]));
    const match = (f: LibraryFilm) => hit(f.title) || (f.series !== undefined && hit(names.get(f.series) ?? ""));
    const cmp = new Intl.Collator(lang, { numeric: true, sensitivity: "base" }).compare;
    const single = films.filter((f) => !f.series && hit(f.title));
    single.sort(sort === "added" ? (a, b) => b.added - a.added || cmp(a.title, b.title) : (a, b) => cmp(a.title, b.title));
    return {
      going: films.filter((f) => f.position > 0 && match(f)).sort((a, b) => (a.recent ?? Infinity) - (b.recent ?? Infinity)).map((f) => d.ofFilm(f)),
      // Sorozatot a részei címe alapján is megtalál
      series: series.filter((s) => hit(s.name) || (needle && d.parts.get(s.id)!.some((f) => hit(f.title)))).sort((a, b) => cmp(a.name, b.name)).map(d.ofSeries),
      films: single.map((f) => d.ofFilm(f)),
      all: films.filter(match),
    };
  }, [d, films, series, needle, lang, sort]);

  /** Mappák szerint: a motor sorrendjében, mappánként egy csoport, a teljes útjával */
  const groups = useMemo(() => {
    if (mode !== "folders") return [];
    const byId = new Map(folders.map((f) => [f.id, f]));
    const out = new Map<string, { id: string; path: string[]; entries: Entry[] }>();
    for (const f of view.all) {
      let g = out.get(f.folder);
      if (!g) {
        const path: string[] = [];
        for (let x = byId.get(f.folder); x && path.length < 32; x = x.parent ? byId.get(x.parent) : undefined) path.unshift(x.name);
        out.set(f.folder, (g = { id: f.folder, path, entries: [] }));
      }
      g.entries.push({ ...d.ofFilm(f), title: f.title, info: filmInfo(lang, t, f) });
    }
    // Ahol egy mappában csak egy sorozat részei vannak, ott elég a rész neve (a sorozat a mappa útjában áll)
    for (const g of out.values()) {
      const s = g.entries[0]!.series;
      if (s && g.entries.every((e) => e.series === s)) for (const e of g.entries) e.title = partTitle(t, e.film!, s);
    }
    return [...out.values()];
  }, [mode, folders, view.all, d, lang, t]);

  /** Lista: ami jobb oldalt nyitva van; választás nélkül az első elemé. Félbehagyott résznél a sorozata: ott van a többi rész is */
  const current = useMemo(() => {
    const list = [...view.going, ...view.series, ...view.films];
    if (mode !== "list" || list.length === 0) return null;
    const wanted = openKey ?? listKey(list[0]!);
    return view.series.find((e) => e.key === wanted) ?? view.films.find((e) => e.key === wanted) ?? view.series[0] ?? view.films[0] ?? list[0]!;
  }, [mode, openKey, view]);

  // A kijelölés sorrendje a képernyőé; ami két polcon is ott van (félbehagyott film), az egyszer számít
  const targets = useMemo(() => {
    const seen = new Map<string, LibraryTarget>();
    const list = mode === "folders" ? groups.flatMap((g) => g.entries) : [...view.going, ...view.series, ...view.films];
    for (const e of list) if (!seen.has(e.key)) seen.set(e.key, e.target);
    const s = current?.film ? undefined : current?.series;
    if (s) for (const f of d.parts.get(s.id) ?? []) { const tg = filmTarget(f); if (!seen.has(targetKey(tg))) seen.set(targetKey(tg), tg); }
    return [...seen.values()];
  }, [mode, groups, view, current, d]);
  const selection = useSelection(`films:${mode}`, targets);
  selRef.current = selection;

  const openSeries = useCallback((s: LibrarySeries) => setOpenKey(`series:${s.id}`), []);

  if (films.length === 0 || view.all.length === 0) {
    return (
      <div className="aq-zt-kartya aq-zt-fal" data-testid="films-pane">
        {!loaded && error ? (
          <div className="aq-zt-ures aq-zt-fhiba" role="alert" data-testid="films-error">
            <p>{error === "remote" ? t("target.remoteForbiddenToast") : t("lib.filmsError")}</p>
            <button type="button" className="aq-btn" onClick={load}>{t("chart.retry")}</button>
          </div>
        ) : loaded && films.length === 0 ? (
          <div className="aq-zt-ures aq-zt-fhiba" data-testid="films-empty">
            <p>{t("lib.noFilms")}</p>
            <button
              type="button"
              className="aq-btn aq-btn-primary"
              onClick={() => openModal("libraryRoots")}
              data-testid="btn-films-empty-roots"
            >
              <FolderCog size={13} aria-hidden="true" />
              <span>{t("lib.roots")}…</span>
            </button>
          </div>
        ) : (
          <p className="aq-zt-ures">{!loaded ? t("lib.loading") : t("lib.filmsNone")}</p>
        )}
      </div>
    );
  }

  if (mode === "folders") {
    return (
      <div className="aq-zt-ket" data-testid="films-pane" data-mode={mode}>
        <div className="aq-zt-kartya aq-zt-fal aq-zt-ffal">
          {groups.map((g) => {
            const whole: LibraryTarget = { kind: "video", id: g.id, key: `group:${g.id}`, title: g.path.at(-1) ?? "", ids: g.entries.map((e) => e.target.id) };
            const menu = () => [...targetEntries([whole], d.ctx, { shuffle: true }), ...d.watch([whole])];
            return (
              <section key={g.id} aria-label={g.path.join(" › ")}>
                <h3 className="aq-zt-resz aq-zt-fut" {...contextMenuProps(t("lib.more"), menu)}>
                  <Folder size={14} aria-hidden="true" />
                  {g.path.slice(0, -1).map((p, i) => <em key={i}>{p}<ChevronRight size={11} aria-hidden="true" className="aq-menu-nyil" /></em>)}
                  <span>{g.path.at(-1)}</span>
                  <small>{t("lib.films", { n: g.entries.length })}</small>
                  <span className="aq-zt-resz-jobb">
                    <button type="button" className="aq-btn aq-btn-ghost" onClick={() => menu()[0]!.onSelect!()}><Play size={13} aria-hidden="true" /><span>{t("lib.play")}</span></button>
                    <ActionMenu ariaLabel={t("lib.more")} entries={menu} />
                  </span>
                </h3>
                <Grid entries={g.entries}>{(e) => <Card key={e.key} e={e} selection={selection} />}</Grid>
              </section>
            );
          })}
          <SelectionBar selection={selection} />
        </div>
      </div>
    );
  }

  if (current) {
    const first = [...view.going, ...view.series, ...view.films].find((e) => listKey(e) === current.key);
    const part = (title: string, list: Entry[]) => list.length > 0 && (
      <section aria-label={title}>
        <h3 className="aq-zt-resz">{title} <small>{list.length}</small></h3>
        <Grid entries={list} className="aq-zt-lsorok">{(e) => <RailRow key={e.key} e={e} selected={e === first} selection={selection} onOpen={() => setOpenKey(listKey(e))} />}</Grid>
      </section>
    );
    return (
      <div className="aq-zt-ket aq-zt-flista" data-open={openKey ? "true" : "false"} data-testid="films-pane" data-mode={mode}>
        <div className="aq-zt-kartya aq-zt-polc">
          <div className="aq-zt-polc-gorg">
            {part(t("video.resumeRow"), view.going)}
            {part(t("lib.series"), view.series)}
            {part(t("lib.filmsTitle"), view.films)}
          </div>
        </div>
        <BigDetail key={current.key} e={current} d={d} selection={selection} onBack={() => setOpenKey(null)} />
        <SelectionBar selection={selection} />
      </div>
    );
  }

  const opened = openKey ? view.series.find((e) => e.key === openKey)?.series : undefined;
  return (
    <div className="aq-zt-ket" data-open={opened ? "true" : "false"} data-testid="films-pane" data-mode={mode}>
      <div className="aq-zt-kartya aq-zt-fal aq-zt-ffal">
        <Shelf title={t("video.resumeRow")} entries={view.going} all={needle !== ""} t={t}>
          {(e) => <Card key={e.key} e={e} selection={selection} testId="films-going" />}
        </Shelf>
        <Shelf title={t("lib.series")} entries={view.series} all={needle !== ""} t={t}>
          {(e) => <Card key={e.key} e={e} selection={selection} stacked selected={opened !== undefined && e.series === opened} onOpen={() => openSeries(e.series!)} />}
        </Shelf>
        {view.films.length > 0 && (
          <section aria-label={t("lib.filmsTitle")}>
            <h3 className="aq-zt-resz">
              {t("lib.filmsTitle")} <small>{view.films.length}</small>
              <select className="aq-select aq-zt-resz-jobb" value={sort} onChange={(ev) => setSort(ev.target.value === "added" ? "added" : "name")} aria-label={t("lib.sort")} data-testid="films-sort">
                <option value="name">{t("lib.sortName")}</option>
                <option value="added">{t("lib.sortAdded")}</option>
              </select>
            </h3>
            <Grid entries={view.films}>{(e) => <Card key={e.key} e={e} selection={selection} />}</Grid>
          </section>
        )}
        <SelectionBar selection={selection} />
      </div>
      {opened && <SeriesCard key={opened.id} s={opened} d={d} onClose={() => setOpenKey(null)} />}
    </div>
  );
}
