import { ArrowLeft, Radio, Wifi, WifiOff } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { changeTargetAndReconnect, switchToClassicUi } from "@/ws/session";

/**
 * A felső sáv jobb oldali vezérlői: célpont (ha több is van), motor állapot + verzió, visszaút a 4.0-ra.
 */
export function TopRightControls() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const targets = useAppStore((s) => s.targets);
  const activeTargetId = useAppStore((s) => s.activeTargetId);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const rateHz = outputRate ?? sampleRate;
  const rateLabel = rateHz ? `${(rateHz / 1000).toFixed(rateHz % 1000 === 0 ? 0 : 1)} kHz` : null;

  const statusDotColor =
    phase === "connected"
      ? "var(--ok)"
      : phase === "connecting"
        ? "var(--warn)"
        : "var(--danger)";

  const statusText =
    phase === "connected"
      ? engineVersion
        ? t("ui5.engineVersion", { ver: engineVersion })
        : t("ui5.connected")
      : phase === "connecting"
        ? t("ui5.connecting")
        : t("ui5.disconnected");

  return (
    <div className="flex items-center gap-2">
      {targets.length > 0 && (
        <label className="flex items-center gap-1.5" aria-label={t("ui5.targetLabel")}>
          <Radio size={13} className="text-ink-muted" aria-hidden="true" />
          <select
            className="aq-select"
            value={activeTargetId}
            onChange={(e) => changeTargetAndReconnect(e.target.value)}
            aria-label={t("ui5.targetLabel")}
          >
            <option value="local">{t("ui5.localEngine")}</option>
            {targets.map((tgt) => (
              <option key={tgt.id} value={tgt.id}>
                {tgt.name || tgt.id}
              </option>
            ))}
          </select>
        </label>
      )}

      <div
        className="flex items-center gap-2 h-[30px] px-2.5 rounded-sm border border-border bg-surface-1 text-[12px] tabular-nums"
        role="status"
        aria-live="polite"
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
        <span className="font-mono text-ink" data-testid="engine-version-text">
          {statusText}
        </span>
        {phase === "connected" && rateLabel && (
          <span className="text-ink-subtle font-mono">· {rateLabel}</span>
        )}
      </div>

      <button
        type="button"
        className="aq-btn"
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
