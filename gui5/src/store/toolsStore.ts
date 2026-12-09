import { create } from "zustand";
import {
  BURN_IN_MODULES,
  BURN_IN_SAVED_KEY,
  BURN_IN_WORKLET_SOURCE,
} from "@/dsp/burnInEngine";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { SharedMicCalResult } from "@/utils/sharedScripts";
import { deviceProfileKeys } from "@/utils/sinkUtils";
import type {
  SinkInfo,
  AudioDevicesMessage,
  AudioInputDeviceInfo,
  AutoProfileConfig,
  AutoProfileConfigMessage,
  AutoProfileSwitchedMessage,
  DspModuleId,
  EqBandPayload,
  IrStoredMessage,
  MeasurementErrorMessage,
  MeasurementPointSummary,
  MeasurementPointsUpdatedMessage,
  MeasurementProgressMessage,
  MeasurementResultMessage,
  MicLevelMessage,
  ServerMessage,
} from "@/ws/protocol";
import { setNativeKeepAwake } from "@/ws/nativeBridge";
import { sendEngineMessage } from "@/ws/session";

const STORAGE_AUTO_PROFILE = "aq_auto_profile_cfg";
const STORAGE_MIC_CAL_PREFIX = "aq_mic_cal_";

export interface StoredMicCalibration {
  fileName: string;
  parsed: SharedMicCalResult;
}

export type RoomTargetModel = "room_balanced" | "room_warm" | "flat";
export type RoomSmoothing = "var" | 1 | 3 | 6 | 12;
export type RoomChannel = "both" | "left" | "right";
export type RoomEqMode = "split" | "common";

export interface RoomPreApplySnapshot {
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  preamp: number;
  eqOn: boolean;
}

export interface RoomCorrectionState {
  step: 1 | 2 | 3 | 4 | 5;
  devicesAvailable: boolean;
  inputs: AudioInputDeviceInfo[];
  selectedMicId: string;
  channel: RoomChannel;
  cal: StoredMicCalibration | null;
  calError: string | null;

  // 2. lépés: Szintellenőrzés (F-064)
  levelDb: number; // -40..-6 dBFS, alap -20
  levelCheckRunning: boolean;
  micPeakDb: number | null;
  micHoldDb: number | null;
  micAgcWarning: boolean;

  // 3. lépés: Mérés (F-065)
  sweepRunning: boolean;
  sweepProgress: number; // 0..1
  sweepStepId: string;
  appendNextPoint: boolean;
  pointCount: number;
  points: MeasurementPointSummary[];
  measureError: string | null;

  // 4. lépés: Eredmény & finomhangolás (F-066)
  result: MeasurementResultMessage | null;
  eqMode: RoomEqMode;
  target: RoomTargetModel;
  bassDb: number;
  trebleDb: number;
  kneeHz: number;
  smoothing: RoomSmoothing;
  headroomDb: number; // -12..-1, alap -4

  // 5. lépés: Alkalmazás (F-067)
  applied: boolean;
  appliedPreampDb: number | null;
  abOriginal: boolean;
  preApplySnapshot: RoomPreApplySnapshot | null;
}

export interface BurnInState {
  running: boolean;
  stopping: boolean;
  durationMin: number;
  elapsedSec: number;
  totalSec: number;
  done: boolean;
  error: string | null;
  savedModules: Partial<Record<DspModuleId, boolean>> | null;
}

/** A motor üzenetéből vagy a helyi tárból: mindig teljes alak (négy kategória, eszközlista csak szöveges értékkel). */
export function normAutoProfileConfig(raw: unknown): AutoProfileConfig {
  const o = raw && typeof raw === "object" ? (raw as Record<string, unknown>) : {};
  const m = o.mappings && typeof o.mappings === "object" ? (o.mappings as Record<string, unknown>) : {};
  const devices: Record<string, string> = {};
  if (o.devices && typeof o.devices === "object" && !Array.isArray(o.devices)) {
    for (const [k, v] of Object.entries(o.devices as Record<string, unknown>)) {
      if (k && typeof v === "string" && v) devices[k] = v;
    }
  }
  return {
    enabled: Boolean(o.enabled),
    mappings: {
      headphones: String(m.headphones ?? ""),
      speakers: String(m.speakers ?? ""),
      usb_dac: String(m.usb_dac ?? ""),
      bluetooth: String(m.bluetooth ?? ""),
    },
    devices,
  };
}

function readAutoProfileStorage(): AutoProfileConfig {
  try {
    const raw = localStorage.getItem(STORAGE_AUTO_PROFILE);
    if (raw) return normAutoProfileConfig(JSON.parse(raw));
  } catch {
    // Alapértelmezett
  }
  return normAutoProfileConfig(null);
}

function writeAutoProfileStorage(cfg: AutoProfileConfig): void {
  try {
    localStorage.setItem(STORAGE_AUTO_PROFILE, JSON.stringify(cfg));
  } catch {
    // Figyelmen kívül hagyható
  }
}

function readMicCalStorage(micId: string): StoredMicCalibration | null {
  try {
    const raw = localStorage.getItem(STORAGE_MIC_CAL_PREFIX + (micId || "default"));
    if (!raw) return null;
    const obj = JSON.parse(raw) as StoredMicCalibration;
    if (obj && obj.fileName && obj.parsed?.ok && Array.isArray(obj.parsed.points)) {
      return obj;
    }
  } catch {
    // Figyelmen kívül hagyható
  }
  return null;
}

function writeMicCalStorage(micId: string, cal: StoredMicCalibration | null): void {
  try {
    const key = STORAGE_MIC_CAL_PREFIX + (micId || "default");
    if (!cal) localStorage.removeItem(key);
    else localStorage.setItem(key, JSON.stringify(cal));
  } catch {
    // Figyelmen kívül hagyható
  }
}

// Globális runtime referenciák a Burn-in AudioContexthez és IR feltöltési ígéretekhez
let burnCtx: AudioContext | null = null;
let burnNode: AudioWorkletNode | null = null;
let burnWakeLock: { release?: () => Promise<void> } | null = null;
let burnRecoveredOnce = false;
let recomputeTimer: ReturnType<typeof setTimeout> | null = null;

const pendingIrResolvers = new Map<string, (ok: boolean) => void>();

export function waitForIrStored(id: string, timeoutMs = 20000): Promise<boolean> {
  return new Promise((resolve) => {
    const timer = window.setTimeout(() => {
      pendingIrResolvers.delete(id);
      resolve(false);
    }, timeoutMs);
    pendingIrResolvers.set(id, (ok) => {
      window.clearTimeout(timer);
      resolve(ok);
    });
  });
}

async function releaseBurnAudioResources(): Promise<void> {
  try {
    burnNode?.disconnect();
  } catch {}
  burnNode = null;
  if (burnCtx) {
    try {
      await burnCtx.close();
    } catch {}
    burnCtx = null;
  }
  if (burnWakeLock) {
    try {
      await burnWakeLock.release?.();
    } catch {}
    burnWakeLock = null;
  }
  setNativeKeepAwake(false);
}

const DEFAULT_ROOM: RoomCorrectionState = {
  step: 1,
  devicesAvailable: true,
  inputs: [],
  selectedMicId: "default",
  channel: "both",
  cal: readMicCalStorage("default"),
  calError: null,

  levelDb: -20,
  levelCheckRunning: false,
  micPeakDb: null,
  micHoldDb: null,
  micAgcWarning: false,

  sweepRunning: false,
  sweepProgress: 0,
  sweepStepId: "",
  appendNextPoint: false,
  pointCount: 0,
  points: [],
  measureError: null,

  result: null,
  eqMode: "split",
  target: "room_balanced",
  bassDb: 4.0,
  trebleDb: -3.0,
  kneeHz: 160,
  smoothing: "var",
  headroomDb: -4.0,

  applied: false,
  appliedPreampDb: null,
  abOriginal: false,
  preApplySnapshot: null,
};

export interface ToolsState {
  // Automatikus profilváltó (F-069)
  autoProfile: AutoProfileConfig;

  // Szobakorrekció (F-063 – F-067)
  room: RoomCorrectionState;

  // Burn-in (F-068)
  burnIn: BurnInState;

  // Bejövő üzenetek feldolgozása
  ingestServerMessage: (msg: ServerMessage) => void;

  // Automatikus profilváltó akciók
  saveAutoProfileConfig: (cfg: AutoProfileConfig) => void;
  syncAutoProfileToEngine: () => void;
  /** „Ehhez az eszközhöz”: a profil a ténylegesen szóló kimenethez (üres profil: a hozzárendelés törlése). */
  assignProfileToDevice: (sink: SinkInfo, profile: string) => void;

  // Szobakorrekció akciók
  setRoomStep: (step: 1 | 2 | 3 | 4 | 5) => void;
  selectRoomMic: (micId: string) => void;
  setRoomChannel: (ch: RoomChannel) => void;
  setRoomCal: (cal: StoredMicCalibration | null, error?: string | null) => void;
  setRoomLevelDb: (db: number) => void;
  startLevelCheck: () => void;
  stopLevelCheck: () => void;
  startMeasurement: () => void;
  stopMeasurement: () => void;
  prepareNextPoint: () => void;
  deleteMeasurementPoint: (pointId: number) => void;
  clearMeasurementPoints: () => void;
  setRoomEqMode: (mode: RoomEqMode) => void;
  setRoomTargetPreset: (target: RoomTargetModel) => void;
  updateRoomTune: (
    patch: Partial<Pick<RoomCorrectionState, "bassDb" | "trebleDb" | "kneeHz" | "smoothing" | "headroomDb">>,
    recompute?: boolean
  ) => void;
  loadSavedMeasurement: (data: MeasurementResultMessage, eqMode?: RoomEqMode) => void;
  applyRoomCorrection: (preampDb: number) => void;
  toggleRoomAbCompare: () => void;
  undoRoomCorrection: () => void;

  // Burn-in akciók
  setBurnInDuration: (min: number) => void;
  startBurnIn: () => Promise<void>;
  stopBurnIn: () => void;
  finishBurnIn: (completed: boolean) => void;
  recoverInterruptedBurnIn: () => void;
}

function sendMeasurementRecompute(r: RoomCorrectionState): void {
  sendEngineMessage({
    type: "measurement_recompute",
    target: r.target,
    target_bass_db: r.bassDb,
    target_treble_db: r.trebleDb,
    target_knee_hz: r.kneeHz,
    smoothing: r.smoothing,
  });
}

function restoreBurnModules(saved: Partial<Record<DspModuleId, boolean>>): void {
  const dsp = useDspStore.getState();
  for (const mod of BURN_IN_MODULES) {
    if (saved[mod] === true) {
      dsp.setModuleEnabled(mod, true);
    }
  }
  try {
    localStorage.removeItem(BURN_IN_SAVED_KEY);
  } catch {
    // Figyelmen kívül hagyható
  }
}

export const useToolsStore = create<ToolsState>((set, get) => ({
  autoProfile: readAutoProfileStorage(),
  room: DEFAULT_ROOM,
  burnIn: {
    running: false,
    stopping: false,
    durationMin: 10,
    elapsedSec: 0,
    totalSec: 600,
    done: false,
    error: null,
    savedModules: null,
  },

  ingestServerMessage: (msg) => {
    if (msg.type === "state") {
      // Első állapot-érkezéskor ellenőrizzük, megszakadt-e korábbi burn-in futás (F-068)
      if (!burnRecoveredOnce) {
        burnRecoveredOnce = true;
        get().recoverInterruptedBurnIn();
      }
      return;
    }

    if (msg.type === "ir_stored") {
      const m = msg as IrStoredMessage;
      const fn = pendingIrResolvers.get(m.id);
      if (fn) {
        pendingIrResolvers.delete(m.id);
        fn(Boolean(m.ok));
      }
      return;
    }

    if (msg.type === "auto_profile_config") {
      const next = normAutoProfileConfig(msg as AutoProfileConfigMessage);
      writeAutoProfileStorage(next);
      set({ autoProfile: next });
      return;
    }

    if (msg.type === "auto_profile_switched") {
      const m = msg as AutoProfileSwitchedMessage;
      if (m.profile) {
        // Az új motor maga tölti be a profilt, és előtte "sync" állapotot küld: ott már ez az aktív profil, így nincs
        // második betöltés. A régi (nem betöltő) motornál a felület tölti be.
        if (useDspStore.getState().presetsDoc.active !== m.profile) {
          useDspStore.getState().selectPreset(m.profile);
        }
        const lang = useAppStore.getState().lang;
        useSystemStore
          .getState()
          .showToast(`${translate(lang, "profile.autoSwitch")}: ${m.profile}`, "info");
      }
      return;
    }

    if (msg.type === "audio_devices") {
      const m = msg as AudioDevicesMessage;
      const inputs = Array.isArray(m.inputs) ? m.inputs : [];
      set((prev) => ({
        room: {
          ...prev.room,
          devicesAvailable: m.available !== false,
          inputs,
        },
      }));
      return;
    }

    if (msg.type === "level_check_started") {
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: true,
          micAgcWarning: false,
          measureError: null,
        },
      }));
      return;
    }

    if (msg.type === "mic_level") {
      const m = msg as MicLevelMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          micPeakDb: typeof m.peak_db === "number" ? m.peak_db : prev.room.micPeakDb,
          micHoldDb: typeof m.hold_db === "number" ? m.hold_db : m.peak_db,
          micAgcWarning: prev.room.micAgcWarning || Boolean(m.agc_warning),
        },
      }));
      return;
    }

    if (msg.type === "mic_level_done") {
      set((prev) => ({
        room: { ...prev.room, levelCheckRunning: false },
      }));
      return;
    }

    if (msg.type === "measurement_started") {
      set((prev) => ({
        room: {
          ...prev.room,
          sweepRunning: true,
          sweepProgress: 0,
          sweepStepId: "sweep_playback",
          measureError: null,
        },
      }));
      return;
    }

    if (msg.type === "measurement_progress") {
      const m = msg as MeasurementProgressMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          sweepRunning: true,
          sweepProgress: Math.max(0, Math.min(1, Number(m.progress) || 0)),
          sweepStepId: m.step_id || prev.room.sweepStepId,
        },
      }));
      return;
    }

    if (msg.type === "measurement_result") {
      const m = msg as MeasurementResultMessage;
      set((prev) => {
        const calFile = prev.room.cal?.fileName ?? m.cal_file ?? null;
        const enriched: MeasurementResultMessage = { ...m, cal_file: calFile };
        const hasSplit =
          m.channel === "both" &&
          Array.isArray(m.bands_left) &&
          Array.isArray(m.bands_right);
        return {
          room: {
            ...prev.room,
            sweepRunning: false,
            sweepProgress: 1,
            appendNextPoint: false,
            measureError: null,
            pointCount: m.point_count ?? m.points?.length ?? 1,
            points: Array.isArray(m.points) ? m.points : [],
            result: enriched,
            eqMode: hasSplit ? prev.room.eqMode : "common",
            step: m.recomputed ? prev.room.step : 4,
          },
        };
      });
      return;
    }

    if (msg.type === "measurement_points_updated") {
      const m = msg as MeasurementPointsUpdatedMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          pointCount: m.point_count ?? 0,
          points: Array.isArray(m.points) ? m.points : [],
          result: (m.point_count ?? 0) === 0 ? null : prev.room.result,
        },
      }));
      return;
    }

    if (msg.type === "measurement_stopped") {
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: false,
          sweepRunning: false,
        },
      }));
      return;
    }

    if (msg.type === "measurement_error") {
      const m = msg as MeasurementErrorMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: false,
          sweepRunning: false,
          measureError: m.error || m.message || "ERROR",
        },
      }));
      return;
    }

    if (msg.type === "measurement_applied") {
      set((prev) => ({
        room: { ...prev.room, applied: true, abOriginal: false },
      }));
    }
  },

  saveAutoProfileConfig: (cfg) => {
    writeAutoProfileStorage(cfg);
    set({ autoProfile: cfg });
    sendEngineMessage({ type: "set_auto_profile_config", config: cfg });
  },

  syncAutoProfileToEngine: () => {
    const cfg = get().autoProfile;
    sendEngineMessage({ type: "set_auto_profile_config", config: cfg });
  },

  assignProfileToDevice: (sink, profile) => {
    const cfg = get().autoProfile;
    const devices = { ...cfg.devices };
    for (const k of deviceProfileKeys(sink, useAppStore.getState().enginePlatform ?? "")) {
      if (profile) devices[k] = profile;
      else delete devices[k];
    }
    // A hozzárendelés értelme az automatikus betöltés: hozzárendeléskor a váltó bekapcsol
    get().saveAutoProfileConfig({ ...cfg, enabled: profile ? true : cfg.enabled, devices });
  },

  setRoomStep: (step) => {
    const cur = get().room;
    if (cur.levelCheckRunning && step !== 2) {
      sendEngineMessage({ type: "stop_level_check" });
    }
    set((prev) => ({
      room: {
        ...prev.room,
        step,
        levelCheckRunning: step === 2 ? prev.room.levelCheckRunning : false,
      },
    }));
  },

  // F-063: Mikrofonváltáskor a kalibrációs fájl NEM veszhet el!
  selectRoomMic: (micId) => {
    const id = micId || "default";
    const prevCal = get().room.cal;
    let nextCal = readMicCalStorage(id);
    if (!nextCal && prevCal) {
      // Megtartjuk az érvényes kalibrációt és mentjük az új mikrofon alá is
      nextCal = prevCal;
      writeMicCalStorage(id, nextCal);
    }
    set((prev) => ({
      room: {
        ...prev.room,
        selectedMicId: id,
        cal: nextCal,
        calError: null,
      },
    }));
  },

  setRoomChannel: (channel) => {
    set((prev) => ({ room: { ...prev.room, channel } }));
  },

  setRoomCal: (cal, error = null) => {
    const micId = get().room.selectedMicId;
    if (error) {
      // Hibás fájlnál a korábbi érvényes kalibráció megmarad!
      set((prev) => ({ room: { ...prev.room, calError: error } }));
      return;
    }
    writeMicCalStorage(micId, cal);
    set((prev) => ({ room: { ...prev.room, cal, calError: null } }));
  },

  setRoomLevelDb: (db) => {
    const clamped = Math.max(-40, Math.min(-6, Math.round(db)));
    set((prev) => ({ room: { ...prev.room, levelDb: clamped } }));
  },

  startLevelCheck: () => {
    const r = get().room;
    sendEngineMessage({
      type: "start_level_check",
      input_device: r.selectedMicId || "default",
      level_db: r.levelDb,
      channel: r.channel,
    });
  },

  stopLevelCheck: () => {
    sendEngineMessage({ type: "stop_level_check" });
    set((prev) => ({ room: { ...prev.room, levelCheckRunning: false } }));
  },

  startMeasurement: () => {
    const r = get().room;
    const msg: Parameters<typeof sendEngineMessage>[0] = {
      type: "start_measurement",
      channel: r.channel,
      level_db: r.levelDb,
      duration: 3.0,
      target: r.target,
      target_bass_db: r.bassDb,
      target_treble_db: r.trebleDb,
      target_knee_hz: r.kneeHz,
      smoothing: r.smoothing,
      append: r.appendNextPoint,
      input_device: r.selectedMicId || "default",
      ...(r.cal?.parsed.points && r.cal.parsed.points.length >= 3
        ? { cal_points: r.cal.parsed.points.map((p) => ({ freq: p.freq, db: p.db })) }
        : {}),
    };
    set((prev) => ({
      room: { ...prev.room, sweepRunning: true, sweepProgress: 0, measureError: null },
    }));
    sendEngineMessage(msg);
  },

  stopMeasurement: () => {
    sendEngineMessage({ type: "stop_measurement" });
    set((prev) => ({
      room: { ...prev.room, sweepRunning: false, levelCheckRunning: false },
    }));
  },

  prepareNextPoint: () => {
    set((prev) => ({
      room: { ...prev.room, appendNextPoint: true, step: 3, measureError: null },
    }));
  },

  deleteMeasurementPoint: (pointId) => {
    const r = get().room;
    sendEngineMessage({
      type: "measurement_delete_point",
      point_id: pointId,
      target: r.target,
      target_bass_db: r.bassDb,
      target_treble_db: r.trebleDb,
      target_knee_hz: r.kneeHz,
      smoothing: r.smoothing,
    });
  },

  clearMeasurementPoints: () => {
    sendEngineMessage({ type: "measurement_clear_points" });
    set((prev) => ({
      room: { ...prev.room, pointCount: 0, points: [], result: null, appendNextPoint: false },
    }));
  },

  setRoomEqMode: (eqMode) => {
    set((prev) => ({ room: { ...prev.room, eqMode } }));
  },

  setRoomTargetPreset: (target) => {
    const defaults: Record<RoomTargetModel, { bassDb: number; trebleDb: number; kneeHz: number }> = {
      room_balanced: { bassDb: 4.0, trebleDb: -3.0, kneeHz: 160 },
      room_warm: { bassDb: 6.0, trebleDb: -3.0, kneeHz: 160 },
      flat: { bassDb: 0.0, trebleDb: 0.0, kneeHz: 160 },
    };
    const d = defaults[target];
    set((prev) => ({
      room: {
        ...prev.room,
        target,
        bassDb: d.bassDb,
        trebleDb: d.trebleDb,
        kneeHz: d.kneeHz,
      },
    }));
    const next = get().room;
    if (next.result) sendMeasurementRecompute(next);
  },

  updateRoomTune: (patch, recompute = true) => {
    set((prev) => ({ room: { ...prev.room, ...patch } }));
    if (recompute && get().room.result) {
      if (recomputeTimer) clearTimeout(recomputeTimer);
      recomputeTimer = setTimeout(() => {
        recomputeTimer = null;
        sendMeasurementRecompute(get().room);
      }, 80);
    }
  },

  loadSavedMeasurement: (data, eqMode) => {
    const hasSplit =
      data.channel === "both" &&
      Array.isArray(data.bands_left) &&
      Array.isArray(data.bands_right);
    set((prev) => ({
      room: {
        ...prev.room,
        result: data,
        channel: data.channel || "both",
        pointCount: data.point_count ?? data.points?.length ?? 1,
        points: Array.isArray(data.points) ? data.points : [],
        eqMode: eqMode ?? (hasSplit ? "split" : "common"),
        step: 4,
        measureError: null,
      },
    }));
  },

  applyRoomCorrection: (preampDb) => {
    const r = get().room;
    const res = r.result;
    if (!res) return;
    const dsp = useDspStore.getState();

    // Visszavonáshoz elmentjük az alkalmazás előtti állapotot (csak első alkalmazáskor)
    const snapshot: RoomPreApplySnapshot = r.preApplySnapshot ?? {
      bands: dsp.bands.map((b) => ({ ...b })),
      bandsR: dsp.bandsR.map((b) => ({ ...b })),
      eqSplit: dsp.eqSplit,
      preamp: dsp.preamp,
      eqOn: dsp.modules.eq,
    };

    const ch = res.channel || r.channel;
    const useSplit =
      ch === "both" &&
      r.eqMode === "split" &&
      Array.isArray(res.bands_left) &&
      Array.isArray(res.bands_right);

    if (useSplit) {
      sendEngineMessage({
        type: "apply_measurement",
        channel: "both",
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        split: true,
        bands: res.bands_left ?? [],
        bands_r: res.bands_right ?? [],
      });
    } else if (ch === "left" || ch === "right") {
      sendEngineMessage({
        type: "apply_measurement",
        channel: ch,
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        bands: res.bands ?? [],
      });
    } else {
      sendEngineMessage({
        type: "apply_measurement",
        channel: "both",
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        split: false,
        bands: res.bands ?? [],
      });
    }

    // Negatív preamp esetén automatikus limiter védelem (gui_integrated_system.html L21124–21126)
    if (preampDb < 0 && !dsp.modules.limiter) {
      dsp.setModuleEnabled("limiter", true);
    }

    set((prev) => ({
      room: {
        ...prev.room,
        applied: true,
        appliedPreampDb: preampDb,
        abOriginal: false,
        preApplySnapshot: snapshot,
      },
    }));
  },

  toggleRoomAbCompare: () => {
    const r = get().room;
    const nextOriginal = !r.abOriginal;
    useDspStore.getState().setModuleCompare("eq", nextOriginal);
    set((prev) => ({ room: { ...prev.room, abOriginal: nextOriginal } }));
  },

  undoRoomCorrection: () => {
    const snap = get().room.preApplySnapshot;
    if (!snap) return;
    sendEngineMessage({
      type: "set_eq",
      bands: snap.bands,
      preamp: snap.preamp,
      split: snap.eqSplit ? 1 : 0,
      ...(snap.eqSplit ? { bandsR: snap.bandsR } : {}),
    });
    sendEngineMessage({ type: "set_preamp", val: snap.preamp });
    useDspStore.getState().setModuleEnabled("eq", snap.eqOn);
    set((prev) => ({
      room: {
        ...prev.room,
        applied: false,
        appliedPreampDb: null,
        abOriginal: false,
        preApplySnapshot: null,
      },
    }));
  },

  // --- Burn-in (F-068) ---
  setBurnInDuration: (min) => {
    set((prev) => ({
      burnIn: { ...prev.burnIn, durationMin: min, totalSec: min * 60 },
    }));
  },

  startBurnIn: async () => {
    const cur = get().burnIn;
    if (cur.running) return;
    const lang = useAppStore.getState().lang;

    const AudioCtxCtor =
      typeof window !== "undefined"
        ? (window.AudioContext ||
            (window as unknown as { webkitAudioContext?: typeof AudioContext }).webkitAudioContext)
        : undefined;

    if (!AudioCtxCtor || typeof AudioWorkletNode === "undefined") {
      set((prev) => ({
        burnIn: { ...prev.burnIn, error: translate(lang, "burnin.unsupported") },
      }));
      return;
    }

    // Ha nem a fő zónán állunk, visszaváltunk 0-ra
    const dsp = useDspStore.getState();
    if (dsp.editZone !== 0) {
      dsp.setEditZone(0);
    }

    // 10 DSP-modul állapotának mentése és kikapcsolása (outstage kivételével)
    const saved: Partial<Record<DspModuleId, boolean>> = {};
    for (const mod of BURN_IN_MODULES) {
      saved[mod] = Boolean(dsp.modules[mod]);
    }
    try {
      localStorage.setItem(BURN_IN_SAVED_KEY, JSON.stringify(saved));
    } catch {
      // Figyelmen kívül hagyható
    }
    for (const mod of BURN_IN_MODULES) {
      dsp.setModuleEnabled(mod, false);
    }

    const totalSec = cur.durationMin * 60;
    try {
      const ctx = new AudioCtxCtor();
      burnCtx = ctx;
      const workletUrl =
        "data:application/javascript;charset=utf-8," + encodeURIComponent(BURN_IN_WORKLET_SOURCE);
      await ctx.audioWorklet.addModule(workletUrl);
      const node = new AudioWorkletNode(ctx, "aqulify-burnin", {
        numberOfInputs: 0,
        numberOfOutputs: 1,
        outputChannelCount: [2],
        processorOptions: { durationSec: totalSec, cycleSec: 600, fadeSec: 10 },
      });
      burnNode = node;
      node.port.onmessage = (ev) => {
        const d = ev.data as { type?: string; pos?: number } | null;
        if (!d) return;
        if (d.type === "progress" && typeof d.pos === "number") {
          const sec = Math.floor(d.pos / ctx.sampleRate);
          set((prev) => ({ burnIn: { ...prev.burnIn, elapsedSec: sec } }));
        } else if (d.type === "done") {
          get().finishBurnIn(true);
        }
      };
      node.connect(ctx.destination);
      if (ctx.state === "suspended") {
        await ctx.resume();
      }
      setNativeKeepAwake(true);
      const nav = navigator as Navigator & {
        wakeLock?: { request: (type: "screen") => Promise<{ release?: () => Promise<void> }> };
      };
      nav.wakeLock?.request("screen").then((wl) => {
        burnWakeLock = wl;
      }).catch(() => {});

      set({
        burnIn: {
          running: true,
          stopping: false,
          durationMin: cur.durationMin,
          elapsedSec: 0,
          totalSec,
          done: false,
          error: null,
          savedModules: saved,
        },
      });
    } catch {
      await releaseBurnAudioResources();
      restoreBurnModules(saved);
      set((prev) => ({
        burnIn: {
          ...prev.burnIn,
          running: false,
          stopping: false,
          savedModules: null,
          error: translate(lang, "burnin.unsupported"),
        },
      }));
    }
  },

  stopBurnIn: () => {
    const cur = get().burnIn;
    if (!cur.running || cur.stopping) return;
    set((prev) => ({ burnIn: { ...prev.burnIn, stopping: true } }));
    if (burnNode) {
      burnNode.port.postMessage({ type: "stop" });
    } else {
      get().finishBurnIn(false);
    }
  },

  finishBurnIn: (completed) => {
    const saved = get().burnIn.savedModules;
    void releaseBurnAudioResources();
    if (saved) {
      restoreBurnModules(saved);
    }
    set((prev) => ({
      burnIn: {
        ...prev.burnIn,
        running: false,
        stopping: false,
        done: completed,
        savedModules: null,
      },
    }));
  },

  recoverInterruptedBurnIn: () => {
    if (burnNode || get().burnIn.running) return;
    try {
      const raw = localStorage.getItem(BURN_IN_SAVED_KEY);
      if (!raw) return;
      const saved = JSON.parse(raw) as Partial<Record<DspModuleId, boolean>>;
      restoreBurnModules(saved);
      const lang = useAppStore.getState().lang;
      useSystemStore.getState().showToast(translate(lang, "burnin.restored"), "info", 8000);
    } catch {
      try {
        localStorage.removeItem(BURN_IN_SAVED_KEY);
      } catch {}
    }
  },
}));
