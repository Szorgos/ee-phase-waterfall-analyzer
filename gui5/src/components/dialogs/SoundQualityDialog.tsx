import { Dialog } from "@base-ui/react/dialog";
import { AlertTriangle, Gauge, X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { tierLabel } from "@/views/sound/SoundQualityCard";
import type { LiveCapMode, LiveCapState, QualityState } from "@/ws/protocol";

type Tier = "low" | "balanced" | "best";
const TIERS: Tier[] = ["low", "balanced", "best"];
const CAP_MODES: LiveCapMode[] = ["auto", "short", "long"];

/**
 * A videós figyelmeztetés kulcsa az élő korlát szerint; null: nincs figyelmeztetés.
 * - nincs liveCap (régebbi motor) vagy "unavailable" (Windows): az általános figyelmeztetés;
 * - Mindig rövid: nincs (a korlát hat, videónál nem késik);
 * - Automatikus felismeréssel: a motor magától vált;
 * - Mindig hosszú, vagy Automatikus felismerés nélkül (macOS): a Mindig rövid módot ajánlja
 *   (macOS-en ez az egyetlen tipp: az állapotsor már kiírja, hogy nincs felismerés).
 */
export function videoWarnKeyFor(cap: LiveCapState | undefined): string | null {
  if (!cap || cap.reason === "unavailable") return "sq.videoWarn";
  if (cap.mode === "short") return null;
  if (cap.mode === "auto" && cap.detection) return "sq.videoWarnAuto";
  return "sq.videoWarnShort";
}

/**
 * Hangminőség fokozatválasztó dialógus (M6).
 * Base UI Dialog – fókuszcsapda, Escape-re zár, fókusz visszaáll (R11).
 * A szegmentált váltó: aria-pressed, egyforma széles gombok (R19).
 */
export function SoundQualityDialog() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const quality = useDspStore((s) => s.quality);
  const setQualityTier = useDspStore((s) => s.setQualityTier);
  const undoQualityTier = useDspStore((s) => s.undoQualityTier);
  const setLiveCapMode = useDspStore((s) => s.setLiveCapMode);
  const capPending = useDspStore((s) => s.liveCapPending);
  const capError = useDspStore((s) => s.liveCapError);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);

  const open = activeModal === "soundQuality";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  if (!quality) return null;

  const isMixer = lastStatus?.path?.mixer === true;
  const cap = quality.liveCap;
  const videoWarnKey = videoWarnKeyFor(cap);
  const isCustom = quality.tier === "custom";
  const activeTier = isCustom ? null : (quality.tier as Tier);

  const formatMs = (q: QualityState, path: "live" | "player"): string => {
    if (isMixer && path === "live") return t("sq.msMixer");
    const ms = path === "live" ? q.live.ms : q.player.ms;
    if (ms >= 1000) {
      return `${(ms / 1000).toFixed(1)} s`;
    }
    return `${Math.round(ms)} ms`;
  };

  // A „lejátszóban saját DSP-lánc” nem hiányosság a felhasználó szemében: a késleltetés résznél a
  // „Lejátszó (megosztott lánc)” sor ugyanezt megmondja
  const notImpl = quality.notImplemented.filter((key) => key !== "player_own_chain");
  const hasNotImpl = notImpl.length > 0;
  const notImplLabels: Record<string, string> = {
    player_long_filter: "sq.notImplPlayerLongFilter",
    player_own_chain: "sq.notImplPlayerOwnChain",
    live_upsample_cap: "sq.notImplLiveUpsample",
    live_cap: "sq.notImplLiveCap",
    live_source_detection: "sq.notImplLiveSourceDetection",
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-sound-quality">
          <div className="flex items-center justify-between gap-2 mb-2">
            <div className="flex items-center gap-2">
              <Gauge size={15} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("sq.title")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <div className="flex flex-col gap-4 text-[12px]">
            {/* Fokozatválasztó szegmentált váltó (R19) */}
            <div className="flex flex-col gap-1.5">
              <span className="font-medium text-ink">{t("sq.tierLabel")}</span>
              <div
                className="flex gap-0 rounded-md border border-border overflow-hidden"
                role="group"
                aria-label={t("sq.tierLabel")}
              >
                {TIERS.map((tier) => (
                  <button
                    key={tier}
                    type="button"
                    role="button"
                    aria-pressed={activeTier === tier}
                    className={`flex-1 h-[32px] text-[12px] font-medium border-0 cursor-pointer transition-colors px-1 ${
                      activeTier === tier
                        ? "bg-accent text-accent-ink"
                        : "bg-surface-1 text-ink hover:bg-surface-2"
                    }`}
                    disabled={offline}
                    aria-disabled={offline || undefined}
                    onClick={() => setQualityTier(tier)}
                    data-testid={`btn-tier-${tier}`}
                  >
                    {tierLabel(tier, t)}
                  </button>
                ))}
              </div>
              {/* Fokozatonként egy sor: mit állít be (include/live_quality.hpp, TierPreset) */}
              <ul className="m-0 p-0 list-none flex flex-col gap-0.5 text-[11px] text-ink-muted" data-testid="sound-quality-tier-hints">
                {TIERS.map((tier) => (
                  <li key={tier} className={activeTier === tier ? "text-ink" : undefined} title={t(`sq.tierTip.${tier}`)}>
                    <span className="font-medium">{tierLabel(tier, t)}:</span> {t(`sq.tierHint.${tier}`)}
                  </li>
                ))}
              </ul>
              {isCustom && (
                <p className="m-0 text-[11px] text-ink-muted" data-testid="sound-quality-custom-note">
                  {t("sq.tierCustomNote")}
                </p>
              )}
            </div>

            {/* Visszaállítás */}
            {quality.undo && (
              <button
                type="button"
                className="aq-btn h-[30px] text-[12px] self-start"
                disabled={offline}
                aria-disabled={offline || undefined}
                onClick={undoQualityTier}
                data-testid="btn-undo-quality"
              >
                {t("sq.undoBtn")}
              </button>
            )}

            {/* Élő korlát (state.quality.liveCap): a kijelölés csak a motor visszaküldött állapotából jön;
                ahol a motor „unavailable”-t küld (Windows), a szakasz nem jelenik meg */}
            {cap && cap.reason !== "unavailable" && (
              <div className="flex flex-col gap-1.5" data-testid="sound-quality-live-cap">
                <span className="font-medium text-ink">{t("sq.cap.title")}</span>
                <div
                  className="flex gap-0 rounded-md border border-border overflow-hidden"
                  role="group"
                  aria-label={t("sq.cap.title")}
                >
                  {CAP_MODES.map((mode) => (
                    <button
                      key={mode}
                      type="button"
                      aria-pressed={cap.mode === mode}
                      title={t(`sq.cap.tip.${mode}`)}
                      className={`flex-1 h-[32px] text-[12px] font-medium border-0 cursor-pointer transition-colors px-1 ${
                        cap.mode === mode
                          ? "bg-accent text-accent-ink"
                          : "bg-surface-1 text-ink hover:bg-surface-2"
                      }`}
                      disabled={offline || capPending !== null}
                      aria-disabled={offline || capPending !== null || undefined}
                      onClick={() => setLiveCapMode(mode)}
                      data-testid={`btn-live-cap-${mode}`}
                    >
                      {t(`sq.cap.mode.${mode}`)}
                    </button>
                  ))}
                </div>
                <p className="m-0 text-[11px] text-ink-muted" data-testid="sound-quality-live-cap-state">
                  {cap.active ? t("sq.cap.active", { ms: quality.liveCapMs }) : t("sq.cap.inactive")}
                  {" – "}
                  {t(`sq.cap.reason.${cap.reason}`)}
                </p>
                {capError && (
                  <p className="m-0 text-[11px] text-danger" role="alert" data-testid="sound-quality-live-cap-error">
                    {t("sq.cap.error")}
                  </p>
                )}
              </div>
            )}

            {/* Videós figyelmeztetés (R15), az élő korlát módja szerint (videoWarnKey) */}
            {videoWarnKey && (
              <div className="flex gap-2 rounded-md bg-warn-bg/60 border border-warn-border/50 p-3 text-warn-text">
                <AlertTriangle size={14} className="shrink-0 mt-0.5" aria-hidden="true" />
                <p className="m-0 text-[11px] leading-relaxed" data-testid="sound-quality-video-warn">
                  {t(videoWarnKey)}
                </p>
              </div>
            )}

            {/* Késés és terhelés */}
            <div className="flex flex-col gap-1.5">
              <span className="font-medium text-ink text-[11px] uppercase tracking-wide text-ink-subtle">
                {t("sq.latencySection")}
              </span>
              <div className="rounded-md border border-border bg-surface-1 p-3 flex flex-col gap-1">
                {/* Élő út */}
                <div className="flex items-center justify-between gap-2">
                  <span className="text-ink-muted">{t("sq.liveMs")}</span>
                  <span
                    className="font-mono tabular-nums text-ink"
                    data-testid="sound-quality-live-ms"
                  >
                    {formatMs(quality, "live")}
                  </span>
                </div>
                {/* Lejátszó */}
                <div className="flex items-center justify-between gap-2">
                  <span className="text-ink-muted">
                    {quality.player.ownChain ? t("sq.playerMs") : t("sq.playerMsShared")}
                  </span>
                  <span
                    className="font-mono tabular-nums text-ink"
                    data-testid="sound-quality-player-ms"
                  >
                    {formatMs(quality, "player")}
                  </span>
                </div>
              </div>
            </div>

            {/* NINCS MEGVALÓSÍTVA */}
            {hasNotImpl && (
              <div className="flex flex-col gap-1" data-testid="sound-quality-not-impl">
                <span className="text-[11px] text-ink-muted font-medium">{t("sq.notImpl")}</span>
                <ul className="m-0 ps-4 flex flex-col gap-0.5 text-[11px] text-ink-muted list-disc">
                  {notImpl.map((key) => (
                    <li key={key}>
                      {notImplLabels[key] ? t(notImplLabels[key]!) : key}
                    </li>
                  ))}
                </ul>
              </div>
            )}
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
