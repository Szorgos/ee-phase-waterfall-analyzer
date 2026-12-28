import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { ReasonButton } from "@/components/ReasonButton";
import { Cpu, X } from "lucide-react";
import { isPhaseSmoothOn } from "@/dsp/phaseSmooth";
import { isSubsonicOn } from "@/dsp/subsonic";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import {
  formatStepLabel,
  stepImpactKeys,
  stepOptionKey,
  stepTargetKey,
  type LoadAdvisorImpactKey,
} from "@/utils/loadAdvisor";

function impactBadgeClass(key: LoadAdvisorImpactKey): string {
  switch (key) {
    case "none":
      return "border-ok/40 bg-ok/10 text-ok-text";
    case "inaudible":
      return "border-border bg-surface-2 text-ink-muted";
    case "rate":
      return "border-accent/40 bg-accent/10 text-accent-text";
    case "audible":
    case "dspEnables":
      return "border-warn/50 bg-warn/10 text-warn-text";
  }
}

/**
 * „Más könnyítés…” párbeszédablak (túlterhelés-javaslat 4. lépés, terv 4.2 / 2.).
 * Rádiógombos lista a motor `loadAdvisor.options` tömbjéből, hatáscímkékkel és célrésszel.
 */
export function LoadAdvisorOptionsDialog() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const masterBypass = useAppStore((s) => s.masterBypass);
  const modules = useDspStore((s) => s.modules);
  const subsonicOn = useDspStore(isSubsonicOn);
  const phaseSmoothOn = useDspStore(isPhaseSmoothOn);

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const laPending = useSystemStore((s) => s.laPending);
  const laApplyStep = useSystemStore((s) => s.laApplyStep);

  const open = activeModal === "loadAdvisorOptions";
  const la = lastStatus?.loadAdvisor;
  const options = Array.isArray(la?.options) ? la.options : [];
  const where = la?.where;
  const lowThresholdPi = typeof la?.threshold === "number" && la.threshold <= 20;
  const hasActiveDsp = !masterBypass && (subsonicOn || phaseSmoothOn || Object.values(modules).some(Boolean));

  const [selectedKey, setSelectedKey] = useState<string>("");

  useEffect(() => {
    if (!open) return;
    if (options.length === 0) {
      setSelectedKey("");
      return;
    }
    const stillValid = options.some((o) => stepOptionKey(o) === selectedKey);
    if (!stillValid) {
      setSelectedKey(stepOptionKey(options[0]!));
    }
  }, [open, options, selectedKey]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const selectedOption =
    options.find((o) => stepOptionKey(o) === selectedKey) ?? options[0] ?? null;

  const handleApply = () => {
    if (!selectedOption || offline || laPending) return;
    laApplyStep(selectedOption);
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup"
          data-testid="dialog-load-advisor-options"
        >
          <div className="flex items-center justify-between gap-2 mb-3">
            <div className="flex items-center gap-2">
              <Cpu size={15} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("la2.moreTitle")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <div className="flex flex-col gap-3 text-[12px]">
            <p className="m-0 text-ink-muted">{t("la2.moreIntro")}</p>

            {options.length === 0 ? (
              <div
                className="rounded-md border border-border bg-surface-1 p-3 text-ink-muted"
                data-testid="la-options-empty"
              >
                {t("la2.noOptions")}
              </div>
            ) : (
              <div
                role="radiogroup"
                aria-label={t("la2.moreTitle")}
                className="flex flex-col gap-2"
                data-testid="la-options-list"
              >
                {options.map((opt, idx) => {
                  const key = stepOptionKey(opt);
                  const checked = selectedOption ? stepOptionKey(selectedOption) === key : idx === 0;
                  const impacts = stepImpactKeys(opt, { hasActiveDsp, lowThresholdPi });
                  const target = stepTargetKey(opt, where);
                  const testId = `la-opt-${opt.id}${opt.to !== undefined ? `-${String(opt.to)}` : ""}`;
                  return (
                    <label
                      key={key}
                      className={`flex items-start gap-2.5 p-2.5 rounded-md border cursor-pointer transition-colors ${
                        checked
                          ? "border-accent bg-accent/10"
                          : "border-border bg-surface-1 hover:bg-surface-2"
                      }`}
                      data-testid={testId}
                    >
                      <input
                        type="radio"
                        name="la-relief-option"
                        className="mt-0.5 shrink-0"
                        checked={checked}
                        onChange={() => setSelectedKey(key)}
                        data-testid={`${testId}-radio`}
                      />
                      <div className="flex flex-col gap-1 min-w-0 flex-1">
                        <div className="flex items-center gap-1.5 flex-wrap">
                          <span className="font-medium text-ink">{formatStepLabel(opt, t)}</span>
                          {idx === 0 && (
                            <span className="px-1.5 py-0.5 rounded-full text-[10px] font-medium border border-accent/50 bg-accent/15 text-accent-text">
                              {t("la2.recommended")}
                            </span>
                          )}
                        </div>
                        <div className="flex items-center gap-1.5 flex-wrap">
                          <span className="text-[11px] text-ink-muted">
                            {t("la2.targetLabel")}: {t(`la2.target.${target}`)}
                          </span>
                          {impacts.map((imp) => (
                            <span
                              key={imp}
                              className={`px-1.5 py-0.5 rounded-full text-[10px] font-medium border ${impactBadgeClass(imp)}`}
                            >
                              {t(`la2.impact.${imp}`)}
                            </span>
                          ))}
                        </div>
                        {opt.id === "max_rate" && (
                          <div className="text-[10px] text-ink-subtle">
                            {t("la2.maxRateSharedNote")}
                          </div>
                        )}
                      </div>
                    </label>
                  );
                })}
              </div>
            )}

            <div className="flex items-center justify-end gap-2 pt-2 border-t border-border">
              <button
                type="button"
                className="aq-btn"
                onClick={closeModal}
                data-testid="btn-la-opt-cancel"
              >
                {t("common.cancel")}
              </button>
              <ReasonButton
                className="aq-btn aq-btn-primary"
                reason={offline ? t("mcal.err.not_sent") : laPending ? t("why.busy") : !selectedOption ? t("why.selectOne") : null}
                onClick={handleApply}
                data-testid="btn-la-opt-apply"
              >
                {t("la2.apply")}
              </ReasonButton>
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
