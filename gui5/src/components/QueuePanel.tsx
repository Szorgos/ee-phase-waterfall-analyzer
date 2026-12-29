import { useState } from "react";
import {
  ArrowDown,
  ArrowLeft,
  ArrowUp,
  ListMusic,
  Play,
  Repeat,
  Repeat1,
  Shuffle,
  Trash2,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { formatDuration } from "@/components/PlayerBar";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { retryOpen, useVideoStore, videoVisible } from "@/store/videoStore";
import { FilmThumb, ResumeRow } from "@/views/nowplaying/VideoQueue";
import { CrossoverStop } from "@/views/nowplaying/CrossoverStop";
import { VideoPackageNeed } from "@/views/nowplaying/VideoPackage";
import { videoErrorText } from "@/views/nowplaying/VideoStage";

export interface QueuePanelProps {
  /** Hangzás nézet inspektorában megjeleníti a „Vissza a lánchoz” gombot (F-048) */
  showBackToChain?: boolean;
}

/**
 * Lejátszási sor panel (F-048, F-049):
 * Használatos a Most szól nézet inspektorában és a Hangzás inspektor sor-módjában.
 */
export function QueuePanel({ showBackToChain = false }: QueuePanelProps) {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const queueItems = usePlayerStore((s) => s.queueItems);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const queueRepeat = usePlayerStore((s) => s.queueRepeat);
  const queueShuffle = usePlayerStore((s) => s.queueShuffle);
  const playlists = usePlayerStore((s) => s.playlists);

  const queueJump = usePlayerStore((s) => s.queueJump);
  const queueMove = usePlayerStore((s) => s.queueMove);
  const queueRemove = usePlayerStore((s) => s.queueRemove);
  const queueClear = usePlayerStore((s) => s.queueClear);
  const cycleRepeat = usePlayerStore((s) => s.cycleRepeat);
  const toggleShuffle = usePlayerStore((s) => s.toggleShuffle);
  const queueLoadPlaylist = usePlayerStore((s) => s.queueLoadPlaylist);
  const setQueuePanelInSound = usePlayerStore((s) => s.setQueuePanelInSound);

  const [confirmClearOpen, setConfirmClearOpen] = useState(false);
  // Ha nem szól semmi, a félbehagyott film a színpadon van (EmptyStage), itt nem ismétlődik
  const mediaAvailable = usePlayerStore((s) => s.media.available);
  const videoOn = useVideoStore((s) => videoVisible(s.engine, mediaAvailable));
  const openError = useVideoStore((s) => s.openError);
  const onStage = useVideoStore((s) => s.engine?.error === s.openError && ["crossover", "measuring"].includes(s.openError)) && videoOn;

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const repeatLabel =
    queueRepeat === "one"
      ? t("queue.repeatOne")
      : queueRepeat === "all"
        ? t("queue.repeatAll")
        : t("queue.repeatOff");

  return (
    <div className="flex flex-col flex-1 min-h-0 gap-2.5 e2-queue-panel" data-testid="queue-panel">
      {/* Fejléc */}
      <div className="flex items-center justify-between gap-2 pb-2 border-b border-border shrink-0 e2-queue-head">
        <div className="flex items-center gap-2 min-w-0">
          <ListMusic size={14} className="text-accent shrink-0" aria-hidden="true" />
          <span className="text-[13px] font-semibold text-ink truncate" title={t("queue.title")}>{t("queue.title")}</span>
          <span className="font-mono text-[11px] text-ink-subtle tabular-nums shrink-0">
            {t(queueItems.some((i) => i.kind === "video") ? "queue.itemsCount" : "queue.tracksCount", { n: queueItems.length })}
          </span>
        </div>

        {showBackToChain && (
          <button
            type="button"
            className="aq-btn h-[26px] text-[11px] shrink-0"
            onClick={() => setQueuePanelInSound(false)}
            data-testid="btn-queue-back-to-chain"
          >
            <ArrowLeft size={12} aria-hidden="true" />
            <span>{t("queue.backToEq")}</span>
          </button>
        )}
      </div>

      {/* a keresztváltó és a szobamérés szövege csak egy helyen: ha a film helyén már ott van, itt nem ismétlődik */}
      {openError && !onStage && (
        <div className="flex flex-col items-start gap-2 text-[12px] text-danger shrink-0" role="alert" data-testid="video-open-error">
          {openError === "no_player" ? (
            <VideoPackageNeed fallback={videoErrorText(openError, undefined, t)} resume={retryOpen()} />
          ) : openError === "crossover" ? (
            <CrossoverStop t={t} small />
          ) : (
            videoErrorText(openError, undefined, t)
          )}
        </div>
      )}

      {!showBackToChain && (mediaAvailable || videoOn) && <ResumeRow />}

      {/* Keverés / ismétlés / ürítés */}
      <div className="flex flex-wrap items-center justify-between gap-1.5 shrink-0 e2-queue-actions">
        {/* A két gomb a feliratához mért; ha hosszú szöveggel a törlés nem fér mellé, az kerül új sorba */}
        <div className="flex gap-1 flex-auto min-w-0 e2-queue-actions-pair">
          <button
            type="button"
            className={`aq-btn h-[26px] flex-auto justify-center text-[11px] ${queueShuffle ? "aq-btn-active" : ""}`}
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={toggleShuffle}
            aria-pressed={queueShuffle}
            data-testid="btn-queue-shuffle"
          >
            <Shuffle size={12} aria-hidden="true" />
            <span>{t("queue.shuffle")}</span>
          </button>
          <button
            type="button"
            className={`aq-btn h-[26px] flex-auto justify-center text-[11px] ${queueRepeat !== "off" ? "aq-btn-active" : ""}`}
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={cycleRepeat}
            data-testid="btn-queue-repeat"
          >
            {queueRepeat === "one" ? (
              <Repeat1 size={12} aria-hidden="true" />
            ) : (
              <Repeat size={12} aria-hidden="true" />
            )}
            <span>{repeatLabel}</span>
          </button>
        </div>

        <ReasonButton
          className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
          reason={offline ? t("mcal.err.not_sent") : queueItems.length === 0 ? t("why.queueClear") : null}
          onClick={() => setConfirmClearOpen(true)}
          title={t("lib.clear")}
          data-testid="btn-queue-clear"
        >
          <Trash2 size={12} aria-hidden="true" />
          <span>{t("lib.clear")}</span>
        </ReasonButton>
      </div>

      {/* Lejátszási lista-pillék (F-049) */}
      {playlists.length > 0 && (
        <div className="flex flex-col gap-1 shrink-0 e2-queue-playlists">
          <span className="font-mono text-[10px] uppercase tracking-wide text-ink-subtle">
            {t("queue.playlists")}
          </span>
          <div className="grid grid-cols-2 gap-1 max-h-[68px] overflow-y-auto e2-queue-playlists-grid">
            {playlists.map((pl) => (
              <button
                key={pl.id}
                type="button"
                className="aq-btn h-[24px] w-full min-w-0 justify-center px-2 text-[11px] rounded-full"
                onClick={() => queueLoadPlaylist(pl.id)}
                title={`${pl.name}${typeof pl.count === "number" ? ` (${pl.count})` : ""}`}
                data-testid={`btn-queue-playlist-${pl.id}`}
              >
                {/* Az .aq-btn sormagassága 1: a levágó (overflow) dobozban enélkül a lenyúló betűk (j, g) alja elveszne */}
                <span className="truncate leading-[1.35]">{pl.name}</span>
              </button>
            ))}
          </div>
        </div>
      )}

      {/* Sor elemei */}
      <div className="flex-1 min-h-0 overflow-y-auto flex flex-col gap-1 pe-0.5 e2-queue-list">
        {queueItems.length === 0 ? (
          <div className="flex items-center justify-center flex-1 text-center p-4 text-[12px] text-ink-muted">
            {t("queue.empty")}
          </div>
        ) : (
          queueItems.map((item, idx) => {
            const isCurrent = idx === queueIndex;
            return (
              <div
                key={`${item.id}-${idx}`}
                className={`group flex items-center gap-2 px-2.5 py-1.5 rounded-[var(--r-ctl)] border text-[12px] ${
                  isCurrent
                    ? "e2-queue-row-current border-accent/50 text-ink"
                    : "border-transparent hover:border-border hover:bg-surface-2 text-ink"
                }`}
                data-testid={`queue-row-${idx}`}
              >
                <button
                  type="button"
                  className="flex items-center gap-2 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() => queueJump(idx)}
                >
                  <span className="w-5 font-mono text-[10px] text-ink-subtle tabular-nums shrink-0">
                    {isCurrent ? (
                      <Play size={11} className="text-accent inline" aria-hidden="true" />
                    ) : (
                      idx + 1
                    )}
                  </span>
                  {item.kind === "video" && <FilmThumb id={item.id} />}
                  <div className="min-w-0 flex-1 e2-queue-meta">
                    <div className="truncate font-medium leading-tight">{item.title}</div>
                    {item.artist && (
                      <div className="truncate text-[11px] text-ink-muted leading-[1.35]">
                        {item.artist}
                      </div>
                    )}
                  </div>
                </button>

                {typeof item.duration === "number" && item.duration > 0 && (
                  <span className="font-mono text-[10px] text-ink-subtle tabular-nums shrink-0">
                    {formatDuration(item.duration)}
                  </span>
                )}

                <div className="flex items-center gap-0.5 shrink-0 opacity-70 group-hover:opacity-100">
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-5 w-5 p-0"
                    disabled={idx === 0}
                    onClick={() => queueMove(idx, idx - 1)}
                    aria-label={t("lib.moveUp")}
                    title={t("lib.moveUp")}
                    data-testid={`btn-queue-up-${idx}`}
                  >
                    <ArrowUp size={11} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-5 w-5 p-0"
                    disabled={idx === queueItems.length - 1}
                    onClick={() => queueMove(idx, idx + 1)}
                    aria-label={t("lib.moveDown")}
                    title={t("lib.moveDown")}
                    data-testid={`btn-queue-down-${idx}`}
                  >
                    <ArrowDown size={11} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-5 w-5 p-0"
                    onClick={() => queueRemove(idx)}
                    aria-label={t("lib.remove")}
                    title={t("lib.remove")}
                    data-testid={`btn-queue-remove-${idx}`}
                  >
                    <X size={11} aria-hidden="true" />
                  </button>
                </div>
              </div>
            );
          })
        )}
      </div>

      {/* R12: Megerősítés a sor ürítése előtt */}
      <ConfirmDialog
        open={confirmClearOpen}
        onOpenChange={setConfirmClearOpen}
        title={t("lib.clear")}
        description={`${t("queue.title")} (${t(queueItems.some((i) => i.kind === "video") ? "queue.itemsCount" : "queue.tracksCount", { n: queueItems.length })})`}
        confirmLabel={t("lib.clear")}
        danger
        onConfirm={queueClear}
      />
    </div>
  );
}
