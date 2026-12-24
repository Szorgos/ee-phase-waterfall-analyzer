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
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const libTab = usePlayerStore((s) => s.libTab);
  const setLibTab = usePlayerStore((s) => s.setLibTab);
  const libraryInfo = usePlayerStore((s) => s.libraryInfo);
  const openModal = useSystemStore((s) => s.openModal);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  return (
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
            </button>
          );
        })}
      </div>

      {/* Statisztika, bejárás jelző, hibajelvény, Zenei mappák gomb */}
      <div className="flex items-center gap-2.5 text-[12px]">
        <HelpLink topic={`library.${libTab}`} short />
        {libraryInfo.scanning ? (
          <span className="flex items-center gap-1.5 font-mono text-[11px] text-accent">
            <RefreshCw size={12} className="animate-spin" aria-hidden="true" />
            <span>{t("library.scanningText")} ({libraryInfo.scanned})</span>
          </span>
        ) : (
          <span className="font-mono text-[11px] text-ink-muted tabular-nums">
            {t("lib.stats", { tracks: libraryInfo.tracks, albums: libraryInfo.albums })}
          </span>
        )}

        {libraryInfo.errorCount > 0 && (
          <button
            type="button"
            className="aq-btn h-[26px] px-2 text-[11px] border-warn/60"
            onClick={() => openModal("libraryRoots")}
            title={t("lib.libErrGeneric")}
          >
            <AlertTriangle size={12} className="text-warn" aria-hidden="true" />
            <span className="font-mono">{libraryInfo.errorCount}</span>
          </button>
        )}

        <button
          type="button"
          className="aq-btn h-[28px] text-[12px]"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => openModal("libraryRoots")}
          title={t("library.btnTitle")}
          data-testid="btn-open-library-roots"
        >
          <FolderCog size={13} aria-hidden="true" />
          <span>{t("lib.roots")}</span>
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
