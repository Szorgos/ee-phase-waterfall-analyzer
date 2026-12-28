import { AlertTriangle, Plus, Trash2 } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { ReasonButton } from "@/components/ReasonButton";
import { classifyExcessCommon } from "@/dsp/excessCommon";
import {
  evaluatePhaseSmooth,
  helperLineMs,
  phaseValleys,
  psViewBand,
  PS_LIMITS,
  type PhaseSmoothConfig,
  type PhaseSmoothSection,
  type PhaseWarnCode,
} from "@/dsp/phaseSmooth";
import { phoneNoticeKey, seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { useCommonPhaseState } from "@/views/measure/CommonPhaseView";
import { fmtHz, fmtNum } from "@/views/measure/excessCommonText";
import { PHASE_SMOOTH_HIGHLIGHT } from "@/views/measure/phaseSmoothHighlight";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

/**
 * S10-M3: a „Fázissimítás” inspektor-rész a Közös fázis nézetben (terv 5.1/M3, 6.1/1b–1e).
 *  - be/ki kapcsoló, 1–4 szakasz (`f0`, `Q` számmezővel); a motorba csak elengedéskor (blur / Enter) megy;
 *  - a mért völgyek adatai (középfrekvencia, mélység, szélesség) – mérési adat, nem szűrőérték;
 *  - figyelmeztetések a beírt beállításra: a hiba fajtája, irány, lépés és érték nélkül;
 *  - zónás módban (`blocked: "zones"`) csak a tény, hogy itt nem hat;
 *  - K30: ha a sorozatban telefonos pont van, nem kapcsolható be és nem állítható (az elemzés látszik, az ok kiírva);
 *    a már bekapcsolt simítás kikapcsolható marad.
 * Tilos (terv 4.2/4.3): javasolt érték, illesztő gomb, magától kitöltött mező, zöld/piros minősítés, pontszám.
 */

/** A figyelmeztetések kulcsai (a szövegteszt ezeket ellenőrzi hu és en nyelven). */
export const PS_WARN_KEYS: Readonly<Record<PhaseWarnCode | "center_no_valley", string>> = {
  center_no_valley: "phase.smooth.warn.centerNoValley",
  no_valleys: "phase.smooth.warn.noValleys",
  over_helper: "phase.smooth.warn.overHelper",
  spread_up: "phase.smooth.warn.spreadUp",
  out_high: "phase.smooth.warn.outHigh",
  out_low: "phase.smooth.warn.outLow",
  uncertain: "phase.smooth.warn.uncertain",
};

/** A megjelenített beállítás: gépelés közben a piszkozat, egyébként a motor értéke. */
export function usePhaseSmoothShown(): PhaseSmoothConfig & { blocked: "zones" | null } {
  const ps = useDspStore((s) => s.phaseSmooth);
  const draft = useDspStore((s) => s.phaseSmoothDraft);
  return draft ? { ...draft, blocked: ps.blocked } : ps;
}

export function phaseSmoothSummary(cfg: PhaseSmoothConfig & { blocked: "zones" | null }, t: T): string {
  if (cfg.blocked === "zones") return t("phase.smooth.summary.blocked");
  return cfg.enabled ? t("phase.smooth.summary.on", { n: cfg.sections.length }) : t("phase.smooth.summary.off");
}

function WarnLine({ text, testId }: { text: string; testId: string }) {
  return (
    <li className="flex items-start gap-1.5 text-ink" data-testid={testId}>
      <AlertTriangle size={12} className="text-warn shrink-0 mt-[2px]" aria-hidden="true" />
      <span>{text}</span>
    </li>
  );
}

export function PhaseSmoothPanel({ model, t }: { model: MeasureModel; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const cfg = usePhaseSmoothShown();
  const edit = useDspStore((s) => s.editPhaseSmooth);
  const send = useDspStore((s) => s.commitPhaseSmooth);
  const phoneKey = useToolsStore((s) =>
    s.room.result && seriesUsesPhoneMic(s.room.result) ? phoneNoticeKey(s.room.result) : null
  );
  const st = useCommonPhaseState(model);
  const blocked = cfg.blocked === "zones";
  const locked = blocked || !model.connected;
  const disabled = locked || phoneKey !== null;
  // K30: telefonos ponttal csak a kikapcsolás mehet a motornak
  const commit = (next: PhaseSmoothConfig) => {
    if (phoneKey === null || !next.enabled) send(next);
  };

  const res = st.shown?.result ?? null;
  const thr = res && st.shown ? classifyExcessCommon(res, st.shown.entry.request).thresholds : null;
  const band = thr ? psViewBand(thr.bandHiHz) : null;
  const helper = res ? helperLineMs(res, band) : null;
  const valleys = res ? phaseValleys(res, band, helper) : [];
  const ev = res ? evaluatePhaseSmooth(res, cfg.sections, band) : null;

  const base = (): PhaseSmoothConfig => ({ enabled: cfg.enabled, sections: cfg.sections.map((s) => ({ ...s })) });
  const editSection = (i: number, patch: Partial<PhaseSmoothSection>) => {
    const next = base();
    next.sections[i] = { ...next.sections[i]!, ...patch };
    edit(next);
  };
  // Az új szakasz semleges alapértékkel indul (a motor alapértéke), soha nem a völgy adataival
  const addSection = () => {
    const next = base();
    next.sections.push({ f0: PS_LIMITS.f0Default, q: PS_LIMITS.qDefault });
    commit(next);
  };
  const removeSection = (i: number) => {
    const next = base();
    next.sections.splice(i, 1);
    commit(next);
  };
  const toggle = () => commit({ ...base(), enabled: !cfg.enabled });
  // Elengedés: a számmező blur / Enter után (a mező előbb a saját értékét kötelezi el, utána ez fut)
  const release = () => {
    const draft = useDspStore.getState().phaseSmoothDraft;
    if (draft) commit(draft);
  };

  return (
    <div className="flex flex-col gap-2 text-[12px]" data-testid="ps-panel" data-blocked={blocked ? "1" : "0"}>
      {blocked && (
        <p className="m-0 text-ink" role="status" data-testid="ps-blocked">
          {t("phase.smooth.blocked")}
        </p>
      )}
      {phoneKey && (
        <p id="ps-phone" className="m-0 text-[11px] text-ink-muted" role="status" data-testid="ps-phone">
          {t(phoneKey)}
        </p>
      )}
      <div className="flex items-center justify-between gap-2">
        <span className="text-ink-muted leading-tight">{t("phase.smooth.enable")}</span>
        <button
          type="button"
          role="switch"
          aria-checked={cfg.enabled}
          className="aq-led-switch shrink-0"
          onClick={toggle}
          disabled={locked || (phoneKey !== null && !cfg.enabled)}
          aria-describedby={phoneKey ? "ps-phone" : undefined}
          data-testid="ps-toggle"
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{cfg.enabled ? t("mod.btnOn") : t("mod.btnOff")}</span>
        </button>
      </div>
      {!cfg.enabled && !blocked && cfg.sections.length > 0 && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="ps-off-note">
          {t("phase.smooth.offNote")}
        </p>
      )}

      {cfg.sections.length === 0 ? (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="ps-empty">
          {t("phase.smooth.empty")}
        </p>
      ) : (
        <ol className="m-0 p-0 list-none flex flex-col gap-1.5" data-testid="ps-sections">
          {cfg.sections.map((s, i) => (
            <li key={i} className="flex flex-col gap-1" data-testid={`ps-section-${i}`}>
              <div
                className="grid grid-cols-[auto_1fr_auto_1fr_auto] items-center gap-1.5"
                onBlur={release}
                onKeyDown={(e) => {
                  if (e.key === "Enter") release();
                }}
              >
                <span className="text-ink-muted" title={t("phase.smooth.f0Tip")}>{t("phase.smooth.f0")}</span>
                <NumberField
                  value={s.f0}
                  min={PS_LIMITS.f0Min}
                  max={PS_LIMITS.f0Max}
                  step={1}
                  format={(v) => String(+v.toFixed(1))}
                  onChange={(v) => editSection(i, { f0: v })}
                  disabled={disabled}
                  aria-label={t("phase.smooth.f0Aria", { n: i + 1 })}
                  data-testid={`ps-f0-${i}`}
                />
                <span className="text-ink-muted">{t("phase.smooth.q")}</span>
                <NumberField
                  value={s.q}
                  min={PS_LIMITS.qMin}
                  max={PS_LIMITS.qMax}
                  step={0.05}
                  format={(v) => String(+v.toFixed(2))}
                  onChange={(v) => editSection(i, { q: v })}
                  disabled={disabled}
                  aria-label={t("phase.smooth.qAria", { n: i + 1 })}
                  data-testid={`ps-q-${i}`}
                />
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost"
                  onClick={() => removeSection(i)}
                  disabled={disabled}
                  aria-label={t("phase.smooth.remove", { n: i + 1 })}
                  data-testid={`ps-remove-${i}`}
                >
                  <Trash2 size={12} aria-hidden="true" />
                </button>
              </div>
              {ev?.sectionNoValley[i] && (
                <ul className="m-0 p-0 list-none text-[11px]">
                  <WarnLine text={t(PS_WARN_KEYS.center_no_valley)} testId={`ps-warn-section-${i}`} />
                </ul>
              )}
            </li>
          ))}
        </ol>
      )}
      <ReasonButton
        className="aq-btn self-start"
        onClick={addSection}
        reason={disabled ? t("why.sweepRunning") : cfg.sections.length >= PS_LIMITS.maxSections ? t("why.maxSections") : null}
        data-testid="ps-add"
      >
        <Plus size={12} aria-hidden="true" />
        <span>{t("phase.smooth.add")}</span>
      </ReasonButton>

      {ev && ev.warnings.length > 0 && (
        <ul className="m-0 p-0 list-none flex flex-col gap-1 text-[11px]" role="status" data-testid="ps-warnings">
          {ev.warnings.map((w) => (
            <WarnLine key={w} text={t(PS_WARN_KEYS[w])} testId={`ps-warn-${w}`} />
          ))}
        </ul>
      )}

      {res && (
        <div className="flex flex-col gap-1" data-testid="ps-valleys">
          <p className="m-0 text-ink font-medium">{t("phase.smooth.valleys.title")}</p>
          {valleys.length === 0 ? (
            <p className="m-0 text-ink-muted">{t("phase.smooth.valleys.none")}</p>
          ) : (
            <ul className="m-0 p-0 list-none flex flex-col gap-0.5 font-mono tabular-nums text-[11px]">
              {valleys.map((v, i) => (
                <li key={i} data-testid={`ps-valley-${i}`}>
                  {t("phase.smooth.valley.row", {
                    f: fmtHz(v.centerHz, lang),
                    ms: fmtNum(v.depthMs, 2, lang),
                    oct: fmtNum(v.widthOct, 2, lang),
                  })}
                </li>
              ))}
            </ul>
          )}
          <p className="m-0 text-[11px] text-ink-muted">{t("phase.smooth.valleys.note")}</p>
        </div>
      )}
    </div>
  );
}

/** A Fázissimítás súgósorai (a Közös fázis súgója mellé, ha a motor ismeri a blokkot). */
export function phaseSmoothHelpLines(t: T): string[] {
  return [
    t("phase.smooth.help.onlyDelay"),
    // M3c: a sáv alji emelkedés a módszer velejárója, nem túllógás
    t("phase.smooth.help.bottomRise"),
    t("phase.smooth.help.loo"),
    t("phase.smooth.help.helper"),
    // A simítás sávja (30–300 Hz) és a közös fázis elemzése (20 Hz-től) eltér; ez a mondat mondja ki
    t("phase.smooth.help.band"),
    t("phase.smooth.help.release"),
    // S10-M3b: a sávozás magyarázata, csak ha a kiemelés be van kapcsolva
    ...(PHASE_SMOOTH_HIGHLIGHT ? [t("phase.smooth.help.hatch")] : []),
  ];
}
