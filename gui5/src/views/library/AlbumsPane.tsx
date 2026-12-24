import { useEffect, useRef, useState } from "react";
import {
  ArrowLeft,
  Disc3,
  ListEnd,
  ListPlus,
  ListStart,
  Play,
  Shuffle,
} from "lucide-react";
import { Dialog } from "@base-ui/react/dialog";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";

type AlbumListMode = "grid" | "list";
const ALBUM_MODE_KEY = "aqulify_lib_album_view";
function readAlbumMode(): AlbumListMode {
  try {
    return localStorage.getItem(ALBUM_MODE_KEY) === "list" ? "list" : "grid";
  } catch {
    return "grid";
  }
}

interface AddToListTarget {
  source: "album" | "tracks";
  id?: string;
  ids?: string[];
}

/**
 * Albumok alnézet (F-052):
 * - Lapozott albumrács (limit: 60), lusta `library_art` kérés max 4 párhuzamosan
 * - Album részletnézet: borító, év, számok, lejátszás, keverve, sorhoz adás, listához adás
 */
export function AlbumsPane() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const albums = usePlayerStore((s) => s.albums);
  const albumsTotal = usePlayerStore((s) => s.albumsTotal);
  const albumsLoading = usePlayerStore((s) => s.albumsLoading);
  const currentAlbum = usePlayerStore((s) => s.currentAlbum);
  const artCache = usePlayerStore((s) => s.artCache);
  const playlists = usePlayerStore((s) => s.playlists);

  const albumsRev = usePlayerStore((s) => s.albumsRev);
  const libraryRev = usePlayerStore((s) => s.libraryInfo.rev);
  const scanning = usePlayerStore((s) => s.libraryInfo.scanning);

  const loadAlbums = usePlayerStore((s) => s.loadAlbums);
  const refreshAlbums = usePlayerStore((s) => s.refreshAlbums);
  const openAlbum = usePlayerStore((s) => s.openAlbum);
  const closeAlbum = usePlayerStore((s) => s.closeAlbum);
  const requestArt = usePlayerStore((s) => s.requestArt);
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const queueAddSource = usePlayerStore((s) => s.queueAddSource);
  const addToPlaylist = usePlayerStore((s) => s.addToPlaylist);
  const showToast = useSystemStore((s) => s.showToast);

  const [addTarget, setAddTarget] = useState<AddToListTarget | null>(null);
  const [query, setQuery] = useState("");
  const [mode, setMode] = useState<AlbumListMode>(readAlbumMode);
  const initialRequestedRef = useRef(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Első oldal betöltése csatlakozáskor (pontosan egyszer, üres zenetárnál ne ismételje végtelenítve)
  useEffect(() => {
    if (!connected) {
      initialRequestedRef.current = false;
      return;
    }
    if (!initialRequestedRef.current && albums.length === 0 && !albumsLoading) {
      initialRequestedRef.current = true;
      loadAlbums(0, false);
    }
  }, [connected, albums.length, albumsLoading, loadAlbums]);

  // Mappa hozzáadása, törlése vagy újraolvasás után a motor új `rev`-et küld: változásonként egy frissítés, a
  // megnyitott album, a betöltött oldalak és a görgetés megtartásával
  useEffect(() => {
    if (connected) refreshAlbums();
  }, [connected, albumsLoading, albumsRev, libraryRev, scanning, refreshAlbums]);

  // Borítóképek lusta lekérése a megjelenített albumokhoz (store korlátozza max 4 párhuzamosra)
  useEffect(() => {
    if (!connected) return;
    for (const alb of albums) {
      if (alb.art && !artCache[alb.id]) {
        requestArt(alb.id);
      }
    }
  }, [connected, albums, artCache, requestArt]);

  useEffect(() => {
    if (connected && currentAlbum?.art && !artCache[currentAlbum.id]) {
      requestArt(currentAlbum.id);
    }
  }, [connected, currentAlbum, artCache, requestArt]);

  const editablePlaylists = playlists.filter((p) => !p.smart);

  const handleChoosePlaylist = (plId: string, plName: string) => {
    if (!addTarget) return;
    if (addTarget.source === "album" && addTarget.id) {
      addToPlaylist(plId, "album", [addTarget.id]);
    } else if (addTarget.ids && addTarget.ids.length > 0) {
      addToPlaylist(plId, "tracks", addTarget.ids);
    }
    showToast(t("lib.added", { name: plName }), "ok");
    setAddTarget(null);
  };

  /** Az album menüje: ugyanaz a rácsban és a listában. */
  const albumMenu = (alb: { id: string }): ActionMenuEntry[] => {
    const menuEntries: ActionMenuEntry[] = [
      {
        id: "play",
        label: t("lib.play"),
        icon: <Play size={13} />,
        onSelect: () => queuePlaySource("album", { id: alb.id }),
      },
      {
        id: "shuffle",
        label: t("lib.shuffle"),
        icon: <Shuffle size={13} />,
        onSelect: () => queuePlaySource("album", { id: alb.id, shuffle: true }),
      },
      {
        id: "next",
        label: t("lib.playNext"),
        icon: <ListStart size={13} />,
        onSelect: () => {
          queueAddSource(true, "album", { id: alb.id });
          showToast(t("lib.queued"), "ok");
        },
      },
      {
        id: "last",
        label: t("lib.playLast"),
        icon: <ListEnd size={13} />,
        onSelect: () => {
          queueAddSource(false, "album", { id: alb.id });
          showToast(t("lib.queued"), "ok");
        },
      },
    ];
    if (editablePlaylists.length > 0) {
      menuEntries.push({
        id: "addlist",
        label: t("lib.addToList"),
        icon: <ListPlus size={13} />,
        separatorBefore: true,
        onSelect: () => setAddTarget({ source: "album", id: alb.id }),
      });
    }
    return menuEntries;
  };

  // G4-2: keresés a már betöltött albumok között (a motornak nincs kereső üzenete), és rács / lista megjelenítés
  const needle = query.trim().toLocaleLowerCase(lang);
  const shown = needle
    ? albums.filter((a) => `${a.title} ${a.artist ?? ""}`.toLocaleLowerCase(lang).includes(needle))
    : albums;
  const pickMode = (m: AlbumListMode) => {
    setMode(m);
    try {
      localStorage.setItem(ALBUM_MODE_KEY, m);
    } catch {
      // a választás e nélkül is érvényes erre az alkalomra
    }
  };

  // Album részletei: széles ablakban a rács mellett, keskenyben a rács helyén (a „Vissza” mindkettőben bezárja)
  const detail = currentAlbum
    ? (() => {
    const albArt = artCache[currentAlbum.id];
    return (
      <div className="aq-lib-detail flex flex-col gap-4" data-testid="album-detail-view">        <div className="flex items-center gap-2">
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            onClick={closeAlbum}
            data-testid="btn-album-back"
          >
            <ArrowLeft size={13} aria-hidden="true" />
            <span>{t("lib.back")}</span>
          </button>
        </div>

        <div className="flex flex-col sm:flex-row items-start gap-4 p-4 rounded-md border border-border bg-surface-1">
          <div className="w-36 h-36 rounded-md border border-border bg-surface-2 flex items-center justify-center overflow-hidden shrink-0">
            {albArt ? (
              <img src={albArt} alt={currentAlbum.title} className="w-full h-full object-cover" />
            ) : (
              <Disc3 size={42} className="text-ink-muted opacity-50" aria-hidden="true" />
            )}
          </div>
          <div className="flex flex-col gap-2 min-w-0 flex-1">
            <h2 className="m-0 text-[18px] font-semibold text-ink">{currentAlbum.title}</h2>
            <div className="text-[13px] text-ink-muted">
              {currentAlbum.various ? t("lib.various") : currentAlbum.artist || ""}
              {currentAlbum.year ? ` · ${currentAlbum.year}` : ""}
              {` · ${t("lib.tracks", { n: currentAlbum.tracks.length })}`}
            </div>
            <div className="flex flex-wrap items-center gap-2 mt-2">
              <button
                type="button"
                className="aq-btn aq-btn-primary h-[30px] text-[12px]"
                onClick={() => queuePlaySource("album", { id: currentAlbum.id })}
                data-testid="btn-album-play"
              >
                <Play size={13} aria-hidden="true" />
                <span>{t("lib.playAlbum")}</span>
              </button>
              <button
                type="button"
                className="aq-btn h-[30px] text-[12px]"
                onClick={() => queuePlaySource("album", { id: currentAlbum.id, shuffle: true })}
              >
                <Shuffle size={13} aria-hidden="true" />
                <span>{t("lib.shuffle")}</span>
              </button>
              <button
                type="button"
                className="aq-btn h-[30px] text-[12px]"
                onClick={() => {
                  queueAddSource(true, "album", { id: currentAlbum.id });
                  showToast(t("lib.queued"), "ok");
                }}
              >
                <ListStart size={13} aria-hidden="true" />
                <span>{t("lib.playNext")}</span>
              </button>
              <button
                type="button"
                className="aq-btn h-[30px] text-[12px]"
                onClick={() => {
                  queueAddSource(false, "album", { id: currentAlbum.id });
                  showToast(t("lib.queued"), "ok");
                }}
              >
                <ListEnd size={13} aria-hidden="true" />
                <span>{t("lib.playLast")}</span>
              </button>
              {editablePlaylists.length > 0 && (
                <button
                  type="button"
                  className="aq-btn h-[30px] text-[12px]"
                  onClick={() => setAddTarget({ source: "album", id: currentAlbum.id })}
                >
                  <ListPlus size={13} aria-hidden="true" />
                  <span>{t("lib.addToList")}</span>
                </button>
              )}
            </div>
          </div>
        </div>

        {/* Számok listája */}
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
          {currentAlbum.tracks.map((tr, i) => {
            const entries: ActionMenuEntry[] = [
              {
                id: "play",
                label: t("lib.play"),
                icon: <Play size={13} />,
                onSelect: () =>
                  queuePlaySource("album", { id: currentAlbum.id, start: tr.id }),
              },
              {
                id: "next",
                label: t("lib.playNext"),
                icon: <ListStart size={13} />,
                onSelect: () => {
                  queueAddSource(true, "tracks", { ids: [tr.id] });
                  showToast(t("lib.queued"), "ok");
                },
              },
              {
                id: "last",
                label: t("lib.playLast"),
                icon: <ListEnd size={13} />,
                onSelect: () => {
                  queueAddSource(false, "tracks", { ids: [tr.id] });
                  showToast(t("lib.queued"), "ok");
                },
              },
            ];
            if (editablePlaylists.length > 0) {
              entries.push({
                id: "list",
                label: t("lib.addToList"),
                icon: <ListPlus size={13} />,
                separatorBefore: true,
                onSelect: () => setAddTarget({ source: "tracks", ids: [tr.id] }),
              });
            }

            return (
              <div
                key={tr.id}
                className="flex items-center gap-3 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
              >
                <button
                  type="button"
                  className="flex items-center gap-3 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() =>
                    queuePlaySource("album", { id: currentAlbum.id, start: tr.id })
                  }
                >
                  <span className="w-6 font-mono text-[11px] text-ink-subtle tabular-nums text-end shrink-0">
                    {tr.track ?? i + 1}
                  </span>
                  <div className="min-w-0 flex-1">
                    <div className="truncate font-medium text-ink">{tr.title}</div>
                    {tr.artist && (
                      <div className="truncate text-[11px] text-ink-muted">{tr.artist}</div>
                    )}
                  </div>
                </button>
                <span className="font-mono text-[11px] text-ink-subtle tabular-nums shrink-0">
                  {typeof tr.duration === "number" ? formatDuration(tr.duration) : ""}
                </span>
                <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
              </div>
            );
          })}
        </div>

      </div>
    );
      })()
    : null;

  return (
    <div className="aq-lib-split" data-open={currentAlbum ? "true" : "false"}>
    <div className="aq-lib-main flex flex-col gap-3" data-testid="albums-grid-view">
      <div className="aq-lib-tools">
        <input
          type="search"
          className="aq-text-input aq-lib-search"
          value={query}
          onChange={(e) => setQuery(e.target.value)}
          placeholder={t("lib.search")}
          aria-label={t("lib.search")}
          data-testid="lib-album-search"
        />
        <span className="aq-lib-note" data-testid="lib-album-loaded">
          {t("lib.loaded", { n: albums.length, total: Math.max(albumsTotal, albums.length) })}
        </span>
        <div className="aq-seg" role="group" aria-label={t("lib.viewLabel")}>
          {(["grid", "list"] as const).map((m) => (
            <button key={m} type="button" aria-pressed={mode === m} onClick={() => pickMode(m)} data-testid={`btn-lib-view-${m}`}>
              {t(m === "grid" ? "lib.viewGrid" : "lib.viewList")}
            </button>
          ))}
        </div>
      </div>
      {albums.length === 0 ? (
        <div className="flex flex-col items-center justify-center py-16 text-center text-ink-muted text-[13px] gap-2">
          <Disc3 size={36} className="opacity-40" aria-hidden="true" />
          <span>{albumsLoading ? t("lib.loading") : t("lib.noAlbums")}</span>
        </div>
      ) : shown.length === 0 ? (
        <p className="aq-lib-note m-0 py-8 text-center" data-testid="lib-album-nomatch">
          {t("lib.searchNone")}
        </p>
      ) : mode === "list" ? (
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden" data-testid="albums-list">
          {shown.map((alb) => {
            const img = artCache[alb.id];
            return (
              <div
                key={alb.id}
                className="aq-lib-row"
                data-selected={currentAlbum?.id === alb.id ? "true" : undefined}
                data-testid={`album-card-${alb.id}`}
              >
                <button type="button" className="aq-lib-row-main" onClick={() => openAlbum(alb.id)}>
                  <span className="aq-lib-row-cover">
                    {img ? (
                      <img src={img} alt="" className="w-full h-full object-cover" loading="lazy" />
                    ) : (
                      <Disc3 size={16} className="text-ink-muted opacity-40" aria-hidden="true" />
                    )}
                  </span>
                  <span className="truncate font-medium text-ink">{alb.title}</span>
                  <span className="truncate text-ink-muted">{alb.various ? t("lib.various") : alb.artist || ""}</span>
                </button>
                <ActionMenu ariaLabel={t("lib.more")} entries={albumMenu(alb)} />
              </div>
            );
          })}
        </div>
      ) : (
        <div className="aq-lib-grid">
          {shown.map((alb) => {
            const img = artCache[alb.id];
            const menuEntries = albumMenu(alb);
            return (
              <div
                key={alb.id}
                className="group relative flex flex-col rounded-md border border-border bg-surface-1 hover:border-border-strong overflow-hidden transition-colors aq-lib-card"
                data-selected={currentAlbum?.id === alb.id ? "true" : undefined}
                data-testid={`album-card-${alb.id}`}
              >
                <button
                  type="button"
                  className="flex flex-col text-start bg-transparent border-0 p-0 cursor-pointer text-inherit w-full"
                  onClick={() => openAlbum(alb.id)}
                >
                  <div className="aspect-square w-full bg-surface-2 flex items-center justify-center overflow-hidden border-b border-border">
                    {img ? (
                      <img src={img} alt={alb.title} className="w-full h-full object-cover" loading="lazy" />
                    ) : (
                      <Disc3 size={34} className="text-ink-muted opacity-40" aria-hidden="true" />
                    )}
                  </div>
                  <div className="p-2.5 pe-8 min-w-0">
                    <div className="text-[12px] font-medium text-ink truncate">{alb.title}</div>
                    <div className="text-[11px] text-ink-muted truncate mt-0.5">
                      {alb.various ? t("lib.various") : alb.artist || ""}
                    </div>
                  </div>
                </button>
                <div className="absolute bottom-1.5 end-1.5">
                  <ActionMenu ariaLabel={t("lib.more")} entries={menuEntries} />
                </div>
              </div>
            );
          })}
        </div>
      )}

      {albums.length < albumsTotal && (
        <div className="flex justify-center pt-2">
          <button
            type="button"
            className="aq-btn"
            disabled={albumsLoading}
            onClick={() => loadAlbums(albums.length, true)}
            data-testid="btn-albums-load-more"
          >
            {albumsLoading ? t("lib.loading") : t("lib.more")}
          </button>
        </div>
      )}

      <PlaylistChooserDialog
        open={addTarget !== null}
        onClose={() => setAddTarget(null)}
        playlists={editablePlaylists}
        title={t("lib.chooseList")}
        onPick={handleChoosePlaylist}
      />
    </div>
    {detail}
    </div>
  );
}

function PlaylistChooserDialog({
  open,
  onClose,
  playlists,
  title,
  onPick,
}: {
  open: boolean;
  onClose: () => void;
  playlists: Array<{ id: string; name: string; count?: number }>;
  title: string;
  onPick: (id: string, name: string) => void;
}) {
  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && onClose()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup">
          <Dialog.Title className="m-0 text-[15px] font-semibold text-ink mb-3">
            {title}
          </Dialog.Title>
          <div className="flex flex-col gap-1.5 max-h-[260px] overflow-y-auto">
            {playlists.map((pl) => (
              <button
                key={pl.id}
                type="button"
                className="aq-btn justify-between w-full"
                onClick={() => onPick(pl.id, pl.name)}
              >
                <span className="truncate">{pl.name}</span>
                {typeof pl.count === "number" && (
                  <span className="font-mono text-[11px] text-ink-subtle">{pl.count}</span>
                )}
              </button>
            ))}
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
