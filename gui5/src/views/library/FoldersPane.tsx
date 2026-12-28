import { memo, useEffect, useRef } from "react";
import {
  ArrowLeft,
  Clapperboard,
  CornerDownRight,
  Folder,
  ListEnd,
  ListStart,
  Music,
  Play,
  Shuffle,
} from "lucide-react";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore, type QueueItem } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { useVideoStore } from "@/store/videoStore";
import { FilmThumb } from "@/views/nowplaying/VideoQueue";
import { FolderFilms } from "./FolderFilms";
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

/** A mappa egy száma. Saját elem, hogy görgetéskor csak az újonnan látható sorok rajzolódjanak. */
const FolderTrackRow = memo(function FolderTrackRow({
  track: tr,
  lang,
  folderId,
  playing,
  ...slot
}: RowSlot & { track: QueueItem; lang: LangCode; folderId: string; playing: boolean }) {
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const queueAddSource = usePlayerStore((s) => s.queueAddSource);
  const showToast = useSystemStore((s) => s.showToast);
  const t = (key: string) => translate(lang, key);
  const play = () => queuePlaySource("folder", { id: folderId, start: tr.id });
  const add = (next: boolean) => {
    queueAddSource(next, "tracks", { ids: [tr.id] });
    showToast(t("lib.queued"), "ok");
  };
  const entries: ActionMenuEntry[] = [
    { id: "play", label: t("lib.play"), icon: <Play size={13} />, onSelect: play },
    { id: "next", label: t("lib.playNext"), icon: <ListStart size={13} />, onSelect: () => add(true) },
    { id: "last", label: t("lib.playLast"), icon: <ListEnd size={13} />, onSelect: () => add(false) },
  ];
  const sub = [tr.artist, tr.album].filter(Boolean).join(" — ");
  return (
    <div className="aq-zt-szam aq-zt-szam-nagy" data-playing={playing ? "true" : undefined} {...rowAttrs(slot)}>
      <button type="button" className="aq-zt-szam-fo" aria-current={playing ? "true" : undefined} onClick={play}>
        <span className="aq-zt-szam-n">
          <Music size={14} aria-hidden="true" />
        </span>
        <span className="aq-zt-szam-cim">
          <span>{tr.title}</span>
          {sub && <small>{sub}</small>}
        </span>
      </button>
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
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const queueAddSource = usePlayerStore((s) => s.queueAddSource);
  // A szóló szám kiemelése, ugyanúgy, mint az album kártyáján (a sor elemei a zenetári szám azonosítóját viszik)
  const playingTrackId = usePlayerStore((s) =>
    s.media.available && s.queueIndex >= 0 ? (s.queueItems[s.queueIndex]?.id ?? null) : null
  );
  const showToast = useSystemStore((s) => s.showToast);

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
  const hasParent = folderTrail.length > 0;
  const folderId = currentFolder?.id ?? "";
  const folderName = currentFolder?.name || t("lib.folders");
  const open = hasParent || Boolean(folderId);

  const queued = () => showToast(t("lib.queued"), "ok");
  /** „12 szám · 8 film”; csak filmes mappánál nem áll ott „0 szám” */
  const counts = (tr: number | undefined, fi: number | undefined) => ({ tracks: typeof tr === "number" && (tr > 0 || !fi) ? tr : null, films: fi || null });
  // Csak filmes mappában a két gomb a filmeké; vegyesben a számoké (a filmek kattintásra egyenként indulnak)
  const filmsOnly = films.length > 0 && tracks.length === 0;
  const playAll = (shuffle: boolean) =>
    filmsOnly ? playFilms(films.map((f) => f.id), shuffle) : queuePlaySource("folder", { id: folderId, ...(shuffle ? { shuffle: true } : {}) });

  return (
    <div className="aq-zt-ket aq-zt-mappak" data-open={open ? "true" : "false"} data-testid="folders-pane">
      <div className="aq-zt-kartya aq-zt-fal">
        {folders.length === 0 && tracks.length === 0 && films.length === 0 ? (
          <p className="aq-zt-ures">{t("lib.folderEmpty")}</p>
        ) : (
          <>
            {folders.length > 0 && (
              <div className="aq-zt-mracs">
                {folders.map((f) => {
                  const n = counts(f.tracks, f.videos);
                  const onlyFilms = n.films !== null && n.tracks === null;
                  const entries: ActionMenuEntry[] = [
                    {
                      id: "play",
                      label: t("lib.play"),
                      icon: <Play size={13} />,
                      onSelect: () => queuePlaySource("folder", { id: f.id }),
                    },
                    {
                      id: "shuffle",
                      label: t("lib.shuffle"),
                      icon: <Shuffle size={13} />,
                      onSelect: () => queuePlaySource("folder", { id: f.id, shuffle: true }),
                    },
                    {
                      id: "next",
                      label: t("lib.playNext"),
                      icon: <ListStart size={13} />,
                      onSelect: () => {
                        queueAddSource(true, "folder", { id: f.id });
                        queued();
                      },
                    },
                    {
                      id: "last",
                      label: t("lib.playLast"),
                      icon: <ListEnd size={13} />,
                      onSelect: () => {
                        queueAddSource(false, "folder", { id: f.id });
                        queued();
                      },
                    },
                  ];
                  return (
                    <div key={f.id} className="aq-zt-mcsempe aq-zt-ramutato">
                      <button
                        type="button"
                        className="aq-zt-mcsempe-fo"
                        title={f.name}
                        onClick={() => openFolder(f.id, f.name)}
                      >
                        <span className="aq-zt-mforma" aria-hidden="true">
                          <span className="aq-zt-gerincek" data-film={n.films !== null ? "true" : undefined}>
                            {onlyFilms && (f.videoIds ?? []).slice(0, 3).map((id) => <FilmThumb key={id} id={id} library />)}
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
                      {/* a menü a mappa számait indítja; csak filmes mappában nincs mit */}
                      {!onlyFilms && (
                        <span className="aq-zt-mcsempe-menu aq-zt-rejtett">
                          <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
                        </span>
                      )}
                    </div>
                  );
                })}
              </div>
            )}

            {folders.length > 0 && (tracks.length > 0 || films.length > 0) && <div className="aq-zt-valaszto" role="separator" />}

            {films.length > 0 && <FolderFilms key={`f-${folderId}`} films={films} lang={lang} />}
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
                  />
                )}
              </LongList>
            )}
          </>
        )}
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
          {films.length > 0 && (
            <p className="aq-zt-mossz" data-testid="folder-counts">{[tracks.length > 0 && t("lib.tracks", { n: tracks.length }), t("lib.films", { n: films.length })].filter(Boolean).join(" · ")}</p>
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
        </section>
      )}
    </div>
  );
}
