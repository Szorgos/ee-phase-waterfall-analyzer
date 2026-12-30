import { memo, useEffect, useMemo, useRef, type ReactNode } from "react";
import {
  ArrowLeft,
  Check,
  Clapperboard,
  CornerDownRight,
  Folder,
  ListPlus,
  Music,
  Play,
  Shuffle,
} from "lucide-react";
import { Menu } from "@base-ui/react/menu";
import { ActionItems, ActionMenu, contextMenuProps } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { clearSelection, playTargets, startSelection, targetCounts, type LibraryTarget } from "@/store/libraryTargets";
import { usePlayerStore, type FolderFilm, type QueueItem } from "@/store/playerStore";
import { useVideoStore } from "@/store/videoStore";
import { FolderFilms, LibraryThumb } from "./FolderFilms";
import { listEntries, menuTargets, SelectBox, SelectionBar, targetEntries, useMenuCtx, useSelection, type Selection } from "./libraryMenu";
import { LongList, rowAttrs, type RowSlot } from "./LongList";

/** A számsor magassága (px), a zenetar.css szerint (.aq-zt-szam-nagy). */
const ROW_H = 42;

/** A mappa dobozában álló lemezgerincek legnagyobb száma (dísz: a darabszámot a mellette álló szöveg mondja meg). */
const MAX_SPINES = 7;

/**
 * A lemezgerincek rajza egy mappához: a darabszámból (legfeljebb hét gerinc) és a mappa azonosítójából adódik, így
 * ugyanaz a mappa mindig ugyanúgy néz ki. Csak dísz, adatot nem közöl: a magasságok egy szűk sávban szórnak (polcon
 * álló lemezek, nem mért értékek), és a rajz a képernyőolvasó elől rejtve van.
 */
export function folderSpines(id: string, tracks: number | undefined): Array<{ height: number; tone: 0 | 1 | 2 }> {
  if (typeof tracks !== "number" || tracks <= 0) return [];
  let seed = 2166136261;
  for (const ch of id) seed = Math.imul(seed ^ ch.charCodeAt(0), 16777619) >>> 0;
  const next = () => {
    seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
    return seed / 4294967296;
  };
  return Array.from({ length: Math.min(MAX_SPINES, Math.floor(tracks)) }, () => {
    const height = 30 + Math.round(next() * 16);
    const r = next();
    return { height, tone: r > 0.86 ? 2 : r > 0.68 ? 1 : 0 };
  });
}

/** Jobb gombos menü a mappa filmjein; a kártyák sorrendje a `films` sorrendje. */
function FilmMenuArea({ films, label, children }: { films: readonly FolderFilm[]; label: string; children: ReactNode }) {
  const ctx = useMenuCtx();
  const under = useRef<FolderFilm | null>(null);
  const menu = contextMenuProps(label, () => {
    const f = under.current;
    // a Lejátszás ugyanaz, mint a kártyára kattintás
    return f ? targetEntries([{ kind: "video", id: f.id, title: f.title }], ctx, { play: () => usePlayerStore.getState().playFilms([f.id]) }) : [];
  });
  const find = (el: EventTarget) => {
    const card = (el as Element).closest?.(".aq-zt-film");
    under.current = card ? films[Array.prototype.indexOf.call(card.parentElement!.children, card)] ?? null : null;
    return under.current !== null;
  };
  return (
    <div
      onContextMenu={(e) => { if (find(e.target)) menu.onContextMenu(e); }}
      onKeyDown={(e) => { if (find(e.target)) menu.onKeyDown(e); }}
    >
      {children}
    </div>
  );
}

/** A mappa egy száma. Saját elem, hogy görgetéskor csak az újonnan látható sorok rajzolódjanak. */
const FolderTrackRow = memo(function FolderTrackRow({
  track: tr,
  lang,
  folderId,
  playing,
  target,
  selection,
  ...slot
}: RowSlot & { track: QueueItem; lang: LangCode; folderId: string; playing: boolean; target: LibraryTarget; selection: Selection }) {
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const ctx = useMenuCtx();
  const t = (key: string) => translate(lang, key);
  const play = () => queuePlaySource("folder", { id: folderId, start: tr.id });
  const entries = () => {
    const many = menuTargets(selection, target);
    return targetEntries(many, ctx, { play: many.length === 1 ? play : undefined, onSelect: () => selection.toggle(target) });
  };
  const sub = [tr.artist, tr.album].filter(Boolean).join(" — ");
  return (
    <div
      className="aq-zt-szam aq-zt-szam-nagy aq-zt-jelolheto"
      data-playing={playing ? "true" : undefined}
      data-picked={selection.has(target) || undefined}
      {...contextMenuProps(t("lib.more"), entries)}
      {...rowAttrs(slot)}
    >
      <button type="button" className="aq-zt-szam-fo" aria-current={playing ? "true" : undefined} onClick={(e) => { if (!selection.click(e, target)) play(); }}>
        <span className="aq-zt-szam-n">
          <Music size={14} aria-hidden="true" />
        </span>
        <span className="aq-zt-szam-cim">
          <span>{tr.title}</span>
          {sub && <small>{sub}</small>}
        </span>
      </button>
      <SelectBox selection={selection} target={target} />
      {/* ismeretlen hossznál a hely üresen megmarad, hogy az oszlop ne csússzon el */}
      <span className="aq-zt-szam-hossz">{typeof tr.duration === "number" ? formatDuration(tr.duration) : ""}</span>
      <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
    </div>
  );
});

/**
 * Mappák alnézet (F-053), az elfogadott rajz szerint (zenetar-mappak, 2026-12-24):
 * - balra a mappa tartalma egy kártyában: fent az almappák dobozai, alattuk a mappa filmjei kis képpel, majd a számai;
 * - jobbra a megnyitott mappa kártyája: „Vissza”, a mappa neve, az útja (csak kijelzés), a telt „Lejátszás” és a
 *   „Keverve”. A gyökérben nincs megnyitott mappa, ott a tartalom a teljes szélességet kapja.
 * A műveletek és az üzenetek ugyanazok, mint eddig: megnyitás, lejátszás, keverve, következőként, a sor végére.
 */
export function FoldersPane() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const currentFolder = usePlayerStore((s) => s.currentFolder);
  const folderTrail = usePlayerStore((s) => s.folderTrail);
  const openFolder = usePlayerStore((s) => s.openFolder);
  const goFolderUp = usePlayerStore((s) => s.goFolderUp);
  const refreshFolder = usePlayerStore((s) => s.refreshFolder);
  const playFilms = usePlayerStore((s) => s.playFilms);
  const libRev = usePlayerStore((s) => s.libraryInfo.rev);
  const filmOn = useVideoStore((s) => s.engine !== null && s.engine.status !== "idle");
  const ctx = useMenuCtx();
  // A szóló szám kiemelése, ugyanúgy, mint az album kártyáján (a sor elemei a zenetári szám azonosítóját viszik)
  const playingTrackId = usePlayerStore((s) =>
    s.media.available && s.queueIndex >= 0 ? (s.queueItems[s.queueIndex]?.id ?? null) : null
  );

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (connected && !currentFolder) {
      openFolder("");
    }
  }, [connected, currentFolder, openFolder]);

  // A lapra visszatérve (film közben a Most szól lap van elöl), új bejárás után és egy film végén a mappa frissül:
  // a darabszám és a félbehagyott hely különben a régi maradna
  const seen = useRef<{ libRev: number; filmOn: boolean } | null>(null);
  useEffect(() => {
    if (!connected) return;
    const was = seen.current;
    seen.current = { libRev, filmOn };
    if (!was || was.libRev !== libRev || (was.filmOn && !filmOn)) refreshFolder();
  }, [connected, libRev, filmOn, refreshFolder]);

  const folders = currentFolder?.folders ?? [];
  const films = currentFolder?.videos ?? [];
  const tracks = currentFolder?.tracks ?? [];
  // Kijelölhető: az almappák, utánuk a számok, ahogy a képernyőn állnak
  const targets = useMemo<LibraryTarget[]>(() => [
    ...(currentFolder?.folders ?? []).map((f): LibraryTarget => ({ kind: "folder", id: f.id, title: f.name, tracks: f.tracks, films: f.videos })),
    ...(currentFolder?.tracks ?? []).map((x): LibraryTarget => ({ kind: "track", id: x.id, title: x.title })),
  ], [currentFolder]);
  const sel = useSelection(`folder:${currentFolder?.id ?? ""}`, targets);
  const hasParent = folderTrail.length > 0;
  const folderId = currentFolder?.id ?? "";
  const folderName = currentFolder?.name || t("lib.folders");
  const open = hasParent || Boolean(folderId);

  /** „12 szám · 8 film”; csak filmes mappánál nem áll ott „0 szám” */
  const counts = (tr: number | undefined, fi: number | undefined) => ({ tracks: typeof tr === "number" && (tr > 0 || !fi) ? tr : null, films: fi || null });
  /** A megnyitott mappa maga, az almappáival együtt számolva */
  const total = targetCounts([...targets, ...films.map((f): LibraryTarget => ({ kind: "video", id: f.id, title: f.title }))]);
  const here: LibraryTarget = { kind: "folder", id: folderId, title: folderName, tracks: total?.tracks, films: total?.films };
  // Csak filmes mappában a két gomb a filmeké; vegyesben a számoké (a filmek kattintásra egyenként indulnak)
  const filmsOnly = films.length > 0 && tracks.length === 0;
  const playAll = (shuffle: boolean) =>
    filmsOnly ? playFilms(films.map((f) => f.id), shuffle) : playTargets([here], shuffle);

  return (
    <div className="aq-zt-ket aq-zt-mappak" data-open={open ? "true" : "false"} data-testid="folders-pane">
      <div className="aq-zt-kartya aq-zt-fal">
        {folders.length === 0 && tracks.length === 0 && films.length === 0 ? (
          <p className="aq-zt-ures">{t("lib.folderEmpty")}</p>
        ) : (
          <>
            {folders.length > 0 && (
              <div className="aq-zt-mracs">
                {folders.map((f, i) => {
                  const n = counts(f.tracks, f.videos);
                  const onlyFilms = n.films !== null && n.tracks === null;
                  const tg = targets[i]!;
                  const entries = () => targetEntries(menuTargets(sel, tg), ctx, { shuffle: true, onSelect: () => sel.toggle(tg) });
                  return (
                    <div
                      key={f.id}
                      className="aq-zt-mcsempe aq-zt-ramutato aq-zt-jelolheto"
                      data-picked={sel.has(tg) || undefined}
                      {...contextMenuProps(t("lib.more"), entries)}
                    >
                      <button
                        type="button"
                        className="aq-zt-mcsempe-fo"
                        title={f.name}
                        onClick={(e) => { if (!sel.click(e, tg)) openFolder(f.id, f.name); }}
                      >
                        <span className="aq-zt-mforma" aria-hidden="true">
                          <span className="aq-zt-gerincek" data-film={n.films !== null ? "true" : undefined}>
                            {onlyFilms && (f.videoIds ?? []).slice(0, 3).map((id) => <LibraryThumb key={id} id={id} />)}
                            {folderSpines(f.id, f.tracks).map((g, i) => (
                              <i key={i} data-tone={g.tone || undefined} style={{ height: g.height }} />
                            ))}
                          </span>
                        </span>
                        <span className="aq-zt-mnev">{f.name}</span>
                        {(n.tracks !== null || n.films !== null) && (
                          <span className="aq-zt-mdb">
                            {n.tracks !== null && <span><Music size={11} aria-hidden="true" />{t("lib.tracks", { n: n.tracks })}</span>}
                            {n.films !== null && <span><Clapperboard size={11} aria-hidden="true" />{t("lib.films", { n: n.films })}</span>}
                          </span>
                        )}
                      </button>
                      <SelectBox selection={sel} target={tg} />
                      <span className="aq-zt-mcsempe-menu aq-zt-rejtett">
                        <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
                      </span>
                    </div>
                  );
                })}
              </div>
            )}

            {folders.length > 0 && (tracks.length > 0 || films.length > 0) && <div className="aq-zt-valaszto" role="separator" />}

            {films.length > 0 && (
              <FilmMenuArea films={films} label={t("lib.more")}>
                <FolderFilms key={`f-${folderId}`} films={films} lang={lang} />
              </FilmMenuArea>
            )}
            {films.length > 0 && tracks.length > 0 && (
              <h3 className="aq-zt-resz">{t("lib.tracksTitle")} <small>{t("lib.tracks", { n: tracks.length })}</small></h3>
            )}

            {tracks.length > 0 && (
              <LongList key={folderId} className="aq-zt-szamlista aq-zt-hosszu" items={tracks} rowHeight={ROW_H}>
                {(tr, slot) => (
                  <FolderTrackRow
                    key={tr.id}
                    {...slot}
                    track={tr}
                    lang={lang}
                    folderId={folderId}
                    playing={tr.id === playingTrackId}
                    target={targets[folders.length + slot.index]!}
                    selection={sel}
                  />
                )}
              </LongList>
            )}
          </>
        )}
        <SelectionBar selection={sel} />
      </div>

      {open && (
        <section className="aq-zt-kartya aq-zt-album aq-zt-mkartya" aria-label={folderName}>
          <div className="aq-zt-album-fej">
            {hasParent && (
              <button type="button" className="aq-btn aq-btn-ghost aq-zt-vissza" onClick={goFolderUp} data-testid="btn-folder-up">
                <ArrowLeft size={13} aria-hidden="true" />
                <span>{t("lib.back")}</span>
              </button>
            )}
          </div>

          {/* A nyitott mappa rajza: dísz */}
          <div className="aq-zt-mnyitott" aria-hidden="true">
            <i data-resz="hat" />
            <i data-resz="lap" />
            <i data-resz="lap" />
            <i data-resz="elol" />
          </div>
          <h2 className="aq-zt-album-cim">{folderName}</h2>
          {currentFolder?.videos && (folders.length > 0 || films.length > 0) && total && total.tracks + total.films > 0 && (
            <p className="aq-zt-mossz" data-testid="folder-counts">
              {[
                folders.length > 0 && t("lib.folderCount", { n: folders.length }),
                total.tracks > 0 && t("lib.tracks", { n: total.tracks }),
                total.films > 0 && t("lib.films", { n: total.films }),
              ].filter(Boolean).join(" · ")}
            </p>
          )}

          {/* A mappa útja: csak kijelzés (a visszalépés a „Vissza” gombbal megy, szintenként) */}
          <div className="aq-zt-ut">
            <div>
              <Folder size={13} aria-hidden="true" />
              <span>{t("lib.folders")}</span>
            </div>
            {folderTrail.map((step, i) => (
              <div
                key={`${step.id}-${i}`}
                data-itt={i === folderTrail.length - 1 ? "true" : undefined}
                style={{ paddingInlineStart: Math.min(i + 1, 6) * 14 }}
              >
                <CornerDownRight size={13} aria-hidden="true" />
                <span>{step.name}</span>
              </div>
            ))}
          </div>

          {folderId && (
            <div className="aq-zt-album-gombok">
              <button
                type="button"
                className="aq-btn aq-btn-primary aq-zt-lejatszas"
                onClick={() => playAll(false)}
              >
                <Play size={13} aria-hidden="true" />
                <span>{t("lib.play")}</span>
              </button>
              <button
                type="button"
                className="aq-btn"
                onClick={() => playAll(true)}
              >
                <Shuffle size={13} aria-hidden="true" />
                <span>{t("lib.shuffle")}</span>
              </button>
            </div>
          )}
          {folderId && (
            <div className="aq-zt-album-gombok aq-zt-masodik">
              <Menu.Root>
                <Menu.Trigger className="aq-btn">
                  <ListPlus size={13} aria-hidden="true" />
                  <span>{t("lib.addTo")}</span>
                </Menu.Trigger>
                <Menu.Portal>
                  <Menu.Positioner className="aq-popover-positioner" sideOffset={4} align="start">
                    <Menu.Popup className="aq-menu-popup aq-menu-hosszu">
                      <ActionItems entries={listEntries([here], ctx)} />
                    </Menu.Popup>
                  </Menu.Positioner>
                </Menu.Portal>
              </Menu.Root>
              {targets.length > 0 && (
                <button type="button" className="aq-btn" aria-pressed={sel.active} onClick={() => { if (sel.active) clearSelection(); else startSelection(`folder:${folderId}`); }}>
                  <Check size={13} aria-hidden="true" />
                  <span>{t("lib.select")}</span>
                </button>
              )}
            </div>
          )}
        </section>
      )}
    </div>
  );
}
