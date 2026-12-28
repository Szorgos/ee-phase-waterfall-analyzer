import { useEffect, useMemo, type KeyboardEvent } from "react";
import {
  AlertTriangle,
  ArrowLeft,
  ArrowRight,
  Check,
  CheckCircle2,
  Loader2,
  Mic,
  Play,
  RefreshCw,
  RotateCcw,
  Square,
  Volume2,
} from "lucide-react";
import type { ChartWheelZoom } from "@/components/chart/MeasureChart";
import { ReasonButton } from "@/components/ReasonButton";
import { roomMeasureErrorText } from "@/components/dialogs/RoomCorrectionDialog";
import {
  SUB_ALIGN_DEFAULT_MAX_HZ,
  SUB_ALIGN_MAX_MAX_HZ,
  SUB_ALIGN_MIN_MAX_HZ,
  SUB_ALIGN_SLOPES,
  SUB_ALIGN_STEP_HZ,
  polarityVerdict,
  proposalReasonKey,
  proposalTitleKey,
  subAlignErrorKey,
} from "@/dsp/subAlign";
import { sliderReset } from "@/components/sliderReset";
import type { LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSubAlignStore, type HighPassedMainsAnswer, type SubAlignErrorInfo, type SubAlignStep } from "@/store/subAlignStore";
import { useSystemStore } from "@/store/systemStore";
import { DEFAULT_ROOM_LEVEL_DB, useToolsStore } from "@/store/toolsStore";
import { isRemoteInput } from "@/utils/remoteMic";
import { sendEngineMessage } from "@/ws/session";
import { useMeasureStore } from "@/views/measure/measureStore";
import { fmtDb } from "@/views/measure/roomFormat";
import { SubAlignChart } from "@/views/measure/SubAlignChart";
import { SubAlignKnobs } from "@/views/measure/SubAlignKnobs";
import type { T } from "@/views/measure/useMeasureModel";

const STEP_LIST: ReadonlyArray<{ id: SubAlignStep; key: string }> = [
  { id: 1, key: "subalign.step.1" },
  { id: 2, key: "subalign.step.2" },
  { id: 3, key: "subalign.step.3" },
  { id: 4, key: "subalign.step.4" },
  { id: 5, key: "subalign.step.5" },
];

function formatSubAlignError(err: SubAlignErrorInfo, lang: LangCode, t: T): string {
  const key = subAlignErrorKey(err.code, err.stepId);
  if (key) {
    return t(key, {
      midDrop: err.midDropDb !== undefined ? fmtDb(err.midDropDb, lang) : "–",
      bassDiff: err.deepBassDiffDb !== undefined ? fmtDb(Math.abs(err.deepBassDiffDb), lang) : "–",
      mainsSnr: err.mainsSnrDb !== undefined ? fmtDb(err.mainsSnrDb, lang) : "–",
      subSnr: err.subSnrDb !== undefined ? fmtDb(err.subSnrDb, lang) : "–",
    });
  }
  return roomMeasureErrorText(lang, err.code, err.message);
}

/**
 * A 2.1 mélynyomó-illesztés (A út, kísérleti) ötlépéses képernyője.
 * Elfogadott tervrajz: `_eszkozok/melynyomo-rajz-2026-12-26/melynyomo-rajz.png`.
 *
 * A program semmit nem állít át a hangláncon és a mélynyomón. A félbehagyott folyamat a munkameneten belül
 * megmarad; ablakváltáskor vagy a fül elhagyásakor a futó mérés / szintpróba szabályosan megszakad.
 */
export function SubAlignPage({ t, wheelZoom = "plain" }: { t: T; wheelZoom?: ChartWheelZoom }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const sa = useSubAlignStore();
  const room = useToolsStore((s) => s.room);
  const selectRoomMic = useToolsStore((s) => s.selectRoomMic);
  const setRoomLevelDb = useToolsStore((s) => s.setRoomLevelDb);
  const startLevelCheck = useToolsStore((s) => s.startLevelCheck);
  const stopLevelCheck = useToolsStore((s) => s.stopLevelCheck);

  // Mikrofonlista lekérése megnyitáskor, ha üres és kapcsolódva vagyunk
  useEffect(() => {
    if (connected && room.inputs.length === 0) {
      sendEngineMessage({ type: "list_audio_devices" });
    }
  }, [connected, room.inputs.length]);

  // Ablakváltáskor (rejtett lap) vagy a képernyő elhagyásakor a futó mérés / szintpróba szabályosan megszakad
  useEffect(() => {
    const onHidden = () => {
      if (document.hidden) {
        useSubAlignStore.getState().abortActiveMeasurement(true);
      }
    };
    const onPageHide = () => {
      useSubAlignStore.getState().abortActiveMeasurement(false);
    };
    document.addEventListener("visibilitychange", onHidden);
    window.addEventListener("pagehide", onPageHide);
    return () => {
      document.removeEventListener("visibilitychange", onHidden);
      window.removeEventListener("pagehide", onPageHide);
      useSubAlignStore.getState().abortActiveMeasurement(true);
    };
  }, []);

  // Ha az 5. lépésen mindkét együtt mért felvétel kész és még nincs polaritás-eredmény, kérjük el a motortól
  useEffect(() => {
    if (
      sa.step === 5 &&
      sa.together0 !== null &&
      sa.together180 !== null &&
      sa.polarityStatus === "idle" &&
      sa.measuringRole === null
    ) {
      sa.requestPolarity();
    }
  }, [sa.step, sa.together0, sa.together180, sa.polarityStatus, sa.measuringRole, sa]);

  const selectedProposal = useMemo(() => {
    if (!sa.analysisResult || sa.analysisResult.proposals.length === 0) return null;
    return (
      sa.analysisResult.proposals.find((p) => p.id === sa.selectedProposalId) ??
      sa.analysisResult.proposals[0] ??
      null
    );
  }, [sa.analysisResult, sa.selectedProposalId]);

  const stepDone: Record<SubAlignStep, boolean> = {
    1: sa.hasSubwoofer && sa.levelChecked,
    2: sa.mains !== null,
    3: sa.sub !== null,
    4: sa.analysisResult !== null,
    5: sa.polarityResult !== null,
  };

  const canVisitStep = (id: SubAlignStep): boolean => {
    if (sa.measuringRole !== null) return false;
    if (id === 1) return true;
    if (!sa.hasSubwoofer) return false;
    if (id === 2) return sa.levelChecked || sa.mains !== null;
    if (id === 3) return sa.mains !== null;
    if (id === 4) return sa.mains !== null && sa.sub !== null;
    if (id === 5) return sa.mains !== null && sa.sub !== null && sa.analysisResult !== null;
    return false;
  };

  const goToStep = (id: SubAlignStep) => {
    if (!canVisitStep(id)) return;
    sa.setStep(id);
    if (id === 4 && sa.analysisStatus === "idle" && sa.mains && sa.sub) {
      sa.requestAnalysis();
    }
  };

  const onStepKeyDown = (e: KeyboardEvent<HTMLOListElement>) => {
    const idx = STEP_LIST.findIndex((s) => s.id === sa.step);
    let next = -1;
    if (e.key === "ArrowRight") next = Math.min(STEP_LIST.length - 1, idx + 1);
    else if (e.key === "ArrowLeft") next = Math.max(0, idx - 1);
    else if (e.key === "Home") next = 0;
    else if (e.key === "End") next = STEP_LIST.length - 1;
    if (next < 0) return;
    const target = STEP_LIST[next]!.id;
    if (!canVisitStep(target)) return;
    e.preventDefault();
    goToStep(target);
    e.currentTarget.querySelectorAll<HTMLButtonElement>("button")[next]?.focus();
  };

  const goToRoomCorrection = () => {
    const hasRoomResult = useToolsStore.getState().room.result !== null;
    useMeasureStore.getState().setPage("result");
    if (!hasRoomResult) {
      useToolsStore.getState().setRoomVerifyMode(false);
      useToolsStore.getState().setRoomStep(1);
      useSystemStore.getState().openModal("roomCorrection");
    }
  };

  const hasMic = room.inputs.length > 0;
  const selectedInput = room.inputs.find((d) => d.id === room.selectedMicId) ?? null;
  const phoneMic = selectedInput ? isRemoteInput(selectedInput) : room.selectedMicId.startsWith("remote:");
  const busy = sa.measuringRole !== null || room.sweepRunning;
  const peakDb = room.micPeakDb;
  const peakClamped = peakDb !== null ? Math.max(-60, Math.min(0, peakDb)) : -60;
  const peakPct = Math.max(0, Math.min(100, ((peakClamped + 60) / 60) * 100));

  return (
    <div className="aq-sub-page" data-testid="subalign-page" data-step={sa.step}>
      {/* Felső lépéssáv (a rajz szerint) */}
      <header className="aq-sub-top" data-testid="subalign-header">
        <div className="aq-sub-top-title">
          <h2 className="aq-sub-title">{t("subalign.title")}</h2>
          <span className="aq-sub-exp-badge" data-testid="subalign-experimental">
            {t("subalign.experimental")}
          </span>
        </div>

        <ol
          className="aq-sub-steps"
          aria-label={t("subalign.stepsLabel")}
          onKeyDown={onStepKeyDown}
          data-testid="subalign-steps"
        >
          {STEP_LIST.map((st) => {
            const active = sa.step === st.id;
            const done = stepDone[st.id] && !active;
            const allowed = canVisitStep(st.id);
            return (
              <li key={st.id}>
                <ReasonButton
                  className="aq-sub-step-pill"
                  data-active={active || undefined}
                  data-done={done || undefined}
                  aria-current={active ? "step" : undefined}
                  reason={!allowed ? (busy ? t("why.sweep") : t("why.finishPrevStep")) : null}
                  onClick={() => goToStep(st.id)}
                  data-testid={`subalign-step-${st.id}`}
                >
                  {done && <Check size={12} className="aq-sub-step-check" aria-hidden="true" />}
                  <span>{t(st.key)}</span>
                </ReasonButton>
              </li>
            );
          })}
        </ol>
      </header>

      {!connected && (
        <div className="aq-sub-banner aq-sub-banner-warn" role="alert" data-testid="subalign-offline">
          <AlertTriangle size={15} className="shrink-0" aria-hidden="true" />
          <span>{t("room.an.offline")}</span>
        </div>
      )}

      {/* ---------------- 1. LÉPÉS: ELŐKÉSZÍTÉS ---------------- */}
      {sa.step === 1 && (
        <div className="aq-sub-grid-2" data-testid="subalign-panel-1">
          <section className="aq-card aq-sub-card">
            <h3 className="aq-sub-card-h">{t("subalign.s1.systemTitle")}</h3>

            <div className="aq-sub-field">
              <span className="aq-sub-label">{t("subalign.s1.hasSubQ")}</span>
              <div className="aq-seg" role="group" aria-label={t("subalign.s1.hasSubQ")}>
                <button
                  type="button"
                  aria-pressed={sa.hasSubwoofer}
                  onClick={() => sa.setHasSubwoofer(true)}
                  data-testid="subalign-has-sub-yes"
                >
                  {t("subalign.yes")}
                </button>
                <button
                  type="button"
                  aria-pressed={!sa.hasSubwoofer}
                  onClick={() => sa.setHasSubwoofer(false)}
                  data-testid="subalign-has-sub-no"
                >
                  {t("subalign.no")}
                </button>
              </div>
            </div>

            {!sa.hasSubwoofer ? (
              <div className="aq-sub-notice" role="status" data-testid="subalign-no-sub-info">
                <p className="m-0">{t("subalign.s1.noSubInfo")}</p>
                <button type="button" className="aq-btn aq-sub-btn-mt" onClick={goToRoomCorrection}>
                  {t("subalign.goToRoom")}
                </button>
              </div>
            ) : (
              <>
                <div className="aq-sub-field">
                  <span className="aq-sub-label">{t("subalign.s1.highPassQ")}</span>
                  <div className="aq-sub-radio-stack" role="radiogroup" aria-label={t("subalign.s1.highPassQ")}>
                    {(
                      [
                        { v: "yes", k: "subalign.s1.highPassYes" },
                        { v: "no_has_out", k: "subalign.s1.highPassNoHasOut" },
                        { v: "no_none", k: "subalign.s1.highPassNoNone" },
                      ] as const satisfies ReadonlyArray<{ v: HighPassedMainsAnswer; k: string }>
                    ).map((opt) => (
                      <button
                        key={opt.v}
                        type="button"
                        role="radio"
                        aria-checked={sa.highPassedMains === opt.v}
                        className="aq-sub-choice"
                        data-on={sa.highPassedMains === opt.v || undefined}
                        onClick={() => sa.setHighPassedMains(opt.v)}
                        data-testid={`subalign-hp-${opt.v}`}
                      >
                        <span className="aq-sub-radio-dot" aria-hidden="true" />
                        <span>{t(opt.k)}</span>
                      </button>
                    ))}
                  </div>
                  {sa.highPassedMains === "no_has_out" && (
                    <p className="aq-sub-hint aq-sub-hint-accent" role="status" data-testid="subalign-hp-suggest">
                      {t("subalign.s1.highPassSuggest")}
                    </p>
                  )}
                  {sa.highPassedMains !== "yes" && (
                    <p className="aq-sub-hint" data-testid="subalign-no-protect-note">
                      {t("subalign.noProtectNote")}
                    </p>
                  )}
                </div>

                <div className="aq-sub-field">
                  <span className="aq-sub-label">{t("subalign.s1.slopeQ")}</span>
                  <div className="aq-seg" role="group" aria-label={t("subalign.s1.slopeQ")}>
                    <button
                      type="button"
                      aria-pressed={!sa.hasSlopeSwitch}
                      onClick={() => sa.setHasSlopeSwitch(false)}
                      data-testid="subalign-slope-switch-no"
                    >
                      {t("subalign.s1.slopeNone")}
                    </button>
                    <button
                      type="button"
                      aria-pressed={sa.hasSlopeSwitch}
                      onClick={() => sa.setHasSlopeSwitch(true)}
                      data-testid="subalign-slope-switch-yes"
                    >
                      {t("subalign.s1.slopeHas")}
                    </button>
                  </div>

                  {sa.hasSlopeSwitch && (
                    <div className="aq-sub-slope-box" data-testid="subalign-slope-options">
                      <span className="aq-sub-sublabel">{t("subalign.s1.slopeAvailable")}</span>
                      <div className="aq-sub-check-row">
                        {SUB_ALIGN_SLOPES.map((sl) => {
                          const on = sa.availableSlopes.includes(sl);
                          return (
                            <label key={sl} className="aq-sub-check-pill" data-on={on || undefined}>
                              <input
                                type="checkbox"
                                checked={on}
                                onChange={() => sa.toggleAvailableSlope(sl)}
                                data-testid={`subalign-slope-opt-${sl}`}
                              />
                              <span>{t("subalign.knob.slopeVal", { n: sl })}</span>
                            </label>
                          );
                        })}
                      </div>
                      <label className="aq-sub-inline-field">
                        <span className="aq-sub-sublabel">{t("subalign.s1.slopeCurrent")}</span>
                        <select
                          className="aq-select"
                          value={sa.currentSlope}
                          onChange={(e) => sa.setCurrentSlope(Number(e.target.value) as 12 | 24 | 48)}
                          data-testid="subalign-slope-current"
                        >
                          {sa.availableSlopes.map((sl) => (
                            <option key={sl} value={sl}>
                              {t("subalign.knob.slopeVal", { n: sl })}
                            </option>
                          ))}
                        </select>
                      </label>
                    </div>
                  )}
                </div>

                <div className="aq-sub-field">
                  <span className="aq-sub-label">{t("subalign.maxHz.title")}</span>
                  <div className="aq-sub-slider-row">
                    <span className="aq-sub-muted">{t("subalign.maxHz.atMost")}</span>
                    <input
                      type="range"
                      className="aq-range aq-sub-range"
                      min={SUB_ALIGN_MIN_MAX_HZ}
                      max={SUB_ALIGN_MAX_MAX_HZ}
                      step={SUB_ALIGN_STEP_HZ}
                      value={sa.maxHz}
                      aria-label={t("subalign.maxHz.title")}
                      onChange={(e) => sa.setMaxHz(Number(e.target.value))}
                      {...sliderReset(t, `${SUB_ALIGN_DEFAULT_MAX_HZ} Hz`, () => sa.setMaxHz(SUB_ALIGN_DEFAULT_MAX_HZ))}
                      data-testid="subalign-s1-maxhz"
                    />
                    <span className="aq-sub-num-box" data-testid="subalign-s1-maxhz-val">
                      {sa.maxHz} Hz
                    </span>
                  </div>
                  <p className="aq-sub-hint">{t("subalign.maxHz.hint")}</p>
                </div>
              </>
            )}
          </section>

          {sa.hasSubwoofer && (
            <section className="aq-card aq-sub-card">
              <h3 className="aq-sub-card-h">{t("subalign.s1.micTitle")}</h3>
              <p className="aq-sub-hint">{t("subalign.s1.micPlace")}</p>

              {sa.levelCheckNotice && (
                <div className="aq-sub-banner aq-sub-banner-warn" role="alert" data-testid="subalign-level-notice">
                  <AlertTriangle size={15} className="shrink-0" aria-hidden="true" />
                  <span>{t("subalign.err.levelCheckRequired")}</span>
                </div>
              )}

              <div className="aq-sub-field">
                <div className="aq-sub-mic-row">
                  <select
                    className="aq-select aq-sub-mic-select"
                    aria-label={t("subalign.s1.micLabel")}
                    value={room.selectedMicId}
                    disabled={!connected || room.levelCheckRunning}
                    onChange={(e) => selectRoomMic(e.target.value)}
                    data-testid="subalign-mic-select"
                  >
                    {room.inputs.length === 0 ? (
                      <option value="">{t("subalign.s1.noMic")}</option>
                    ) : (
                      room.inputs.map((d) => (
                        <option key={d.id} value={d.id}>
                          {d.name}
                        </option>
                      ))
                    )}
                  </select>
                  <ReasonButton
                    className="aq-btn"
                    reason={!connected ? t("mcal.err.not_sent") : room.levelCheckRunning ? t("why.sweepRunning") : null}
                    onClick={() => sendEngineMessage({ type: "list_audio_devices" })}
                    title={t("rw.micRefresh")}
                    aria-label={t("rw.micRefresh")}
                    data-testid="subalign-mic-refresh"
                  >
                    <RefreshCw size={13} aria-hidden="true" />
                  </ReasonButton>
                </div>

                {!hasMic && connected && (
                  <div className="aq-sub-banner aq-sub-banner-warn" role="alert" data-testid="subalign-no-mic">
                    <AlertTriangle size={15} className="shrink-0" aria-hidden="true" />
                    <span>{t("subalign.s1.noMicWarn")}</span>
                  </div>
                )}

                {phoneMic && (
                  <div className="aq-sub-banner aq-sub-banner-warn" role="status" data-testid="subalign-phone-mic">
                    <AlertTriangle size={15} className="shrink-0" aria-hidden="true" />
                    <span>{t("subalign.s1.phoneMicWarn")}</span>
                  </div>
                )}
              </div>

              <div className="aq-sub-field">
                <span className="aq-sub-label">{t("subalign.s1.levelTitle")}</span>
                <div className="aq-sub-slider-row">
                  <Volume2 size={14} className="text-ink-muted shrink-0" aria-hidden="true" />
                  <input
                    type="range"
                    className="aq-range aq-sub-range"
                    min={-40}
                    max={-6}
                    step={1}
                    value={room.levelDb}
                    disabled={room.levelCheckRunning}
                    aria-label={t("subalign.s1.levelTitle")}
                    onChange={(e) => setRoomLevelDb(Number(e.target.value))}
                    {...sliderReset(t, `${DEFAULT_ROOM_LEVEL_DB} dBFS`, () => setRoomLevelDb(DEFAULT_ROOM_LEVEL_DB))}
                    data-testid="subalign-level-range"
                  />
                  <span className="aq-sub-num-box" data-testid="subalign-level-val">
                    {room.levelDb} dBFS
                  </span>
                </div>

                <div className="aq-sub-meter-wrap" aria-label={t("subalign.s1.meterLabel")}>
                  <div className="aq-sub-meter-bar">
                    <div
                      className="aq-sub-meter-fill"
                      style={{ transform: `scaleX(${peakPct / 100})` }}
                    />
                  </div>
                  <span className="aq-sub-meter-db tabular-nums" data-testid="subalign-meter-db">
                    {peakDb !== null && peakDb > -89 ? `${fmtDb(peakDb, lang)} dBFS` : "–"}
                  </span>
                </div>

                <div className="aq-sub-btn-row">
                  {room.levelCheckRunning ? (
                    <button
                      type="button"
                      className="aq-btn"
                      onClick={() => stopLevelCheck()}
                      data-testid="subalign-level-stop"
                    >
                      <Square size={13} aria-hidden="true" />
                      <span>{t("subalign.s1.levelStop")}</span>
                    </button>
                  ) : (
                    <ReasonButton
                      className="aq-btn"
                      reason={!connected ? t("mcal.err.not_sent") : !hasMic ? t("why.needMic") : null}
                      onClick={() => startLevelCheck()}
                      data-testid="subalign-level-start"
                    >
                      <Play size={13} aria-hidden="true" />
                      <span>{t("subalign.s1.levelStart")}</span>
                    </ReasonButton>
                  )}
                  {sa.levelChecked && (
                    <span className="aq-sub-ok-inline" role="status" data-testid="subalign-level-ok">
                      <CheckCircle2 size={14} aria-hidden="true" />
                      <span>{t("subalign.s1.levelOk")}</span>
                    </span>
                  )}
                </div>

                {room.micAgcWarning && (
                  <p className="aq-sub-hint aq-sub-hint-warn" role="status">
                    {t("rw.agcWarning")}
                  </p>
                )}
              </div>

              <p className="aq-sub-hint" data-testid="subalign-no-change-note">
                {t("subalign.noChangeNote")}
              </p>

              <div className="aq-sub-foot-actions">
                <ReasonButton
                  className="aq-btn aq-btn-primary aq-sub-primary-btn"
                  reason={!connected ? t("mcal.err.not_sent") : !hasMic ? t("why.needMic") : !sa.levelChecked ? t("why.finishPrevStep") : null}
                  onClick={() => {
                    if (room.levelCheckRunning) stopLevelCheck();
                    sa.setStep(2);
                  }}
                  data-testid="subalign-s1-next"
                >
                  <span>{t("subalign.s1.next")}</span>
                  <ArrowRight size={14} aria-hidden="true" />
                </ReasonButton>
              </div>
            </section>
          )}
        </div>
      )}

      {/* ---------------- 2. LÉPÉS: HANGFALAK ---------------- */}
      {sa.step === 2 && (
        <section className="aq-card aq-sub-card aq-sub-narrow" data-testid="subalign-panel-2">
          <h3 className="aq-sub-card-h">{t("subalign.s2.title")}</h3>
          <p className="aq-sub-lead" data-testid="subalign-s2-instruction">
            {t("subalign.s2.instruction")}
          </p>
          <p className="aq-sub-hint">{t("subalign.s2.micStay")}</p>

          <MeasureRunBlock
            running={sa.measuringRole === "mains"}
            disabled={!connected || busy}
            progress={sa.measureProgress}
            aborted={sa.measureAborted}
            error={sa.measureError}
            lang={lang}
            startLabel={t(sa.mains ? "subalign.s2.remeasure" : "subalign.s2.measure")}
            onStart={() => sa.startRoleMeasurement("mains")}
            onAbort={() => sa.abortActiveMeasurement(true)}
            t={t}
            testPrefix="subalign-s2"
          />

          {sa.mains && (
            <div className="aq-sub-result-box" role="status" data-testid="subalign-s2-result">
              <div className="aq-sub-ok-inline">
                <CheckCircle2 size={15} aria-hidden="true" />
                <strong>{t("subalign.s2.done")}</strong>
              </div>
              <p className="m-0 aq-sub-result-line" data-testid="subalign-s2-cutoff">
                {sa.mains.speakerLowCutoffHz !== null
                  ? t("subalign.s2.cutoff", { hz: Math.round(sa.mains.speakerLowCutoffHz) })
                  : t("subalign.s2.cutoffUnknown")}
              </p>
              <p className="aq-sub-hint tabular-nums">
                {t("subalign.snrLine", { snr: fmtDb(sa.mains.snrDb, lang) })}
              </p>
            </div>
          )}

          <div className="aq-sub-foot-actions">
            <button
              type="button"
              className="aq-btn"
              disabled={busy}
              onClick={() => sa.setStep(1)}
              data-testid="subalign-s2-back"
            >
              <ArrowLeft size={14} aria-hidden="true" />
              <span>{t("subalign.back")}</span>
            </button>
            <ReasonButton
              className="aq-btn aq-btn-primary aq-sub-primary-btn"
              reason={busy ? t("why.sweepRunning") : !sa.mains ? t("why.finishPrevStep") : null}
              onClick={() => sa.setStep(3)}
              data-testid="subalign-s2-next"
            >
              <span>{t("subalign.s2.next")}</span>
              <ArrowRight size={14} aria-hidden="true" />
            </ReasonButton>
          </div>
        </section>
      )}

      {/* ---------------- 3. LÉPÉS: MÉLYNYOMÓ ---------------- */}
      {sa.step === 3 && (
        <section className="aq-card aq-sub-card aq-sub-narrow" data-testid="subalign-panel-3">
          <h3 className="aq-sub-card-h">{t("subalign.s3.title")}</h3>
          <p className="aq-sub-lead" data-testid="subalign-s3-instruction">
            {t("subalign.s3.instruction")}
          </p>
          <p className="aq-sub-hint">{t("subalign.s3.isolationNote")}</p>

          <MeasureRunBlock
            running={sa.measuringRole === "sub"}
            disabled={!connected || busy}
            progress={sa.measureProgress}
            aborted={sa.measureAborted}
            error={sa.measureError}
            lang={lang}
            startLabel={t(sa.sub ? "subalign.s3.remeasure" : "subalign.s3.measure")}
            onStart={() => sa.startRoleMeasurement("sub")}
            onAbort={() => sa.abortActiveMeasurement(true)}
            onBackToMains={
              sa.measureError?.code === "sub_still_playing" ? () => sa.setStep(2) : undefined
            }
            t={t}
            testPrefix="subalign-s3"
          />

          {sa.sub && (
            <div className="aq-sub-result-box" role="status" data-testid="subalign-s3-result">
              <div className="aq-sub-ok-inline">
                <CheckCircle2 size={15} aria-hidden="true" />
                <strong>{t("subalign.s3.done")}</strong>
              </div>
              <p className="aq-sub-hint tabular-nums">
                {t("subalign.snrLine", { snr: fmtDb(sa.sub.snrDb, lang) })}
              </p>
            </div>
          )}

          <div className="aq-sub-foot-actions">
            <button
              type="button"
              className="aq-btn"
              disabled={busy}
              onClick={() => sa.setStep(2)}
              data-testid="subalign-s3-back"
            >
              <ArrowLeft size={14} aria-hidden="true" />
              <span>{t("subalign.back")}</span>
            </button>
            <ReasonButton
              className="aq-btn aq-btn-primary aq-sub-primary-btn"
              reason={busy ? t("why.sweepRunning") : !sa.sub ? t("why.finishPrevStep") : null}
              onClick={() => {
                sa.setStep(4);
                sa.requestAnalysis();
              }}
              data-testid="subalign-s3-next"
            >
              <span>{t("subalign.s3.next")}</span>
              <ArrowRight size={14} aria-hidden="true" />
            </ReasonButton>
          </div>
        </section>
      )}

      {/* ---------------- 4. LÉPÉS: JAVASLAT (a rajz szerint) ---------------- */}
      {sa.step === 4 && (
        <div className="aq-sub-s4-grid" data-testid="subalign-panel-4">
          {/* Bal oszlop: grafikon + „Mit látsz?” */}
          <div className="aq-sub-s4-left">
            <section className="aq-card aq-sub-card aq-sub-chart-card">
              {sa.analysisStatus === "running" && !sa.analysisResult ? (
                <div className="aq-sub-loading" role="status" data-testid="subalign-analysis-loading">
                  <Loader2 size={18} className="animate-spin" aria-hidden="true" />
                  <span>{t("subalign.s4.calculating")}</span>
                </div>
              ) : sa.analysisStatus === "error" && !sa.analysisResult ? (
                <div className="aq-sub-error-block" role="alert" data-testid="subalign-analysis-error">
                  <AlertTriangle size={16} className="shrink-0" aria-hidden="true" />
                  <span>
                    {formatSubAlignError(
                      { code: sa.analysisError || "ANALYSIS_FAILED", stepId: "analysis_sub_align" },
                      lang,
                      t
                    )}
                  </span>
                  <button
                    type="button"
                    className="aq-btn"
                    onClick={() => sa.requestAnalysis()}
                    data-testid="subalign-analysis-retry"
                  >
                    <RotateCcw size={13} aria-hidden="true" />
                    <span>{t("chart.retry")}</span>
                  </button>
                </div>
              ) : sa.analysisResult ? (
                <SubAlignChart
                  result={sa.analysisResult}
                  proposal={selectedProposal}
                  mode="proposal"
                  wheelZoom={wheelZoom}
                  t={t}
                />
              ) : null}
            </section>

            <section className="aq-card aq-sub-card aq-sub-explain-card" data-testid="subalign-explain">
              <p className="m-0">
                <strong>{t("subalign.s4.whatYouSee")}</strong>{" "}
                <span className="aq-sub-muted">
                  {sa.analysisResult
                    ? t("subalign.s4.whatYouSeeBody", {
                        hz: Math.round(sa.analysisResult.speaker_low_cutoff_hz),
                      })
                    : t("subalign.s4.whatYouSeeEmpty")}
                </span>
              </p>
              {sa.highPassedMains !== "yes" && (
                <p className="aq-sub-hint aq-sub-mt-sm" data-testid="subalign-s4-no-protect">
                  {t("subalign.noProtectNote")}
                </p>
              )}
            </section>
          </div>

          {/* Jobb oszlop: felső határ + javaslatok + gombok */}
          <div className="aq-sub-s4-right">
            <section className="aq-card aq-sub-card">
              <h3 className="aq-sub-card-h">{t("subalign.maxHz.title")}</h3>
              <div className="aq-sub-slider-row">
                <span className="aq-sub-muted">{t("subalign.maxHz.atMost")}</span>
                <input
                  type="range"
                  className="aq-range aq-sub-range"
                  min={SUB_ALIGN_MIN_MAX_HZ}
                  max={SUB_ALIGN_MAX_MAX_HZ}
                  step={SUB_ALIGN_STEP_HZ}
                  value={sa.maxHz}
                  disabled={!connected}
                  aria-label={t("subalign.maxHz.title")}
                  onChange={(e) => sa.setMaxHz(Number(e.target.value))}
                  {...sliderReset(t, `${SUB_ALIGN_DEFAULT_MAX_HZ} Hz`, () => sa.setMaxHz(SUB_ALIGN_DEFAULT_MAX_HZ))}
                  data-testid="subalign-s4-maxhz"
                />
                <span className="aq-sub-num-box" data-testid="subalign-s4-maxhz-val">
                  {sa.maxHz} Hz
                </span>
              </div>
              <p className="aq-sub-hint">{t("subalign.maxHz.hint")}</p>
            </section>

            <section className="aq-card aq-sub-card" data-testid="subalign-proposals-card">
              <div className="aq-sub-card-head-row">
                <h3 className="aq-sub-card-h">{t("subalign.s4.proposalsTitle")}</h3>
                {sa.analysisStatus === "running" && (
                  <Loader2 size={13} className="animate-spin text-ink-muted" aria-hidden="true" />
                )}
              </div>

              {sa.analysisResult?.cutoff_above_limit && (
                <div className="aq-sub-banner aq-sub-banner-warn" role="status" data-testid="subalign-cutoff-above">
                  <AlertTriangle size={14} className="shrink-0" aria-hidden="true" />
                  <span>
                    {t("subalign.s4.cutoffAboveLimit", {
                      spk: Math.round(sa.analysisResult.speaker_low_cutoff_hz),
                      max: Math.round(sa.analysisResult.max_hz),
                    })}
                  </span>
                </div>
              )}

              {sa.analysisResult && (sa.analysisResult.no_better || sa.analysisResult.proposals.length === 0) ? (
                <div className="aq-sub-notice" role="status" data-testid="subalign-no-better">
                  <strong>{t("subalign.s4.noBetterTitle")}</strong>
                  <p className="m-0 mt-1 aq-sub-muted">{t("subalign.s4.noBetterBody")}</p>
                </div>
              ) : sa.analysisResult ? (
                <div
                  className="aq-sub-prop-list"
                  role="radiogroup"
                  aria-label={t("subalign.s4.proposalsTitle")}
                  data-testid="subalign-proposals"
                >
                  {sa.analysisResult.proposals.map((p) => {
                    const on = selectedProposal?.id === p.id;
                    const isRec = p.id === "recommended";
                    return (
                      <button
                        key={p.id}
                        type="button"
                        role="radio"
                        aria-checked={on}
                        className="aq-sub-prop"
                        data-on={on || undefined}
                        onClick={() => sa.selectProposal(p.id)}
                        data-testid={`subalign-prop-${p.id}`}
                      >
                        <span className="aq-sub-radio-dot" aria-hidden="true" />
                        <span className="aq-sub-prop-body">
                          <span className="aq-sub-prop-head">
                            <strong>{t(proposalTitleKey(p.id))}</strong>
                            {isRec && (
                              <span className="aq-sub-pill-badge aq-sub-pill-badge-ok">
                                {Math.round(p.crossover_hz)} Hz
                              </span>
                            )}
                          </span>
                          <span className="aq-sub-prop-desc">
                            {t(proposalReasonKey(p.id), { hz: Math.round(p.crossover_hz) })}
                          </span>
                        </span>
                      </button>
                    );
                  })}
                </div>
              ) : null}
            </section>

            <section className="aq-card aq-sub-card aq-sub-knobs-card">
              <h3 className="aq-sub-card-h">{t("subalign.s4.knobsTitle")}</h3>
              {selectedProposal && sa.analysisResult ? (
                <SubAlignKnobs
                  proposal={selectedProposal}
                  estimatedSubCutoffHz={sa.analysisResult.estimated_sub_cutoff_hz}
                  showSlope={sa.hasSlopeSwitch}
                  currentSlope={sa.currentSlope}
                  lang={lang}
                  t={t}
                />
              ) : (
                <p className="aq-sub-hint">{t("subalign.s4.noKnobAction")}</p>
              )}

              <ReasonButton
                className="aq-btn aq-btn-primary aq-sub-go-btn"
                reason={!sa.analysisResult ? t("why.notReady") : null}
                onClick={() => sa.setStep(5)}
                data-testid="subalign-s4-next"
              >
                {t("subalign.s4.goVerify")}
              </ReasonButton>
              <p className="aq-sub-hint">{t("subalign.s4.manualNote")}</p>
            </section>
          </div>
        </div>
      )}

      {/* ---------------- 5. LÉPÉS: ELLENŐRZÉS ---------------- */}
      {sa.step === 5 && (
        <div className="aq-sub-s4-grid" data-testid="subalign-panel-5">
          <div className="aq-sub-s4-left">
            <section className="aq-card aq-sub-card aq-sub-chart-card">
              {sa.analysisResult && (
                <SubAlignChart
                  result={sa.analysisResult}
                  proposal={selectedProposal}
                  polarity={sa.polarityResult}
                  mode="verify"
                  wheelZoom={wheelZoom}
                  t={t}
                />
              )}
            </section>
          </div>

          <div className="aq-sub-s4-right">
            <section className="aq-card aq-sub-card">
              <h3 className="aq-sub-card-h">{t("subalign.s5.title")}</h3>
              <p className="aq-sub-hint">{t("subalign.s5.intro")}</p>

              <div className="aq-sub-verify-step" data-testid="subalign-s5-m0">
                <div className="aq-sub-verify-head">
                  <strong>{t("subalign.s5.deg0Title")}</strong>
                  {sa.together0 && (
                    <span className="aq-sub-ok-inline">
                      <CheckCircle2 size={14} aria-hidden="true" />
                      <span>{t("subalign.snrLine", { snr: fmtDb(sa.together0.snrDb, lang) })}</span>
                    </span>
                  )}
                </div>
                <p className="aq-sub-hint">{t("subalign.s5.deg0Hint")}</p>
                <div className="aq-sub-btn-row">
                  <button
                    type="button"
                    className="aq-btn"
                    disabled={!connected || busy}
                    onClick={() => sa.startRoleMeasurement("together_0")}
                    data-testid="subalign-s5-measure-0"
                  >
                    <Mic size={13} aria-hidden="true" />
                    <span>{t(sa.together0 ? "subalign.s5.remeasure0" : "subalign.s5.measure0")}</span>
                  </button>
                  {sa.measuringRole === "together_0" && (
                    <button
                      type="button"
                      className="aq-btn"
                      onClick={() => sa.abortActiveMeasurement(true)}
                      data-testid="subalign-s5-abort-0"
                    >
                      <Square size={13} aria-hidden="true" />
                      <span>{t("subalign.abort")}</span>
                    </button>
                  )}
                </div>
              </div>

              <div className="aq-sub-verify-step" data-testid="subalign-s5-m180">
                <div className="aq-sub-verify-head">
                  <strong>{t("subalign.s5.deg180Title")}</strong>
                  {sa.together180 && (
                    <span className="aq-sub-ok-inline">
                      <CheckCircle2 size={14} aria-hidden="true" />
                      <span>{t("subalign.snrLine", { snr: fmtDb(sa.together180.snrDb, lang) })}</span>
                    </span>
                  )}
                </div>
                <p className="aq-sub-hint">{t("subalign.s5.deg180Hint")}</p>
                <div className="aq-sub-btn-row">
                  <ReasonButton
                    className="aq-btn"
                    reason={!connected ? t("mcal.err.not_sent") : busy ? t("why.sweepRunning") : !sa.together0 ? t("why.finishPrevStep") : null}
                    onClick={() => sa.startRoleMeasurement("together_180")}
                    data-testid="subalign-s5-measure-180"
                  >
                    <Mic size={13} aria-hidden="true" />
                    <span>{t(sa.together180 ? "subalign.s5.remeasure180" : "subalign.s5.measure180")}</span>
                  </ReasonButton>
                  {sa.measuringRole === "together_180" && (
                    <button
                      type="button"
                      className="aq-btn"
                      onClick={() => sa.abortActiveMeasurement(true)}
                      data-testid="subalign-s5-abort-180"
                    >
                      <Square size={13} aria-hidden="true" />
                      <span>{t("subalign.abort")}</span>
                    </button>
                  )}
                </div>
              </div>

              {sa.measuringRole && (sa.measuringRole === "together_0" || sa.measuringRole === "together_180") && (
                <div className="aq-sub-progress-wrap" role="status" data-testid="subalign-s5-progress">
                  <div className="aq-sub-progress-bar">
                    <div
                      className="aq-sub-progress-fill"
                      style={{ transform: `scaleX(${Math.max(0.05, sa.measureProgress)})` }}
                    />
                  </div>
                  <span className="aq-sub-hint tabular-nums">{Math.round(sa.measureProgress * 100)}%</span>
                </div>
              )}

              {sa.measureAborted && (
                <div className="aq-sub-banner aq-sub-banner-warn" role="status" data-testid="subalign-s5-aborted">
                  <AlertTriangle size={14} className="shrink-0" aria-hidden="true" />
                  <span>{t("subalign.aborted")}</span>
                </div>
              )}

              {sa.measureError && (
                <div className="aq-sub-banner aq-sub-banner-danger" role="alert" data-testid="subalign-s5-error">
                  <AlertTriangle size={14} className="shrink-0" aria-hidden="true" />
                  <span>{formatSubAlignError(sa.measureError, lang, t)}</span>
                </div>
              )}
            </section>

            {/* Polaritás-döntés és zárás */}
            <section className="aq-card aq-sub-card" data-testid="subalign-s5-verdict-card">
              <h3 className="aq-sub-card-h">{t("subalign.s5.verdictTitle")}</h3>

              {sa.polarityStatus === "running" && (
                <div className="aq-sub-ok-inline" role="status" data-testid="subalign-s5-pol-loading">
                  <Loader2 size={14} className="animate-spin" aria-hidden="true" />
                  <span>{t("subalign.s5.comparing")}</span>
                </div>
              )}

              {sa.polarityStatus === "error" && (
                <div className="aq-sub-error-block" role="alert" data-testid="subalign-s5-pol-error">
                  <AlertTriangle size={14} className="shrink-0" aria-hidden="true" />
                  <span>
                    {formatSubAlignError(
                      { code: sa.polarityError || "ANALYSIS_FAILED", stepId: "analysis_sub_align_polarity" },
                      lang,
                      t
                    )}
                  </span>
                  <button type="button" className="aq-btn" onClick={() => sa.requestPolarity()}>
                    <RotateCcw size={13} aria-hidden="true" />
                    <span>{t("chart.retry")}</span>
                  </button>
                </div>
              )}

              {sa.polarityResult ? (
                (() => {
                  const v = polarityVerdict(sa.polarityResult);
                  return (
                    <div
                      className={`aq-sub-verdict aq-sub-verdict-${v.kind}`}
                      role="status"
                      data-verdict={v.kind}
                      data-testid="subalign-s5-verdict"
                    >
                      <strong className="aq-sub-verdict-head">
                        {v.kind === "ok"
                          ? t("subalign.s5.verdictOkTitle")
                          : v.kind === "switch180"
                            ? t("subalign.s5.verdict180Title")
                            : t("subalign.s5.verdictUndecidedTitle")}
                      </strong>
                      <p className="m-0 mt-1">
                        {v.kind === "ok"
                          ? t("subalign.s5.verdictOkBody", { db: fmtDb(v.diffAbsDb, lang) })
                          : v.kind === "switch180"
                            ? t("subalign.s5.verdict180Body", { db: fmtDb(v.diffAbsDb, lang) })
                            : t("subalign.s5.verdictUndecidedBody", { db: fmtDb(v.diffAbsDb, lang) })}
                      </p>
                      <p className="aq-sub-hint aq-sub-mt-sm tabular-nums">
                        {t("subalign.s5.polarityNumbers", {
                          d0: fmtDb(sa.polarityResult.mean_0_db, lang),
                          d180: fmtDb(sa.polarityResult.mean_180_db, lang),
                        })}
                      </p>
                    </div>
                  );
                })()
              ) : (
                sa.polarityStatus === "idle" && (
                  <p className="aq-sub-hint">{t("subalign.s5.waitBoth")}</p>
                )
              )}

              <div className="aq-sub-foot-actions">
                <button
                  type="button"
                  className="aq-btn"
                  disabled={busy}
                  onClick={() => sa.setStep(4)}
                  data-testid="subalign-s5-back"
                >
                  <ArrowLeft size={14} aria-hidden="true" />
                  <span>{t("subalign.back")}</span>
                </button>
                <button
                  type="button"
                  className="aq-btn aq-btn-primary aq-sub-primary-btn"
                  disabled={busy}
                  onClick={goToRoomCorrection}
                  data-testid="subalign-go-room"
                >
                  <span>{t("subalign.goToRoom")}</span>
                  <ArrowRight size={14} aria-hidden="true" />
                </button>
              </div>
            </section>
          </div>
        </div>
      )}
    </div>
  );
}

/** Közös mérésindító, haladásjelző és hiba-blokk a 2. és 3. lépéshez. */
function MeasureRunBlock({
  running,
  disabled,
  progress,
  aborted,
  error,
  lang,
  startLabel,
  onStart,
  onAbort,
  onBackToMains,
  t,
  testPrefix,
}: {
  running: boolean;
  disabled: boolean;
  progress: number;
  aborted: boolean;
  error: SubAlignErrorInfo | null;
  lang: LangCode;
  startLabel: string;
  onStart: () => void;
  onAbort: () => void;
  onBackToMains?: () => void;
  t: T;
  testPrefix: string;
}) {
  return (
    <div className="aq-sub-run-block">
      <div className="aq-sub-btn-row">
        {running ? (
          <button
            type="button"
            className="aq-btn"
            onClick={onAbort}
            data-testid={`${testPrefix}-abort`}
          >
            <Square size={13} aria-hidden="true" />
            <span>{t("subalign.abort")}</span>
          </button>
        ) : (
          <button
            type="button"
            className="aq-btn aq-btn-primary"
            disabled={disabled}
            onClick={onStart}
            data-testid={`${testPrefix}-start`}
          >
            <Mic size={13} aria-hidden="true" />
            <span>{startLabel}</span>
          </button>
        )}
      </div>

      {running && (
        <div className="aq-sub-progress-wrap" role="status" data-testid={`${testPrefix}-progress`}>
          <div className="aq-sub-progress-bar">
            <div
              className="aq-sub-progress-fill"
              style={{ transform: `scaleX(${Math.max(0.05, progress)})` }}
            />
          </div>
          <span className="aq-sub-hint tabular-nums">{Math.round(progress * 100)}%</span>
        </div>
      )}

      {aborted && (
        <div className="aq-sub-banner aq-sub-banner-warn" role="status" data-testid={`${testPrefix}-aborted`}>
          <AlertTriangle size={14} className="shrink-0" aria-hidden="true" />
          <span>{t("subalign.aborted")}</span>
        </div>
      )}

      {error && (
        <div className="aq-sub-banner aq-sub-banner-danger" role="alert" data-testid={`${testPrefix}-error`}>
          <AlertTriangle size={14} className="shrink-0 mt-[1px]" aria-hidden="true" />
          <div className="flex flex-col gap-1.5">
            <span>{formatSubAlignError(error, lang, t)}</span>
            {onBackToMains && (
              <div>
                <button
                  type="button"
                  className="aq-btn aq-sub-btn-sm"
                  onClick={onBackToMains}
                  data-testid={`${testPrefix}-back-mains`}
                >
                  {t("subalign.s3.backToMains")}
                </button>
              </div>
            )}
          </div>
        </div>
      )}
    </div>
  );
}
