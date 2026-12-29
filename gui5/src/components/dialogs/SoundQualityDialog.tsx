import { Dialog } from "@base-ui/react/dialog";
import { AlertTriangle, Gauge, X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { aboutMs, browserCapPlatform, livePathMs, livePathParts, tierLabel } from "@/views/sound/SoundQualityCard";
import type { LiveCapMode, LiveCapState } from "@/ws/protocol";

type Tier = "low" | "balanced" | "best";
const TIERS: Tier[] = ["low", "balanced", "best"];
const CAP_MODES: LiveCapMode[] = ["auto", "short", "long"];

/**
 * A videós figyelmeztetés kulcsa az élő korlát szerint; null: nincs figyelmeztetés.
 * - nincs liveCap (régebbi motor) vagy "unavailable": az általános figyelmeztetés;
 * - Mindig rövid: nincs (a korlát hat, videónál nem késik);
 * - Automatikus felismeréssel: a motor magától vált (Windowson és macOS-en böngészőnél is);
 * - Mindig hosszú, vagy Automatikus felismerés nélkül (régebbi macOS): a Mindig rövid módot ajánlja
 *   (macOS-en ez az egyetlen tipp: az állapotsor már kiírja, hogy nincs felismerés).
 */
export function videoWarnKeyFor(cap: LiveCapState | undefined, browserCaps = false): string | null {
  if (!cap || cap.reason === "unavailable") return "sq.videoWarn";
  if (cap.mode === "short") return null;
  if (cap.mode === "auto" && cap.detection) return browserCaps ? "sq.videoWarnAutoBrowser" : "sq.videoWarnAuto";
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
  const setLiveCapApp = useDspStore((s) => s.setLiveCapApp);
  const capPending = useDspStore((s) => s.liveCapPending);
  const capError = useDspStore((s) => s.liveCapError);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);

  const open = activeModal === "soundQuality";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  if (!quality) return null;

  const cap = quality.liveCap;
  const browserCaps = browserCapPlatform(lastStatus);
  const videoWarnKey = videoWarnKeyFor(cap, browserCaps);
  // Az élő út részei: csak az látszik, amelyik fut, és amelyiket a motor ismeri
  const parts = livePathParts(quality, lastStatus);
  // Windowson és macOS-en a motor nem figyeli a hangforrást, ha a lánc késése eleve a korlát alatt van, és a „Minden hang” útja is rövid
  const capNotNeeded = browserCaps && cap?.reason === "idle" && !cap.active && quality.live.ms <= quality.liveCapMs && (parts.bridge ?? 0) <= 150;
  const capReasonKey = capNotNeeded
    ? "sq.cap.reason.notNeeded"
    : cap?.reason === "settling" && browserCaps
      ? "sq.cap.reason.settlingQuiet"
      : `sq.cap.reason.${cap?.reason}`;
  // Átírható programok: a felismert böngésző, és amit a felhasználó már átírt
  const capApps = browserCaps && cap?.mode === "auto"
    ? (cap.sources ?? []).filter((s) => s.kind === "browser" || s.override !== "auto")
    : [];
  const isCustom = quality.tier === "custom";
  const activeTier = isCustom ? null : (quality.tier as Tier);

  const lu = lastStatus?.liveUpsample;
  const bridgeNote = !lu?.active
    ? null
    : lu.shortPath
      ? t(cap?.reason === "browser" ? "sq.path.shortBrowser" : "sq.path.short")
      : lu.shortFailed
        ? t("sq.path.shortFailed")
        : null;
  const partRows: { id: string; label: string; ms: number | null; note?: string | null }[] = [
    { id: "modules", label: t("sq.path.modules"), ms: parts.modules },
    { id: "bridge", label: t("ups.chainLive"), ms: parts.bridge, note: bridgeNote },
    { id: "output", label: t("sq.path.output"), ms: parts.output },
  ];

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
                ahol a motor „unavailable”-t küld, a szakasz nem jelenik meg */}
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
                      title={t(mode === "auto" && browserCaps ? "sq.cap.tip.autoBrowser" : `sq.cap.tip.${mode}`)}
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
                  {t(capReasonKey)}
                </p>
                {capApps.map((s) => (
                  <p key={s.app} className="m-0 flex items-center justify-between gap-2 text-[11px] text-ink-muted" data-testid={`live-cap-app-${s.app}`}>
                    <span className="truncate">{t(s.override === "music" ? "sq.cap.appMusic" : "sq.cap.appShort", { app: s.name })}</span>
                    <button
                      type="button"
                      className="text-accent-text hover:underline bg-transparent border-0 p-0 cursor-pointer text-[11px] shrink-0"
                      disabled={offline}
                      aria-disabled={offline || undefined}
                      onClick={() => setLiveCapApp(s.app, s.override === "auto" ? "music" : "auto")}
                    >
                      {t(s.override === "auto" ? "sq.cap.setMusic" : "sq.cap.setAuto")}
                    </button>
                  </p>
                ))}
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
                  <span className="text-ink">{t("sq.path.total")}</span>
                  <span
                    className="font-mono tabular-nums text-ink"
                    data-testid="sound-quality-live-ms"
                  >
                    {aboutMs(livePathMs(quality, lastStatus))}
                  </span>
                </div>
                {partRows.map((r) => r.ms !== null && (
                  <div key={r.id} className="ps-3">
                    <div className="flex items-center justify-between gap-2" data-testid={`sound-quality-live-${r.id}`}>
                      <span className="text-ink-muted">{r.label}</span>
                      <span className="font-mono tabular-nums text-ink-muted">{aboutMs(r.ms)}</span>
                    </div>
                    {r.note && (
                      <p className="m-0 text-[11px] text-ink-muted" data-testid={`sound-quality-live-${r.id}-note`}>{r.note}</p>
                    )}
                  </div>
                ))}
                <p className="m-0 mb-1 ps-3 text-[11px] text-ink-muted" data-testid="sound-quality-live-missing">
                  {t(lastStatus?.platform === "windows" ? "sq.path.missingWindows" : "sq.path.missing")}
                </p>
                {/* Lejátszó */}
                <div className="flex items-center justify-between gap-2">
                  <span className="text-ink-muted">
                    {quality.player.ownChain ? t("sq.playerMs") : t("sq.playerMsShared")}
                  </span>
                  <span
                    className="font-mono tabular-nums text-ink"
                    data-testid="sound-quality-player-ms"
                  >
                    {aboutMs(quality.player.ms)}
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
