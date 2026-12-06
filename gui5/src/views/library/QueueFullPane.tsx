import { useState } from "react";
import {
  ArrowDown,
  ArrowUp,
  Play,
  Repeat,
  Repeat1,
  Save,
  Shuffle,
  Trash2,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { formatDuration } from "@/components/PlayerBar";
import { PromptDialog } from "@/components/PromptDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";

/**
 * Zenetár → Sor teljes alnézet (F-055):
 * Ugrás, átrendezés, eltávolítás, mentés listaként, ürítés (AlertDialog R12), keverés/ismétlés.
 */
export function QueueFullPane() {
  const lang = useAppStore((s) => s.lang);
  const queueItems = usePlayerStore((s) => s.queueItems);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const queueRepeat = usePlayerStore((s) => s.queueRepeat);
  const queueShuffle = usePlayerStore((s) => s.queueShuffle);

  const queueJump = usePlayerStore((s) => s.queueJump);
  const queueMove = usePlayerStore((s) => s.queueMove);
  const queueRemove = usePlayerStore((s) => s.queueRemove);
  const queueClear = usePlayerStore((s) => s.queueClear);
  const cycleRepeat = usePlayerStore((s) => s.cycleRepeat);
  const toggleShuffle = usePlayerStore((s) => s.toggleShuffle);
  const createPlaylist = usePlayerStore((s) => s.createPlaylist);
  const showToast = useSystemStore((s) => s.showToast);

  const [savePromptOpen, setSavePromptOpen] = useState(false);
  const [clearConfirmOpen, setClearConfirmOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const repeatLabel =
    queueRepeat === "one"
      ? t("lib.repeatOne")
      : queueRepeat === "all"
        ? t("lib.repeatAll")
        : t("lib.repeatOff");

  return (
    <div className="flex flex-col gap-3" data-testid="queue-full-pane">
      <div className="flex flex-wrap items-center justify-between gap-2 p-2.5 rounded-md border border-border bg-surface-1">
        <div className="flex items-center gap-2">
          <button
            type="button"
            className={`aq-btn h-[28px] text-[12px] ${queueShuffle ? "aq-btn-active" : ""}`}
            onClick={toggleShuffle}
            aria-pressed={queueShuffle}
          >
            <Shuffle size={13} aria-hidden="true" />
            <span>{queueShuffle ? t("lib.shuffleOn") : t("lib.shuffleOff")}</span>
          </button>
          <button
            type="button"
            className={`aq-btn h-[28px] text-[12px] ${queueRepeat !== "off" ? "aq-btn-active" : ""}`}
            onClick={cycleRepeat}
          >
            {queueRepeat === "one" ? (
              <Repeat1 size={13} aria-hidden="true" />
            ) : (
              <Repeat size={13} aria-hidden="true" />
            )}
            <span>{repeatLabel}</span>
          </button>
        </div>

        <div className="flex items-center gap-2">
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={queueItems.length === 0}
            onClick={() => setSavePromptOpen(true)}
            data-testid="btn-queue-save-list"
          >
            <Save size={13} aria-hidden="true" />
            <span>{t("lib.saveAsList")}</span>
          </button>
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={queueItems.length === 0}
            onClick={() => setClearConfirmOpen(true)}
            data-testid="btn-queue-full-clear"
          >
            <Trash2 size={13} aria-hidden="true" />
            <span>{t("lib.clear")}</span>
          </button>
        </div>
      </div>

      {queueItems.length === 0 ? (
        <div className="py-12 text-center text-[13px] text-ink-muted">{t("lib.queueEmpty")}</div>
      ) : (
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
          {queueItems.map((item, idx) => {
            const isCurrent = idx === queueIndex;
            return (
              <div
                key={`${item.id}-${idx}`}
                className={`flex items-center gap-3 px-3 py-2 border-b border-border last:border-b-0 text-[12px] ${
                  isCurrent ? "bg-accent/12" : "hover:bg-surface-2"
                }`}
              >
                <button
                  type="button"
                  className="flex items-center gap-3 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() => queueJump(idx)}
                >
                  <span className="w-6 font-mono text-[11px] text-ink-subtle tabular-nums text-end shrink-0">
                    {isCurrent ? (
                      <Play size={12} className="text-accent inline" aria-hidden="true" />
                    ) : (
                      idx + 1
                    )}
                  </span>
                  <div className="min-w-0 flex-1">
                    <div className="truncate font-medium text-ink">{item.title}</div>
                    {(item.artist || item.album) && (
                      <div className="truncate text-[11px] text-ink-muted">
                        {[item.artist, item.album].filter(Boolean).join(" — ")}
                      </div>
                    )}
                  </div>
                </button>
                {typeof item.duration === "number" && (
                  <span className="font-mono text-[11px] text-ink-subtle tabular-nums shrink-0">
                    {formatDuration(item.duration)}
                  </span>
                )}
                <div className="flex items-center gap-1 shrink-0">
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    disabled={idx === 0}
                    onClick={() => queueMove(idx, idx - 1)}
                    aria-label={t("lib.moveUp")}
                  >
                    <ArrowUp size={12} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    disabled={idx === queueItems.length - 1}
                    onClick={() => queueMove(idx, idx + 1)}
                    aria-label={t("lib.moveDown")}
                  >
                    <ArrowDown size={12} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    onClick={() => queueRemove(idx)}
                    aria-label={t("lib.remove")}
                  >
                    <X size={12} aria-hidden="true" />
                  </button>
                </div>
              </div>
            );
          })}
        </div>
      )}

      <PromptDialog
        open={savePromptOpen}
        onOpenChange={setSavePromptOpen}
        title={t("lib.saveAsList")}
        description={t("lib.listName")}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => {
          createPlaylist({ name, source: "queue" });
          showToast(t("lib.saved", { name }), "ok");
        }}
      />

      <ConfirmDialog
        open={clearConfirmOpen}
        onOpenChange={setClearConfirmOpen}
        title={t("lib.clear")}
        description={t("queue.tracksCount", { n: queueItems.length })}
        confirmLabel={t("lib.clear")}
        danger
        onConfirm={queueClear}
      />
    </div>
  );
}
