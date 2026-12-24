import { useEffect, useLayoutEffect, useRef, useState } from "react";
import {
  ArrowLeft,
  ListEnd,
  ListPlus,
  ListStart,
  Play,
  Search,
  Shuffle,
} from "lucide-react";
import { Dialog } from "@base-ui/react/dialog";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { useAlbumViewStore } from "./albumViewStore";

interface AddToListTarget {
  source: "album" | "tracks";
  id?: string;
  ids?: string[];
}

/** Borító nélküli album jele: a cím első két szavának kezdőbetűje (egy szónál az első két betű). */
export function albumMonogram(title: string): string {
  const words = title.trim().split(/\s+/).filter(Boolean);
  const first = (w: string | undefined) => (w ? (Array.from(w)[0] ?? "") : "");
  const letters = words.length >= 2 ? first(words[0]) + first(words[1]) : Array.from(words[0] ?? "").slice(0, 2).join("");
  return letters.toLocaleUpperCase();
}

/** Borító: a kép, vagy ha nincs, a cím kezdőbetűi halk alapon. Díszítő elem, a cím mindig mellette áll. */
export function Cover({ src, title, className }: { src: string | null | undefined; title: string; className?: string }) {
  return (
    <span className={`aq-zt-borito${className ? ` ${className}` : ""}`}>
      {src ? (
        <img src={src} alt="" loading="lazy" />
      ) : (
        // A betűjel stílusból jelenik meg (attribútumból), így nem kerül a gomb szövegébe és elérhető nevébe
        <span className="aq-zt-monogram" aria-hidden="true" data-jel={albumMonogram(title)} />
      )}
    </span>
  );
}

/**
 * Az Albumok alnézet eszközei a nézet felső sorában: keresés a betöltött albumok között (a motornak nincs kereső
 * üzenete, ezért a felirat ezt mondja), és rács / lista váltó.
 */
export function AlbumTools() {
  const lang = useAppStore((s) => s.lang);
  const query = useAlbumViewStore((s) => s.query);
  const mode = useAlbumViewStore((s) => s.mode);
  const setQuery = useAlbumViewStore((s) => s.setQuery);
  const pickMode = useAlbumViewStore((s) => s.pickMode);
  const t = (key: string) => translate(lang, key);

  return (
    <>
      <label className="aq-zt-kereso">
        <Search size={14} aria-hidden="true" />
        <input
          type="search"
          value={query}
          onChange={(e) => setQuery(e.target.value)}
          placeholder={t("lib.search")}
          aria-label={t("lib.search")}
          data-testid="lib-album-search"
        />
      </label>
      <div className="aq-seg" role="group" aria-label={t("lib.viewLabel")}>
        {(["grid", "list"] as const).map((m) => (
          <button key={m} type="button" aria-pressed={mode === m} onClick={() => pickMode(m)} data-testid={`btn-lib-view-${m}`}>
            {t(m === "grid" ? "lib.viewGrid" : "lib.viewList")}
          </button>
        ))}
      </div>
    </>
  );
}

/**
 * Albumok alnézet (F-052), az elfogadott terv szerint (asztal-A-zenetar-5):
 * - balra az albumok fala egy kártyában (lapozva, limit: 60; lusta `library_art` kérés, legfeljebb 4 egyszerre),
 * - jobbra a megnyitott album kártyája: borító, cím, előadó, a telt „Lejátszás” és mellette „A sor végére”, alattuk
 *   halkan a ritkább műveletek, majd a számok. Keskeny ablakban az album kártyája a fal helyére kerül; a „Vissza”
 *   mindkét esetben bezárja.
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
  // A szóló szám: a sor a zenetárból épül, ezért a sor aktuális elemének azonosítója a zenetári szám azonosítója
  // (src/play_queue.cpp: a sor elemei a forrás számainak `id`-jét viszik tovább). Más forrásból (rádió, külső
  // lejátszó) szóló hangnál nincs egyezés, így kiemelés sincs.
  const playingTrackId = usePlayerStore((s) =>
    s.media.available && s.queueIndex >= 0 ? (s.queueItems[s.queueIndex]?.id ?? null) : null
  );
  const addToPlaylist = usePlayerStore((s) => s.addToPlaylist);
  const showToast = useSystemStore((s) => s.showToast);

  const query = useAlbumViewStore((s) => s.query);
  const mode = useAlbumViewStore((s) => s.mode);

  const [addTarget, setAddTarget] = useState<AddToListTarget | null>(null);
  const initialRequestedRef = useRef(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // A keresett szöveg az alnézet megnyitásakor üres, a megjelenítés a tárolt választás (festés előtt, villanás nélkül)
  useLayoutEffect(() => {
    useAlbumViewStore.getState().reset();
  }, []);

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

  const queueAlbum = (id: string, next: boolean) => {
    queueAddSource(next, "album", { id });
    showToast(t("lib.queued"), "ok");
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
        onSelect: () => queueAlbum(alb.id, true),
      },
      {
        id: "last",
        label: t("lib.playLast"),
        icon: <ListEnd size={13} />,
        onSelect: () => queueAlbum(alb.id, false),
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

  const artistOf = (a: { artist?: string; various?: boolean }) => (a.various ? t("lib.various") : a.artist || "");

  // A megnyitott album kártyája: széles ablakban a fal mellett, keskenyben a fal helyén
  const detail = currentAlbum
    ? (() => {
        const albumId = currentAlbum.id;
        const albumArtist = artistOf(currentAlbum);

        return (
          <section className="aq-zt-kartya aq-zt-album" data-testid="album-detail-view" aria-label={currentAlbum.title}>
            <div className="aq-zt-album-fej">
              <button type="button" className="aq-btn aq-btn-ghost aq-zt-vissza" onClick={closeAlbum} data-testid="btn-album-back">
                <ArrowLeft size={13} aria-hidden="true" />
                <span>{t("lib.back")}</span>
              </button>
            </div>

            <Cover src={artCache[albumId]} title={currentAlbum.title} className="aq-zt-borito-nagy" />
            <h2 className="aq-zt-album-cim">{currentAlbum.title}</h2>
            {albumArtist && <div className="aq-zt-album-eloado">{albumArtist}</div>}
            {currentAlbum.year ? <div className="aq-zt-album-adat">{currentAlbum.year}</div> : null}

            <div className="aq-zt-album-gombok">
              <button
                type="button"
                className="aq-btn aq-btn-primary aq-zt-lejatszas"
                onClick={() => queuePlaySource("album", { id: albumId })}
                title={t("lib.playAlbum")}
                data-testid="btn-album-play"
              >
                <Play size={13} aria-hidden="true" />
                <span>{t("lib.play")}</span>
              </button>
              <button type="button" className="aq-btn" onClick={() => queueAlbum(albumId, false)}>
                {t("lib.playLast")}
              </button>
            </div>
            {/* A ritkább műveletek halkan, felirattal: egy kattintásra maradnak, de nem versenyeznek a telt gombbal */}
            <div className="aq-zt-album-tobbi">
              <button
                type="button"
                className="aq-btn aq-btn-ghost"
                onClick={() => queuePlaySource("album", { id: albumId, shuffle: true })}
              >
                <Shuffle size={13} aria-hidden="true" />
                <span>{t("lib.shuffle")}</span>
              </button>
              <button type="button" className="aq-btn aq-btn-ghost" onClick={() => queueAlbum(albumId, true)}>
                <ListStart size={13} aria-hidden="true" />
                <span>{t("lib.playNext")}</span>
              </button>
              {editablePlaylists.length > 0 && (
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost"
                  onClick={() => setAddTarget({ source: "album", id: albumId })}
                >
                  <ListPlus size={13} aria-hidden="true" />
                  <span>{t("lib.addToList")}</span>
                </button>
              )}
            </div>

            <div className="aq-zt-szamlista-cim">{t("lib.tracks", { n: currentAlbum.tracks.length })}</div>
            <div className="aq-zt-szamlista">
              {currentAlbum.tracks.map((tr, i) => {
                const entries: ActionMenuEntry[] = [
                  {
                    id: "play",
                    label: t("lib.play"),
                    icon: <Play size={13} />,
                    onSelect: () => queuePlaySource("album", { id: albumId, start: tr.id }),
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
                // Az előadó csak ott áll a számnál, ahol más, mint az albumé (egy adat egyszer)
                const trackArtist = tr.artist && tr.artist !== currentAlbum.artist ? tr.artist : "";

                const playing = tr.id === playingTrackId;

                return (
                  <div key={tr.id} className="aq-zt-szam" data-playing={playing ? "true" : undefined}>
                    <button
                      type="button"
                      className="aq-zt-szam-fo"
                      aria-current={playing ? "true" : undefined}
                      onClick={() => queuePlaySource("album", { id: albumId, start: tr.id })}
                    >
                      <span className="aq-zt-szam-n">{tr.track ?? i + 1}</span>
                      <span className="aq-zt-szam-cim">
                        <span>{tr.title}</span>
                        {trackArtist && <small>{trackArtist}</small>}
                      </span>
                      <span className="aq-zt-szam-hossz">
                        {typeof tr.duration === "number" ? formatDuration(tr.duration) : ""}
                      </span>
                    </button>
                    <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
                  </div>
                );
              })}
            </div>
          </section>
        );
      })()
    : null;

  return (
    <div className="aq-zt-ket" data-open={currentAlbum ? "true" : "false"}>
      <div className="aq-zt-kartya aq-zt-fal" data-testid="albums-grid-view">
        {albums.length === 0 ? (
          <div className="aq-zt-ures">{albumsLoading ? t("lib.loading") : t("lib.noAlbums")}</div>
        ) : shown.length === 0 ? (
          <p className="aq-zt-ures" data-testid="lib-album-nomatch">
            {t("lib.searchNone")}
          </p>
        ) : mode === "list" ? (
          <div className="aq-zt-sorok" data-testid="albums-list">
            {shown.map((alb) => (
              <div
                key={alb.id}
                className="aq-zt-sor"
                data-selected={currentAlbum?.id === alb.id ? "true" : undefined}
                data-testid={`album-card-${alb.id}`}
              >
                <button
                  type="button"
                  className="aq-zt-sor-fo"
                  aria-current={currentAlbum?.id === alb.id ? "true" : undefined}
                  onClick={() => openAlbum(alb.id)}
                >
                  <Cover src={artCache[alb.id]} title={alb.title} className="aq-zt-borito-kis" />
                  <span className="aq-zt-sor-cim">{alb.title}</span>
                  <span className="aq-zt-sor-eloado">{artistOf(alb)}</span>
                </button>
                <ActionMenu ariaLabel={t("lib.more")} entries={albumMenu(alb)} />
              </div>
            ))}
          </div>
        ) : (
          <div className="aq-zt-racs">
            {shown.map((alb) => (
              <div
                key={alb.id}
                className="aq-zt-csempe"
                data-selected={currentAlbum?.id === alb.id ? "true" : undefined}
                data-testid={`album-card-${alb.id}`}
              >
                <button
                  type="button"
                  className="aq-zt-csempe-fo"
                  aria-current={currentAlbum?.id === alb.id ? "true" : undefined}
                  onClick={() => openAlbum(alb.id)}
                >
                  <Cover src={artCache[alb.id]} title={alb.title} />
                  <span className="aq-zt-csempe-cim">{alb.title}</span>
                  <span className="aq-zt-csempe-eloado">{artistOf(alb)}</span>
                </button>
                <div className="aq-zt-csempe-menu">
                  <ActionMenu ariaLabel={t("lib.more")} entries={albumMenu(alb)} />
                </div>
              </div>
            ))}
          </div>
        )}

        {albums.length > 0 && (
          <div className="aq-zt-fal-lab">
            <span data-testid="lib-album-loaded">
              {t("lib.loaded", { n: albums.length, total: Math.max(albumsTotal, albums.length) })}
            </span>
            {albums.length < albumsTotal && (
              <button
                type="button"
                className="aq-btn"
                disabled={albumsLoading}
                onClick={() => loadAlbums(albums.length, true)}
                data-testid="btn-albums-load-more"
              >
                {albumsLoading ? t("lib.loading") : t("lib.more")}
              </button>
            )}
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
