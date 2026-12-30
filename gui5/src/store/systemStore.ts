import { create } from "zustand";
import type {
  AudioOptsCaps,
  AudioOptsData,
  AudioOptsMessage,
  EngineStateMessage,
  EngineStatusMessage,
  LoadAdvisorStep,
  RemoteStateMessage,
  RestoreParts,
  ServerMessage,
  StreamerDevice,
  StreamersMessage,
} from "@/ws/protocol";
import {
  EMPTY_RESERVE_HISTORY,
  isLoadAdvisorV2,
  pushReserveSample,
  type ReserveHistory,
} from "@/utils/loadAdvisor";
import { sendEngineMessage } from "@/ws/session";
import { askEngineState } from "@/ws/stateAsks";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { relayErrorText } from "@/utils/engineTexts";
import { heldOutput, heldOutputText } from "@/utils/heldOutput";

export type ActiveModalId =
  | null
  | "errorReport"
  | "whatsNew"
  | "remote"
  | "targetPair"
  | "libraryRoots"
  | "update"
  | "close"
  | "restore"
  | "pairRequest"
  | "support"
  | "importAutoEq"
  | "roomCorrection"
  | "burnIn"
  | "autoProfile"
  | "soundQuality"
  | "loadAdvisorOptions"
  | "help";

export interface ToastAction {
  label: string;
  onClick: () => void;
}

export interface ToastItem {
  id: number;
  text: string;
  kind: "info" | "ok" | "warn" | "error";
  action?: ToastAction;
  tag?: string;
}

const HELD_OUTPUT_TOAST_TAG = "held-output";

export interface PairRequestData {
  requestId: string;
  name: string;
  ip: string;
  client?: string;
  tier?: string;
  receivedAt: number;
}

export interface DiscoveredEngine {
  name: string;
  addrs?: string[];
  host?: string;
  port?: number;
}

export interface StreamersState {
  devices: StreamerDevice[];
  loading: boolean;
  error: "remote" | "failed" | null;
  /** Érkezett már válasz (az üres lista csak ekkor jelent „nem található”-t). */
  searched: boolean;
}

/** Ennyi idő után a válasz nélküli keresés hibának számít (pl. régebbi motor, ami nem ismeri az üzenetet). */
export const STREAMERS_TIMEOUT_MS = 20000;
let streamersTimer: ReturnType<typeof setTimeout> | undefined;

export interface RestoreStateData {
  pending: boolean;
  mode: "ask" | "always" | "never";
  parts: RestoreParts;
  available: RestoreParts;
  admin?: boolean;
}

export interface ErrorReportState {
  mode: "manual" | "previous" | "previewOnly" | "log";
  symptom: string;
  note: string;
  preview: string;
  bytes: number;
  configured: boolean;
  logText: string;
  logLines: number;
  loading: boolean;
  feedback: { ok: boolean; text: string; id?: string } | null;
}

export type CloseActionPref = "ask" | "tray" | "quit";

const STORAGE_CLOSE_ACTION = "aqulify_close_action";

function readClosePref(): CloseActionPref {
  try {
    const v = localStorage.getItem(STORAGE_CLOSE_ACTION);
    if (v === "tray" || v === "quit") return v;
  } catch {}
  return "ask";
}

function writeClosePref(pref: CloseActionPref): void {
  try {
    if (pref === "ask") localStorage.removeItem(STORAGE_CLOSE_ACTION);
    else localStorage.setItem(STORAGE_CLOSE_ACTION, pref);
  } catch {}
}

/**
 * Pontosan a régi 4.0 `aoSend()` (gui_integrated_system.html L14370–14463) szerint
 * állítja össze a `set_audio_opts` teljes, képesség-függő `opts` objektumát.
 */
export function buildAudioOptsPayload(
  opts: AudioOptsData,
  caps: AudioOptsCaps,
  affinitySupported = false
): AudioOptsData {
  const out: AudioOptsData = {
    buffer: Number.isFinite(Number(opts.buffer)) ? Number(opts.buffer) : 0,
    rateMode: opts.rateMode === "follow" || opts.rateMode === "fixed" ? opts.rateMode : "system",
    resampleQuality: Number.isFinite(Number(opts.resampleQuality)) ? Number(opts.resampleQuality) : -1,
    keepAwake: Boolean(opts.keepAwake),
  };

  if (out.rateMode === "fixed") {
    out.fixedRate = Number.isFinite(Number(opts.fixedRate)) ? Number(opts.fixedRate) : 48000;
  }

  if (caps.netRecv === true) {
    out.netRecv = Boolean(opts.netRecv);
    out.netRecvName = String(opts.netRecvName ?? "").trim().slice(0, 50);
  }

  if (caps.upnp === true) {
    out.upnp = Boolean(opts.upnp);
    out.upnpName = String(opts.upnpName ?? "").trim().slice(0, 64);
    out.upnpFixedVolume = Boolean(opts.upnpFixedVolume);
    out.upnpAllow = String(opts.upnpAllow ?? "").trim().slice(0, 512);
  }

  if (caps.player === true) {
    out.replayGain =
      opts.replayGain === "track" || opts.replayGain === "album" ? opts.replayGain : "off";
    const rgp = Number(opts.rgPreamp ?? DEFAULT_AUDIO_OPTS.rgPreamp);
    out.rgPreamp = Number.isFinite(rgp) ? Math.max(-15, Math.min(15, rgp)) : DEFAULT_AUDIO_OPTS.rgPreamp;
    out.rgClip = opts.rgClip !== false;
    out.preload = Boolean(opts.preload);
    if (caps.quietPlayback === true) out.quietPlayback = Boolean(opts.quietPlayback);
    out.loadAdvisor = opts.loadAdvisor !== false;

    out.upsampleRule = Number.isFinite(Number(opts.upsampleRule)) ? Number(opts.upsampleRule) : 0;
    out.upsampleEngine = Number.isFinite(Number(opts.upsampleEngine)) ? Number(opts.upsampleEngine) : 0;
    out.downsampleEngine = Number.isFinite(Number(opts.downsampleEngine))
      ? Number(opts.downsampleEngine)
      : -1;

    if (caps.systemUpsample) {
      out.upsampleSystemAudio = Boolean(opts.upsampleSystemAudio);
    }
    if (Array.isArray(caps.virtualCables)) {
      out.systemCaptureDevice = String(opts.systemCaptureDevice ?? "");
      out.systemCableRate = Number.isFinite(Number(opts.systemCableRate))
        ? Number(opts.systemCableRate)
        : 48000;
    }

    out.upsamplePreset = Number.isFinite(Number(opts.upsamplePreset)) ? Number(opts.upsamplePreset) : 1;
    const pb = Number(opts.upsamplePassbandEnd ?? 0.95);
    out.upsamplePassbandEnd = Number.isFinite(pb) ? Math.max(0.8, Math.min(0.997, pb)) : 0.95;
    const sb = Number(opts.upsampleStopbandBegin ?? 1.0);
    out.upsampleStopbandBegin = Number.isFinite(sb) ? Math.max(1.0, Math.min(1.5, sb)) : 1.0;
    const prec = Number(opts.upsamplePrecision ?? 28);
    out.upsamplePrecision = [20, 24, 28, 32].includes(prec) ? prec : 28;
    const ph = Number(opts.upsamplePhase ?? DEFAULT_AUDIO_OPTS.upsamplePhase);
    out.upsamplePhase = Number.isFinite(ph) ? Math.max(0, Math.min(50, ph)) : DEFAULT_AUDIO_OPTS.upsamplePhase;
    const hr = Number(opts.upsampleHeadroomDb ?? -1);
    out.upsampleHeadroomDb = [0, -1, -3, -6].includes(hr) ? hr : -1;
    out.upsampleTaps = sanitizeUpsampleTaps(opts.upsampleTaps);

    const custom: Record<string, number> = {};
    if (opts.upsampleCustom && typeof opts.upsampleCustom === "object") {
      for (const [k, v] of Object.entries(opts.upsampleCustom)) {
        const src = Number(k);
        const tgt = Number(v);
        if (Number.isFinite(src) && Number.isFinite(tgt) && tgt > 0 && tgt !== src) {
          custom[k] = tgt;
        }
      }
    }
    out.upsampleCustom = custom;

    out.upsampleThreads = Number.isFinite(Number(opts.upsampleThreads))
      ? Number(opts.upsampleThreads)
      : 0;
    out.upsampleMaxRate = Number.isFinite(Number(opts.upsampleMaxRate))
      ? Number(opts.upsampleMaxRate)
      : 0;
    if (affinitySupported || opts.dedicatedCore !== undefined) {
      out.dedicatedCore = Number.isFinite(Number(opts.dedicatedCore))
        ? Number(opts.dedicatedCore)
        : -1;
    }
  }

  if (caps.exclusive === true) {
    out.exclusive = Boolean(opts.exclusive);
    out.exclHwVolume = Boolean(opts.exclHwVolume);
    if (caps.asio === true) {
      out.asio = Boolean(opts.asio);
      out.asioDriver = String(opts.asioDriver ?? "");
    }
    if (caps.dop === true) {
      out.dsdDop = Boolean(opts.dsdDop);
    }
  }

  if (typeof opts.errorReports === "boolean") {
    out.errorReports = opts.errorReports;
  }
  if (typeof opts.errorReportsAsked === "boolean") {
    out.errorReportsAsked = opts.errorReportsAsked;
  }

  return out;
}

export const UPSAMPLE_TAPS_MIN = 100;
export const UPSAMPLE_TAPS_MAX = 30000;

/** Szűrőhossz (taps) ellenőrzése küldés előtt: csak 0 (automatikus) vagy 100–30 000 közötti egész engedett. */
export function sanitizeUpsampleTaps(v: unknown): number {
  const n = Number(v);
  if (!Number.isFinite(n) || !Number.isInteger(n)) return 0;
  if (n === 0) return 0;
  if (n < UPSAMPLE_TAPS_MIN || n > UPSAMPLE_TAPS_MAX) return 0;
  return n;
}

export const UPSAMPLE_PRESETS: Readonly<
  Record<number, { passbandEnd: number; stopbandBegin: number; precision: number; phase: number; taps: number }>
> = {
  0: { passbandEnd: 0.95, stopbandBegin: 1.0, precision: 28, phase: 50, taps: 0 }, // Lineáris
  1: { passbandEnd: 0.95, stopbandBegin: 1.0, precision: 28, phase: 25, taps: 0 }, // Köztes
  2: { passbandEnd: 0.95, stopbandBegin: 1.0, precision: 28, phase: 0, taps: 0 }, // Minimum
  4: { passbandEnd: 0.997, stopbandBegin: 1.0, precision: 32, phase: 50, taps: 0 }, // Referencia
};

let toastSeq = 1;

export interface SystemState {
  // Hangbeállítások (F-073 – F-079)
  audioOpts: AudioOptsData;
  audioCaps: AudioOptsCaps;
  netRecvState: AudioOptsMessage["netRecvState"] | null;
  upnpState: AudioOptsMessage["upnpState"] | null;

  // Motor telemetria / jelút / bannerek (F-005, F-010 – F-017)
  lastStatus: EngineStatusMessage | null;
  dualInstallDismissed: boolean;
  errRepPrevDismissed: boolean;
  laSnoozed: boolean;
  laUndoSnapshot: AudioOptsData | null;
  /** v2 tanácsadó: kérés folyamatban (apply / undo / live_retry); válaszra vagy hibára azonnal törlődik. */
  laPending: boolean;
  /** v2 tanácsadó utolsó hibája (`error: load_advisor` / `remote`). */
  laError: { code: "not_offered" | "busy" | "failed" | "remote"; at: number } | null;
  /** v2 tartalék görgetett ablaka (A6 mediánhoz). */
  laReserveHistory: ReserveHistory;
  remoteUpdateHiddenKey: string | null;

  // Rendszerállapotok (F-070, F-080 – F-085)
  remoteState: RemoteStateMessage | null;
  pairRequest: PairRequestData | null;
  discoveredEngines: DiscoveredEngine[];
  streamers: StreamersState;
  targetPairFeedback: { ok: boolean; error?: string } | null;
  restoreState: RestoreStateData;
  errorReport: ErrorReportState;
  updateResultError: string | null;
  closePref: CloseActionPref;

  // Globális UI elemek
  activeModal: ActiveModalId;
  /** Hányadszor kérdez az ablak a bezárásról: a kérdés minden kérésre újra jelez neki. */
  closeAsks: number;
  /** Megjött-e már motorállapot. A motor a `restore` üzenetet ez előtt küldi, így innentől ismert, lesz-e kérdés. */
  engineStateSeen: boolean;
  toasts: ToastItem[];

  // Bejövő üzenetek feldolgozása
  ingestServerMessage: (msg: ServerMessage) => void;

  // Toast
  showToast: (
    text: string,
    kind?: ToastItem["kind"],
    ms?: number,
    action?: ToastAction,
    tag?: string
  ) => void;
  dismissToast: (id: number) => void;
  dismissToastsByTag: (tag: string) => void;

  // Modálok
  openModal: (id: ActiveModalId) => void;
  askClose: () => void;
  closeModal: () => void;
  openErrorReport: (mode: ErrorReportState["mode"]) => void;

  // Hangbeállítások & bannerek akciói
  updateAudioOpts: (patch: Partial<AudioOptsData>) => void;
  applyUpsamplePreset: (presetId: 0 | 1 | 2 | 4) => void;
  sendErrorReportToggle: (enabled: boolean) => void;
  dismissDualInstall: () => void;
  dismissPrevErrorBanner: () => void;
  laOptimize: () => void;
  laApplyStep: (step: LoadAdvisorStep) => void;
  laUndo: () => void;
  laKeep: () => void;
  laNever: () => void;
  liveUpsampleRetry: () => void;
  clearLaError: () => void;
  hideRemoteUpdate: (key: string) => void;

  // Bezárási & visszaállítási beállítások
  setClosePref: (pref: CloseActionPref) => void;
  sendRestoreChoice: (choice: "restore" | "default", parts: RestoreParts, remember: boolean) => void;
  sendRestoreMode: (mode: "ask" | "always" | "never", parts: RestoreParts) => void;

  // Hibajelentés műveletek
  setErrorReportDraft: (patch: Partial<Pick<ErrorReportState, "symptom" | "note">>) => void;
  requestErrorReportPreview: () => void;
  requestErrorLog: (lines?: number) => void;
  sendErrorReportNow: () => void;
  saveErrorReportNow: () => void;

  // Távirányító & célgépek
  requestRemote: () => void;
  setRemoteEnabled: (enabled: boolean) => void;
  setRemoteBluetooth: (enabled: boolean) => void;
  requestNewRemoteCode: () => void;
  setRemoteDeviceAdmin: (id: string, admin: boolean) => void;
  revokeRemoteDevice: (id: string) => void;
  respondPairRequest: (approve: boolean) => void;
  requestDiscover: () => void;
  searchStreamers: () => void;
  pairTarget: (host: string, port: number, code: string, name?: string) => void;
  forgetTarget: (id: string) => void;
}

const DEFAULT_RESTORE: RestoreStateData = {
  pending: false,
  mode: "ask",
  parts: { chain: true, multi: true, audio: true },
  available: { chain: true, multi: true, audio: true },
};

/** Tünetváltás után ennyi idővel kér új előnézetet a hibajelentő ablak (gyors kattintgatásnál csak egyszer). */
export const ERR_REP_PREVIEW_DEBOUNCE_MS = 300;
let errRepPreviewTimer: ReturnType<typeof setTimeout> | null = null;

/**
 * Késleltetett előnézet-kérés. A végrehajtáskor nézi meg az állapotot: ha az ablak közben bezárult, vagy
 * naplónézetre váltott, nem kér semmit.
 */
function scheduleErrorReportPreview(get: () => SystemState): void {
  if (errRepPreviewTimer !== null) clearTimeout(errRepPreviewTimer);
  errRepPreviewTimer = setTimeout(() => {
    errRepPreviewTimer = null;
    const s = get();
    if (s.activeModal !== "errorReport" || s.errorReport.mode === "log") return;
    s.requestErrorReportPreview();
  }, ERR_REP_PREVIEW_DEBOUNCE_MS);
}

const DEFAULT_ERR_REP: ErrorReportState = {
  mode: "manual",
  symptom: "",
  note: "",
  preview: "",
  bytes: 0,
  configured: true,
  logText: "",
  logLines: 0,
  loading: false,
  feedback: null,
};

// F1: saját set_audio_opts után az audio_opts visszaigazolásakor kérjük le a friss state-et (quality.tier).
let pendingAudioOptsSync = false;

/**
 * T1: a motor minden `set_audio_opts` kérésre a teljes beállításcsomagot küldi vissza, a kérések sorrendjében. Gyors
 * egymás utáni módosításnál egy korábbi kérés válasza a frissebb helyi értéket a régire írná, és a következő módosítás
 * (ami a teljes csomagot küldi) ezt a régit küldené a motornak: a kattintás elveszne. Ezért a saját kérésre várva a
 * módosított mezők a helyi értéket tartják, amíg a rájuk vonatkozó válasz meg nem jött; az már a motor szava.
 */
const AUDIO_OPTS_REPLY_MAX_MS = 5000;
let audioOptsSent = 0;
let audioOptsAnswered = 0;
const audioOptsWaiting = new Map<string, { request: number; at: number }>();

function audioOptsRequestSent(keys: string[]): void {
  audioOptsSent += 1;
  for (const key of keys) audioOptsWaiting.set(key, { request: audioOptsSent, at: Date.now() });
}

/** Egy `audio_opts` válasz mezői, a még megválaszolatlan saját módosítások nélkül. */
function settleAudioOpts(opts: AudioOptsData): AudioOptsData {
  if (audioOptsAnswered < audioOptsSent) audioOptsAnswered += 1;
  const out: Record<string, unknown> = { ...opts };
  for (const [key, w] of audioOptsWaiting) {
    if (w.request <= audioOptsAnswered || Date.now() - w.at > AUDIO_OPTS_REPLY_MAX_MS) audioOptsWaiting.delete(key);
    else delete out[key];
  }
  return out as AudioOptsData;
}

/** Megszakadt kapcsolat vagy elutasított kérés: nem jön több válasz, a következő `audio_opts` egésze érvényes. */
export function forgetAudioOptsRequests(): void {
  audioOptsWaiting.clear();
  audioOptsAnswered = audioOptsSent;
}

/** A hangbeállítások kezdőértékei, amíg a motor a sajátját el nem küldi. */
export const DEFAULT_AUDIO_OPTS = {
  buffer: 0,
  rateMode: "system",
  fixedRate: 48000,
  resampleQuality: -1,
  keepAwake: false,
  replayGain: "off",
  rgPreamp: 0,
  rgClip: true,
  preload: false,
  loadAdvisor: true,
  upsampleRule: 0,
  upsampleEngine: 0,
  downsampleEngine: -1,
  upsamplePreset: 1,
  upsamplePassbandEnd: 0.95,
  upsampleStopbandBegin: 1.0,
  upsamplePrecision: 28,
  upsamplePhase: 25,
  upsampleHeadroomDb: -1,
  upsampleCustom: {},
  upsampleThreads: 0,
  upsampleMaxRate: 0,
  dedicatedCore: -1,
} satisfies AudioOptsData;

export const useSystemStore = create<SystemState>((set, get) => ({
  audioOpts: DEFAULT_AUDIO_OPTS,
  audioCaps: {},
  netRecvState: null,
  upnpState: null,

  lastStatus: null,
  dualInstallDismissed: false,
  errRepPrevDismissed: false,
  laSnoozed: false,
  laUndoSnapshot: null,
  laPending: false,
  laError: null,
  laReserveHistory: EMPTY_RESERVE_HISTORY,
  remoteUpdateHiddenKey: null,

  remoteState: null,
  pairRequest: null,
  discoveredEngines: [],
  streamers: { devices: [], loading: false, error: null, searched: false },
  targetPairFeedback: null,
  restoreState: DEFAULT_RESTORE,
  errorReport: DEFAULT_ERR_REP,
  updateResultError: null,
  closePref: readClosePref(),

  activeModal: null,
  closeAsks: 0,
  engineStateSeen: false,
  toasts: [],

  showToast: (text, kind = "info", ms = 4500, action, tag) => {
    if (!text) return;
    const id = toastSeq++;
    set((prev) => {
      const base = tag ? prev.toasts.filter((t) => t.tag !== tag) : prev.toasts;
      return { toasts: [...base.slice(-3), { id, text, kind, action, tag }] };
    });
    if (ms > 0 && typeof window !== "undefined") {
      window.setTimeout(() => {
        get().dismissToast(id);
      }, ms);
    }
  },

  dismissToast: (id) => {
    set((prev) => ({ toasts: prev.toasts.filter((t) => t.id !== id) }));
  },

  dismissToastsByTag: (tag) => {
    set((prev) => {
      if (!prev.toasts.some((t) => t.tag === tag)) return prev;
      return { toasts: prev.toasts.filter((t) => t.tag !== tag) };
    });
  },

  openModal: (id) => {
    set({ activeModal: id });
    if (id === "remote") {
      sendEngineMessage({ type: "get_remote" });
    } else if (id === "targetPair") {
      set({ targetPairFeedback: null });
      sendEngineMessage({ type: "discover" });
      sendEngineMessage({ type: "targets" });
    } else if (id === "libraryRoots") {
      sendEngineMessage({ type: "library_info" });
    } else if (id === "roomCorrection") {
      sendEngineMessage({ type: "list_audio_devices" });
    } else if (id === "autoProfile") {
      sendEngineMessage({ type: "get_auto_profile_config" });
    }
  },

  askClose: () => set((prev) => ({ activeModal: "close", closeAsks: prev.closeAsks + 1 })),

  closeModal: () => set({ activeModal: null }),

  openErrorReport: (mode) => {
    set((prev) => ({
      activeModal: "errorReport",
      errorReport: {
        ...prev.errorReport,
        mode,
        loading: true,
        feedback: null,
      },
    }));
    if (mode === "log") {
      sendEngineMessage({ type: "error_log", lines: 500 });
    } else {
      const er = get().errorReport;
      sendEngineMessage({
        type: "error_report_preview",
        kind: mode === "previous" ? "previous" : "manual",
        symptom: er.symptom,
        note: er.note.slice(0, 400),
      });
    }
  },

  ingestServerMessage: (msg) => {
    if (msg.type === "status") {
      const st = msg as EngineStatusMessage;
      const { lastStatus: before, audioOpts } = get();
      const hwVolume = audioOpts.exclHwVolume === true;
      const heldBefore = heldOutput(before, hwVolume);
      const held = heldOutput(st, hwVolume);
      set((prev) => {
        const isV2 = isLoadAdvisorV2(st.loadAdvisor);
        const phase = st.loadAdvisor?.phase;
        // Ha a motor már túllépett az alkalmazáson (observe/resolved/snoozed/ok), ne ragadjon be a helyi várakozás
        const clearPending =
          isV2 &&
          prev.laPending &&
          (phase === "observe" || phase === "resolved" || phase === "snoozed");
        return {
          lastStatus: st,
          laReserveHistory: pushReserveSample(prev.laReserveHistory, st.loadAdvisor?.reserve, phase),
          ...(isV2 && prev.laUndoSnapshot !== null ? { laUndoSnapshot: null } : {}),
          ...(clearPending ? { laPending: false } : {}),
        };
      });
      // Csak a bekövetkezéskor szól, nem minden állapotüzenetnél; ha a zene újra szól, az értesítés eltűnik
      if (held && held.kind !== heldBefore?.kind) {
        get().showToast(heldOutputText(useAppStore.getState().lang, held), "warn", 9000, undefined, HELD_OUTPUT_TOAST_TAG);
      } else if (!held && heldBefore) {
        get().dismissToastsByTag(HELD_OUTPUT_TOAST_TAG);
      }
      return;
    }

    if (msg.type === "state") {
      const stMsg = msg as EngineStateMessage;
      if (!get().engineStateSeen) set({ engineStateSeen: true });
      if (stMsg.loadAdvisor !== undefined || stMsg.liveUpsample !== undefined) {
        set((prev) => {
          const base: EngineStatusMessage = prev.lastStatus ?? { type: "status" };
          const nextLa = stMsg.loadAdvisor ?? base.loadAdvisor;
          const nextLive = stMsg.liveUpsample ?? base.liveUpsample;
          const isV2 = isLoadAdvisorV2(nextLa);
          return {
            lastStatus: {
              ...base,
              ...(nextLa !== undefined ? { loadAdvisor: nextLa } : {}),
              ...(nextLive !== undefined ? { liveUpsample: nextLive } : {}),
            },
            laReserveHistory:
              stMsg.loadAdvisor !== undefined
                ? pushReserveSample(prev.laReserveHistory, stMsg.loadAdvisor.reserve, stMsg.loadAdvisor.phase)
                : prev.laReserveHistory,
            ...(isV2 && prev.laUndoSnapshot !== null ? { laUndoSnapshot: null } : {}),
          };
        });
      }
      return;
    }

    if (msg.type === "audio_opts") {
      const m = msg as AudioOptsMessage;
      const opts = m.opts ? settleAudioOpts(m.opts) : null;
      set((prev) => ({
        audioOpts: opts ? { ...prev.audioOpts, ...opts } : prev.audioOpts,
        audioCaps: m.caps ? { ...prev.audioCaps, ...m.caps } : prev.audioCaps,
        netRecvState: m.netRecvState !== undefined ? m.netRecvState : prev.netRecvState,
        upnpState: m.upnpState !== undefined ? m.upnpState : prev.upnpState,
        // A motor audio_opts üzenettel igazolja vissza a tanácsadó parancsokat: várakozás és hiba törlődik
        ...(prev.laPending ? { laPending: false, laError: null } : {}),
      }));
      if (pendingAudioOptsSync) {
        pendingAudioOptsSync = false;
        askEngineState();
      }
      return;
    }

    if (msg.type === "remote") {
      set({ remoteState: msg as unknown as RemoteStateMessage });
      return;
    }

    if (msg.type === "pair_request") {
      const r = msg as unknown as {
        requestId?: string;
        name?: string;
        ip?: string;
        client?: string;
        tier?: string;
      };
      if (r.requestId) {
        set({
          pairRequest: {
            requestId: r.requestId,
            name: r.name || "",   // név nélkül az ablak a lefordított „Távoli eszköz” feliratot mutatja
            ip: r.ip || "",
            client: r.client,
            tier: r.tier,
            receivedAt: Date.now(),
          },
          activeModal: "pairRequest",
        });
      }
      return;
    }

    if (msg.type === "pair_cancel") {
      const cur = get();
      set({
        pairRequest: null,
        activeModal: cur.activeModal === "pairRequest" ? null : cur.activeModal,
      });
      return;
    }

    if (msg.type === "discovered") {
      const raw = (msg as { engines?: unknown }).engines;
      const engines = Array.isArray(raw) ? (raw as DiscoveredEngine[]) : [];
      set({ discoveredEngines: engines });
      return;
    }

    if (msg.type === "streamers") {
      const m = msg as StreamersMessage;
      clearTimeout(streamersTimer);
      set({
        streamers: {
          devices: Array.isArray(m.devices) ? m.devices : [],
          loading: false,
          error: m.error ? (m.error === "remote" ? "remote" : "failed") : null,
          searched: true,
        },
      });
      return;
    }

    if (msg.type === "target_pair_result") {
      const r = msg as { ok?: boolean; error?: string };
      set({ targetPairFeedback: { ok: Boolean(r.ok), error: r.error } });
      if (r.ok) {
        sendEngineMessage({ type: "targets" });
      }
      return;
    }

    if (msg.type === "target_forget_result") {
      sendEngineMessage({ type: "targets" });
      return;
    }

    if (msg.type === "relay_error") {
      const reason = String((msg as { reason?: string }).reason ?? "relay");
      get().showToast(relayErrorText(useAppStore.getState().lang, reason), "error", 6000);
      return;
    }

    if (msg.type === "remote_opened_url") {
      const m = msg as { device?: string; host?: string };
      get().showToast(`${m.device || translate(useAppStore.getState().lang, "remote.btn")}: ${m.host || ""}`, "info", 4500);
      return;
    }

    if (msg.type === "restore") {
      const r = msg as unknown as Partial<RestoreStateData>;
      const next: RestoreStateData = {
        pending: Boolean(r.pending),
        mode: r.mode === "always" || r.mode === "never" ? r.mode : "ask",
        parts: {
          chain: r.parts?.chain !== false,
          multi: r.parts?.multi !== false,
          audio: r.parts?.audio !== false,
        },
        available: {
          chain: r.available?.chain !== false,
          multi: r.available?.multi !== false,
          audio: r.available?.audio !== false,
        },
        admin: r.admin,
      };
      set((prev) => ({
        restoreState: next,
        activeModal: next.pending ? "restore" : prev.activeModal === "restore" ? null : prev.activeModal,
      }));
      return;
    }

    if (msg.type === "error_report_preview") {
      const m = msg as { configured?: boolean; preview?: string; bytes?: number };
      set((prev) => ({
        errorReport: {
          ...prev.errorReport,
          configured: m.configured !== false,
          preview: typeof m.preview === "string" ? m.preview : "",
          bytes: typeof m.bytes === "number" ? m.bytes : 0,
          loading: false,
        },
      }));
      return;
    }

    if (msg.type === "error_report_result") {
      const m = msg as { ok?: boolean; id?: string; error?: string };
      // Sikeres küldés után a megjegyzés és a tünet alaphelyzetbe áll, hogy a következő jelentés tisztán induljon
      // (#109). Sikertelen küldésnél minden marad, hogy újra lehessen próbálni.
      set((prev) => ({
        errorReport: {
          ...prev.errorReport,
          ...(m.ok ? { note: "", symptom: "" } : {}),
          loading: false,
          feedback: m.ok
            ? { ok: true, text: m.id ? `AQ-${m.id}` : "OK", id: m.id }
            : { ok: false, text: m.error || "" },
        },
      }));
      // Az előnézet a kiürített mezőket mutassa, ne az elküldött szöveget
      if (m.ok) scheduleErrorReportPreview(get);
      return;
    }

    if (msg.type === "error_report_saved") {
      const m = msg as { ok?: boolean; filename?: string };
      set((prev) => ({
        errorReport: {
          ...prev.errorReport,
          loading: false,
          feedback: m.ok
            ? { ok: true, text: m.filename || "" }
            : { ok: false, text: "save_failed" },
        },
      }));
      return;
    }

    if (msg.type === "error_log") {
      const m = msg as { text?: string; lines?: number };
      set((prev) => ({
        errorReport: {
          ...prev.errorReport,
          logText: typeof m.text === "string" ? m.text : "",
          logLines: typeof m.lines === "number" ? m.lines : 0,
          loading: false,
        },
      }));
      return;
    }

    if (msg.type === "error_report_dismissed") {
      set({ errRepPrevDismissed: true });
      return;
    }

    if (msg.type === "update_result") {
      const m = msg as { ok?: boolean; error?: string };
      if (!m.ok) {
        set({ updateResultError: m.error || "other" });
      }
      return;
    }

    if (msg.type === "error") {
      const m = msg as { error?: string; reason?: string; request?: string; message?: string };
      if (m.error === "load_advisor") {
        const code =
          m.reason === "not_offered" || m.reason === "busy" || m.reason === "failed"
            ? m.reason
            : "failed";
        set({ laPending: false, laError: { code, at: Date.now() } });
        return;
      }
      if (m.error === "remote") {
        // Az elutasított módosítás helyett a motor tényleges beállítása látsszon
        if (audioOptsWaiting.size > 0) {
          forgetAudioOptsRequests();
          sendEngineMessage({ type: "get_audio_opts" });
        }
        if (get().laPending) {
          set({ laPending: false, laError: { code: "remote", at: Date.now() } });
        }
        get().showToast(m.message || translate(useAppStore.getState().lang, "target.remoteForbiddenToast"), "warn", 5000);
      }
    }
  },

  updateAudioOpts: (patch) => {
    const prev = get();
    const nextOpts = { ...prev.audioOpts, ...patch };
    set({ audioOpts: nextOpts });
    const affinity = Boolean(prev.lastStatus?.loadAdvisor?.affinity);
    const payload = buildAudioOptsPayload(nextOpts, prev.audioCaps, affinity);
    pendingAudioOptsSync = true;
    if (sendEngineMessage({ type: "set_audio_opts", opts: payload }) !== false) audioOptsRequestSent(Object.keys(patch));
  },

  applyUpsamplePreset: (presetId) => {
    const p = UPSAMPLE_PRESETS[presetId];
    if (!p) return;
    get().updateAudioOpts({
      upsamplePreset: presetId,
      upsamplePassbandEnd: p.passbandEnd,
      upsampleStopbandBegin: p.stopbandBegin,
      upsamplePrecision: p.precision,
      upsamplePhase: p.phase,
      upsampleTaps: p.taps,
    });
  },

  // Pontosan a 4.0 errRepToggle(on) részleges patch-e (gui_integrated_system.html L14483–14490)
  sendErrorReportToggle: (enabled) => {
    set((prev) => ({
      audioOpts: { ...prev.audioOpts, errorReports: enabled, errorReportsAsked: true },
    }));
    const opts = { errorReports: enabled, errorReportsAsked: true };
    if (sendEngineMessage({ type: "set_audio_opts", opts }) !== false) audioOptsRequestSent(Object.keys(opts));
  },

  dismissDualInstall: () => set({ dualInstallDismissed: true }),

  dismissPrevErrorBanner: () => {
    set({ errRepPrevDismissed: true });
    sendEngineMessage({ type: "error_report_dismiss_previous" });
  },

  laApplyStep: (step) => {
    if (!step?.id) return;
    set((prev) => ({
      laPending: true,
      laError: null,
      activeModal: prev.activeModal === "loadAdvisorOptions" ? null : prev.activeModal,
    }));
    const payload: { type: "load_advisor_apply"; id: string; to?: number | string } = {
      type: "load_advisor_apply",
      id: step.id,
    };
    if (step.to !== undefined) {
      payload.to = step.to;
    }
    sendEngineMessage(payload);
  },

  laOptimize: () => {
    const s = get();
    const la = s.lastStatus?.loadAdvisor;
    // v2 motor: soha nem küld set_audio_opts-ot (M1), hanem az ajánlott lépést kéri load_advisor_apply-jal
    if (isLoadAdvisorV2(la)) {
      const first = la?.options?.[0];
      if (!first) return;
      get().laApplyStep(first);
      return;
    }
    const step = la?.step;
    if (!step || step === "none") return;
    const undoSnap = { ...s.audioOpts };
    const patch: Partial<AudioOptsData> = {};
    if (step === "two_threads") patch.upsampleThreads = 2;
    else if (step === "precision24") {
      patch.upsamplePrecision = 24;
      patch.upsamplePreset = 3;
    } else if (step === "lower_target") {
      patch.upsampleMaxRate = 96000;
    } else if (step === "upsample_off") {
      patch.upsampleRule = 0;
    }
    set({ laUndoSnapshot: undoSnap });
    get().updateAudioOpts(patch);
  },

  laUndo: () => {
    const s = get();
    if (isLoadAdvisorV2(s.lastStatus?.loadAdvisor)) {
      set({ laPending: true, laError: null });
      sendEngineMessage({ type: "load_advisor_undo" });
      return;
    }
    const snap = s.laUndoSnapshot;
    if (!snap) return;
    set({ laUndoSnapshot: null });
    get().updateAudioOpts(snap);
  },

  laKeep: () => {
    const s = get();
    if (isLoadAdvisorV2(s.lastStatus?.loadAdvisor)) {
      set({ laPending: false, laError: null });
      sendEngineMessage({ type: "load_advisor_snooze" });
      return;
    }
    set({ laSnoozed: true });
  },

  laNever: () => {
    const s = get();
    if (isLoadAdvisorV2(s.lastStatus?.loadAdvisor)) {
      set({ laPending: false, laError: null });
      get().updateAudioOpts({ loadAdvisor: false });
      return;
    }
    set({ laSnoozed: true });
    get().updateAudioOpts({ loadAdvisor: false });
  },

  liveUpsampleRetry: () => {
    set({ laPending: true, laError: null });
    sendEngineMessage({ type: "live_upsample_retry" });
  },

  clearLaError: () => set({ laError: null }),

  hideRemoteUpdate: (key) => set({ remoteUpdateHiddenKey: key }),

  setClosePref: (pref) => {
    writeClosePref(pref);
    set({ closePref: pref });
  },

  sendRestoreChoice: (choice, parts, remember) => {
    sendEngineMessage({ type: "restore_choice", choice, parts, remember });
    set((prev) => ({
      restoreState: { ...prev.restoreState, pending: false, parts },
      activeModal: prev.activeModal === "restore" ? null : prev.activeModal,
    }));
  },

  sendRestoreMode: (mode, parts) => {
    set((prev) => ({ restoreState: { ...prev.restoreState, mode, parts } }));
    sendEngineMessage({ type: "restore_mode", mode, parts });
  },

  setErrorReportDraft: (patch) => {
    const symptomChanged = patch.symptom !== undefined && patch.symptom !== get().errorReport.symptom;
    if (symptomChanged) scheduleErrorReportPreview(get);
    set((prev) => ({
      errorReport: {
        ...prev.errorReport,
        symptom: patch.symptom !== undefined ? patch.symptom : prev.errorReport.symptom,
        note: patch.note !== undefined ? patch.note.slice(0, 400) : prev.errorReport.note,
      },
    }));
  },

  requestErrorReportPreview: () => {
    const er = get().errorReport;
    set((prev) => ({ errorReport: { ...prev.errorReport, loading: true } }));
    sendEngineMessage({
      type: "error_report_preview",
      kind: er.mode === "previous" ? "previous" : "manual",
      symptom: er.symptom,
      note: er.note.slice(0, 400),
    });
  },

  requestErrorLog: (lines = 500) => {
    set((prev) => ({ errorReport: { ...prev.errorReport, loading: true } }));
    sendEngineMessage({ type: "error_log", lines });
  },

  // KIZÁRÓLAG felhasználói kattintásra hívható (adatvédelmi követelmény!)
  sendErrorReportNow: () => {
    const er = get().errorReport;
    set((prev) => ({ errorReport: { ...prev.errorReport, loading: true, feedback: null } }));
    sendEngineMessage({
      type: "error_report_send",
      kind: er.mode === "previous" ? "previous" : "manual",
      symptom: er.symptom,
      note: er.note.slice(0, 400),
    });
  },

  saveErrorReportNow: () => {
    const er = get().errorReport;
    set((prev) => ({ errorReport: { ...prev.errorReport, loading: true, feedback: null } }));
    sendEngineMessage({
      type: "error_report_save",
      kind: er.mode === "previous" ? "previous" : "manual",
      symptom: er.symptom,
      note: er.note.slice(0, 400),
    });
  },

  requestRemote: () => {
    sendEngineMessage({ type: "get_remote" });
  },

  setRemoteEnabled: (enabled) => {
    sendEngineMessage({ type: "set_remote", enabled: enabled ? 1 : 0 });
  },

  setRemoteBluetooth: (enabled) => {
    sendEngineMessage({ type: "set_remote", bluetooth: enabled ? 1 : 0 });
  },

  requestNewRemoteCode: () => {
    sendEngineMessage({ type: "remote_new_code" });
  },

  setRemoteDeviceAdmin: (id, admin) => {
    sendEngineMessage({ type: "remote_set_admin", id, admin: admin ? 1 : 0 });
  },

  revokeRemoteDevice: (id) => {
    sendEngineMessage({ type: "remote_revoke", id });
  },

  respondPairRequest: (approve) => {
    const pr = get().pairRequest;
    if (!pr) return;
    sendEngineMessage({ type: "pair_approve", requestId: pr.requestId, approve });
    set({ pairRequest: null, activeModal: null });
  },

  requestDiscover: () => {
    sendEngineMessage({ type: "discover" });
  },

  searchStreamers: () => {
    if (get().streamers.loading) return;
    clearTimeout(streamersTimer);
    const fail = () =>
      set({ streamers: { devices: [], loading: false, error: "failed", searched: true } });
    if (!sendEngineMessage({ type: "discover_streamers" })) {
      fail();
      return;
    }
    set((prev) => ({ streamers: { ...prev.streamers, loading: true, error: null } }));
    streamersTimer = setTimeout(fail, STREAMERS_TIMEOUT_MS);
  },

  pairTarget: (host, port, code, name) => {
    set({ targetPairFeedback: null });
    sendEngineMessage({
      type: "target_pair",
      host: host.trim(),
      port,
      code: code.trim(),
      ...(name && name.trim() ? { name: name.trim() } : {}),
    });
  },

  forgetTarget: (id) => {
    sendEngineMessage({ type: "target_forget", id });
  },
}));
