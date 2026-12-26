/**
 * 2.1 mélynyomó-illesztés (A út, L3) állapotkezelője.
 *
 * A munkameneten belül megőrzi a félbehagyott folyamatot (lépés, válaszok, mért adatok, javaslatok), ugyanakkor
 * ablakváltáskor vagy kilépéskor a futó mérés / szintpróba szabályosan megszakad (`abortActiveMeasurement`).
 * A hangláncon és a mélynyomón a program semmit nem állít át.
 */

import { create } from "zustand";
import {
  SUB_ALIGN_DEFAULT_MAX_HZ,
  SUB_ALIGN_TIMEOUT_MS,
  buildSubAlignPolarityRequest,
  buildSubAlignRequest,
  clampSubAlignMaxHz,
  hasSubAlignCap,
} from "@/dsp/subAlign";
import { useDspStore } from "@/store/dspStore";
import { calFieldsForMeasurement, roomSweepSec, useToolsStore } from "@/store/toolsStore";
import type {
  AnalysisSubAlignPolarityResult,
  AnalysisSubAlignResult,
  MeasurementErrorMessage,
  MeasurementProgressMessage,
  MicLevelMessage,
  ServerMessage,
  SubAlignMeasuredMessage,
  SubAlignProposal,
  SubAlignRole,
  SubAlignSlope,
} from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export type SubAlignStep = 1 | 2 | 3 | 4 | 5;
export type HighPassedMainsAnswer = "yes" | "no_has_out" | "no_none";
export type AsyncStatus = "idle" | "running" | "ok" | "error";

export interface SubAlignMainsSummary {
  snrDb: number;
  peakDb: number;
  speakerLowCutoffHz: number | null;
  speakerSlopeDbPerOct: number | null;
  speakerSteepRolloff: boolean;
}

export interface SubAlignSubSummary {
  snrDb: number;
  peakDb: number;
  midDropDb: number | null;
  deepBassDiffDb: number | null;
}

export interface SubAlignTogetherSummary {
  snrDb: number;
  peakDb: number;
}

export interface SubAlignErrorInfo {
  code: string;
  stepId?: string;
  message?: string;
  midDropDb?: number;
  deepBassDiffDb?: number;
  mainsSnrDb?: number;
  subSnrDb?: number;
}

export interface SubAlignState {
  step: SubAlignStep;
  /** 1. lépés kérdések */
  hasSubwoofer: boolean;
  highPassedMains: HighPassedMainsAnswer;
  hasSlopeSwitch: boolean;
  availableSlopes: SubAlignSlope[];
  currentSlope: SubAlignSlope;
  maxHz: number;
  /** Szintpróba állapota ebben a munkamenetben */
  levelChecked: boolean;
  /** Ha a motor LEVEL_CHECK_REQUIRED hibával visszaküldte az 1. lépésre */
  levelCheckNotice: boolean;

  /** Futó 2.1 mérés */
  measuringRole: SubAlignRole | null;
  measureProgress: number;
  measureStepId: string | null;
  measureError: SubAlignErrorInfo | null;
  /** Ha a felhasználó vagy ablakváltás megszakította a mérést */
  measureAborted: boolean;

  /** 2. és 3. lépés mért adatai */
  mains: SubAlignMainsSummary | null;
  sub: SubAlignSubSummary | null;

  /** 4. lépés elemzés */
  analysisStatus: AsyncStatus;
  analysisReq: string | null;
  analysisError: string | null;
  analysisResult: AnalysisSubAlignResult | null;
  selectedProposalId: string | null;

  /** 5. lépés ellenőrzés (0° és 180° együtt mért + polaritás-döntés) */
  together0: SubAlignTogetherSummary | null;
  together180: SubAlignTogetherSummary | null;
  polarityStatus: AsyncStatus;
  polarityReq: string | null;
  polarityError: string | null;
  polarityResult: AnalysisSubAlignPolarityResult | null;

  setStep: (step: SubAlignStep) => void;
  setHasSubwoofer: (has: boolean) => void;
  setHighPassedMains: (ans: HighPassedMainsAnswer) => void;
  setHasSlopeSwitch: (has: boolean) => void;
  toggleAvailableSlope: (slope: SubAlignSlope) => void;
  setCurrentSlope: (slope: SubAlignSlope) => void;
  setMaxHz: (hz: number) => void;
  selectProposal: (id: string) => void;

  startRoleMeasurement: (role: SubAlignRole) => boolean;
  abortActiveMeasurement: (markAborted?: boolean) => void;
  requestAnalysis: () => boolean;
  requestPolarity: () => boolean;
  clearMeasureError: () => void;
  resetSession: () => void;

  ingestServerMessage: (msg: ServerMessage) => void;
  onDisconnected: () => void;
}

let reqSeq = 0;
let analysisTimer: ReturnType<typeof setTimeout> | null = null;
let polarityTimer: ReturnType<typeof setTimeout> | null = null;

function clearAnalysisTimer() {
  if (analysisTimer) clearTimeout(analysisTimer);
  analysisTimer = null;
}

function clearPolarityTimer() {
  if (polarityTimer) clearTimeout(polarityTimer);
  polarityTimer = null;
}

const INITIAL_DATA = {
  step: 1 as SubAlignStep,
  hasSubwoofer: true,
  highPassedMains: "no_none" as HighPassedMainsAnswer,
  hasSlopeSwitch: false,
  availableSlopes: [12, 24] as SubAlignSlope[],
  currentSlope: 12 as SubAlignSlope,
  maxHz: SUB_ALIGN_DEFAULT_MAX_HZ,
  levelChecked: false,
  levelCheckNotice: false,
  measuringRole: null as SubAlignRole | null,
  measureProgress: 0,
  measureStepId: null as string | null,
  measureError: null as SubAlignErrorInfo | null,
  measureAborted: false,
  mains: null as SubAlignMainsSummary | null,
  sub: null as SubAlignSubSummary | null,
  analysisStatus: "idle" as AsyncStatus,
  analysisReq: null as string | null,
  analysisError: null as string | null,
  analysisResult: null as AnalysisSubAlignResult | null,
  selectedProposalId: null as string | null,
  together0: null as SubAlignTogetherSummary | null,
  together180: null as SubAlignTogetherSummary | null,
  polarityStatus: "idle" as AsyncStatus,
  polarityReq: null as string | null,
  polarityError: null as string | null,
  polarityResult: null as AnalysisSubAlignPolarityResult | null,
};

/** Az ellenőrzés (5. lépés) üres állapota. */
const NO_VERIFY = {
  together0: null as SubAlignTogetherSummary | null,
  together180: null as SubAlignTogetherSummary | null,
  polarityStatus: "idle" as AsyncStatus,
  polarityReq: null as string | null,
  polarityError: null as string | null,
  polarityResult: null as AnalysisSubAlignPolarityResult | null,
};

/** Ugyanazok a gombállások-e: ha nem, az ellenőrző mérést meg kell ismételni. */
const sameSetting = (a: SubAlignProposal | undefined, b: SubAlignProposal | undefined) =>
  a?.crossover_hz === b?.crossover_hz && a?.sub_gain_delta_db === b?.sub_gain_delta_db && a?.sub_slope_db_per_oct === b?.sub_slope_db_per_oct;

export const useSubAlignStore = create<SubAlignState>((set, get) => ({
  ...INITIAL_DATA,

  setStep: (step) => set({ step, measureError: null, measureAborted: false }),

  setHasSubwoofer: (hasSubwoofer) => set({ hasSubwoofer }),

  setHighPassedMains: (highPassedMains) => set({ highPassedMains }),

  setHasSlopeSwitch: (hasSlopeSwitch) =>
    set((s) => {
      const availableSlopes = s.availableSlopes.length > 0 ? s.availableSlopes : ([12, 24] as SubAlignSlope[]);
      const currentSlope = availableSlopes.includes(s.currentSlope) ? s.currentSlope : availableSlopes[0]!;
      return { hasSlopeSwitch, availableSlopes, currentSlope };
    }),

  toggleAvailableSlope: (slope) =>
    set((s) => {
      const has = s.availableSlopes.includes(slope);
      const next = has ? s.availableSlopes.filter((x) => x !== slope) : ([...s.availableSlopes, slope].sort((a, b) => a - b) as SubAlignSlope[]);
      // Legalább egy meredekség maradjon kiválasztva, ha a kapcsoló be van jelölve
      if (next.length === 0) return s;
      const currentSlope = next.includes(s.currentSlope) ? s.currentSlope : next[0]!;
      return { availableSlopes: next, currentSlope };
    }),

  setCurrentSlope: (currentSlope) => set({ currentSlope }),

  setMaxHz: (hz) => {
    const clamped = clampSubAlignMaxHz(hz);
    const prev = get().maxHz;
    set({ maxHz: clamped });
    // A 4. lépésen a felső határ módosítása azonnal új javaslatot kér a motortól
    if (clamped !== prev && get().step === 4 && get().mains && get().sub) {
      get().requestAnalysis();
    }
  },

  // Más javaslat más gombállás: a korábbi együtt mért felvétel és döntés arra már nem érvényes
  selectProposal: (selectedProposalId) =>
    set((s) => (s.selectedProposalId === selectedProposalId ? s : { selectedProposalId, ...NO_VERIFY })),

  startRoleMeasurement: (role) => {
    if (!hasSubAlignCap(useDspStore.getState().caps)) return false;
    const tools = useToolsStore.getState();
    if (get().measuringRole !== null || tools.room.sweepRunning) return false;
    if (tools.room.levelCheckRunning) {
      tools.stopLevelCheck();
    }
    const r = tools.room;
    const calFields = calFieldsForMeasurement(r);
    const levelDb = Math.max(-60, Math.min(-6, r.levelDb));
    const ok = sendEngineMessage({
      type: "start_measurement",
      channel: role === "mains" ? "both" : "sum",
      level_db: levelDb,
      duration: roomSweepSec(r),
      keep_ir: true,
      target: r.target,
      target_bass_db: r.bassDb,
      target_treble_db: r.trebleDb,
      target_knee_hz: r.kneeHz,
      smoothing: r.smoothing,
      append: false,
      input_device: r.selectedMicId || "default",
      ...calFields,
      sub_role: role,
    });
    if (!ok) {
      set({ measureError: { code: "NOT_SENT" }, measureAborted: false });
      return false;
    }
    set({
      measuringRole: role,
      measureProgress: 0,
      measureStepId: "mic_start",
      measureError: null,
      measureAborted: false,
      levelCheckNotice: false,
    });
    return true;
  },

  abortActiveMeasurement: (markAborted = true) => {
    const s = get();
    const tools = useToolsStore.getState();
    const wasMeasuring = s.measuringRole !== null;
    if (wasMeasuring) {
      sendEngineMessage({ type: "stop_measurement" });
      useToolsStore.setState((prev) => ({ room: { ...prev.room, sweepRunning: false } }));
    }
    if (tools.room.levelCheckRunning) {
      tools.stopLevelCheck();
    }
    if (wasMeasuring) {
      set({
        measuringRole: null,
        measureProgress: 0,
        measureStepId: null,
        measureAborted: markAborted,
      });
    }
  },

  requestAnalysis: () => {
    if (!hasSubAlignCap(useDspStore.getState().caps)) return false;
    const s = get();
    const r = useToolsStore.getState().room;
    const req = `sa${++reqSeq}_${Date.now().toString(36)}`;
    const msg = buildSubAlignRequest(req, {
      maxHz: s.maxHz,
      hasSlopeSwitch: s.hasSlopeSwitch,
      availableSlopes: s.availableSlopes,
      currentSlope: s.currentSlope,
      target: r.target,
      targetBassDb: r.bassDb,
      targetTrebleDb: r.trebleDb,
      targetKneeHz: r.kneeHz,
    });
    const ok = sendEngineMessage(msg);
    if (!ok) {
      set({ analysisStatus: "error", analysisError: "NOT_SENT", analysisReq: null });
      return false;
    }
    clearAnalysisTimer();
    analysisTimer = setTimeout(() => {
      if (get().analysisReq === req) {
        set({ analysisStatus: "error", analysisError: "TIMEOUT", analysisReq: null });
      }
    }, SUB_ALIGN_TIMEOUT_MS);
    set({ analysisStatus: "running", analysisReq: req, analysisError: null });
    return true;
  },

  requestPolarity: () => {
    if (!hasSubAlignCap(useDspStore.getState().caps)) return false;
    const s = get();
    const selectedProp =
      s.analysisResult?.proposals.find((p) => p.id === s.selectedProposalId) ??
      s.analysisResult?.proposals[0] ??
      null;
    const fc = selectedProp?.crossover_hz ?? s.maxHz;
    const req = `sap${++reqSeq}_${Date.now().toString(36)}`;
    const ok = sendEngineMessage(buildSubAlignPolarityRequest(req, fc));
    if (!ok) {
      set({ polarityStatus: "error", polarityError: "NOT_SENT", polarityReq: null });
      return false;
    }
    clearPolarityTimer();
    polarityTimer = setTimeout(() => {
      if (get().polarityReq === req) {
        set({ polarityStatus: "error", polarityError: "TIMEOUT", polarityReq: null });
      }
    }, SUB_ALIGN_TIMEOUT_MS);
    set({ polarityStatus: "running", polarityReq: req, polarityError: null });
    return true;
  },

  clearMeasureError: () => set({ measureError: null, measureAborted: false }),

  resetSession: () => {
    clearAnalysisTimer();
    clearPolarityTimer();
    get().abortActiveMeasurement(false);
    set({ ...INITIAL_DATA });
  },

  onDisconnected: () => {
    clearAnalysisTimer();
    clearPolarityTimer();
    set((s) => ({
      measuringRole: null,
      measureProgress: 0,
      measureStepId: null,
      measureAborted: s.measuringRole !== null ? true : s.measureAborted,
      analysisStatus: s.analysisStatus === "running" ? "error" : s.analysisStatus,
      analysisError: s.analysisStatus === "running" ? "NOT_SENT" : s.analysisError,
      analysisReq: null,
      polarityStatus: s.polarityStatus === "running" ? "error" : s.polarityStatus,
      polarityError: s.polarityStatus === "running" ? "NOT_SENT" : s.polarityError,
      polarityReq: null,
    }));
  },

  ingestServerMessage: (msg: ServerMessage) => {
    // Szintpróba érvényes mikrofonjellel: a motor elfogadja a 2.1 méréseket (-80 < peak_db < -0.5)
    if (msg.type === "mic_level") {
      const m = msg as MicLevelMessage;
      if (typeof m.peak_db === "number" && m.peak_db > -80 && m.peak_db < -0.5) {
        if (!get().levelChecked || get().levelCheckNotice) {
          set({ levelChecked: true, levelCheckNotice: false });
        }
      }
      return;
    }

    if (msg.type === "measurement_progress") {
      if (get().measuringRole !== null) {
        const m = msg as MeasurementProgressMessage;
        set({
          measureProgress: Math.max(0, Math.min(1, Number(m.progress) || 0)),
          measureStepId: m.step_id || get().measureStepId,
        });
      }
      return;
    }

    if (msg.type === "sub_align_measured") {
      const m = msg as SubAlignMeasuredMessage;
      useToolsStore.setState((prev) => ({ room: { ...prev.room, sweepRunning: false } }));
      if (m.role === "mains") {
        set({
          measuringRole: null,
          measureProgress: 1,
          measureStepId: null,
          measureError: null,
          measureAborted: false,
          mains: {
            snrDb: m.snr_db,
            peakDb: m.peak_db,
            speakerLowCutoffHz: typeof m.speaker_low_cutoff_hz === "number" ? m.speaker_low_cutoff_hz : null,
            speakerSlopeDbPerOct: typeof m.speaker_slope_db_per_oct === "number" ? m.speaker_slope_db_per_oct : null,
            speakerSteepRolloff: Boolean(m.speaker_steep_rolloff),
          },
          // A motor új hangfal-mérésnél törli a korábbi szub és együtt felvételeket
          sub: null,
          analysisStatus: "idle",
          analysisResult: null,
          selectedProposalId: null,
          together0: null,
          together180: null,
          polarityStatus: "idle",
          polarityResult: null,
        });
      } else if (m.role === "sub") {
        set({
          measuringRole: null,
          measureProgress: 1,
          measureStepId: null,
          measureError: null,
          measureAborted: false,
          sub: {
            snrDb: m.snr_db,
            peakDb: m.peak_db,
            midDropDb: typeof m.mid_drop_db === "number" ? m.mid_drop_db : null,
            deepBassDiffDb: typeof m.deep_bass_diff_db === "number" ? m.deep_bass_diff_db : null,
          },
          // Az előző felvételből számolt javaslat már nem érvényes
          analysisStatus: "idle",
          analysisResult: null,
          selectedProposalId: null,
          ...NO_VERIFY,
        });
      } else if (m.role === "together_0") {
        set({
          measuringRole: null,
          measureProgress: 1,
          measureStepId: null,
          measureError: null,
          measureAborted: false,
          together0: { snrDb: m.snr_db, peakDb: m.peak_db },
          polarityStatus: "idle",
          polarityResult: null,
        });
      } else if (m.role === "together_180") {
        set({
          measuringRole: null,
          measureProgress: 1,
          measureStepId: null,
          measureError: null,
          measureAborted: false,
          together180: { snrDb: m.snr_db, peakDb: m.peak_db },
          polarityStatus: "idle",
          polarityResult: null,
        });
      }
      return;
    }

    if (msg.type === "analysis_result" && "kind" in msg && msg.kind === "sub_align") {
      const m = msg as AnalysisSubAlignResult;
      const expected = get().analysisReq;
      if (expected && m.req && m.req !== expected) return;
      clearAnalysisTimer();
      const prevSel = get().selectedProposalId;
      const hasPrev = prevSel !== null && m.proposals.some((p) => p.id === prevSel);
      const nextSel = hasPrev ? prevSel : (m.proposals[0]?.id ?? null);
      const before = get().analysisResult?.proposals.find((p) => p.id === prevSel);
      const kept = sameSetting(before, m.proposals.find((p) => p.id === nextSel));
      set({
        analysisStatus: "ok",
        analysisReq: null,
        analysisError: null,
        analysisResult: m,
        selectedProposalId: nextSel,
        ...(kept ? {} : NO_VERIFY),
      });
      return;
    }

    if (msg.type === "analysis_result" && "kind" in msg && msg.kind === "sub_align_polarity") {
      const m = msg as AnalysisSubAlignPolarityResult;
      const expected = get().polarityReq;
      if (expected && m.req && m.req !== expected) return;
      clearPolarityTimer();
      set({
        polarityStatus: "ok",
        polarityReq: null,
        polarityError: null,
        polarityResult: m,
      });
      return;
    }

    if (msg.type === "measurement_error") {
      const m = msg as MeasurementErrorMessage;
      // 1. Elemzési hiba (`sub_align` vagy `sub_align_polarity`)
      if (m.kind === "sub_align" || m.step_id === "analysis_sub_align") {
        const expected = get().analysisReq;
        if (expected && m.req && m.req !== expected) return;
        clearAnalysisTimer();
        set({
          analysisStatus: "error",
          analysisReq: null,
          analysisError: m.error || "ANALYSIS_FAILED",
        });
        return;
      }
      if (m.kind === "sub_align_polarity" || m.step_id === "analysis_sub_align_polarity") {
        const expected = get().polarityReq;
        if (expected && m.req && m.req !== expected) return;
        clearPolarityTimer();
        set({
          polarityStatus: "error",
          polarityReq: null,
          polarityError: m.error || "ANALYSIS_FAILED",
        });
        return;
      }

      // 2. Futó 2.1 mérés vagy némítás-ellenőrzés hibája
      if (get().measuringRole !== null || m.step_id === "sub_align_isolation") {
        const errInfo: SubAlignErrorInfo = {
          code: m.error || "ANALYSIS_FAILED",
          stepId: m.step_id,
          message: m.message,
          midDropDb: typeof m.mid_drop_db === "number" ? m.mid_drop_db : undefined,
          deepBassDiffDb: typeof m.deep_bass_diff_db === "number" ? m.deep_bass_diff_db : undefined,
          mainsSnrDb: typeof m.mains_snr_db === "number" ? m.mains_snr_db : undefined,
          subSnrDb: typeof m.sub_snr_db === "number" ? m.sub_snr_db : undefined,
        };
        // LEVEL_CHECK_REQUIRED: a felület vigyen vissza az 1. lépésre a szintpróbához, magyarázattal
        if (m.error === "LEVEL_CHECK_REQUIRED") {
          set({
            step: 1,
            levelChecked: false,
            levelCheckNotice: true,
            measuringRole: null,
            measureProgress: 0,
            measureStepId: null,
            measureError: errInfo,
            measureAborted: false,
          });
        } else {
          set({
            measuringRole: null,
            measureProgress: 0,
            measureStepId: null,
            measureError: errInfo,
            measureAborted: false,
          });
        }
      }
    }
  },
}));
