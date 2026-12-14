import { Activity, AlertTriangle, RotateCcw } from "lucide-react";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import {
  computeSmoothedReserve,
  formatAppliedStepShort,
  formatAppliedTime,
  isLoadAdvisorV2,
  minReserve,
} from "@/utils/loadAdvisor";

/** Félköríves ívmérő a mért valós idejű tartalékhoz (0–100 %). */
function ReserveArcGauge({
  value,
  label,
}: {
  value: number | null;
  label: string;
}) {
  // 220°-os ív: -200° → +20° (R = 38, középpont 50,52)
  const r = 38;
  const cx = 50;
  const cy = 52;
  const startDeg = 160;
  const sweepDeg = 220;
  const rad = (deg: number) => (deg * Math.PI) / 180;
  const pt = (deg: number) => ({
    x: cx + r * Math.cos(rad(deg)),
    y: cy + r * Math.sin(rad(deg)),
  });

  const start = pt(startDeg);
  const end = pt(startDeg + sweepDeg);
  const trackPath = `M ${start.x.toFixed(1)} ${start.y.toFixed(1)} A ${r} ${r} 0 1 1 ${end.x.toFixed(1)} ${end.y.toFixed(1)}`;

  const clamped = value === null ? 0 : Math.max(0, Math.min(1, value));
  const arcLen = (sweepDeg / 360) * 2 * Math.PI * r;
  const fillOffset = arcLen * (1 - clamped);
  const strokeColor =
    value === null
      ? "var(--border-strong)"
      : clamped >= 0.3
        ? "var(--ok)"
        : clamped >= 0.15
          ? "var(--warn)"
          : "var(--danger)";
  const pctText = value === null ? "—" : `${Math.round(clamped * 100)} %`;

  return (
    <div
      className="flex flex-col items-center justify-center shrink-0"
      data-testid="la-reserve-gauge"
      data-reserve={value === null ? "" : Math.round(clamped * 100)}
    >
      <svg
        width="104"
        height="84"
        viewBox="0 0 100 84"
        role="img"
        aria-label={`${label}: ${pctText}`}
      >
        <path
          d={trackPath}
          fill="none"
          stroke="var(--surface-2)"
          strokeWidth="8"
          strokeLinecap="round"
        />
        {value !== null && (
          <path
            d={trackPath}
            fill="none"
            stroke={strokeColor}
            strokeWidth="8"
            strokeLinecap="round"
            strokeDasharray={`${arcLen.toFixed(2)} ${arcLen.toFixed(2)}`}
            strokeDashoffset={fillOffset.toFixed(2)}
          />
        )}
        <text
          x={cx}
          y={cy + 2}
          textAnchor="middle"
          fill="var(--ink)"
          fontSize="16"
          fontWeight="600"
          className="font-mono tabular-nums"
        >
          {pctText}
        </text>
        <text
          x={cx}
          y={cy + 18}
          textAnchor="middle"
          fill="var(--ink-muted)"
          fontSize="9.5"
        >
          {label}
        </text>
      </svg>
    </div>
  );
}

/**
 * „Terhelés” kártya a Beállítások › Mintavételezés fülön (túlterhelés-javaslat 4. lépés, terv 4.3):
 * - Állapot (Rendben / Kevés a tartalék / Túlterhelt)
 * - Simított (medián, A6) valós idejű tartalék ívmérőn + aktív szálak bontása
 * - T4 reteszelés tartós jelzése (`loadAdvisor.helperFallback`)
 * - Alkalmazott könnyítések időponttal és visszaállítással
 * - „Szóljon, ha akadozik” kapcsoló (M6 frissített súgószöveggel)
 */
export function LoadAdvisorCard({ readOnly }: { readOnly: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const opts = useSystemStore((s) => s.audioOpts);
  const caps = useSystemStore((s) => s.audioCaps);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const laReserveHistory = useSystemStore((s) => s.laReserveHistory);
  const laPending = useSystemStore((s) => s.laPending);
  const updateAudioOpts = useSystemStore((s) => s.updateAudioOpts);
  const laUndo = useSystemStore((s) => s.laUndo);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const la = lastStatus?.loadAdvisor;
  const isV2 = isLoadAdvisorV2(la);
  const smoothed = computeSmoothedReserve(laReserveHistory, la?.reserve);
  const overallReserve = minReserve(smoothed, laReserveHistory.noData);

  const statusInfo = (() => {
    if (isV2) {
      if (la?.phase === "overload") {
        return { text: t("la2.statusOverload"), cls: "border-danger/50 bg-danger/10 text-danger-text", code: "overload" };
      }
      if (la?.phase === "watch") {
        return { text: t("la2.statusWatch"), cls: "border-warn/50 bg-warn/10 text-warn-text", code: "watch" };
      }
      if (la?.phase === "applying") {
        return { text: t("la2.applying"), cls: "border-accent/50 bg-accent/10 text-accent-text", code: "applying" };
      }
      return { text: t("la2.statusOk"), cls: "border-ok/40 bg-ok/10 text-ok-text", code: "ok" };
    }
    if (la?.warn) {
      return { text: t("la2.statusOverload"), cls: "border-danger/50 bg-danger/10 text-danger-text", code: "overload" };
    }
    return { text: t("la2.statusOk"), cls: "border-ok/40 bg-ok/10 text-ok-text", code: "ok" };
  })();

  const applied = isV2 && Array.isArray(la?.applied) ? la.applied : [];
  const appliedTime = formatAppliedTime(la?.appliedAt);
  const appliedStepsText = applied.map((s) => formatAppliedStepShort(s, t)).join(", ");
  const helperFallback = Boolean(la?.helperFallback);
  const toggleDisabled = readOnly || caps.player !== true;

  // `value: null` = „nincs adat”: addig mért szál, amelynek a tartaléka most ismeretlen.
  const activeChannels = (
    [
      ["decoder", "la2.target.player"],
      ["bridge", "la2.target.system"],
      ["dsp", "la2.target.dsp"],
    ] as const
  ).flatMap(([id, labelKey]) => {
    const value = smoothed[id] ?? null;
    return value !== null || laReserveHistory.noData[id] ? [{ id, label: t(labelKey), value }] : [];
  });

  return (
    <Card className="flex flex-col gap-3 text-[12px]" data-testid="card-load-advisor">
      <div className="flex items-center justify-between gap-2 flex-wrap">
        <div className="flex items-center gap-2">
          <Activity size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("la2.cardTitle")}</h3>
        </div>
        <span
          className={`px-2 py-0.5 rounded-full text-[11px] font-medium border ${statusInfo.cls}`}
          data-testid="la-status-badge"
          data-status={statusInfo.code}
        >
          {statusInfo.text}
        </span>
      </div>

      {/* Mért valós idejű tartalék ívmérőn (A6 medián) */}
      <div className="flex flex-wrap items-center gap-4 p-3 rounded-md border border-border bg-surface-0">
        <ReserveArcGauge value={overallReserve} label={t("la2.reserveLabel")} />
        <div className="flex flex-col gap-1.5 min-w-0 flex-1">
          {activeChannels.length > 0 ? (
            <div className="flex flex-col gap-1" data-testid="la-reserve-channels">
              {activeChannels.map((ch) => (
                <div
                  key={ch.id}
                  className="flex items-center justify-between gap-3 text-[11px]"
                  data-testid={`la-reserve-${ch.id}`}
                  data-nodata={ch.value === null ? "1" : undefined}
                >
                  <span className="text-ink-muted">{ch.label}</span>
                  {ch.value === null ? (
                    <span className="text-ink-muted">{t("la2.reserveNoData")}</span>
                  ) : (
                    <span className="font-mono tabular-nums text-ink font-medium">
                      {Math.round(ch.value * 100)} %
                    </span>
                  )}
                </div>
              ))}
            </div>
          ) : (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="la-reserve-idle">
              {t("la2.reserveIdle")}
            </p>
          )}
        </div>
      </div>

      {/* T4 reteszelés tartós jelzése (`loadAdvisor.helperFallback`) */}
      {helperFallback && (
        <div
          className="flex items-start gap-2 p-2.5 rounded-md border border-warn/50 bg-warn/10 text-warn-text text-[11px]"
          role="status"
          data-testid="la-helper-fallback"
        >
          <AlertTriangle size={14} className="shrink-0 mt-0.5" aria-hidden="true" />
          <span>{t("la2.helperFallback")}</span>
        </div>
      )}

      {/* Alkalmazott könnyítések + visszaállítás */}
      {applied.length > 0 && (
        <div
          className="flex flex-wrap items-center justify-between gap-2 p-2.5 rounded-md border border-border bg-surface-0"
          data-testid="la-applied-box"
        >
          <span className="text-ink">
            {appliedTime
              ? t("la2.appliedSince", { steps: appliedStepsText, time: appliedTime })
              : t("la2.appliedNoTime", { steps: appliedStepsText })}
          </span>
          <button
            type="button"
            className="aq-btn h-[28px] text-[11px]"
            disabled={readOnly || laPending}
            onClick={laUndo}
            data-testid="btn-la-card-undo"
          >
            <RotateCcw size={12} aria-hidden="true" />
            <span>{t("la2.restore")}</span>
          </button>
        </div>
      )}

      {/* „Szóljon, ha akadozik” kapcsoló (M6 frissített súgószöveggel) */}
      <label className="flex items-start gap-2.5 cursor-pointer pt-1 border-t border-border">
        <input
          type="checkbox"
          className="mt-0.5"
          disabled={toggleDisabled}
          checked={opts.loadAdvisor !== false}
          onChange={(e) => updateAudioOpts({ loadAdvisor: e.target.checked })}
          data-testid="ao-load-advisor"
        />
        <div>
          <div className="font-medium text-ink">{t("la.setting")}</div>
          <div className="text-[11px] text-ink-muted">{t("la.settingHint")}</div>
        </div>
      </label>
    </Card>
  );
}
