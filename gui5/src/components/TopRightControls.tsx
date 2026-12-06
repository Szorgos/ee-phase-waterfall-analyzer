import {
  ArrowLeft,
  Bug,
  Heart,
  Radio,
  Smartphone,
  Wifi,
  WifiOff,
} from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { changeTargetAndReconnect, switchToClassicUi } from "@/ws/session";

const ADD_TARGET_VALUE = "__add_target__";

/**
 * A felső sáv jobb oldali vezérlői (F-004, F-007, F-010):
 * - Gyors dialógus gombok (Távirányító, Hibajelentés, Támogatás)
 * - Vezérelt gép választó (Ez a gép + mentett gépek + „+ Gép hozzáadása…”)
 * - Részletes élő motorjelvény (Live/Offline, mintavétel/DSD, verzió-eltérés tooltip)
 * - Visszaút a 4.0 klasszikus felületre
 */
export function TopRightControls() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const targets = useAppStore((s) => s.targets);
  const activeTargetId = useAppStore((s) => s.activeTargetId);

  const lastStatus = useSystemStore((s) => s.lastStatus);
  const openModal = useSystemStore((s) => s.openModal);
  const openErrorReport = useSystemStore((s) => s.openErrorReport);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const rateHz = lastStatus?.sr ?? outputRate ?? sampleRate;
  const dopInfo =
    lastStatus?.path?.dop && typeof lastStatus.path.dop === "object"
      ? lastStatus.path.dop
      : null;
  const dopActive =
    lastStatus?.path?.dop === true || Boolean(dopInfo?.active);
  const rateLabel = dopActive && dopInfo?.dsd
    ? dopInfo.dsd
    : rateHz
      ? `${(rateHz / 1000).toFixed(rateHz % 1000 === 0 ? 0 : 1)} kHz`
      : null;

  const isWinIdle =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    lastStatus?.dspState === "idle";
  const isWinAnalysisOnly =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    !isWinIdle;
  const isMacProblem =
    phase === "connected" &&
    lastStatus?.platform === "macos" &&
    lastStatus?.dspActive === false &&
    Boolean(lastStatus?.problem);

  const statusDotColor =
    phase === "disconnected"
      ? "var(--danger)"
      : phase === "connecting"
        ? "var(--warn)"
        : (isWinAnalysisOnly && lastStatus?.pluginExpected) || isMacProblem
          ? "var(--warn)"
          : isWinIdle
            ? "var(--accent)"
            : "var(--ok)";

  const srcName = lastStatus?.source || t("engine.src");
  const srSuffix = rateLabel ? ` · ${rateLabel}` : "";

  let statusText: string;
  let statusTitle = "";

  if (phase === "disconnected") {
    statusText = t("engine.offline");
    statusTitle = t("engine.offlineTitle");
  } else if (phase === "connecting") {
    statusText = t("ui5.connecting");
  } else if (isWinIdle) {
    statusText = t("engine.idle");
    statusTitle =
      (lastStatus?.device ? `${t("engine.device", { device: lastStatus.device })}\n` : "") +
      t("engine.idleTitle");
  } else if (isWinAnalysisOnly) {
    statusText = t("engine.liveAnalysis", { src: srcName, sr: srSuffix });
    statusTitle =
      (lastStatus?.device ? `${t("engine.device", { device: lastStatus.device })}\n` : "") +
      t("engine.analysisOnly");
  } else if (isMacProblem) {
    const key =
      lastStatus?.problem === "permission"
        ? "engine.macPermission"
        : lastStatus?.problem === "nosource"
          ? "engine.macNoSource"
          : "engine.macDevice";
    statusText = t(key);
    statusTitle = t(`${key}Title`);
  } else {
    statusText = engineVersion
      ? t("ui5.engineVersion", { ver: engineVersion })
      : t("engine.live", { src: srcName, sr: "" });
    const parts: string[] = [];
    if (lastStatus?.device) parts.push(t("engine.device", { device: lastStatus.device }));
    if (typeof lastStatus?.gr === "number" && lastStatus.gr < -0.05) {
      parts.push(t("engine.grTitle", { v: lastStatus.gr.toFixed(1) }));
    }
    if (lastStatus?.exe) {
      parts.push(t("ver.enginePath", { path: lastStatus.exe }));
    }
    statusTitle = parts.join("\n");
  }

  const handleTargetChange = (val: string) => {
    if (val === ADD_TARGET_VALUE) {
      openModal("targetPair");
      return;
    }
    changeTargetAndReconnect(val);
  };

  return (
    <div className="flex items-center gap-1.5">
      {/* F-004: Gyors dialógusok (Távirányító, Hibajelentés, Támogatás) */}
      <div className="flex items-center gap-1" aria-label={t("nav.quickDialogs")}>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[30px] px-2"
          onClick={() => openModal("remote")}
          title={t("remote.btnTitle")}
          aria-label={t("remote.btn")}
          data-testid="btn-open-remote"
        >
          <Smartphone size={14} aria-hidden="true" />
        </button>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[30px] px-2"
          onClick={() => openErrorReport("manual")}
          title={t("er.reportBtn")}
          aria-label={t("er.reportBtn")}
          data-testid="btn-open-error-report"
        >
          <Bug size={14} aria-hidden="true" />
        </button>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[30px] px-2"
          onClick={() => openModal("support")}
          title={t("support.btnTitle")}
          aria-label={t("support.btn")}
          data-testid="btn-open-support"
        >
          <Heart size={14} aria-hidden="true" />
        </button>
      </div>

      {/* F-007: Vezérelt gép választó */}
      <label className="flex items-center gap-1" aria-label={t("ui5.targetLabel")}>
        <Radio size={13} className="text-ink-muted shrink-0 e2-compact-hide" aria-hidden="true" />
        <select
          className="aq-select h-[30px] max-w-[140px] text-[12px]"
          value={activeTargetId}
          onChange={(e) => handleTargetChange(e.target.value)}
          aria-label={t("ui5.targetLabel")}
          data-testid="select-target-machine"
        >
          <option value="local">{t("target.thisMachine")}</option>
          {targets.map((tgt) => (
            <option key={tgt.id} value={tgt.id}>
              {tgt.name || tgt.id}
            </option>
          ))}
          <option value={ADD_TARGET_VALUE}>{t("target.addMachine")}</option>
        </select>
      </label>

      {/* F-010: Részletes élő motorjelvény */}
      <div
        className="flex items-center gap-1.5 h-[30px] px-2.5 rounded-sm border border-border bg-surface-1 text-[12px] tabular-nums"
        role="status"
        aria-live="polite"
        title={statusTitle}
        data-testid="engine-status"
      >
        <span
          className="inline-block w-2 h-2 rounded-full shrink-0"
          style={{ backgroundColor: statusDotColor }}
          aria-hidden="true"
        />
        {phase === "connected" ? (
          <Wifi size={13} className="text-ink-muted shrink-0" aria-hidden="true" />
        ) : (
          <WifiOff size={13} className="text-ink-muted shrink-0" aria-hidden="true" />
        )}
        <span className="font-mono text-ink whitespace-nowrap" data-testid="engine-version-text">
          {statusText}
        </span>
        {phase === "connected" && rateLabel && !isWinIdle && !isWinAnalysisOnly && !isMacProblem && (
          <span className="text-ink-subtle font-mono whitespace-nowrap">· {rateLabel}</span>
        )}
      </div>

      <button
        type="button"
        className="aq-btn h-[30px]"
        onClick={switchToClassicUi}
        title={t("ui5.backToClassicHint")}
        aria-label={t("ui5.backToClassic")}
        data-testid="btn-back-to-classic"
      >
        <ArrowLeft size={14} aria-hidden="true" />
        <span className="e2-compact-hide">{t("ui5.backToClassic")}</span>
        <span className="hidden max-[1179px]:inline font-mono">4.0</span>
      </button>
    </div>
  );
}
