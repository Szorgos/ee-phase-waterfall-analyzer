/**
 * Basszus-összhang (L3) tároló: a kérés, a motor válasza, az alkalmazás és a pontos visszavonás.
 * A motorral csak meglévő üzenetek mennek: `analysis_request` (`kind: "bass_joint"`), `set_eq`, `set_preamp`,
 * `set_eq_mode`, `set_module_eq`. Magától semmit nem állít be; az alkalmazás és a visszavonás gombnyomásra fut.
 */

import { create } from "zustand";
import {
  BASS_JOINT_DEFAULTS,
  BASS_JOINT_TIMEOUT_MS,
  bassJointRequest,
  planBassJointApply,
  planIsEmpty,
  readBassJointUndo,
  writeBassJointUndo,
  type BassJointSettings,
  type BassJointUndo,
  type EqState,
} from "@/dsp/bassJoint";
import { useDspStore } from "@/store/dspStore";
import type { AnalysisBassJointResult, MeasurementErrorMessage, ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export type BassJointStatus = "idle" | "running" | "ok" | "error";

interface BassJointState {
  settings: BassJointSettings;
  status: BassJointStatus;
  /** A futó kérés azonosítója (a válasz ezzel párosul). */
  req: string | null;
  result: AnalysisBassJointResult | null;
  /** A motor hibakódja (vagy „TIMEOUT”, „NOT_SENT”). */
  error: string | null;
  /** A hibás pont (BAD_POINT). */
  errorPointId: number | null;
  undo: BassJointUndo | null;
  setSettings: (patch: Partial<BassJointSettings>) => void;
  request: () => boolean;
  apply: () => boolean;
  revert: () => boolean;
  ingestServerMessage: (msg: ServerMessage) => void;
}

let seq = 0;
let timer: ReturnType<typeof setTimeout> | null = null;

function clearTimer() {
  if (timer) clearTimeout(timer);
  timer = null;
}

/** A mostani EQ-állapot (a motor tükre a felületen). */
export function currentEqState(): EqState {
  const d = useDspStore.getState();
  return {
    bands: d.bands.map((b) => ({ ...b })),
    bandsR: d.bandsR.map((b) => ({ ...b })),
    eqSplit: d.eqSplit,
    preamp: d.preamp,
    eqMode: d.eqMode,
    eqOn: d.modules.eq,
    convOn: d.modules.convolver,
  };
}

/** Az EQ-állapot beírása a motorba (és a felület tükrébe, mert a motor a `set_eq`-et a küldőnek nem küldi vissza). */
function writeEq(s: {
  bandsL: EqState["bands"];
  bandsR: EqState["bands"];
  split: boolean;
  preamp: number;
  eqMode: number;
  eqOn: boolean;
  convOn: boolean;
}) {
  const dsp = useDspStore.getState();
  if (dsp.eqMode !== s.eqMode) dsp.setEqMode(s.eqMode);
  useDspStore.setState({
    bands: s.bandsL.map((b) => ({ ...b })),
    bandsR: s.split ? s.bandsR.map((b) => ({ ...b })) : [],
    eqSplit: s.split,
    preamp: s.preamp,
  });
  sendEngineMessage({
    type: "set_eq",
    bands: s.bandsL,
    preamp: s.preamp,
    split: s.split ? 1 : 0,
    ...(s.split ? { bandsR: s.bandsR } : {}),
  });
  sendEngineMessage({ type: "set_preamp", val: s.preamp });
  // Az EQ és a konvolver kizárja egymást (a bekapcsolás a másikat kikapcsolja): előbb a kikapcsolás, utána a bekapcsolás
  const mods = () => useDspStore.getState().modules;
  if (!s.eqOn && mods().eq) useDspStore.getState().setModuleEnabled("eq", false);
  if (!s.convOn && mods().convolver) useDspStore.getState().setModuleEnabled("convolver", false);
  if (s.eqOn && !mods().eq) useDspStore.getState().setModuleEnabled("eq", true);
  if (s.convOn && !mods().convolver) useDspStore.getState().setModuleEnabled("convolver", true);
}

export const useBassJointStore = create<BassJointState>((set, get) => ({
  settings: { ...BASS_JOINT_DEFAULTS },
  status: "idle",
  req: null,
  result: null,
  error: null,
  errorPointId: null,
  undo: readBassJointUndo(),

  setSettings: (patch) => set((s) => ({ settings: { ...s.settings, ...patch } })),

  request: () => {
    if (get().status === "running") return false;
    const req = `bj${++seq}_${Date.now().toString(36)}`;
    const ok = sendEngineMessage(bassJointRequest(req, get().settings));
    if (!ok) {
      set({ status: "error", error: "NOT_SENT", errorPointId: null, req: null });
      return false;
    }
    clearTimer();
    timer = setTimeout(() => {
      if (get().req === req) set({ status: "error", error: "TIMEOUT", errorPointId: null, req: null });
    }, BASS_JOINT_TIMEOUT_MS);
    set({ status: "running", req, error: null, errorPointId: null });
    return true;
  },

  apply: () => {
    const r = get().result;
    if (!r) return false;
    // A szerkesztett zóna a több kimenet zónáját is jelentheti; a javaslat a fő kimenetre szól
    if (useDspStore.getState().editZone !== 0) return false;
    const before = currentEqState();
    const plan = planBassJointApply(r, before);
    if (!plan || plan.overLimit || planIsEmpty(plan, r)) return false;
    // Ismételt alkalmazásnál a legelső (a Basszus-összhang előtti) állapot marad a visszavonás célja
    const prev = get().undo;
    const undo: BassJointUndo = {
      before: prev ? prev.before : before,
      applied: { bandsL: plan.bandsL, bandsR: plan.bandsR, eqMode: plan.eqMode, preamp: plan.preamp, fHi: plan.fHi },
    };
    writeBassJointUndo(undo);
    writeEq({
      bandsL: plan.bandsL,
      bandsR: plan.bandsR,
      split: true,
      preamp: plan.preamp,
      eqMode: plan.eqMode,
      eqOn: true,
      convOn: false,
    });
    set({ undo });
    return true;
  },

  revert: () => {
    const u = get().undo;
    if (!u) return false;
    if (useDspStore.getState().editZone !== 0) return false;
    const b = u.before;
    writeEq({
      bandsL: b.bands,
      bandsR: b.bandsR,
      split: b.eqSplit,
      preamp: b.preamp,
      eqMode: b.eqMode,
      eqOn: b.eqOn,
      convOn: b.convOn,
    });
    writeBassJointUndo(null);
    set({ undo: null });
    return true;
  },

  ingestServerMessage: (msg) => {
    const req = get().req;
    if (!req) return;
    if (msg.type === "analysis_result" && (msg as { kind?: string }).kind === "bass_joint") {
      const m = msg as AnalysisBassJointResult;
      if (m.req !== req) return;
      clearTimer();
      set({ status: "ok", result: m, error: null, errorPointId: null, req: null });
      return;
    }
    if (msg.type === "measurement_error") {
      const m = msg as MeasurementErrorMessage;
      if (m.req !== req || m.step_id !== "analysis_bass_joint") return;
      clearTimer();
      set({
        status: "error",
        error: m.error || "ERROR",
        errorPointId: m.error === "BAD_POINT" && typeof m.point_id === "number" && m.point_id > 0 ? m.point_id : null,
        req: null,
      });
    }
  },
}));
