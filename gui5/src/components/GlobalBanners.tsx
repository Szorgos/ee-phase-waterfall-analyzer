import { useEffect, useState } from "react";
import {
  AlertTriangle,
  Cast,
  Check,
  Copy,
  Cpu,
  Info,
  Package,
  Radio,
  RefreshCw,
  ShieldAlert,
  Sparkles,
  WifiOff,
  Wrench,
  X,
} from "lucide-react";
import { translate } from "@/i18n";
import { takeClassicUiRetiredNotice } from "@/utils/classicUiRetired";
import { isDopActive } from "@/utils/signalPathBadge";
import { isOutputBluetooth } from "@/utils/sinkUtils";
import {
  BANNER_MIN_DISPLAY_MS,
  formatStepLabel,
  isLoadAdvisorV2,
  isV2SuggestionOrInfo,
} from "@/utils/loadAdvisor";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { isStreaming, streamerErrorKey, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { openApoConfigurator } from "@/ws/nativeBridge";
import type { LoadAdvisorState } from "@/ws/protocol";
import { openedWithoutKey } from "@/ws/localKey";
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
  const laPending = useSystemStore((s) => s.laPending);
  const laError = useSystemStore((s) => s.laError);
  const sendErrorReportToggle = useSystemStore((s) => s.sendErrorReportToggle);
  const openErrorReport = useSystemStore((s) => s.openErrorReport);
  const openModal = useSystemStore((s) => s.openModal);
  const dismissPrevErrorBanner = useSystemStore((s) => s.dismissPrevErrorBanner);
  const dismissDualInstall = useSystemStore((s) => s.dismissDualInstall);
  const laOptimize = useSystemStore((s) => s.laOptimize);
  const laApplyStep = useSystemStore((s) => s.laApplyStep);
  const laUndo = useSystemStore((s) => s.laUndo);
  const laKeep = useSystemStore((s) => s.laKeep);
  const laNever = useSystemStore((s) => s.laNever);
  const liveUpsampleRetry = useSystemStore((s) => s.liveUpsampleRetry);
  const clearLaError = useSystemStore((s) => s.clearLaError);
  const showToast = useSystemStore((s) => s.showToast);

  const activeView = useAppStore((s) => s.activeView);
  const streamerTarget = useStreamerStore((s) => s.target);
  const retryStreamer = useStreamerStore((s) => s.retry);
  const selectStreamer = useStreamerStore((s) => s.select);

  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);
  // Bluetooth kimenet: "default" elemnél devKind, egyébként kind (isOutputBluetooth segédfüggvény)
  const isBtSink = isOutputBluetooth(currentSink, outputSinks);

  // Fájlból, kulcs nélkül megnyitott lap: a motor futhat, de ezt a lapot nem fogadja; az újrapróbálás nem segít
  const [withoutKey] = useState(openedWithoutKey);
  const [copiedDual, setCopiedDual] = useState(false);
  const [showOfflineBanner, setShowOfflineBanner] = useState(false);
  const [heldV2, setHeldV2] = useState<{ la: LoadAdvisorState; shownAt: number } | null>(null);
  // Egyszeri tájékoztató: a régi (4.x) felület megszűnt, és a felhasználó eddig azt választotta
  const [showClassicRetired, setShowClassicRetired] = useState(takeClassicUiRetiredNotice);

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

  // Mac, első indítás: a videóhoz hiányzik a csomag. A hibajelentés kérdése után jön, és csak a saját gépről szól.
  const videoPackage = useVideoPackageStore((s) => s.info);
  const videoLater = useVideoPackageStore((s) => s.later);
  const showVideoPackage =
    phase === "connected" && audioOptsMsg !== null && !showFirstRunErrConsent && activeTargetId === "local" &&
    Boolean(videoPackage?.mac) && videoPackage?.state === "missing" && !videoLater;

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

  // F-016: Terhelés-tanácsadó (régi és v2 kölcsönösen kizárják egymást)
  const la = lastStatus?.loadAdvisor;
  const isV2 = isLoadAdvisorV2(la);
  const advisorEnabled = audioOpts.loadAdvisor !== false;

  // Hiszterézis (terv 4.1): a v2 javaslat/tájékoztató sáv legalább 20 s-ig látszik,
  // kivéve ha a felhasználó elutasítja, elfogadja, kikapcsolja, vagy a motor továbblép.
  const rawV2Suggest = phase === "connected" && isV2 && advisorEnabled && isV2SuggestionOrInfo(la);
  useEffect(() => {
    if (rawV2Suggest && la) {
      setHeldV2((prev) => (prev && prev.la === la ? prev : { la, shownAt: prev ? prev.shownAt : Date.now() }));
      return;
    }
    if (
      phase !== "connected" ||
      !isV2 ||
      !advisorEnabled ||
      la?.phase === "applying" ||
      la?.phase === "observe" ||
      la?.phase === "resolved" ||
      la?.phase === "snoozed"
    ) {
      setHeldV2((prev) => (prev === null ? prev : null));
    }
  }, [rawV2Suggest, la, phase, isV2, advisorEnabled]);

  useEffect(() => {
    if (rawV2Suggest || !heldV2) return;
    const remaining = BANNER_MIN_DISPLAY_MS - (Date.now() - heldV2.shownAt);
    if (remaining <= 0) {
      setHeldV2(null);
      return;
    }
    const timer = window.setTimeout(() => setHeldV2(null), remaining);
    return () => window.clearTimeout(timer);
  }, [rawV2Suggest, heldV2]);

  // Régi sávok csak `v` nélkül (távoli/régebbi motor); v2 mellett soha nem jelennek meg
  const showLoadAdvisorUndo = !isV2 && laUndoSnapshot !== null;
  const showLoadAdvisorWarn =
    !isV2 &&
    phase === "connected" &&
    !showLoadAdvisorUndo &&
    !laSnoozed &&
    advisorEnabled &&
    Boolean(la?.warn);

  // v2 sáv tényleges állapota
  type V2BannerState =
    | { kind: "applying"; data: LoadAdvisorState }
    | { kind: "observe"; data: LoadAdvisorState }
    | { kind: "resolved"; data: LoadAdvisorState }
    | { kind: "overload"; data: LoadAdvisorState }
    | { kind: "system"; data: LoadAdvisorState }
    | { kind: "io"; data: LoadAdvisorState };

  const v2Banner: V2BannerState | null = (() => {
    if (phase !== "connected" || !isV2 || !la) return null;
    // Hibaválasznál nem ragadhat be „folyamatban” állapot
    if ((la.phase === "applying" && !(laError && !laPending)) || (laPending && isV2SuggestionOrInfo(la))) {
      return { kind: "applying", data: la };
    }
    if (la.phase === "observe") {
      return { kind: "observe", data: la };
    }
    if (la.phase === "resolved") {
      return { kind: "resolved", data: la };
    }
    if (advisorEnabled && isV2SuggestionOrInfo(la)) {
      const kind = la.phase === "overload" ? "overload" : la.where === "io" ? "io" : "system";
      return { kind, data: la };
    }
    if (advisorEnabled && heldV2) {
      const kind = heldV2.la.phase === "overload" ? "overload" : heldV2.la.where === "io" ? "io" : "system";
      return { kind, data: heldV2.la };
    }
    return null;
  })();

  const showLoadAdvisorError = phase === "connected" && laError !== null;
  // Végső védőháló (terv 4.5): a tanácsadó kapcsolójától független
  const showLiveSafety = phase === "connected" && Boolean(lastStatus?.liveUpsample?.safetyOff);

  const handleV2Snooze = () => {
    setHeldV2(null);
    laKeep();
  };

  const handleV2Never = () => {
    setHeldV2(null);
    laNever();
  };

  const handleV2Undo = () => {
    setHeldV2(null);
    laUndo();
  };

  // F-017: Windows APO DSP figyelmeztetés (a régi updateDspWarn feltételeivel azonos; DoP-nál sosem jelenik meg)
  const showWinApoWarn =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    !isDopActive(lastStatus?.path) &&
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
    !showVideoPackage &&
    !showPrevCrash &&
    !showDual &&
    !showHiRes &&
    !showLoadAdvisorWarn &&
    !showLoadAdvisorUndo &&
    !v2Banner &&
    !showLoadAdvisorError &&
    !showLiveSafety &&
    !showWinApoWarn &&
    !showStreamerError &&
    !showStreamerNote &&
    !showClassicRetired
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
              {withoutKey ? (
                t("engine.openFromApp")
              ) : (
                <>
                  <strong className="me-1.5">{t("engine.offline")}:</strong>
                  <span className="text-ink-muted">{t("engine.offlineTitle")}</span>
                </>
              )}
            </span>
          </div>
          {!withoutKey && (
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[26px] text-[11px] shrink-0"
              onClick={reconnectEngineNow}
              data-testid="btn-engine-retry"
            >
              <RefreshCw size={12} aria-hidden="true" />
              <span>{t("ui5.retry")}</span>
            </button>
          )}
        </div>
      )}

      {/* Egyszeri tájékoztató: a régi (4.x) felület megszűnt (2026-12-21) */}
      {showClassicRetired && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 text-[12px]"
          data-tone="accent"
          role="status"
          data-testid="banner-classic-retired"
        >
          <div className="flex items-center gap-2 text-ink min-w-0 flex-1">
            <Info size={14} className="text-accent shrink-0" aria-hidden="true" />
            <span className="min-w-0">{t("ui5.classicRetired")}</span>
          </div>
          <button
            type="button"
            className="aq-btn aq-btn-ghost shrink-0"
            onClick={() => setShowClassicRetired(false)}
            aria-label={t("common.close")}
            data-testid="btn-classic-retired-dismiss"
          >
            <X size={13} aria-hidden="true" />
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

      {showVideoPackage && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 bg-surface-1 border-b border-border text-[12px]"
          data-tone="neutral"
          role="region"
          aria-label={t("video.pkg.title")}
          data-testid="banner-video-package"
        >
          <div className="flex items-center gap-2 text-ink min-w-0 flex-1 basis-64">
            <Package size={14} className="text-accent shrink-0" aria-hidden="true" />
            <span className="min-w-0">{t("video.pkg.banner")}</span>
          </div>
          <div className="flex items-center gap-1.5 shrink-0">
            <button type="button" className="aq-btn h-[26px] text-[11px]" onClick={() => useVideoPackageStore.getState().postpone()} data-testid="btn-video-package-later">
              {t("upd.later")}
            </button>
            <button type="button" className="aq-btn aq-btn-primary h-[26px] text-[11px]" onClick={() => useVideoPackageStore.getState().show()} data-testid="btn-video-package-get">
              {t("video.pkg.get")}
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

      {/* F-016 v2: Valódi túlterhelés-tanácsadó (csak v >= 2 mellett; régi sávval soha nem jelenik meg együtt) */}
      {v2Banner && (() => {
        const d = v2Banner.data;
        const opts = Array.isArray(d.options) ? d.options : [];
        const applied = Array.isArray(d.applied) ? d.applied : [];
        const recommended = opts[0];
        const appliedText = applied.map((s) => formatStepLabel(s, t)).join(", ");
        const badSec = typeof d.badSec30 === "number" && d.badSec30 > 0 ? d.badSec30 : 0;

        if (v2Banner.kind === "applying") {
          return (
            <div
              className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
              data-tone="accent"
              role="status"
              data-testid="banner-load-advisor-v2"
              data-phase="applying"
            >
              <div className="flex items-center gap-2 text-ink">
                <Cpu size={14} className="text-accent shrink-0" aria-hidden="true" />
                <span>{t("la2.applying")}</span>
              </div>
            </div>
          );
        }

        if (v2Banner.kind === "observe") {
          const hasApplied = applied.length > 0;
          const sec = typeof d.observeSec === "number" ? Math.max(0, Math.round(d.observeSec)) : 0;
          return (
            <div
              className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
              data-tone="accent"
              role="status"
              data-testid="banner-load-advisor-v2"
              data-phase="observe"
            >
              <div className="flex items-center gap-2 text-ink min-w-0">
                <Cpu size={14} className="text-accent shrink-0" aria-hidden="true" />
                <span>
                  {hasApplied
                    ? sec > 0
                      ? t("la2.observeWithSec", { step: appliedText, sec })
                      : t("la2.observeText", { step: appliedText })
                    : t("la2.observeGeneric")}
                </span>
              </div>
              {hasApplied && (
                <div className="flex items-center gap-1.5 shrink-0">
                  <button
                    type="button"
                    className="aq-btn h-[26px] text-[11px]"
                    disabled={laPending}
                    onClick={handleV2Undo}
                    data-testid="btn-la2-undo"
                  >
                    {t("la.undo")}
                  </button>
                </div>
              )}
            </div>
          );
        }

        if (v2Banner.kind === "resolved") {
          const hasApplied = applied.length > 0;
          return (
            <div
              className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
              data-tone="ok"
              role="status"
              data-testid="banner-load-advisor-v2"
              data-phase="resolved"
            >
              <div className="flex items-center gap-2 text-ink min-w-0">
                <Check size={14} className="text-ok shrink-0" aria-hidden="true" />
                <span>
                  {hasApplied
                    ? t("la2.resolvedWithStep", { step: appliedText })
                    : t("la2.resolvedText")}
                </span>
              </div>
              <div className="flex items-center gap-1.5 shrink-0">
                {hasApplied && (
                  <button
                    type="button"
                    className="aq-btn h-[26px] text-[11px]"
                    disabled={laPending}
                    onClick={handleV2Undo}
                    data-testid="btn-la2-undo"
                  >
                    {t("la.undo")}
                  </button>
                )}
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                  onClick={handleV2Snooze}
                  data-testid="btn-la2-dismiss"
                >
                  {t("common.close")}
                </button>
              </div>
            </div>
          );
        }

        if (v2Banner.kind === "system") {
          return (
            <div
              className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
              data-tone="warn"
              role="status"
              data-testid="banner-load-advisor-v2"
              data-phase="system"
            >
              <div className="flex items-center gap-2 text-ink min-w-0">
                <Cpu size={14} className="text-warn shrink-0" aria-hidden="true" />
                <span>{t("la2.systemText")}</span>
              </div>
              <div className="flex items-center gap-1.5 shrink-0">
                <button
                  type="button"
                  className="aq-btn h-[26px] text-[11px]"
                  onClick={handleV2Snooze}
                  data-testid="btn-la2-snooze"
                >
                  {t("la2.snooze")}
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                  onClick={handleV2Never}
                  data-testid="btn-la2-never"
                >
                  {t("la2.never")}
                </button>
              </div>
            </div>
          );
        }

        if (v2Banner.kind === "io") {
          const preloadOpt = opts.find((o) => o.id === "preload");
          return (
            <div
              className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
              data-tone="warn"
              role="status"
              data-testid="banner-load-advisor-v2"
              data-phase="io"
            >
              <div className="flex items-center gap-2 text-ink min-w-0">
                <Cpu size={14} className="text-warn shrink-0" aria-hidden="true" />
                <span>{t("la2.ioText")}</span>
              </div>
              <div className="flex items-center gap-1.5 shrink-0">
                {preloadOpt && (
                  <button
                    type="button"
                    className="aq-btn aq-btn-primary h-[26px] text-[11px]"
                    disabled={laPending}
                    onClick={() => laApplyStep(preloadOpt)}
                    data-testid="btn-la2-preload"
                  >
                    {t("la2.preloadBtn")}
                  </button>
                )}
                <button
                  type="button"
                  className="aq-btn h-[26px] text-[11px]"
                  onClick={handleV2Snooze}
                  data-testid="btn-la2-snooze"
                >
                  {t("la2.snooze")}
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                  onClick={handleV2Never}
                  data-testid="btn-la2-never"
                >
                  {t("la2.never")}
                </button>
              </div>
            </div>
          );
        }

        // overload
        const recText = recommended ? formatStepLabel(recommended, t) : "";
        const msgText = (() => {
          if (!recommended) {
            return badSec > 0
              ? t("la2.overloadNoOptionsWithCount", { n: badSec })
              : t("la2.overloadNoOptions");
          }
          if (applied.length > 0) {
            return badSec > 0
              ? t("la2.stillStutteringWithCount", { n: badSec, step: recText })
              : t("la2.stillStuttering", { step: recText });
          }
          return badSec > 0
            ? t("la2.overloadWithCount", { n: badSec, step: recText })
            : t("la2.overloadText", { step: recText });
        })();

        return (
          <div
            className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
            data-tone="warn"
            role="alert"
            data-testid="banner-load-advisor-v2"
            data-phase="overload"
          >
            <div className="flex items-center gap-2 text-ink min-w-0">
              <Cpu size={14} className="text-warn shrink-0" aria-hidden="true" />
              <span>{msgText}</span>
            </div>
            <div className="flex items-center gap-1.5 shrink-0">
              {recommended && (
                <>
                  <button
                    type="button"
                    className="aq-btn aq-btn-primary h-[26px] text-[11px]"
                    disabled={laPending}
                    onClick={() => {
                      setHeldV2(null);
                      laApplyStep(recommended);
                    }}
                    data-testid="btn-la2-apply"
                  >
                    {t("la2.apply")}
                  </button>
                  <button
                    type="button"
                    className="aq-btn h-[26px] text-[11px]"
                    disabled={laPending}
                    onClick={() => openModal("loadAdvisorOptions")}
                    data-testid="btn-la2-more"
                  >
                    {t("la2.moreBtn")}
                  </button>
                </>
              )}
              <button
                type="button"
                className="aq-btn h-[26px] text-[11px]"
                onClick={handleV2Snooze}
                data-testid="btn-la2-snooze"
              >
                {t("la2.snooze")}
              </button>
              <button
                type="button"
                className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                onClick={handleV2Never}
                data-testid="btn-la2-never"
              >
                {t("la2.never")}
              </button>
            </div>
          </div>
        );
      })()}

      {/* F-016 v2: Hibaüzenet (`error: load_advisor` / `remote`) */}
      {showLoadAdvisorError && laError && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
          data-tone="danger"
          role="alert"
          data-testid="banner-load-advisor-error"
        >
          <div className="flex items-center gap-2 text-ink min-w-0">
            <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
            <span>{t(`la2.err.${laError.code}`)}</span>
          </div>
          <button
            type="button"
            className="aq-btn aq-btn-ghost h-[26px] px-1.5 shrink-0"
            onClick={clearLaError}
            aria-label={t("common.close")}
            data-testid="btn-la2-error-close"
          >
            <X size={13} aria-hidden="true" />
          </button>
        </div>
      )}

      {/* Terv 4.5: Rendszerhang felmintavételezésének végső védőhálója */}
      {showLiveSafety && (
        <div
          className="aq-banner flex flex-wrap items-center justify-between gap-2 px-3.5 py-1.5 text-[12px]"
          data-tone="warn"
          role="alert"
          data-testid="banner-live-safety"
        >
          <div className="flex items-center gap-2 text-ink min-w-0">
            <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
            <span>{t("la2.safetyText")}</span>
          </div>
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[26px] text-[11px] shrink-0"
            disabled={laPending}
            onClick={liveUpsampleRetry}
            data-testid="btn-live-upsample-retry"
          >
            <RefreshCw size={12} aria-hidden="true" />
            <span>{t("la2.safetyRetry")}</span>
          </button>
        </div>
      )}

      {/* F-016 régi: CPU terhelés-tanácsadó (csak v nélküli, régebbi motornál) */}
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
