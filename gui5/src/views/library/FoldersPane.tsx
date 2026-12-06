import { useEffect } from "react";
import {
  ArrowLeft,
  Folder,
  ListEnd,
  ListStart,
  Music,
  Play,
  Shuffle,
} from "lucide-react";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";

/**
 * Mappák böngésző alnézet (F-053):
 * Mappahierarchia bejárása, felfelé navigáció, mappa / szám lejátszása és sorba tétele.
 */
export function FoldersPane() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const currentFolder = usePlayerStore((s) => s.currentFolder);
  const folderTrail = usePlayerStore((s) => s.folderTrail);
  const openFolder = usePlayerStore((s) => s.openFolder);
  const goFolderUp = usePlayerStore((s) => s.goFolderUp);
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const queueAddSource = usePlayerStore((s) => s.queueAddSource);
  const showToast = useSystemStore((s) => s.showToast);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (connected && !currentFolder) {
      openFolder("");
    }
  }, [connected, currentFolder, openFolder]);

  const folders = currentFolder?.folders ?? [];
  const tracks = currentFolder?.tracks ?? [];
  const hasParent = folderTrail.length > 0;

  return (
    <div className="flex flex-col gap-3" data-testid="folders-pane">
      {/* Morzsamenü + mappaműveletek */}
      <div className="flex flex-wrap items-center justify-between gap-2 p-2.5 rounded-md border border-border bg-surface-1">
        <div className="flex items-center gap-2 min-w-0">
          {hasParent && (
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px]"
              onClick={goFolderUp}
              data-testid="btn-folder-up"
            >
              <ArrowLeft size={13} aria-hidden="true" />
              <span>{t("lib.back")}</span>
            </button>
          )}
          <span className="text-[13px] font-medium text-ink truncate">
            {currentFolder?.name || t("lib.folders")}
          </span>
        </div>

        {currentFolder?.id && (
          <div className="flex items-center gap-1.5">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[28px] text-[12px]"
              onClick={() => queuePlaySource("folder", { id: currentFolder.id })}
            >
              <Play size={12} aria-hidden="true" />
              <span>{t("lib.play")}</span>
            </button>
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px]"
              onClick={() => queuePlaySource("folder", { id: currentFolder.id, shuffle: true })}
            >
              <Shuffle size={12} aria-hidden="true" />
              <span>{t("lib.shuffle")}</span>
            </button>
          </div>
        )}
      </div>

      {/* Üres mappa */}
      {folders.length === 0 && tracks.length === 0 ? (
        <div className="py-12 text-center text-[13px] text-ink-muted">{t("lib.folderEmpty")}</div>
      ) : (
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
          {/* Almappák */}
          {folders.map((f) => {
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
                  showToast(t("lib.queued"), "ok");
                },
              },
              {
                id: "last",
                label: t("lib.playLast"),
                icon: <ListEnd size={13} />,
                onSelect: () => {
                  queueAddSource(false, "folder", { id: f.id });
                  showToast(t("lib.queued"), "ok");
                },
              },
            ];
            return (
              <div
                key={f.id}
                className="flex items-center gap-3 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
              >
                <button
                  type="button"
                  className="flex items-center gap-2.5 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() => openFolder(f.id, f.name)}
                >
                  <Folder size={15} className="text-accent shrink-0" aria-hidden="true" />
                  <span className="truncate font-medium text-ink">{f.name}</span>
                  {typeof f.tracks === "number" && (
                    <span className="font-mono text-[11px] text-ink-subtle shrink-0">
                      ({t("lib.tracks", { n: f.tracks })})
                    </span>
                  )}
                </button>
                <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
              </div>
            );
          })}

          {/* Számok a mappában */}
          {tracks.map((tr) => {
            const entries: ActionMenuEntry[] = [
              {
                id: "play",
                label: t("lib.play"),
                icon: <Play size={13} />,
                onSelect: () =>
                  queuePlaySource("folder", { id: currentFolder?.id ?? "", start: tr.id }),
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
            return (
              <div
                key={tr.id}
                className="flex items-center gap-3 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
              >
                <button
                  type="button"
                  className="flex items-center gap-2.5 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() =>
                    queuePlaySource("folder", { id: currentFolder?.id ?? "", start: tr.id })
                  }
                >
                  <Music size={14} className="text-ink-muted shrink-0" aria-hidden="true" />
                  <div className="min-w-0 flex-1">
                    <div className="truncate font-medium text-ink">{tr.title}</div>
                    {(tr.artist || tr.album) && (
                      <div className="truncate text-[11px] text-ink-muted">
                        {[tr.artist, tr.album].filter(Boolean).join(" — ")}
                      </div>
                    )}
                  </div>
                </button>
                {typeof tr.duration === "number" && (
                  <span className="font-mono text-[11px] text-ink-subtle tabular-nums shrink-0">
                    {formatDuration(tr.duration)}
                  </span>
                )}
                <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
              </div>
            );
          })}
        </div>
      )}
    </div>
  );
}
