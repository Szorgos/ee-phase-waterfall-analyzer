import { useEffect, useState } from "react";
import {
  AlertTriangle,
  Cast,
  Check,
  Copy,
  Cpu,
  Radio,
  RefreshCw,
  ShieldAlert,
  Sparkles,
  WifiOff,
  Wrench,
  X,
} from "lucide-react";
import { translate } from "@/i18n";
import { isOutputBluetooth } from "@/utils/sinkUtils";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { isStreaming, streamerErrorKey, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { openApoConfigurator } from "@/ws/nativeBridge";
import { changeTargetAndReconnect, reconnectEngineNow } from "@/ws/session";

const OFFLINE_BANNER_DELAY_MS = 1500;
/** A README-beli parancs: a csomagok `aqulify` firewalld-szolgáltatása a TCP 47825-öt is tartalmazza. */
const FIREWALL_CMD = "sudo firewall-cmd --permanent --add-service=aqulify && sudo firewall-cmd --reload";

function formatKhz(hz: number): string {
  const k = hz / 1000;
  return `${k % 1 === 0 ? k.toFixed(0) : k.toFixed(1)} kHz`;
}

/**
 * Globális információs és figyelmeztető sávok (F-011 – F-017).
 * Sorrend: vezérelt gép → első indítási hibajelentés-hozzájárulás → előző leállás →
 * kettős telepítés → Hi-Res (>384 kHz) → terhelés-tanácsadó → Windows APO figyelmeztetés.
 */
export function GlobalBanners() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const targets = useAppStore((s) => s.targets);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const audioOptsMsg = useAppStore((s) => s.audioOpts);

  const audioOpts = useSystemStore((s) => s.audioOpts);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const dualInstallDismissed = useSystemStore((s) => s.dualInstallDismissed);
  const errRepPrevDismissed = useSystemStore((s) => s.errRepPrevDismissed);
  const laSnoozed = useSystemStore((s) => s.laSnoozed);
  const laUndoSnapshot = useSystemStore((s) => s.laUndoSnapshot);
  const sendErrorReportToggle = useSystemStore((s) => s.sendErrorReportToggle);
  const openErrorReport = useSystemStore((s) => s.openErrorReport);
  const dismissPrevErrorBanner = useSystemStore((s) => s.dismissPrevErrorBanner);
  const dismissDualInstall = useSystemStore((s) => s.dismissDualInstall);
  const laOptimize = useSystemStore((s) => s.laOptimize);
  const laUndo = useSystemStore((s) => s.laUndo);
  const laKeep = useSystemStore((s) => s.laKeep);
  const laNever = useSystemStore((s) => s.laNever);
  const showToast = useSystemStore((s) => s.showToast);

  const activeView = useAppStore((s) => s.activeView);
  const streamerTarget = useStreamerStore((s) => s.target);
  const retryStreamer = useStreamerStore((s) => s.retry);
  const selectStreamer = useStreamerStore((s) => s.select);

  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);
  // Bluetooth kimenet: "default" elemnél devKind, egyébként kind (isOutputBluetooth segédfüggvény)
  const isBtSink = isOutputBluetooth(currentSink, outputSinks);

  const [copiedDual, setCopiedDual] = useState(false);
  const [showOfflineBanner, setShowOfflineBanner] = useState(false);

  // 4b #3: 1,5 s késleltetés, hogy rövid újracsatlakozásnál ne villogjon, de < 3 s alatt biztosan megjelenjen
  useEffect(() => {
    if (phase === "connected") {
      setShowOfflineBanner(false);
      return;
    }
    const timer = window.setTimeout(() => {
      setShowOfflineBanner(true);
    }, OFFLINE_BANNER_DELAY_MS);
    return () => window.clearTimeout(timer);
  }, [phase === "connected"]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Hálózati lejátszó a cél: a hibája minden nézetben, a „beállítások nem hatnak” tudnivaló a Hangzás nézetben.
  const streaming = isStreaming(streamerTarget);
  const showStreamerError = phase === "connected" && streaming && streamerTarget.status === "error";
  const showStreamerNote = phase === "connected" && streaming && !showStreamerError && activeView === "sound";

  // F-011: Vezérelt távoli gép sáv
  const isRemoteTarget = activeTargetId !== "local";
  const remoteTargetName =
    targets.find((tgt) => tgt.id === activeTargetId)?.name || activeTargetId;

  // F-012: Első indítású hibajelentés hozzájárulás (adatvédelem: alapból semmit nem küld)
  const showFirstRunErrConsent =
    phase === "connected" &&
    audioOptsMsg !== null &&
    audioOpts.errorReportsAsked === false;

  // F-013: Előző összeomlás / rendellenes leállás sáv
  const showPrevCrash =
    phase === "connected" &&
    Boolean(lastStatus?.error_report?.has_previous) &&
    !errRepPrevDismissed;

  // F-014: Kettős telepítés / másik futó motor figyelmeztetés
  const dual = lastStatus?.dualInstall;
  const showDual = phase === "connected" && Boolean(dual) && !dualInstallDismissed;

  // F-015: Hi-Res (>384 kHz) DSP bypass tájékoztató
  const activeRateHz = Math.max(
    lastStatus?.sr ?? 0,
    outputRate ?? 0,
    sampleRate ?? 0
  );
  const showHiRes =
    phase === "connected" &&
    (activeRateHz > 384000 || Boolean(lastStatus?.loadAdvisor?.dspBypassed));

  // F-016: CPU terhelés-tanácsadó / visszavonás
  const la = lastStatus?.loadAdvisor;
  const showLoadAdvisorUndo = laUndoSnapshot !== null;
  const showLoadAdvisorWarn =
    phase === "connected" &&
    !showLoadAdvisorUndo &&
    !laSnoozed &&
    audioOpts.loadAdvisor !== false &&
    Boolean(la?.warn);

  // F-017: Windows APO DSP figyelmeztetés (a régi updateDspWarn feltételeivel azonos)
  const showWinApoWarn =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    Boolean(lastStatus?.pluginExpected) &&
    lastStatus?.dspState !== "idle" &&
    lastStatus?.dspState !== "active";

  const canOpenApo =
    showWinApoWarn &&
    lastStatus?.dspState !== "noDevice" &&
    Boolean(lastStatus?.apoConfigurator) &&
    typeof window !== "undefined" &&
    typeof window.aetherOpenApoConfigurator === "function";

  if (
    !showOfflineBanner &&
    !isRemoteTarget &&
    !showFirstRunErrConsent &&
    !showPrevCrash &&
    !showDual &&
    !showHiRes &&
    !showLoadAdvisorWarn &&
    !showLoadAdvisorUndo &&
    !showWinApoWarn &&
    !showStreamerError &&
    !showStreamerNote
  ) {
    return null;
  }

  const copyDualCmd = () => {
    const cmd = dual?.removeCmd ?? "";
    if (!cmd) return;
    navigator.clipboard?.writeText(cmd).then(() => {
      setCopiedDual(true);
      window.setTimeout(() => setCopiedDual(false), 2000);
    }).catch(() => {});
  };

  const handleOpenApo = () => {
    // Az openApoConfigurator aszinkron (Promise<boolean>): az eredményt meg kell várni
    void openApoConfigurator().then((ok) => {
      if (!ok) showToast(t("engine.apoConfiguratorFailed"), "warn");
    });
  };

  return (
    <div className="aq-banners flex flex-col" data-testid="global-banners">
      {/* 4b #3: Motor nem elérhető (globális figyelmeztető sáv + Újrapróbálás) */}
      {showOfflineBanner && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 bg-danger/15 border-b border-danger/40 text-[12px]"
          data-tone="danger"
          role="alert"
          data-testid="banner-engine-offline"
        >
          <div className="flex items-center gap-2 text-ink min-w-0 flex-1">
            <WifiOff size={14} className="text-danger shrink-0" aria-hidden="true" />
            <span className="min-w-0">
              <strong className="me-1.5">{t("engine.offline")}:</strong>
              <span className="text-ink-muted">{t("engine.offlineTitle")}</span>
            </span>
          </div>
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[26px] text-[11px] shrink-0"
            onClick={reconnectEngineNow}
            data-testid="btn-engine-retry"
          >
            <RefreshCw size={12} aria-hidden="true" />
            <span>{t("ui5.retry")}</span>
          </button>
        </div>
      )}

      {/* F-011: Vezérelt távoli gép */}
      {isRemoteTarget && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-accent/15 border-b border-border text-[12px]"
          data-tone="accent"
          role="status"
          data-testid="banner-remote-target"
        >
          <div className="flex items-center gap-2 text-ink">
            <Radio size={14} className="text-accent shrink-0" aria-hidden="true" />
            <span className="font-medium">
              {t("target.controlledBanner", { name: remoteTargetName })}
            </span>
          </div>
          <button
            type="button"
            className="aq-btn h-[26px] text-[11px]"
            onClick={() => changeTargetAndReconnect("local")}
                data-testid="btn-target-switch-back"
          >
            {t("target.switchBack")}
          </button>
        </div>
      )}

      {showStreamerError && streaming && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-warn/15 border-b border-border text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-streamer-error"
        >
          <div className="flex items-start gap-2 text-ink min-w-0 flex-1 basis-64">
            <AlertTriangle size={14} className="text-warn shrink-0 mt-0.5" aria-hidden="true" />
            <div className="min-w-0 flex flex-col gap-1">
              <span>
                <strong className="me-1.5">{streamerTarget.name || streamerTarget.id}:</strong>
                {t(streamerErrorKey(streamerTarget.error))}
              </span>
              {streamerTarget.error === "no_fetch" && lastStatus?.platform === "linux" && (
                <code className="font-mono text-[11px] bg-surface-0 px-2 py-0.5 rounded-sm border border-border w-fit max-w-full break-all select-all">
                  {FIREWALL_CMD}
                </code>
              )}
            </div>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            <button type="button" className="aq-btn aq-btn-primary h-[26px] text-[11px]" onClick={retryStreamer}
                data-testid="btn-streamer-retry">
              {t("streamer.retry")}
            </button>
            <button
              type="button"
              className="aq-btn h-[26px] text-[11px]"
              onClick={() => selectStreamer("")}
              data-testid="btn-streamer-to-local"
            >
              {t("streamer.thisDevice")}
            </button>
          </div>
        </div>
      )}

      {showStreamerNote && streaming && (
        <div
          className="aq-banner flex items-center gap-2 px-3.5 py-1.5 bg-accent/15 border-b border-border text-[12px] text-ink"
          data-tone="accent"
          role="status"
          data-testid="banner-streamer-note"
        >
          <Cast size={14} className="text-accent shrink-0" aria-hidden="true" />
          <span>{t("streamer.soundBanner", { name: streamerTarget.name || streamerTarget.id })}</span>
        </div>
      )}

      {/* F-012: Első indítású névtelen hibajelentés hozzájárulás */}
      {showFirstRunErrConsent && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-surface-1 border-b border-border text-[12px]"
          data-tone="neutral"
          role="region"
          aria-label={t("er.section")}
          data-testid="banner-first-run-error-report"
        >
          <div className="flex items-center gap-2 text-ink">
            <ShieldAlert size={14} className="text-accent shrink-0" aria-hidden="true" />
            <span>{t("er.firstRunText")}</span>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            <button
              type="button"
              className="aq-btn h-[26px] text-[11px]"
              onClick={() => sendErrorReportToggle(false)}
              data-testid="btn-er-consent-no"
            >
              {t("er.no")}
            </button>
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[26px] text-[11px]"
              onClick={() => sendErrorReportToggle(true)}
              data-testid="btn-er-consent-yes"
            >
              {t("er.yes")}
            </button>
          </div>
        </div>
      )}

      {/* F-013: Előző rendellenes leállás */}
      {showPrevCrash && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-warn/15 border-b border-border text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-prev-crash"
        >
          <div className="flex items-center gap-2 text-ink">
            <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
            <span>{t("er.prevBannerText")}</span>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[26px] text-[11px]"
              onClick={() => openErrorReport("previous")}
                data-testid="btn-prev-crash-review"
            >
              {t("er.prevReviewBtn")}
            </button>
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-[26px] px-1.5"
              onClick={dismissPrevErrorBanner}
                data-testid="btn-prev-crash-dismiss"
              aria-label={t("dual.dismiss")}
            >
              <X size={13} aria-hidden="true" />
            </button>
          </div>
        </div>
      )}

      {/* F-014: Kettős telepítés / másik futó Aqulify motor */}
      {showDual && dual && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-2 bg-warn/15 border-b border-border text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-dual-install"
        >
          <div className="flex flex-col gap-1 min-w-0 flex-1">
            <div className="flex items-center gap-2 font-medium text-ink">
              <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
              <span>
                {dual.reason === "other_running" ? t("dual.otherTitle") : t("dual.title")}
              </span>
            </div>
            <p className="text-ink-muted m-0">
              {dual.reason === "other_running"
                ? t("dual.otherDesc")
                : t("dual.desc", {
                    running:
                      dual.running === "script" ? t("dual.kindScript") : t("dual.kindPkg"),
                    other: dual.other === "script" ? t("dual.kindScript") : t("dual.kindPkg"),
                  })}
            </p>
            {dual.removeCmd && (
              <code className="font-mono text-[11px] bg-surface-0 px-2 py-0.5 rounded-sm border border-border w-fit max-w-full overflow-x-auto">
                {dual.removeCmd}
              </code>
            )}
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            {dual.removeCmd && (
              <button
                type="button"
                className="aq-btn h-[26px] text-[11px]"
                onClick={copyDualCmd}
                data-testid="btn-dual-copy"
              >
                {copiedDual ? <Check size={12} aria-hidden="true" /> : <Copy size={12} aria-hidden="true" />}
                <span>{copiedDual ? t("dual.copied") : t("dual.copy")}</span>
              </button>
            )}
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
              onClick={dismissDualInstall}
                data-testid="btn-dual-dismiss"
            >
              {t("dual.dismiss")}
            </button>
          </div>
        </div>
      )}

      {/* F-015: Hi-Res >384 kHz DSP bypass tájékoztató */}
      {showHiRes && (
        <div
          className="aq-banner flex items-center gap-2 px-3.5 py-1.5 bg-surface-1 border-b border-border text-[12px] text-ink-muted"
          data-tone="neutral"
          role="status"
          data-testid="banner-hires"
        >
          <Sparkles size={14} className="text-accent shrink-0" aria-hidden="true" />
          <span>{t("hires.dspOff", { rate: formatKhz(activeRateHz > 384000 ? activeRateHz : 768000) })}</span>
        </div>
      )}

      {/* F-016: CPU terhelés-tanácsadó (javaslat vagy visszavonás) */}
      {showLoadAdvisorUndo && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-ok/15 border-b border-border text-[12px]"
          data-tone="ok"
          role="status"
          data-testid="banner-load-advisor-undo"
        >
          <div className="flex items-center gap-2 text-ink">
            <Cpu size={14} className="text-ok shrink-0" aria-hidden="true" />
            <span>
              <strong>{t("la.doneTitle")}</strong> — {t("la.doneText")}
            </span>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            <button
              type="button"
              className="aq-btn h-[26px] text-[11px]"
              onClick={laUndo}
                data-testid="btn-la-undo"
            >
              {t("la.undo")}
            </button>
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-[26px] px-1.5"
              onClick={laKeep}
              data-testid="btn-la-undo-keep"
              aria-label={t("dual.dismiss")}
            >
              <X size={13} aria-hidden="true" />
            </button>
          </div>
        </div>
      )}

      {showLoadAdvisorWarn && la && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-warn/15 border-b border-border text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-load-advisor"
        >
          <div className="flex items-center gap-2 text-ink min-w-0">
            <Cpu size={14} className="text-warn shrink-0" aria-hidden="true" />
            <span>
              <strong>{t("la.title")}:</strong>{" "}
              {la.recentUnderruns && la.recentUnderruns > 0
                ? t("la.whyXrun", { n: la.recentUnderruns })
                : t("la.whyCpu", { cpu: Math.round(la.cpu ?? 0) })}{" "}
              {la.step ? t(`la.step.${la.step}`) : t("la.step.none")}
            </span>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            {la.step && la.step !== "none" && (
              <button
                type="button"
                className="aq-btn aq-btn-primary h-[26px] text-[11px]"
                onClick={laOptimize}
                data-testid="btn-la-optimize"
              >
                {t("la.optimize")}
              </button>
            )}
            <button
              type="button"
              className="aq-btn h-[26px] text-[11px]"
              onClick={laKeep}
                data-testid="btn-la-keep"
            >
              {t("la.keep")}
            </button>
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
              onClick={laNever}
                data-testid="btn-la-never"
            >
              {t("la.never")}
            </button>
          </div>
        </div>
      )}

      {/* F-017: Windows APO DSP figyelmeztetés */}
      {showWinApoWarn && lastStatus && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-warn/15 border-b border-border text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-win-apo"
        >
          <div className="flex items-center gap-2 text-ink">
            <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
            <span>
              {lastStatus.dspState === "noDevice"
                ? t("engine.noDevice")
                : lastStatus.apoDevice
                  ? t("engine.apoOtherDevice", {
                      device: lastStatus.device || "?",
                      apoDevice: lastStatus.apoDevice,
                    })
                  : isBtSink
                    ? t("engine.apoNotOnBt")
                    : t("engine.pluginNotLoaded", { device: lastStatus.device || "?" })}
            </span>
          </div>
          {canOpenApo && (
            <button
              type="button"
              className="aq-btn h-[26px] text-[11px]"
              onClick={handleOpenApo}
                data-testid="btn-open-apo-config"
              title={t("engine.apoConfiguratorTitle")}
            >
              <Wrench size={12} aria-hidden="true" />
              <span>{t("engine.apoConfigurator")}</span>
            </button>
          )}
        </div>
      )}
    </div>
  );
}
