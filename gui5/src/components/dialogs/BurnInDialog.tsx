import { Dialog } from "@base-ui/react/dialog";
import { AlertTriangle, AudioLines, Play, Square, X } from "lucide-react";
import { BURN_IN_MINUTES } from "@/dsp/burnInEngine";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";

function formatClock(sec: number): string {
  const s = Math.max(0, Math.floor(sec));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const r = s % 60;
  if (h > 0) {
    return `${h}:${m < 10 ? "0" : ""}${m}:${r < 10 ? "0" : ""}${r}`;
  }
  return `${m}:${r < 10 ? "0" : ""}${r}`;
}

/**
 * Burn-in (fejhallgató-bejárató) dialógus (F-068).
 * - AudioWorklet zajgenerátor: rózsaszín/barna/fehér ciklus, 20 Hz LR4 HPF,
 *   -30 dBFS RMS, -18 dBFS soft-limit, 10 s fade.
 * - Futás közben a 10 DSP-modul mentése és bypassa, végén vagy újrainduláskor visszaállítás.
 */
export function BurnInDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);

  const burnIn = useToolsStore((s) => s.burnIn);
  const setBurnInDuration = useToolsStore((s) => s.setBurnInDuration);
  const startBurnIn = useToolsStore((s) => s.startBurnIn);
  const stopBurnIn = useToolsStore((s) => s.stopBurnIn);

  const open = activeModal === "burnIn";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const formatDurationLabel = (min: number) =>
    min < 60 ? t("burnin.minutes", { n: min }) : t("burnin.hours", { n: min / 60 });

  const progress =
    burnIn.totalSec > 0 ? Math.max(0, Math.min(1, burnIn.elapsedSec / burnIn.totalSec)) : 0;

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-burnin">
          <div className="flex items-center justify-between gap-2 mb-2">
            <div className="flex items-center gap-2">
              <AudioLines size={16} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("burnin.title")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-3">
            {t("burnin.desc")}
          </Dialog.Description>

          <div className="flex items-start gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-[12px] text-ink mb-3">
            <AlertTriangle size={14} className="text-warn shrink-0 mt-0.5" aria-hidden="true" />
            <span>{t("burnin.warning")}</span>
          </div>

          <div className="flex flex-col gap-3 text-[12px]">
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("burnin.duration")}</span>
              <select
                className="aq-select w-full"
                disabled={burnIn.running}
                value={burnIn.durationMin}
                onChange={(e) => setBurnInDuration(Number(e.target.value))}
                data-testid="burnin-duration-select"
              >
                {BURN_IN_MINUTES.map((m) => (
                  <option key={m} value={m}>
                    {formatDurationLabel(m)}
                  </option>
                ))}
              </select>
            </label>

            {/* Folyamatjelző (R2 scaleX, R8 tabular-nums) */}
            {(burnIn.running || burnIn.done) && (
              <div className="flex flex-col gap-1.5">
                <div className="aq-meter-track h-2">
                  <div
                    className="aq-meter-fill"
                    style={{
                      transform: `scaleX(${burnIn.done ? 1 : progress})`,
                      backgroundColor: burnIn.done ? "var(--ok)" : "var(--accent)",
                    }}
                  />
                </div>
                <div className="font-mono text-[11px] text-ink tabular-nums" data-testid="burnin-status">
                  {burnIn.stopping
                    ? t("burnin.stopping")
                    : burnIn.running
                      ? t("burnin.running", {
                          elapsed: formatClock(burnIn.elapsedSec),
                          total: formatClock(burnIn.totalSec),
                        })
                      : t("burnin.done")}
                </div>
              </div>
            )}

            {burnIn.error && (
              <div
                className="flex items-center gap-2 p-2 rounded-sm border border-danger/60 bg-danger/15 text-ink"
                role="alert"
              >
                <AlertTriangle size={13} className="text-danger shrink-0" aria-hidden="true" />
                <span>{burnIn.error}</span>
              </div>
            )}

            <div className="flex items-center justify-end gap-2 aq-actions pt-2 border-t border-border">
              <Dialog.Close className="aq-btn">{t("common.close")}</Dialog.Close>
              {burnIn.running ? (
                <button
                  type="button"
                  className="aq-btn aq-btn-danger-led"
                  disabled={burnIn.stopping}
                  onClick={stopBurnIn}
                  data-testid="btn-burnin-stop"
                >
                  <Square size={12} aria-hidden="true" />
                  <span>{burnIn.stopping ? t("burnin.stopping") : t("burnin.stop")}</span>
                </button>
              ) : (
                <button
                  type="button"
                  className="aq-btn aq-btn-primary"
                  onClick={() => void startBurnIn()}
                  data-testid="btn-burnin-start"
                >
                  <Play size={12} aria-hidden="true" />
                  <span>{t("burnin.start")}</span>
                </button>
              )}
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
