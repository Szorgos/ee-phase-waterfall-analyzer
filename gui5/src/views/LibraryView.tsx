import {
  AlertTriangle,
  Clapperboard,
  Disc3,
  Folder,
  FolderCog,
  ListMusic,
  ListOrdered,
  Radio,
  RefreshCw,
} from "lucide-react";
import { HelpLink } from "@/help/HelpLink";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { FILMS_CAP } from "@/store/filmStore";
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import type { ViewSlots } from "@/types/layout";
import { AlbumsPane, AlbumTools } from "./library/AlbumsPane";
import { FilmsPane, FilmTools } from "./library/FilmsPane";
import { FoldersPane } from "./library/FoldersPane";
import { LibraryMenuHost } from "./library/libraryMenu";
import { PlaylistsPane } from "./library/PlaylistsPane";
import { QueueFullPane } from "./library/QueueFullPane";
import { RadioPane, RadioTools } from "./library/RadioPane";
import "@/styles/views/zenetar.css";

const SUBTABS: ReadonlyArray<{ id: LibrarySubTab; labelKey: string; icon: typeof Disc3 }> = [
  { id: "albums", labelKey: "lib.albums", icon: Disc3 },
  { id: "folders", labelKey: "lib.folders", icon: Folder },
  { id: "films", labelKey: "lib.filmsTitle", icon: Clapperboard },
  { id: "lists", labelKey: "lib.lists", icon: ListMusic },
  { id: "queue", labelKey: "lib.queue", icon: ListOrdered },
  { id: "radio", labelKey: "lib.radio", icon: Radio },
];

/** A Filmek fül csak ott van, ahol a motor filmlistát is ad; régebbi motornál a filmek a Mappák fülön látszanak. */
const useHasFilms = () => useDspStore((s) => s.caps.includes(FILMS_CAP));
/** A megnyitott alnézet: ha a Filmek fül a másik gépen nincs meg, helyette a Mappák nyílik. */
function useLibTab(): LibrarySubTab {
  const tab = usePlayerStore((s) => s.libTab);
  const films = useHasFilms();
  return tab === "films" && !films ? "folders" : tab;
}

/**
 * A Zenetár felső sora az elfogadott terv szerint (asztal-A-zenetar-5): balra az öt alnézet füle a darabszámmal,
 * jobbra az alnézet eszközei (Albumok: kereső és rács / lista; Rádió: „Új állomás” és, amíg szól, „Leállítás”), a
 * „Zenei mappák…” gomb és a súgó; alatta egy halk
 * sorban a zenetár állapota. Nincs külön csík és doboz: a sor a kártyák fölött, a háttéren áll.
 */
function LibraryToolbar() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const libTab = useLibTab();
  const hasFilms = useHasFilms();
  const filmCount = usePlayerStore((s) => s.libraryInfo.videos ?? 0);
  const setLibTab = usePlayerStore((s) => s.setLibTab);
  const albumCount = usePlayerStore((s) => s.libraryInfo.albums);
  const listCount = usePlayerStore((s) => s.playlists.length);
  const radioCount = usePlayerStore((s) => s.radioItems.length);
  const queueCount = usePlayerStore((s) => s.queueCount);
  const openModal = useSystemStore((s) => s.openModal);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  // Darabszám csak ott áll, ahol van mit számolni: a listák és az állomások száma a betöltött adatból jön, ezért a
  // nullát nem írjuk ki (lehet, hogy még nem érkezett meg)
  const counts: Partial<Record<LibrarySubTab, number>> = {
    albums: albumCount > 0 ? albumCount : undefined,
    films: filmCount > 0 ? filmCount : undefined,
    lists: listCount > 0 ? listCount : undefined,
    radio: radioCount > 0 ? radioCount : undefined,
    queue: queueCount > 0 ? queueCount : undefined,
  };

  return (
    <div className="aq-zt-fejlec">
      <div className="aq-zt-fejlec-sor">
        {/* 5 alnézet fül */}
        <div className="aq-seg aq-seg-phone-icons aq-zt-fulek" role="tablist" aria-label={t("view.library")}>
          {SUBTABS.filter((tab) => tab.id !== "films" || hasFilms).map((tab) => {
            const Icon = tab.icon;
            const active = libTab === tab.id;
            return (
              <button
                key={tab.id}
                type="button"
                role="tab"
                aria-selected={active}
                data-active={active ? "true" : "false"}
                onClick={() => setLibTab(tab.id)}
                title={t(tab.labelKey)}
                data-testid={`lib-subtab-${tab.id}`}
              >
                <Icon size={13} aria-hidden="true" />
                <span>{t(tab.labelKey)}</span>
                {counts[tab.id] !== undefined && (
                  <small className="aq-lib-count" data-testid={`lib-count-${tab.id}`}>
                    {counts[tab.id]}
                  </small>
                )}
              </button>
            );
          })}
        </div>

        <div className="aq-zt-eszkozok">
          {libTab === "albums" && <AlbumTools />}
          {libTab === "films" && <FilmTools />}
          {libTab === "radio" && <RadioTools />}
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("libraryRoots")}
            title={t("library.btnTitle")}
            data-testid="btn-open-library-roots"
          >
            <FolderCog size={13} aria-hidden="true" />
            <span>{t("lib.roots")}…</span>
          </button>
          <HelpLink topic={`library.${libTab}`} short />
        </div>
      </div>
      <LibraryStatus />
    </div>
  );
}

/**
 * A zenetár állapota egy halk sorban a fülek alatt: méret, zenei mappák, és ha fut, a bejárás. A három adat neve
 * (Zenetár, Zenei mappák, Bejárás) a képernyőolvasónak megmarad; a szemnek a szöveg maga mondja meg, miről szól.
 * A hiba szóval áll; a hibák száma gomb, a mappák ablakát nyitja. Amíg nem fut bejárás, az a rész nem látszik.
 */
function LibraryStatus() {
  const lang = useAppStore((s) => s.lang);
  const info = usePlayerStore((s) => s.libraryInfo);
  const openModal = useSystemStore((s) => s.openModal);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const roots = info.roots.length;
  const rootsState = roots === 0 && info.errorCount === 0 ? "none" : info.errorCount > 0 ? "error" : "ok";

  return (
    <div className="aq-zt-allapot" data-testid="lib-status">
      <span>
        <span className="sr-only">{t("view.library")}: </span>
        <b data-testid="lib-status-size">{t("lib.stats", { tracks: info.tracks, albums: info.albums })}{info.videos ? ` · ${t("lib.films", { n: info.videos })}` : ""}</b>
      </span>
      <span data-state={rootsState}>
        <span className="sr-only">{t("lib.roots")}: </span>
        <b data-testid="lib-status-roots" data-error={info.errorCount > 0 ? "true" : undefined}>
          {rootsState === "none"
            ? t("lib.status.rootsNone")
            : rootsState === "error"
              ? t("lib.status.rootsErr", { n: roots })
              : t("lib.status.rootsOk", { n: roots })}
          {info.errorCount > 0 && (
            <button
              type="button"
              className="aq-btn aq-zt-hiba-gomb"
              onClick={() => openModal("libraryRoots")}
              title={t("lib.libErrGeneric")}
            >
              <AlertTriangle size={12} className="text-warn" aria-hidden="true" />
              <span className="font-mono">{info.errorCount}</span>
            </button>
          )}
        </b>
      </span>
      <span className={info.scanning ? undefined : "sr-only"}>
        <span className="sr-only">{t("lib.status.scan")}: </span>
        <b data-testid="lib-status-scan">
          {info.scanning && <RefreshCw size={12} className="animate-spin text-accent" aria-hidden="true" />}
          {info.scanning ? `${t("library.scanningText")} (${info.scanned})` : t("lib.status.scanIdle")}
        </b>
      </span>
    </div>
  );
}

function LibraryStage() {
  const libTab = useLibTab();
  const offline = useAppStore((s) => s.connectionPhase !== "connected");

  const pane = (() => {
    switch (libTab) {
      case "albums":
        return <AlbumsPane />;
      case "folders":
        return <FoldersPane />;
      case "films":
        return <FilmsPane />;
      case "lists":
        return <PlaylistsPane />;
      case "queue":
        return <QueueFullPane />;
      case "radio":
        return <RadioPane />;
    }
  })();

  return (
    <fieldset
      disabled={offline}
      aria-disabled={offline || undefined}
      className="aq-zt-szinpad border-0 p-0 m-0 min-w-0 disabled:opacity-65"
      data-tab={libTab}
    >
      {pane}
      <LibraryMenuHost />
    </fieldset>
  );
}

/**
 * Zenetár & Rádió munkaterület (F-051 – F-059):
 * Teljes szélességű színpad (oldalsó panel nélkül), az alnézet-sáv a nézet felső sorában.
 */
export function buildLibraryViewSlots(): ViewSlots {
  return {
    toolbar: <LibraryToolbar />,
    stage: <LibraryStage />,
  };
}
