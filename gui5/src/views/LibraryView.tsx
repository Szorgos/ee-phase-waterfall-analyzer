import {
  AlertTriangle,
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
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import type { ViewSlots } from "@/types/layout";
import { AlbumsPane } from "./library/AlbumsPane";
import { FoldersPane } from "./library/FoldersPane";
import { PlaylistsPane } from "./library/PlaylistsPane";
import { QueueFullPane } from "./library/QueueFullPane";
import { RadioPane } from "./library/RadioPane";

const SUBTABS: ReadonlyArray<{ id: LibrarySubTab; labelKey: string; icon: typeof Disc3 }> = [
  { id: "albums", labelKey: "lib.albums", icon: Disc3 },
  { id: "folders", labelKey: "lib.folders", icon: Folder },
  { id: "lists", labelKey: "lib.lists", icon: ListMusic },
  { id: "queue", labelKey: "lib.queue", icon: ListOrdered },
  { id: "radio", labelKey: "lib.radio", icon: Radio },
];

function LibraryToolbar() {
  const lang = useAppStore((s) => s.lang);
  const libTab = usePlayerStore((s) => s.libTab);
  const setLibTab = usePlayerStore((s) => s.setLibTab);
  const albumCount = usePlayerStore((s) => s.libraryInfo.albums);
  const listCount = usePlayerStore((s) => s.playlists.length);
  const radioCount = usePlayerStore((s) => s.radioItems.length);
  const queueCount = usePlayerStore((s) => s.queueCount);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  // Darabszám csak ott áll, ahol van mit számolni: a listák és az állomások száma a betöltött adatból jön, ezért a
  // nullát nem írjuk ki (lehet, hogy még nem érkezett meg)
  const counts: Partial<Record<LibrarySubTab, number>> = {
    albums: albumCount > 0 ? albumCount : undefined,
    lists: listCount > 0 ? listCount : undefined,
    radio: radioCount > 0 ? radioCount : undefined,
    queue: queueCount > 0 ? queueCount : undefined,
  };

  return (
    <div className="flex flex-col gap-2 w-full">
    <div className="flex flex-wrap items-center justify-between gap-2 w-full">
      {/* 5 alnézet fül az eszközsorban */}
      <div className="aq-seg aq-seg-phone-icons" role="tablist" aria-label={t("view.library")}>
        {SUBTABS.map((tab) => {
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

      <HelpLink topic={`library.${libTab}`} short />
    </div>
    <LibraryStatus />
    </div>
  );
}

/**
 * G4-2: a zenetár állapota egy helyen, a lapok alatt: méret, zenei mappák, bejárás, és a „Zenei mappák” gomb.
 * A hiba szóval áll a mappák cellájában; a hibák száma gomb, a mappák ablakát nyitja (mint eddig a jelvény).
 */
function LibraryStatus() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const info = usePlayerStore((s) => s.libraryInfo);
  const openModal = useSystemStore((s) => s.openModal);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const roots = info.roots.length;

  return (
    <div className="aq-lib-status" data-testid="lib-status">
      <div>
        <span className="aq-lib-status-k">{t("view.library")}</span>
        <b data-testid="lib-status-size">{t("lib.stats", { tracks: info.tracks, albums: info.albums })}</b>
      </div>
      <div>
        <span className="aq-lib-status-k">{t("lib.roots")}</span>
        <b data-testid="lib-status-roots" data-error={info.errorCount > 0 ? "true" : undefined}>
          {roots === 0 && info.errorCount === 0
            ? t("lib.status.rootsNone")
            : info.errorCount > 0
              ? t("lib.status.rootsErr", { n: roots })
              : t("lib.status.rootsOk", { n: roots })}
          {info.errorCount > 0 && (
            <button
              type="button"
              className="aq-btn aq-lib-err-btn"
              onClick={() => openModal("libraryRoots")}
              title={t("lib.libErrGeneric")}
            >
              <AlertTriangle size={12} className="text-warn" aria-hidden="true" />
              <span className="font-mono">{info.errorCount}</span>
            </button>
          )}
        </b>
      </div>
      <div>
        <span className="aq-lib-status-k">{t("lib.status.scan")}</span>
        <b data-testid="lib-status-scan">
          {info.scanning && <RefreshCw size={12} className="animate-spin text-accent" aria-hidden="true" />}
          {info.scanning ? `${t("library.scanningText")} (${info.scanned})` : t("lib.status.scanIdle")}
        </b>
      </div>
      <div className="aq-lib-status-end">
        <button
          type="button"
          className="aq-btn aq-lib-roots-btn"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => openModal("libraryRoots")}
          title={t("library.btnTitle")}
          data-testid="btn-open-library-roots"
        >
          <FolderCog size={13} aria-hidden="true" />
          <span>{t("lib.roots")}…</span>
        </button>
      </div>
    </div>
  );
}
function LibraryStage() {
  const libTab = usePlayerStore((s) => s.libTab);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");

  const pane = (() => {
    switch (libTab) {
      case "albums":
        return <AlbumsPane />;
      case "folders":
        return <FoldersPane />;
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
      className="border-0 p-0 m-0 min-w-0 disabled:opacity-65"
    >
      {pane}
    </fieldset>
  );
}

/**
 * Zenetár & Rádió munkaterület (F-051 – F-059):
 * Teljes szélességű színpad (inspektor nélkül), az alnézet-sáv az eszközsorban.
 */
export function buildLibraryViewSlots(): ViewSlots {
  return {
    toolbar: <LibraryToolbar />,
    stage: <LibraryStage />,
  };
}
