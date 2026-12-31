import {
  behaviourPatch,
  DEFAULT_HARMONICS,
  harmonicsFields,
  harmonicsForProfile,
  mergeHarmonics,
  parseHarmonics,
  type HarmonicsEased,
  type HarmonicsModel,
  type HarmonicsParams,
  type HarmonicsPatch,
} from "@/dsp/harmonics";
import type { HarmonicsModelMessage } from "@/ws/protocol";
import { compressorFields, DEFAULT_COMPRESSOR, parseCompressor, type CompressorParams, type CompressorPatch } from "@/dsp/compressor";
import {
  delayToRestore,
  presetDelay,
  readDelayMemory,
  rememberDelay,
  writeDelayMemory,
} from "@/dsp/profileDelay";
import { create } from "zustand";
import {
  buildAeirFrame,
  buildAeisFrame,
  computeIrContentId,
  irMatchesEngine,
  type DecodedIr,
} from "@/dsp/irBinary";
import {
  MOTOR_MAX_EQ_BANDS,
  bandsSignature,
  loadLocalPresetsDoc,
  normBand,
  normEqMode,
  persistLocalPresetsDoc,
  sanitizePresetsDoc,
  uniquePresetName,
  type PresetEntry,
  type PresetIrRef,
  type PresetsDoc,
} from "@/dsp/presets";
import {
  PROFILE_CHAIN_CAP,
  buildProfileChain,
  chainSection,
  isChainModule,
  mergeChainPatch,
  patchedChain,
  readProfileChain,
  type ProfileChain,
  type ProfileChainPatch,
} from "@/dsp/profileChain";
import {
  PHASE_SMOOTH_CAP,
  PHASE_SMOOTH_OFF,
  clampSection,
  parsePhaseSmoothState,
  phaseSmoothForProfile,
  phaseSmoothSignature,
  profilePhaseSmooth,
  type PhaseSmoothConfig,
  type PhaseSmoothState,
} from "@/dsp/phaseSmooth";
import type {
  AbState,
  AutogainParams,
  BassParams,
  ChainModuleId,
  ConvolverParams,
  CrossfeedParams,
  DspModuleId,
  EngineStateMessage,
  EngineStatusMessage,
  EqBandPayload,
  EqResponseMessage,
  IrMetadata,
  IrStoredMessage,
  LimiterParams,
  LiveCapMode,
  LiveCapReason,
  LiveCapSource,
  LiveCapState,
  LoudnessParams,
  MagicDiagStatus,
  MagicParams,
  MonoParams,
  MonoRuntime,
  MultiOutStatus,
  OutstageParams,
  ProfileLoadedMessage,
  QualityState,
  ServerMessage,
  SinkInfo,
  StereoParams,
  WayEqBand,
} from "@/ws/protocol";
import { sendEngineBinary, sendEngineMessage } from "@/ws/session";
import { askEngineState, forgetAsks, lastAskOrder, nextOrder, takeAnsweredAsk } from "@/ws/stateAsks";
import { profileMismatch } from "@/store/profileMatch";
import { ROOM_DETAILED_CAP } from "@/dsp/detailedCorrection";
import { computePreampGuard, type LinearKernel } from "@/dsp/eqMath";
import { decrampFactor } from "@/utils/upsampleStatus";
import {
  nextOutstageAutoOn,
  outstageRestNeutral,
  readOutstageAutoOn,
  writeOutstageAutoOn,
  type OutstageAutoOn,
} from "@/dsp/outstageNeutral";
import {
  clampSubsonicHz,
  readSubsonicLastHz,
  readSubsonicUndo,
  subsonicOnHz,
  writeSubsonicLastHz,
  writeSubsonicUndo,
  type SubsonicSnapshot,
} from "@/dsp/subsonic";
import {
  computeEqTargetOverlay,
  computeOverlayExtent,
  readRoomMeasurementSnapshot,
} from "@/dsp/eqTargetOverlay";
import { eqChartRange, eqCurveExtent, fitDbView, visibleUBounds } from "@/dsp/eqView";
import { loadFreqRange, makeFreqAxis, saveFreqRange, type FreqRangeId } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { notifyProfileRenamed } from "@/store/profileRenameHooks";
import { useQuickProfiles } from "@/store/quickProfilesStore";
import { useSystemStore } from "@/store/systemStore";
import {
  profileTargetFromSlots,
  readProfileMeasurement,
  readProfileTarget,
  sameProfileTarget,
  slotsFromProfileTarget,
  type ProfileMeasurement,
  type ProfileTarget,
  targetKindOfId,
} from "@/dsp/profileTarget";
import { readEqFor, type EqFor } from "@/dsp/eqFor";
import { recommendedTargetName, type AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { autoEqTargetKind, type IndexItemLike } from "@/dsp/rigMap";
import {
  engineIrCurveOnGrid,
  irResponseCurve,
  parseEngineIrCurve,
  type EngineIrCurve,
  type IrSide,
} from "@/dsp/irResponse";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import {
  registerTargetOverlayChangeHook,
  headphoneMeasurementShown,
  useTargetOverlayStore,
} from "@/store/targetOverlayStore";
import {
  isAnalogStyleForMachine,
  loadAnalogMachine,
  loadAnalogStyles,
  loadVuRef,
  saveAnalogMachine,
  saveAnalogStyles,
  saveVuRef,
  type AnalogMachine,
  type AnalogStyle,
  type AnalogStyleMap,
} from "@/analog/analogSettings";
import {
  loadVisualSettings,
  saveVisualSettings,
  type VisualKind,
  type VisualPaletteId,
  type VisualSettings,
} from "@/dsp/visual/types";
import type { VuRefDbfs } from "@/analog/analogMath";

/** Profil átnevezésének eredménye (a helyben átnevezéshez és a párbeszédablakhoz). */
export type RenamePresetResult =
  | { ok: true; finalName: string }
  | { ok: false; reason: "empty" | "same" | "duplicate" | "missing" };

export const EQ_BAND_UNDO_TOAST_TAG = "eq-band-undo";

export type StageMode = "curve" | "waterfall" | "analog" | "visual" | "spectrogram";
const STORAGE_SPECTROGRAM_TAB = "aqulify_spectrogram_tab";
export type WfCameraView = "iso" | "side" | "top";

export const EQ_BAND_PALETTE = [
  "#60a5fa",
  "#34d399",
  "#fbbf24",
  "#f472b6",
  "#a78bfa",
  "#38bdf8",
  "#fb923c",
  "#4ade80",
  "#f87171",
] as const;

/** Az új EQ-sáv kezdőértékei (a frekvenciáját az `emptiestFreq` adja). */
export const DEFAULT_EQ_BAND = { type: 1, mode: 0, slope: 0, gain: 0, q: 1.0, width: 4.0 } as const;

/** Az új sáv helye: a legnagyobb log10 rés mértani közepe a [20, …sávok, 20000] pontok között. */
export function emptiestFreq(list: ReadonlyArray<Pick<EqBandPayload, "freq">>): number {
  const fs = [20, ...list.map((b) => clamp(b.freq, 20, 20000)).sort((a, b) => a - b), 20000];
  let bestGap = -1;
  let bestMid = 1000;
  for (let i = 0; i < fs.length - 1; i++) {
    const l0 = Math.log10(fs[i]!);
    const l1 = Math.log10(fs[i + 1]!);
    if (l1 - l0 > bestGap) {
      bestGap = l1 - l0;
      bestMid = Math.round(Math.pow(10, 0.5 * (l0 + l1)));
    }
  }
  return bestMid;
}

export const DEFAULT_CROSSFEED: CrossfeedParams = { fcut: 700, feed: 4.5 };
/** Az EQ-grafikon alapnagyítása (×). */
export const DEFAULT_EQ_ZOOM = 1;
/** A 3D vízesés elhalványulása (%). */
export const DEFAULT_WF_FADE = 100;
export const DEFAULT_CONVOLVER: ConvolverParams = {
  irWidth: 100,
  autogain: true,
  dry: -100,
  wet: 0,
  inputGain: 0,
  outputGain: 0,
};
export const DEFAULT_LIMITER: LimiterParams = {
  mode: 0,
  oversampling: 22,
  dither: 0,
  threshold: -1.0,
  lookahead: 5,
  attack: 5,
  release: 5,
  stereoLink: 100,
  boost: false,
  inputGain: 0,
  outputGain: 0,
  alr: false,
  alrAttack: 5,
  alrRelease: 50,
  alrKnee: 0,
  alrKneeSmooth: -5,
};
export const DEFAULT_LOUDNESS: LoudnessParams = {
  volume: 0,
  std: 1,
  mode: 5,
  approx: 2,
  hclip: false,
  hclipRange: 6,
  inputGain: 0,
  outputGain: 0,
};
export const DEFAULT_BASS: BassParams = {
  amount: 0,
  harmonics: 8.5,
  scope: 100,
  blend: 0,
  floorActive: false,
  floor: 20,
  listen: false,
  inputGain: 0,
  outputGain: 0,
};
export const DEFAULT_STEREO: StereoParams = {
  mode: 0,
  stereoBase: 0,
  stereoPhase: 0,
  balanceIn: 0,
  balanceOut: 0,
  delay: 0,
  softclip: false,
  scLevel: 1,
  mutel: false,
  muter: false,
  phasel: false,
  phaser: false,
  slev: 0,
  sbal: 0,
  mlev: 0,
  mpan: 0,
  dry: -100,
  wet: 0,
  inputGain: 0,
  outputGain: 0,
};
export const DEFAULT_MONO: MonoParams = { subsonicHz: 0, amount: 0, freqHz: 100 };

function toMonoRuntime(m: Partial<MonoRuntime>): MonoRuntime | null {
  const { modeActive, subModeActive, latencyMs, subLatencyMs } = m;
  return typeof modeActive === "number" &&
    typeof subModeActive === "number" &&
    typeof latencyMs === "number" &&
    typeof subLatencyMs === "number"
    ? { modeActive, subModeActive, latencyMs, subLatencyMs }
    : null;
}
export const DEFAULT_AUTOGAIN: AutogainParams = { target: -18, maxGain: 6 };
export const DEFAULT_OUTSTAGE: OutstageParams = {
  delayL: 0,
  delayR: 0,
  gainL: 0,
  gainR: 0,
  invertL: false,
  invertR: false,
  dither: 0,
  bits: 24,
};
export const DEFAULT_MAGIC: MagicParams = {
  amount: 50,
  character: 0,
  content: 0,
  compare: false,
};

function readBoolStorage(key: string, def: boolean): boolean {
  try {
    const v = localStorage.getItem(key);
    if (v === "1") return true;
    if (v === "0") return false;
  } catch {}
  return def;
}

function readNumStorage(key: string, def: number, min: number, max: number): number {
  try {
    const raw = localStorage.getItem(key);
    if (raw === null || raw.trim() === "") return def;
    const v = Number(raw);
    if (Number.isFinite(v) && v >= min && v <= max) return v;
  } catch {}
  return def;
}

function writeStorage(key: string, val: string): void {
  try {
    localStorage.setItem(key, val);
  } catch {}
}

let eqSeqCounter = 1;
/** Húzás közben legfeljebb ilyen sűrűn megy új EQ-beállítás a motornak. */
export const EQ_SEND_INTERVAL_MS = 40;
/** Fut, amíg a sávok utolsó állapota még nem ment ki; a lejárta a pillanatnyi (legfrissebb) állapotot küldi. */
let eqSendTimer: ReturnType<typeof setTimeout> | null = null;
/** A Kimenetek kapcsoló kért állása, amíg a több kimenet állapota (multiout) még nem érkezett meg (F6). */
let pendingMultioutEnable: boolean | null = null;
let presetAutosaveTimer: ReturnType<typeof setTimeout> | null = null;
let presetDelayTimer: ReturnType<typeof setTimeout> | null = null;
/**
 * A9: a láncos profil közben kézzel állított, még el nem mentett modulbeállítások. Csak az állított mezők, a kattintás
 * értékével: a mentés soha nem a tároló egészéből készül, mert azt egy közben érkező, régebbi állapot visszaírhatja.
 */
let pendingChain: { profile: string; patch: ProfileChainPatch } | null = null;
let chainAutosaveTimer: ReturnType<typeof setTimeout> | null = null;
let chainAutosaveMuted = 0;
/** Belső jelző: a szobamérés mélyvágás-művelete hívja a setMono-t, nem a Mélyvágás sorának kézi állítása. */
let subsonicInternal = false;
/** Bekapcsolt vágásnál megjegyzi a frekvenciát; kikapcsolva (0) a korábbi marad. */
function rememberSubsonic(hz: number, last: number): number {
  if (!(hz > 0) || hz === last) return last;
  writeSubsonicLastHz(hz);
  return hz;
}
/** Az utolsó motor `eq_response` válasz a J1 automatikus igazításhoz (a meglévő subscribeEqResponse úton érkezik). */
let latestEqResponse: EqResponseMessage | null = null;
let lastEqRespFitKey = "";

export const STORAGE_BAND_LABELS_EQ = "aqulify_band_labels_eq";
export const MAX_COMPARE_CURVES = 2;

export interface CompareCurveEntry {
  id: string;
  name: string;
  source: "preset" | "file";
  bands: EqBandPayload[];
  bandsR?: EqBandPayload[];
  eqSplit?: boolean;
  preamp: number;
  visible: boolean;
}

export function nextEqSeq(): number {
  return ++eqSeqCounter;
}

export interface EqDeletedBandUndo {
  epoch: number;
  activePreset: string | null;
  eqSplit: boolean;
  channel: "L" | "R";
  deletedIndex: number;
  deletedBand: EqBandPayload;
  prevEqOn: boolean;
}

export type RestoreDeletedBandResult = "restored" | "stale" | "full";

/** A „Legjobb minőség" által felülírt modulmódok (a motor state.maxQuality.overrides nevei, ebben a sorrendben) */
export const MAX_QUALITY_OVERRIDES = ["subsonic", "mono", "eq", "loudness", "limiter", "dither"] as const;
export type MaxQualityOverride = (typeof MAX_QUALITY_OVERRIDES)[number];

export interface MaxQualityState {
  on: boolean;
  /** A ténylegesen felülírt módok (ami már a legjobb módban van, az nincs benne) */
  overrides: MaxQualityOverride[];
}

/** state.maxQuality beolvasása; null, ha hiányzik vagy hibás (régebbi motor, zóna-state) */
export function parseMaxQuality(v: unknown): MaxQualityState | null {
  if (!v || typeof v !== "object") return null;
  const o = v as { on?: unknown; overrides?: unknown };
  if (typeof o.on !== "number" && typeof o.on !== "boolean") return null;
  const list = Array.isArray(o.overrides) ? o.overrides : [];
  return {
    on: Boolean(o.on),
    overrides: MAX_QUALITY_OVERRIDES.filter((id) => list.includes(id)),
  };
}

const LIVE_CAP_MODES: readonly LiveCapMode[] = ["auto", "short", "long"];
const LIVE_CAP_REASONS: readonly LiveCapReason[] = [
  "manual_short", "manual_long", "no_detection", "idle", "video", "unknown", "settling", "music", "browser", "unavailable",
];

/** state.quality.liveCap beolvasása; undefined, ha hiányzik, vagy a mód / az ok ismeretlen (nem találunk ki értéket). */
export function parseLiveCap(v: unknown): LiveCapState | undefined {
  if (!v || typeof v !== "object") return undefined;
  const o = v as Record<string, unknown>;
  const mode = o.mode as LiveCapMode;
  const reason = o.reason as LiveCapReason;
  if (!LIVE_CAP_MODES.includes(mode) || !LIVE_CAP_REASONS.includes(reason)) return undefined;
  const sources = (Array.isArray(o.sources) ? (o.sources as unknown[]) : []).filter((x): x is LiveCapSource => {
    const s = x as Partial<LiveCapSource> | null;
    return !!s && typeof s.app === "string" && s.app !== "" && typeof s.name === "string" &&
      ["music", "video", "unknown", "browser"].includes(String(s.kind)) && ["auto", "music", "video"].includes(String(s.override));
  });
  return { mode, active: o.active === true, reason, detection: o.detection === true, ...(sources.length ? { sources } : {}) };
}

/** state.quality beolvasása; null, ha hiányzik vagy hibás (régebbi motor, zóna-state) */
export function parseQualityState(v: unknown): QualityState | null {
  if (!v || typeof v !== "object") return null;
  const o = v as Record<string, unknown>;
  if (typeof o.tier !== "string") return null;
  const tier = o.tier as QualityState["tier"];
  if (tier !== "low" && tier !== "balanced" && tier !== "best" && tier !== "custom") return null;
  const live = o.live as Record<string, unknown> | undefined;
  const player = o.player as Record<string, unknown> | undefined;
  if (!live || typeof live !== "object") return null;
  if (!player || typeof player !== "object") return null;
  const liveModes = live.modes as Record<string, unknown> | undefined;
  const playerModes = player.modes as Record<string, unknown> | undefined;
  const toModes = (m: Record<string, unknown> | undefined) => ({
    eq: typeof m?.eq === "number" ? m.eq : 0,
    loudness: typeof m?.loudness === "number" ? m.loudness : 0,
    mono: typeof m?.mono === "number" ? m.mono : 0,
    subsonic: typeof m?.subsonic === "number" ? m.subsonic : 0,
    limiterOversampling: typeof m?.limiterOversampling === "number" ? m.limiterOversampling : 0,
  });
  const liveCap = parseLiveCap(o.liveCap);
  return {
    tier,
    undo: Boolean(o.undo),
    liveCapMs: typeof o.liveCapMs === "number" ? o.liveCapMs : 0,
    ...(liveCap ? { liveCap } : {}),
    live: {
      ms: typeof live.ms === "number" ? live.ms : 0,
      overrides: Array.isArray(live.overrides)
        ? (live.overrides as unknown[]).filter((x): x is string => typeof x === "string")
        : [],
      modes: toModes(liveModes),
    },
    player: {
      ms: typeof player.ms === "number" ? player.ms : 0,
      ownChain: Boolean(player.ownChain),
      modes: toModes(playerModes),
    },
    notImplemented: Array.isArray(o.notImplemented)
      ? (o.notImplemented as unknown[]).filter((x): x is string => typeof x === "string")
      : [],
  };
}

/** Az EQ ténylegesen futó módja: bekapcsolt „Legjobb minőség" mellett SPM (3), mint a motor maxq::apply szabálya */
export function effectiveEqMode(s: Pick<DspState, "eqMode" | "maxQuality">): number {
  return s.maxQuality?.on ? 3 : s.eqMode;
}

/**
 * Az EQ az élő úton ténylegesen futó módja: ha a késési korlát lelépteti (state.quality.live.overrides, Linux és macOS
 * rendszerhang-útja), a lelépett mód (jellemzően IIR), különben a hatásos mód.
 */
export function liveEqMode(s: Pick<DspState, "eqMode" | "maxQuality" | "quality">): number {
  const q = s.quality;
  if (q && q.live.overrides.includes("eq")) return q.live.modes.eq;
  return effectiveEqMode(s);
}

/**
 * A mély, keskeny sávokat most IIR számolja-e a lineáris fázisú kernel mellett: SPM módban mindig, FIR / FFT módban a
 * „Pontos” beállításnál. A régebbi motorról (null) nem tudjuk, ott nem állítjuk.
 */
export function bassBandsMinPhase(s: Pick<DspState, "eqMode" | "eqLowBands" | "maxQuality" | "quality">): boolean {
  const mode = liveEqMode(s);
  return s.eqLowBands !== null && (mode === 3 || ((mode === 1 || mode === 2) && s.eqLowBands === 0));
}

/**
 * A „Végig lineáris” mély sávok kernele a túlvezérlés elleni számításhoz, vagy null, ha a sávok névleges görbéje szól
 * (pontos beállítás, IIR vagy SPM mód).
 */
export function linearKernelOf(
  s: Pick<DspState, "eqMode" | "eqLowBands" | "decramp" | "maxQuality" | "quality">,
  sr: number
): LinearKernel | null {
  const mode = effectiveEqMode(s);
  if (s.eqLowBands !== 1 || (mode !== 1 && mode !== 2)) return null;
  const q = s.quality;
  return {
    mode,
    oversampling: decrampFactor(s.decramp, sr),
    alsoExact: Boolean(q && (q.live.overrides.includes("eq") || q.player.ownChain)),
  };
}

/** Felülírja-e a „Legjobb minőség" az adott modulmódot (a felület „felülírva" jelzéséhez) */
export function isMaxQualityOverride(s: Pick<DspState, "maxQuality">, id: MaxQualityOverride): boolean {
  return Boolean(s.maxQuality?.on && s.maxQuality.overrides.includes(id));
}

export interface DspState {
  // Képességek és szinkron
  hasEngineState: boolean;
  eqUndoEpoch: number;
  caps: string[];
  admin: boolean;
  outputSinks: SinkInfo[];
  currentSink: string;
  editZone: number;

  // Modul BE/KI és A/B
  modules: Record<DspModuleId, boolean>;
  ab: AbState;

  // EQ állapot
  eqMode: number; // 0:IIR, 1:FIR, 2:FFT, 3:SPM
  /** Mély sávok FIR / FFT módban: 0 = pontos, 1 = végig lineáris; null: a motor nem küldi (régebbi), a választó nem látszik */
  eqLowBands: 0 | 1 | null;
  decramp: number; // 0..3
  /** „Legjobb minőség" a fő láncon; null: a motor nem küldi (régebbi motor), a kapcsoló nem látszik – KIVEZETVE M1 */
  maxQuality: MaxQualityState | null;
  /** Hangminőség fokozat és élő út késés (M1+); null: régebbi motor vagy zóna-state */
  quality: QualityState | null;
  /** Elküldött, még válasz nélküli set_live_cap_mode (a kijelölés ettől nem változik, csak a gombok tiltottak). */
  liveCapPending: LiveCapMode | null;
  /** A motor hibát adott a legutóbbi set_live_cap_mode-ra (error: live_cap / live_cap_mode). */
  liveCapError: boolean;
  preamp: number;
  preampOrigin: "clean" | "manual" | "auto" | "profile";
  eqSplit: boolean;
  eqActiveChannel: "L" | "R";
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  selectedBandIndex: number;
  lastEqSeq: number;

  // 10 további modul paraméterei
  crossfeedPreset: number;
  crossfeed: CrossfeedParams;
  /** A Crossfeed javasolt beállítás előtti („Egyéni”) határ és erősség; csak a futó felületen él, nincs mentve */
  crossfeedPresetPrev: CrossfeedParams | null;
  convolver: ConvolverParams;
  ir: IrMetadata | null;
  /** A motor által küldött szűrőgörbe (caps „ir_curve”); csak akkor érvényes, ha a mostani `ir`-hez tartozik. */
  irCurve: EngineIrCurve | null;
  /** Igaz, amíg a megjelenített motoros görbe egy beállítás változása miatt már nem a mostani, és az új úton van. */
  irCurveStale: boolean;
  /** Igaz, ha az újrakérésre a motor az időkorláton belül nem válaszolt: a látható görbe a korábbi beállításé. */
  irCurveOutdated: boolean;
  irMissingId: string | null;
  limiter: LimiterParams;
  limiterGr: number;
  loudness: LoudnessParams;
  bass: BassParams;
  harmonics: HarmonicsParams;
  /** A motor által küldött jelleggörbe; `null`: még nem jött. */
  harmonicsModel: HarmonicsModel | null;
  /** A modul késése (ms), ha hat. */
  harmonicsLatencyMs: number | null;
  compressor: CompressorParams;
  stereo: StereoParams;
  monoBass: MonoParams;
  /** null: a motor (még) nem jelentette a futó módot és a késleltetést. */
  monoRuntime: MonoRuntime | null;
  /** S10-M3: a motor `state.phase_smooth` (a legutóbb elküldött vagy kapott, elkötelezett érték). */
  phaseSmooth: PhaseSmoothState;
  /**
   * S10-M3: gépelés közbeni piszkozat (az előnézet és a figyelmeztetések ebből számolnak). `null`: nincs
   * szerkesztés, a felület a `phaseSmooth`-ot mutatja. Csak elengedéskor (blur / Enter) megy a motorba.
   */
  phaseSmoothDraft: PhaseSmoothConfig | null;
  /**
   * A Mono javasolt beállítás bekapcsolása előtti keverés, határ és mód (csak a futó felületen él, nincs mentve).
   * null: nincs ilyen (nem javasolt beállításból indult, vagy azóta kézzel állítottak).
   */
  monoPresetPrev: Pick<MonoParams, "amount" | "freqHz" | "mode"> | null;
  /**
   * S2c: a mérés utáni mélyvágás-javaslat alkalmazása előtti beállítás (a böngésző tárolójában is megmarad).
   * null: nincs mit visszavonni.
   */
  subsonicUndo: SubsonicSnapshot | null;
  /**
   * S2c: a mélyvágás értéke a motor legutóbbi `state` üzenete szerint (a `monoBass.subsonicHz` a felület saját,
   * azonnal frissülő értéke). A „Beállítva” felirat ebből dől el. null: még nem jött állapot.
   */
  subsonicEngineHz: number | null;
  /** A legutóbbi bekapcsolt mélyvágás (Hz): kikapcsolva is megmarad, és a bekapcsoláskor ez megy a motornak. */
  subsonicLastHz: number;
  autogain: AutogainParams;
  outstage: OutstageParams;
  /**
   * S5-2: a fő lánc „Csatornák és dither” moduljának kapcsolója, polaritása, késleltetése és szintje a motor legutóbbi `state` üzenete szerint
   * (az `outstage` és a `modules` a felület saját, azonnal frissülő értéke). null: még nem jött állapot.
   */
  engineOutstage: {
    on: boolean;
    invertL: boolean;
    invertR: boolean;
    delayL: number;
    delayR: number;
    gainL: number;
    gainR: number;
    /** A jobb csatorna megfordításán kívül minden érték alapállásban van; null: nem ismert. */
    restNeutral: boolean | null;
  } | null;
  /** S5-2: a modult a megfordító gomb kapcsolta be, és azóta más nem változott (a visszavonás ki is kapcsolhatja). */
  outstageAutoOn: OutstageAutoOn;
  magic: MagicParams;
  magicDiag: MagicDiagStatus | null;

  // Több kimenet & Way EQ
  multiout: MultiOutStatus | null;
  wayEqOutputIndex: number | null;
  wayEqError: string | null;

  // Profilok
  presetsDoc: PresetsDoc;
  presetNotice: string | null;

  // UI nézetállapot (Hangzás munkaterület)
  selectedModule: ChainModuleId;
  /** A kijelölt modul beállításai le vannak-e nyitva a DSP-lánc sorában (harmonika; nem mentett) */
  moduleParamsOpen: boolean;
  stageMode: StageMode;
  /** Látszik-e a Spektrogram füle (alapból rejtett; a „…” menüben kapcsolható). */
  spectrogramTab: boolean;
  // EQ grafikon nézet
  showEqCurve: boolean;
  showDelay: boolean;
  showPhase: boolean;
  eqDbRange: number;
  eqDbCenter: number;
  eqAutoFit: boolean;
  /** Igaz, ha rajzoláskor a görbe kilóg a nézetből és az „Auto” ki van kapcsolva (4.x `attn` jelzés) */
  eqFitAttn: boolean;
  /** Igaz sávhúzás közben: ilyenkor a J1 önjavítás szünetel, hogy a nézet ne ugorjon el az egér alól */
  eqDraggingBand: boolean;
  eqZoomX: number;
  /** Normalizált vízszintes eltolás-középpont u ∈ [0, 1] az aktív frekvenciatengelyen (J2) */
  eqPanCenterU: number;
  /** Választott frekvenciatartomány (közös a 4 vászonra: EQ, modul, Way EQ, vízesés; alap: 1 Hz–24 kHz log) */
  eqFreqRange: FreqRangeId;
  eqFreqRangePicked: boolean;
  eqHeldAxis: FreqRangeId | null;
  /** Mély / Közép / Magas sávcímke-csík az EQ-vászon fölött (alapból be, mentett) */
  showBandLabelsEq: boolean;
  eqExpanded: boolean;
  /** J3 összevetés: legfeljebb 2 további görbe csak megjelenítésre (WS-üzenetet nem küld) */
  compareCurves: CompareCurveEntry[];
  compareDiffMode: boolean;
  compareDiffTargetId: string | null;
  // 3D vízesés beállítások (F-023, F-024)
  wfOn: boolean;
  wfLevel: 1 | 2 | 3 | 4;
  wfFlowUp: boolean;
  wfTimeSteps: 60 | 120 | 180;
  wfCamera: WfCameraView;
  wfKeystone: number;
  wfFade: number;
  // Analóg fül (mentett): a választott gép és gépenként a stílus
  analogMachine: AnalogMachine;
  analogStyles: AnalogStyleMap;
  /** VU-referencia: 0 VU = ennyi dBFS RMS (csak felületi beállítás, a böngésző tárában) */
  vuRef: VuRefDbfs;
  // Látvány fül (mentett): aktív látvány, látványonkénti színvilág és beállítások
  visual: VisualSettings;

  // Bejövő üzenetek feldolgozása
  ingestServerMessage: (msg: ServerMessage) => void;
  resetEngineState: () => void;

  // Navigáció / UI műveletek
  /** Kijelöli a modult, és lenyitja a beállításait (programból hívva is: a célmodul beállítása látszik) */
  setSelectedModule: (mod: ChainModuleId) => void;
  /** A DSP-lánc modulnevének gombja: más modulnál kijelöl és lenyit, a kijelöltnél nyit/csuk */
  toggleModuleParams: (mod: ChainModuleId) => void;
  setStageMode: (mode: StageMode) => void;
  /** Bekapcsoláskor a nézet meg is nyílik; kikapcsoláskor, ha épp az látszik, a görbe jön vissza. */
  setSpectrogramTab: (on: boolean) => void;
  setSelectedBandIndex: (idx: number) => void;
  setEqActiveChannel: (ch: "L" | "R") => void;
  setEqGraphOption: (
    patch: Partial<
      Pick<
        DspState,
        | "showEqCurve"
        | "showDelay"
        | "showPhase"
        | "eqDbRange"
        | "eqDbCenter"
        | "eqAutoFit"
        | "eqZoomX"
        | "eqPanCenterU"
        | "eqExpanded"
      >
    >
  ) => void;
  setEqFreqRange: (range: FreqRangeId) => void;
  setShowBandLabelsEq: (show: boolean) => void;
  setEqFitAttn: (attn: boolean) => void;
  setEqDraggingBand: (dragging: boolean) => void;
  /** Motor `eq_response` érkezésekor (subscribeEqResponse úton): frissíti a J1 igazítást (pl. EQ mód váltás után). */
  onEqResponse: (resp: EqResponseMessage) => void;
  /** J3 összevetés (csak felületi, WS-üzenetet soha nem küld) */
  addComparePreset: (name: string) => boolean;
  addCompareFile: (entry: Omit<CompareCurveEntry, "id" | "visible" | "source">) => boolean;
  removeCompareCurve: (id: string) => void;
  toggleCompareCurveVisible: (id: string) => void;
  setCompareDiffMode: (on: boolean, targetId?: string | null) => void;
  clearCompareCurves: () => void;
  setWfOption: (
    patch: Partial<
      Pick<
        DspState,
        "wfOn" | "wfLevel" | "wfFlowUp" | "wfTimeSteps" | "wfCamera" | "wfKeystone" | "wfFade"
      >
    >
  ) => void;
  setAnalogMachine: (machine: AnalogMachine) => void;
  setAnalogStyle: (machine: AnalogMachine, style: AnalogStyle) => void;
  setVuRef: (ref: VuRefDbfs) => void;
  setVisualActive: (kind: VisualKind) => void;
  setVisualPalette: (kind: VisualKind, palette: VisualPaletteId) => void;
  setVisualOption: (patch: Partial<Omit<VisualSettings, "active" | "palettes">>) => void;

  // DSP parancsok (WS küldéssel)
  setModuleEnabled: (mod: ChainModuleId, enabled: boolean) => void;
  setModuleCompare: (mod: keyof AbState, compare: boolean) => void;
  setEditZone: (zone: number) => void;
  /**
   * EQ-mód, és ha a `lowBands` adott, vele a mély sávok kezelése (egy üzenetben). `guard`: a túlvezérlés elleni védelem
   * fusson-e, ha a szóló görbe a „Végig lineáris” miatt változik (false: a hívó maga állítja az előerősítést).
   */
  setEqMode: (mode: number, lowBands?: 0 | 1, guard?: boolean) => void;
  setEqLowBands: (lowBands: 0 | 1) => void;
  setDecramp: (val: number) => void;
  setQualityTier: (tier: "low" | "balanced" | "best") => void;
  /** Az élő korlát üzemmódja (set_live_cap_mode); a kijelölés csak a motor visszaküldött state-jéből jön. */
  setLiveCapMode: (mode: LiveCapMode) => void;
  /** Egy program átírása: "music" = a beállított minőség akkor is, ha böngésző; "auto" = az átírás törlése. */
  setLiveCapApp: (app: string, kind: "music" | "auto") => void;
  undoQualityTier: () => void;
  setPreamp: (val: number, origin?: DspState["preampOrigin"]) => void;
  setEqSplit: (split: boolean) => void;
  /** „Igazít”: a függőleges nézet (±dB, közép) a teljes látható görbéhez igazodik (az „Auto” állapota nem változik) */
  fitEqView: () => void;
  /** Bekapcsolt „Auto” mellett ugyanez (import, profilbetöltés, csatornaváltás után) */
  autoFitEqView: () => void;
  updateActiveBands: (updater: (prev: EqBandPayload[]) => EqBandPayload[], immediate?: boolean) => void;
  addEqBand: (freq?: number, gain?: number) => void;
  deleteSelectedBand: () => EqDeletedBandUndo | null;
  restoreDeletedBand: (undo: EqDeletedBandUndo) => RestoreDeletedBandResult;
  reduceEqBands: (targetCount: number) => { kept: number; maxDiff: number } | null;

  setCrossfeed: (patch: Partial<CrossfeedParams>, preset?: number) => void;
  /** Crossfeed javasolt beállítás; az „Egyéni” állapotot elmenti, hogy az aktív gomb vissza tudjon állni rá */
  applyCrossfeedPreset: (presetId: number, params: CrossfeedParams) => void;
  /** Az aktív javasolt beállítás kikapcsolása: vissza a megnyomás előtti állapotra (ha nem ismert: „Egyéni”, értékek maradnak) */
  revertCrossfeedPreset: () => void;
  /** Kézi állítás (határ, erősség): „Egyéni”, a mentett előző állapot elévül */
  setCrossfeedManual: (patch: Partial<CrossfeedParams>) => void;
  setConvolver: (patch: Partial<ConvolverParams>) => void;
  uploadIr: (ir: DecodedIr, saveAsProfile?: boolean) => void;
  /**
   * A motor IR-tárába már bekerült IR (pl. a mért szoba-IR) IR-profilként: ha ugyanezzel az azonosítóval már van
   * profil, annak a nevét adja vissza, különben új, sorszámozott nevű profilt hoz létre (a meglévőt nem írja felül).
   * Az aktív profil nem változik. @returns a profil neve
   */
  registerIrProfile: (ir: { id: string; name: string; sr: number; ch: number; frames: number }) => string;
  clearIr: () => void;
  setLimiter: (patch: Partial<LimiterParams>) => void;
  setLoudness: (patch: Partial<LoudnessParams>) => void;
  setBass: (patch: Partial<BassParams>) => void;
  /** Felharmonikusok: részleges beállítás (`set_harmonics`), és az A/B. */
  setHarmonics: (patch: HarmonicsPatch) => void;
  /** Az Egyenletesre váltás miatti átállás, amíg visszavonható (csak a felületé, nem mentődik). */
  harmonicsEased: HarmonicsEased | null;
  /** A viselkedés kézi váltása (behaviourPatch); a visszavonás az erősödőre váltással azonos. */
  setHarmonicsBehaviour: (dynamics: 0 | 1) => void;
  setHarmonicsCompare: (compare: boolean) => void;
  /** Kompresszor: részleges beállítás (`set_compressor`), és az A/B. */
  setCompressor: (patch: CompressorPatch) => void;
  setCompressorCompare: (compare: boolean) => void;
  setStereo: (patch: Partial<StereoParams>) => void;
  setMono: (patch: Partial<MonoParams>) => void;
  /** S10-M3: piszkozat gépelés közben (csak előnézet; a motorba nem megy). */
  editPhaseSmooth: (cfg: PhaseSmoothConfig) => void;
  /** S10-M3: elengedéskor a piszkozat (vagy a megadott beállítás) elküldése `set_phase_smooth`-ként. */
  commitPhaseSmooth: (cfg?: PhaseSmoothConfig) => void;
  /**
   * S2c: a mérés javasolta mélyvágás beállítása egy kattintással. A mostani mélyvágás (Hz és mód) pillanatképe a
   * visszavonáshoz kerül (ha már van korábbi, az marad: a visszavonás az első alkalmazás előtti állapotra visz).
   */
  /** A Mélyvágás frekvenciája. Kikapcsolva csak megjegyzi (a motornál a 0 fölötti érték bekapcsolna). */
  setSubsonicHz: (hz: number) => void;
  applySubsonicRecommendation: (hz: number, opts?: { withRoom?: boolean }) => void;
  /** S2c: pontosan a pillanatkép visszaállítása (mélyvágás Hz és mód); a többi mono-mező a mostani marad. */
  undoSubsonicRecommendation: () => void;
  /**
   * Mono javasolt beállítás. `captureCurrent`: a mostani állapot nem egy javasolt beállítás, így ez lesz a
   * „gomb megnyomása előtti” állapot. Ha már van mentett előző (A → B váltás), az marad.
   */
  applyMonoPreset: (preset: Pick<MonoParams, "amount" | "freqHz" | "mode">, captureCurrent: boolean) => void;
  /** Az aktív javasolt beállítás kikapcsolása: vissza a megnyomás előtti állapotra, ha nem ismert, 0 % keverés */
  revertMonoPreset: () => void;
  /** Kézi állítás (keverés, határ, mód): a mentett előző állapot elévül */
  setMonoManual: (patch: Partial<MonoParams>) => void;
  setAutogain: (patch: Partial<AutogainParams>) => void;
  setOutstage: (patch: Partial<OutstageParams>) => void;
  /** S5-2: a jobb csatorna megfordítása és a kikapcsolt modul bekapcsolása egy lépésben. */
  invertRightWithModule: () => void;
  /** S5-2: az előző visszavonása: a modul kikapcsolása és a megfordítás törlése. */
  undoInvertRightWithModule: () => void;
  setMagic: (patch: Partial<MagicParams>) => void;

  // Több kimenet & Way EQ
  requestMultiout: () => void;
  updateMultiout: (next: MultiOutStatus) => void;
  openWayEq: (outputIndex: number) => void;
  closeWayEq: () => void;
  sendWayEq: (outputIndex: number, on: boolean, bands: WayEqBand[]) => void;

  // Profilok
  selectPreset: (name: string) => void;
  /** withChain: a teljes hanglánc is a profilba kerül (a motor friss állapotából; a profil a válasza után készül el). */
  savePresetAs: (name: string, withChain?: boolean) => void;
  /** A9: a szóló hanglánc mentése az aktív profilba (a motor friss állapotából), illetve levétele róla. */
  saveChainToActive: () => void;
  removeChainFromActive: () => void;
  /** A9: az utoljára aktív láncos profil neve, amíg utána lánc nélküli profil aktív; különben null. */
  chainOwner: string | null;
  /** A9: nyitva van-e a „csak hangszín” sáv. */
  chainNoticeOpen: boolean;
  closeChainNotice: () => void;
  /** Bármely mentett profil átnevezése (helyben vagy menüből); a hivatkozások is követik. */
  renamePreset: (
    oldName: string,
    newName: string,
    opts?: { allowUniqueSuffix?: boolean }
  ) => RenamePresetResult;
  renameActivePreset: (newName: string) => void;
  deleteActivePreset: () => void;
  /** Egy profil törlése a nevével; ha nem ez az aktív, az aktív profil marad. */
  deletePreset: (name: string) => void;
  clearPresetNotice: () => void;
  /** G3d: az aktív profil célgörbéje (a profil bejegyzésének `target` mezője); null: a profilnak nincs célja. */
  setActiveProfileTarget: (target: ProfileTarget | null) => void;
}

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

function toBool(v: unknown, def: boolean): boolean {
  if (typeof v === "boolean") return v;
  if (typeof v === "number") return v !== 0;
  return def;
}

function toNum(v: unknown, def: number): number {
  return typeof v === "number" && Number.isFinite(v) ? v : def;
}

/** A Crossfeed „Egyéni” (nem javasolt) beállításának azonosítója a motor `preset` mezőjében */
const CROSSFEED_CUSTOM_PRESET = 3;

function defaultCrossfeedPreset(fcut: number, feed: number): number {
  if (Math.abs(fcut - 700) < 0.5 && Math.abs(feed - 4.5) < 0.05) return 0;
  if (Math.abs(fcut - 650) < 0.5 && Math.abs(feed - 9.5) < 0.05) return 1;
  if (Math.abs(fcut - 600) < 0.5 && Math.abs(feed - 3.5) < 0.05) return 2;
  return 3;
}

function sendEqNow(state: DspState): number {
  const seq = nextEqSeq();
  const payload: {
    type: "set_eq";
    bands: EqBandPayload[];
    bandsR?: EqBandPayload[];
    split: 0 | 1;
    preamp: number;
    seq: number;
  } = {
    type: "set_eq",
    bands: state.bands,
    split: state.eqSplit ? 1 : 0,
    preamp: Number(state.preamp.toFixed(2)),
    seq,
  };
  if (state.eqSplit) {
    payload.bandsR = state.bandsR;
  }
  sendEngineMessage(payload);
  sendEngineMessage({ type: "get_eq_response", seq });
  return seq;
}

function engineSampleRate(): number {
  const sr = useAppStore.getState().sampleRate;
  return typeof sr === "number" && sr > 0 ? sr : 48000;
}

/**
 * Túlvezérlés elleni védelem (`computePreampGuard`, a 4.x szabálya) az adott EQ-állapotra: a módosítandó preamp és
 * eredet, vagy null, ha nincs változás. A motor saját állapotüzenetére nem fut (más kliens, szobakorrekció).
 */
function preampGuardPatch(
  s: Pick<
    DspState,
    | "bands"
    | "bandsR"
    | "eqSplit"
    | "preamp"
    | "preampOrigin"
    | "eqMode"
    | "eqLowBands"
    | "decramp"
    | "maxQuality"
    | "quality"
  >
): Pick<DspState, "preamp" | "preampOrigin"> | null {
  const sr = engineSampleRate();
  const g = computePreampGuard(s.bands, s.bandsR, s.eqSplit, s.preamp, s.preampOrigin, sr, linearKernelOf(s, sr));
  return g.changed ? { preamp: g.preamp, preampOrigin: g.origin } : null;
}

/** Ha a védelem a preampot 0 dB alá vitte, a limiter is bekapcsol a mintaközi csúcsok ellen (4.x: `drawEq`). */
function armLimiterAfterGuard(get: () => DspState, prevPreamp: number): void {
  const s = get();
  if (s.preamp < 0 && prevPreamp >= 0 && !s.modules.limiter) {
    s.setModuleEnabled("limiter", true);
    guardLog.limiterAt = ++guardLog.seq;
  }
}

/** Mikor és mit írt utoljára a védelem sávállításkor; 0: azóta a felhasználó maga állította. */
const guardLog = { seq: 0, preampAt: 0, preamp: 0, limiterAt: 0 };

/**
 * Az EQ-sávok csúszkáihoz (`sliderReset`): a dupla kattintás első kattintása egy pillanatra nagy kiemelést állíthat, és a
 * védelem ettől lejjebb viszi a preampot, és bekapcsolja a Limitert. A visszaállítás a lenyomás előtti preampból indul, így
 * a visszaállított sávokra a szokásos számítás dönt; a Limiter csak akkor marad bekapcsolva, ha a védelem most is kéri.
 * Amit közben nem a védelem írt, az marad.
 */
export function traceEqGuard(): (reset: () => void) => void {
  const { preamp, preampOrigin, modules } = useDspStore.getState();
  const from = guardLog.seq;
  return (reset) => {
    const { getState: get, setState: set } = useDspStore;
    if (guardLog.preampAt > from && Math.abs(get().preamp - guardLog.preamp) < 0.006) set({ preamp, preampOrigin });
    reset();
    const needed = preamp >= 0 && get().preamp < 0;
    if (guardLog.limiterAt > from && !modules.limiter && get().modules.limiter && !needed) get().setModuleEnabled("limiter", false);
  };
}

/** A mély sávok kezelése a profilba; régebbi motornál nincs mező. */
export function lowBandsForProfile(s: Pick<DspState, "eqLowBands">): { eqLowBands?: number } {
  return s.eqLowBands === null ? {} : { eqLowBands: s.eqLowBands };
}

function buildEqSnapshot(s: DspState): Partial<PresetEntry> & {
  bands: EqBandPayload[];
  preamp: number;
  eqMode: number;
} {
  const snap: Partial<PresetEntry> & {
    bands: EqBandPayload[];
    preamp: number;
    eqMode: number;
  } = {
    bands: s.bands.map((b) => ({
      type: b.type,
      mode: b.mode,
      slope: b.slope,
      freq: +(+b.freq).toFixed(2),
      gain: +(+b.gain).toFixed(2),
      q: +(+b.q).toFixed(3),
      width: +(+b.width).toFixed(3),
    })),
    preamp: +(+s.preamp).toFixed(2),
    eqMode: s.eqMode,
    ...lowBandsForProfile(s),
  };
  if (s.eqSplit) {
    snap.eqSplit = true;
    snap.bandsR = s.bandsR.map((b) => ({
      type: b.type,
      mode: b.mode,
      slope: b.slope,
      freq: +(+b.freq).toFixed(2),
      gain: +(+b.gain).toFixed(2),
      q: +(+b.q).toFixed(3),
      width: +(+b.width).toFixed(3),
    }));
  }
  const dL = Number(s.outstage.delayL) || 0;
  const dR = Number(s.outstage.delayR) || 0;
  if (s.modules.outstage && (dL > 0 || dR > 0)) {
    snap.delayLMs = +dL.toFixed(3);
    snap.delayRMs = +dR.toFixed(3);
  }
  // S10-M3 (M2b): a fázissimítás a profil része; a `blocked` nem kerül bele. Régi motornál nincs mező.
  if (s.caps.includes(PHASE_SMOOTH_CAP)) snap.phase_smooth = phaseSmoothForProfile(s.phaseSmooth);
  return snap;
}

/**
 * Friss kattintás után a felület a kapcsoló saját állását tartja, ha a motortól eltérő állapot jön. A motor minden késésváltozás
 * után visszaküldi a teljes állapotát, és az a még úton lévő, újabb kattintásról nem tud: a kapcsoló visszaugrana, és a
 * következő kattintás a régi állást fordítaná meg. Eltérésnél a felület rögtön megkérdezi a motort: a válasz már a kattintás
 * utáni állapot, így egy másik eszközről jött valódi változás is egy kérdés-válasz alatt megjelenik.
 */
const SWITCH_HOLD_MS = 1200;
const heldSwitches = new Map<string, { value: boolean; at: number; order: number }>();

function holdSwitch(key: string, value: boolean): void {
  heldSwitches.set(key, { value, at: Date.now(), order: nextOrder() });
}

function releaseSwitches(): void {
  heldSwitches.clear();
}

/** Egy beérkezett állapot előtt: melyik kapcsolónál dönt már a motor. */
function settleSwitches(reason: string | undefined, withPresets: boolean): void {
  const answered = reason === "full" ? takeAnsweredAsk() : null;
  // Csak a profilok nélküli `sync` lehet egy kattintás késett válasza; a többi (profilváltás, másik zóna) a motor szava
  if (reason === "sync" && !withPresets) return;
  if (answered === null) return releaseSwitches();
  // A kérdésre jött válasz: a kérdés után megnyomott kapcsolót még nem ismerheti
  for (const [key, h] of heldSwitches) if (h.order < answered) heldSwitches.delete(key);
}

/** A kapcsoló állása egy beérkezett állapotból: friss kattintás után a kattintásé. */
function settledSwitch(key: string, incoming: boolean): boolean {
  const h = heldSwitches.get(key);
  if (!h || Date.now() - h.at >= SWITCH_HOLD_MS) return incoming;
  if (incoming !== h.value && lastAskOrder() < h.order) askEngineState();
  return h.value;
}

/**
 * Kimenetek: a motor minden `set_multiout` / `get_multiout` után mindenkinek visszaküldi az állapotot. Amíg a saját kérések közül
 * van megválaszolatlan, a jött állapot a legutóbbi kattintás előtti lehet: a kapcsoló a kattintásé, a többi mező a motoré.
 */
const multioutAsks = { open: 0, at: 0 };
function multioutSent(): void {
  const now = Date.now();
  multioutAsks.open = (now - multioutAsks.at < SWITCH_HOLD_MS ? multioutAsks.open : 0) + 1;
  multioutAsks.at = now;
}
function multioutIsLate(): boolean {
  multioutAsks.open = Date.now() - multioutAsks.at < SWITCH_HOLD_MS ? Math.max(0, multioutAsks.open - 1) : 0;
  return multioutAsks.open > 0;
}

/**
 * Profilválasztás után minden modul „Feldolgozott”: aki profilt választ, azt akarja hallani; bent maradó „Eredeti” állásnál a
 * profil nem hatna. A motor a maga betöltésénél (`load_profile`, automatikus váltás) ugyanezt teszi: param_block.hpp, clearCompare.
 */
function hearProcessed(s: DspState): void {
  for (const mod of Object.keys(DEFAULT_AB) as Array<keyof AbState>) if (s.ab[mod]) s.setModuleCompare(mod, false);
  if (s.magic.compare) s.setMagic({ compare: false });
  if (s.harmonics.compare) s.setHarmonicsCompare(false);
  if (s.compressor.compare) s.setCompressorCompare(false);
}

function persistPresetsToEngine(doc: PresetsDoc): void {
  persistLocalPresetsDoc(doc);
  sendEngineMessage({ type: "save_presets", data: JSON.stringify(doc) });
}

function schedulePresetAutosave(get: () => DspState, set: (p: Partial<DspState>) => void): void {
  // Zónaszerkesztéskor a sávok a zónáé, az aktív profil viszont a fő kimeneté: nincs automatikus mentés
  if (get().editZone > 0) return;
  if (presetAutosaveTimer) clearTimeout(presetAutosaveTimer);
  presetAutosaveTimer = setTimeout(() => {
    presetAutosaveTimer = null;
    storePresetsDoc(set, docWithEqEdit(get()));
  }, 900);
}

/**
 * A program saját modulállításai (import, bejáratás, szobakorrekció): nem a felhasználó hangolja velük az aktív profilt, ezért
 * nem kerülnek a láncába.
 */
export function withoutChainAutosave(run: () => void): void {
  chainAutosaveMuted += 1;
  try {
    run();
  } finally {
    chainAutosaveMuted -= 1;
  }
}

/** Kézi modulállítás láncos profil közben: rövid szünet után a profil láncába mentődik (szűrőprofilnál is). */
function noteChainEdit(get: () => DspState, set: (p: Partial<DspState>) => void, patch: ProfileChainPatch): void {
  const s = get();
  const active = s.presetsDoc.active;
  if (chainAutosaveMuted > 0 || s.editZone > 0 || !active || !s.caps.includes(PROFILE_CHAIN_CAP)) return;
  if (!readProfileChain(s.presetsDoc.presets[active])) return;
  pendingChain = { profile: active, patch: mergeChainPatch(pendingChain?.profile === active ? pendingChain.patch : {}, patch) };
  if (chainAutosaveTimer) clearTimeout(chainAutosaveTimer);
  chainAutosaveTimer = setTimeout(() => storePresetsDoc(set, takeChainEdit(get())), 900);
}

function dropChainEdit(): void {
  if (chainAutosaveTimer) clearTimeout(chainAutosaveTimer);
  chainAutosaveTimer = null;
  pendingChain = null;
}

/** A függő láncmódosítás levétele: a kiegészített dokumentum, vagy null, ha nincs mit menteni. */
function takeChainEdit(s: DspState): PresetsDoc | null {
  const edit = pendingChain;
  dropChainEdit();
  const cur = edit && edit.profile === s.presetsDoc.active ? s.presetsDoc.presets[edit.profile] : undefined;
  const chain = cur && patchedChain(cur, edit!.patch);
  return chain ? docWithChain(s.presetsDoc, edit!.profile, chain) : null;
}

/** A dokumentum, amelyben a megadott profil lánca `chain` (null: nincs lánca). */
function docWithChain(doc: PresetsDoc, name: string, chain: ProfileChain | null): PresetsDoc {
  const entry: PresetEntry = { ...doc.presets[name]!, updated: new Date().toISOString() };
  if (chain) entry.chain = chain;
  else delete entry.chain;
  return { ...doc, presets: { ...doc.presets, [name]: entry } };
}

/** A motor friss (`get_state`) állapotára váró műveletek: a lánc mentése a motor szavából készül, nem a felület másolatából. */
let stateWaiters: Array<{ run: () => void; timer: ReturnType<typeof setTimeout> }> = [];
const ENGINE_REPLY_MAX_MS = 5000;

function afterFreshState(run: () => void, fail: () => void): void {
  const waiter = {
    run,
    timer: setTimeout(() => {
      stateWaiters = stateWaiters.filter((w) => w !== waiter);
      fail();
    }, ENGINE_REPLY_MAX_MS),
  };
  stateWaiters.push(waiter);
  if (!askEngineState()) {
    clearTimeout(waiter.timer);
    stateWaiters = stateWaiters.filter((w) => w !== waiter);
    fail();
  }
}

function runStateWaiters(): void {
  const ready = stateWaiters;
  stateWaiters = [];
  for (const w of ready) {
    clearTimeout(w.timer);
    w.run();
  }
}

/** A profil betöltésének egy helyen megjelenő üzenete: az újabb a régit váltja. */
const PROFILE_LOAD_TOAST_TAG = "profile-load";
let profileLoadTimer: ReturnType<typeof setTimeout> | null = null;

function profileToast(key: string, vars: Record<string, string>, kind: "ok" | "warn" | "error"): void {
  useSystemStore
    .getState()
    .showToast(translate(useAppStore.getState().lang, key, vars), kind, kind === "ok" ? 4500 : 9000, undefined, PROFILE_LOAD_TOAST_TAG);
}

function overLimitNoticeOf(p: PresetEntry): string | null {
  const n = Math.max(p.bands.length, p.eqSplit && p.bandsR ? p.bandsR.length : 0);
  return n > MOTOR_MAX_EQ_BANDS
    ? translate(useAppStore.getState().lang, "preset.overLimitNotice", { n, max: MOTOR_MAX_EQ_BANDS })
    : null;
}

function storePresetsDoc(set: (p: Partial<DspState>) => void, doc: PresetsDoc | null): void {
  if (!doc) return;
  set({ presetsDoc: doc });
  persistPresetsToEngine(doc);
}

/**
 * A függőben lévő (még 900 ms-on belüli) sáv-, késleltetés- és láncmentés levétele az időzítőkről: a módosítással kiegészített
 * dokumentum, vagy null, ha nincs mit menteni. A store-ba és a motorba a hívó írja.
 */
function takePendingPresetEdits(s: DspState): PresetsDoc | null {
  let doc: PresetsDoc | null = takeChainEdit(s);
  if (presetDelayTimer) {
    clearTimeout(presetDelayTimer);
    presetDelayTimer = null;
    doc = docWithDelayEdit(doc ? { ...s, presetsDoc: doc } : s) ?? doc;
  }
  if (presetAutosaveTimer) {
    clearTimeout(presetAutosaveTimer);
    presetAutosaveTimer = null;
    doc = docWithEqEdit(doc ? { ...s, presetsDoc: doc } : s) ?? doc;
  }
  return doc;
}

/**
 * A függő profilmentés azonnali lefuttatása. Olyan művelet ELŐTT kell hívni, ami másik profilt tesz aktívvá vagy lecseréli
 * a store sávjait: addig a store még a régi profil értékeit tartja.
 */
export function flushPendingPresetEdits(): void {
  storePresetsDoc(useDspStore.setState, takePendingPresetEdits(useDspStore.getState()));
}

/**
 * A motor vagy egy másik kliens profilt váltott („sync” állapot, más aktív profillal): a felületen még el nem mentett
 * állítás a régi profilé. A kapott dokumentumba kerül, az új aktív profil marad. Ha a régi profil közben eltűnt vagy más is
 * módosította, az állítás elvész.
 */
function mergePendingIntoSwitch(prev: DspState, incoming: PresetsDoc): PresetsDoc | null {
  const old = prev.presetsDoc.active;
  if (!old || !prev.hasEngineState || incoming.active === old) return null;
  const saved = takePendingPresetEdits(prev);
  const theirs = incoming.presets[old];
  if (!saved || !theirs || theirs.updated !== prev.presetsDoc.presets[old]?.updated) return null;
  const presets = { ...incoming.presets };
  for (const [name, entry] of Object.entries(saved.presets)) {
    if (entry === prev.presetsDoc.presets[name]) continue;
    presets[name === old ? old : uniquePresetName(name, presets)] = entry;
  }
  return { ...incoming, presets };
}

/** Az utoljára AEIR keretben betöltött IR: a motor azonosító nélkül kapja, ezért a profilmentéshez az adat itt marad meg. */
let heldIr: DecodedIr | null = null;

export function holdIrForProfile(ir: DecodedIr | null): void {
  heldIr = ir;
}

/**
 * G3e: a felületen meglévő szűrőminták, de csak akkor, ha a motorban most tényleg ez a szűrő van betöltve (`meta` a
 * state `ir` mezője). Profilból, másik kliensről vagy újraindítás után betöltött szűrőnél null: a mintái nincsenek itt.
 */
export function heldIrIfLive(meta: IrMetadata | null): DecodedIr | null {
  return meta && heldIr && irMatchesEngine(heldIr, meta) ? heldIr : null;
}

/** A motorképesség neve: a motor elküldi a ténylegesen szóló szűrő nagyságmenetét (`ir_curve_get` → `ir_curve`). */
export const IR_CURVE_CAP = "ir_curve";

/** A motor görbéje, ha a most betöltött szűrőhöz tartozik (név, mintavétel, csatornaszám). */
export function engineIrCurveIfLive(meta: IrMetadata | null, curve: EngineIrCurve | null): EngineIrCurve | null {
  return meta && curve && curve.name === meta.name && curve.sr === meta.sr && curve.channels === meta.channels
    ? curve
    : null;
}

/**
 * A Convolverben szóló szűrő nagyságmenete a várható görbéhez. Ha a motor elküldte a görbét, az számít (a ténylegesen
 * szóló szűrőből készül); különben a felületen meglévő mintákból számolunk; ha egyik sincs, null.
 */
export function liveFilterResponse(
  convolverOn: boolean,
  ir: IrMetadata | null,
  irCurve: EngineIrCurve | null,
  side: IrSide
): ((grid: readonly number[]) => ReturnType<typeof irResponseCurve>) | null {
  if (!convolverOn || !ir) return null;
  const fromEngine = engineIrCurveIfLive(ir, irCurve);
  if (fromEngine) return (grid) => engineIrCurveOnGrid(fromEngine, side, grid);
  const held = heldIrIfLive(ir);
  return held ? (grid) => irResponseCurve(held, side, grid) : null;
}

/** A tárba írás (`ir_stored`) visszajelzésére váró IR-profilok; a profil csak a sikeres válasz után készül el. */
interface PendingIrProfile {
  name: string;
  entry: PresetEntry & { ir: PresetIrRef };
  /** A mentéskor aktív profil: ha közben másikra váltottak, az marad az aktív */
  activeBefore: string | null;
  timer: ReturnType<typeof setTimeout>;
  done?: (ok: boolean) => void;
}
let pendingIrProfiles: PendingIrProfile[] = [];
const IR_STORE_TIMEOUT_MS = 20000;

function storeIrProfile(name: string, entry: PresetEntry, activeBefore: string | null): void {
  const s = useDspStore.getState();
  const doc = s.presetsDoc;
  const finalName = uniquePresetName(name, doc.presets);
  const active = doc.active === activeBefore && s.modules.convolver ? finalName : doc.active;
  storePresetsDoc(useDspStore.setState, { ...doc, active, presets: { ...doc.presets, [finalName]: entry } });
  useDspStore.setState({ chainNoticeOpen: false }); // a felhasználó most döntött arról, mi kerül a profilba
}

function irProfileToast(key: "preset.irSaveNoData" | "preset.irSaveFailed", name: string): void {
  useSystemStore.getState().showToast(translate(useAppStore.getState().lang, key, { name }), "error", 9000);
}

/** A motor válasza (vagy annak elmaradása) az IR tárba írására: siker esetén készül el a profil, különben szólunk. */
function settleIrProfiles(id: string, ok: boolean): void {
  const done = pendingIrProfiles.filter((p) => p.entry.ir.id === id);
  pendingIrProfiles = pendingIrProfiles.filter((p) => p.entry.ir.id !== id);
  for (const p of done) {
    clearTimeout(p.timer);
    if (ok) storeIrProfile(p.name, p.entry, p.activeBefore);
    else irProfileToast("preset.irSaveFailed", p.name);
    p.done?.(ok);
  }
}

/**
 * Mentés új profilként, amikor a Convolver szól: IR-profil készül (`kind: "ir"`), az importálóéval azonos formátumban.
 * Az EQ ilyenkor biztosan ki van kapcsolva (a két modul kizárja egymást), ezért a sávok és a preamp nem kerülnek bele.
 * A késleltetés és a fázissimítás igen: azokat a betöltés IR-profilnál is alkalmazza.
 */
function saveIrProfileAs(name: string, meta: IrMetadata, done?: (ok: boolean) => void, chain?: ProfileChain): void {
  flushPendingPresetEdits(); // innentől az IR-profil az aktív
  const s = useDspStore.getState();
  // A régebbi motornál a betöltött IR azonosítója csak akkor biztos, ha profil hivatkozik rá: a törölt profil IR-je tovább
  // szól, de a tárból már kikerült (`ir_delete`). A Részletes korrekciót ismerő motor ilyenkor az azonosítót is törli
  const stored =
    Boolean(meta.id) &&
    (s.caps.includes(ROOM_DETAILED_CAP) || Object.values(s.presetsDoc.presets).some((p) => p.ir?.id === meta.id));
  const data = !stored && heldIr && irMatchesEngine(heldIr, meta) ? heldIr : null;
  if (!stored && !data) {
    irProfileToast("preset.irSaveNoData", name);
    done?.(false);
    return;
  }
  const id = data ? computeIrContentId(data.sr, data.channels) : meta.id!;
  const nowIso = new Date().toISOString();
  const entry: PendingIrProfile["entry"] = {
    ...buildEqSnapshot(s),
    ...curveFieldsForNewProfile(),
    ...(chain ? { chain } : {}),
    kind: "ir",
    bands: [],
    preamp: 0,
    ir: { id, name: meta.name, sr: meta.sr, ch: meta.channels, frames: meta.frames },
    created: nowIso,
    updated: nowIso,
  };
  delete entry.eqSplit;
  delete entry.bandsR;
  const activeBefore = s.presetsDoc.active;
  if (!data) {
    storeIrProfile(name, entry, activeBefore);
    done?.(true);
    return;
  }
  const timer = setTimeout(() => settleIrProfiles(id, false), IR_STORE_TIMEOUT_MS);
  pendingIrProfiles.push({ name, entry, activeBefore, timer, done });
  if (!sendEngineBinary(buildAeisFrame(id, data))) settleIrProfiles(id, false);
}

/**
 * A betöltött szűrő mentése profilként, a fájl nevével, bekapcsolt és kikapcsolt Convolvernél is (kikapcsoltnál az aktív
 * profil marad). `false`: nem készült el, az okát üzenet mondja.
 */
export function saveLoadedIrAsProfile(): Promise<boolean> {
  const meta = useDspStore.getState().ir;
  if (!meta) return Promise.resolve(false);
  return new Promise((resolve) => saveIrProfileAs(meta.name.replace(/\.(wav|irs)$/i, "") || "IR", meta, resolve));
}

/** A mostani hang mentése új profilként; `chain`: a teljes hanglánc is belekerül. */
function savePresetNow(get: () => DspState, set: (p: Partial<DspState>) => void, name: string, chain?: ProfileChain): void {
  const s = get();
  // A profil azt őrizze meg, ami szól: bekapcsolt Convolvernél a szűrőt, nem a kikapcsolt EQ sávjait
  if (s.modules.convolver && s.ir) {
    saveIrProfileAs(name, s.ir, undefined, chain);
    return;
  }
  const finalName = uniquePresetName(name, s.presetsDoc.presets);
  const nowIso = new Date().toISOString();
  const entry: PresetEntry = {
    ...buildEqSnapshot(s),
    ...curveFieldsForNewProfile(),
    ...(chain ? { chain } : {}),
    kind: "manual",
    created: nowIso,
    updated: nowIso,
  };
  const nextDoc: PresetsDoc = {
    ...s.presetsDoc,
    active: finalName,
    presets: { ...s.presetsDoc.presets, [finalName]: entry },
  };
  set({ presetsDoc: nextDoc });
  persistPresetsToEngine(nextDoc);
  set({ chainNoticeOpen: false }); // a felhasználó most döntött arról, mi kerül a profilba
}

/** A profildokumentum a store sávjaival, preampjával és fázissimításával; null, ha nincs változás. */
function docWithEqEdit(s: DspState): PresetsDoc | null {
  const active = s.presetsDoc.active;
  if (!active || s.editZone > 0) return null;
  const cur = s.presetsDoc.presets[active];
  if (!cur || cur.kind === "ir") return null;

  const curPreamp = typeof cur.preamp === "number" ? cur.preamp : 0;
  const sigNow = bandsSignature(s.bands);
  const sigSaved = bandsSignature(cur.bands);
  // Külön bal/jobb nélkül a jobb csatorna maga a bal: így a külön B/J bekapcsolásakor készülő másolat még nem
  // sávmódosítás, a csak a jobb oldalon végzett változtatás viszont az
  const sigNowR = s.eqSplit ? bandsSignature(s.bandsR) : sigNow;
  const sigSavedR = cur.eqSplit && cur.bandsR ? bandsSignature(cur.bandsR) : sigSaved;
  const bandsChanged = sigNow !== sigSaved || sigNowR !== sigSavedR;
  const preampChanged = Math.abs(s.preamp - curPreamp) > 0.005;
  // S10-M3: a fázissimítás változása is mentendő (hiányzó mező = ki, 0 szakasz)
  const psChanged =
    s.caps.includes(PHASE_SMOOTH_CAP) &&
    phaseSmoothSignature(s.phaseSmooth) !== phaseSmoothSignature(profilePhaseSmooth(cur.phase_smooth));
  if (!bandsChanged && !preampChanged && !psChanged && Boolean(cur.eqSplit) === s.eqSplit) return null;

  const nowIso = new Date().toISOString();
  const snap = buildEqSnapshot(s);

  if ((cur.kind === "autoeq" || cur.kind === "import") && bandsChanged) {
    const suffix = translate(useAppStore.getState().lang, "preset.modifiedSuffix");
    const nextName = uniquePresetName(`${active}${suffix}`, s.presetsDoc.presets);
    const nextEntry: PresetEntry = {
      ...snap,
      // A másolat ugyanahhoz az eszközhöz készül: a cél vele megy (a telefonos app ugyanígy másolja)
      ...(cur.target !== undefined ? { target: cur.target } : {}),
      ...(cur.measurement !== undefined ? { measurement: cur.measurement } : {}),
      ...(cur.eqFor !== undefined ? { eqFor: cur.eqFor } : {}),
      // A9: a hanglánc is a másolaté (különben a következő betöltésnél eltűnne)
      ...(cur.chain !== undefined ? { chain: cur.chain } : {}),
      kind: "manual",
      created: nowIso,
      updated: nowIso,
    };
    return {
      ...s.presetsDoc,
      active: nextName,
      presets: { ...s.presetsDoc.presets, [nextName]: nextEntry },
    };
  }

  const updatedEntry: PresetEntry = {
    ...cur,
    ...snap,
    updated: nowIso,
  };
  if (!s.eqSplit) {
    delete updatedEntry.eqSplit;
    delete updatedEntry.bandsR;
  }
  return {
    ...s.presetsDoc,
    active,
    presets: { ...s.presetsDoc.presets, [active]: updatedEntry },
  };
}

/** Egyes mezők helyben frissítése az aktív profilban (EQ-mód, késleltetés): új profil nem készül, a sávok maradnak. */
function docWithActivePatch(
  s: DspState,
  change: (cur: PresetEntry) => Partial<PresetEntry> | null
): PresetsDoc | null {
  const active = s.presetsDoc.active;
  // Zónaszerkesztéskor az értékek a zónáé, a fő kimenet aktív profiljába nem íródhatnak
  if (!active || s.editZone > 0) return null;
  const cur = s.presetsDoc.presets[active];
  if (!cur || cur.kind === "ir") return null;
  const patch = change(cur);
  if (!patch) return null;
  const entry: PresetEntry = { ...cur, ...patch, updated: new Date().toISOString() };
  return { ...s.presetsDoc, presets: { ...s.presetsDoc.presets, [active]: entry } };
}

/**
 * A késleltetés módosítása a már késleltetést tároló profilban frissül. A többi profilhoz – mint eddig – csak egy
 * sáv- vagy preamp-mentés csatolja.
 */
function schedulePresetDelaySave(get: () => DspState, set: (p: Partial<DspState>) => void): void {
  // Zónaszerkesztéskor a késleltetés a zónáé: a fő kimenetre visszaváltva sem íródhat a profilba
  if (chainAutosaveMuted > 0 || get().editZone > 0) return;
  if (presetDelayTimer) clearTimeout(presetDelayTimer);
  presetDelayTimer = setTimeout(() => {
    presetDelayTimer = null;
    storePresetsDoc(set, docWithDelayEdit(get()));
  }, 900);
}

function docWithDelayEdit(s: DspState): PresetsDoc | null {
  return docWithActivePatch(s, (cur) => {
    const { modules, outstage } = s;
    if (!modules.outstage || (cur.delayLMs === undefined && cur.delayRMs === undefined)) return null;
    const delayLMs = +(Number(outstage.delayL) || 0).toFixed(3);
    const delayRMs = +(Number(outstage.delayR) || 0).toFixed(3);
    const same = (a: number, b: number | undefined) => Math.abs(a - (b ?? 0)) < 0.0005;
    return same(delayLMs, cur.delayLMs) && same(delayRMs, cur.delayRMs) ? null : { delayLMs, delayRMs };
  });
}

/**
 * Az összes késleltetett küldés és profilmentés azonnali lefuttatása (ablak bezárása, újratöltés, célváltás előtt).
 * Ha nincs függő módosítás, nem küld semmit.
 */
export function flushPendingDspSends(): void {
  const { getState: get, setState: set } = useDspStore;
  if (eqSendTimer) {
    clearTimeout(eqSendTimer);
    eqSendTimer = null;
    set({ lastEqSeq: sendEqNow(get()) });
  }
  flushPendingPresetEdits();
}

const DEFAULT_MODULES: Record<DspModuleId, boolean> = {
  eq: false,
  convolver: false,
  loudness: false,
  magic: false,
  crossfeed: false,
  stereo: false,
  bass: false,
  harmonics: false,
  compressor: false,
  mono: false,
  autogain: false,
  limiter: false,
  outstage: false,
};

const DEFAULT_AB: AbState = {
  eq: false,
  conv: false,
  bass: false,
  mono: false,
  loudness: false,
  stereo: false,
};

export const useDspStore = create<DspState>((set, get) => ({
  hasEngineState: false,
  eqUndoEpoch: 0,
  caps: [],
  admin: true,
  outputSinks: [],
  currentSink: "",
  editZone: 0,

  modules: { ...DEFAULT_MODULES },
  ab: { ...DEFAULT_AB },

  eqMode: 0,
  eqLowBands: null,
  decramp: 0,
  maxQuality: null,
  quality: null,
  liveCapPending: null,
  liveCapError: false,
  preamp: 0,
  preampOrigin: "clean",
  eqSplit: false,
  eqActiveChannel: "L",
  bands: [],
  bandsR: [],
  selectedBandIndex: -1,
  lastEqSeq: 0,

  crossfeedPreset: 0,
  crossfeed: { ...DEFAULT_CROSSFEED },
  crossfeedPresetPrev: null,
  convolver: { ...DEFAULT_CONVOLVER },
  ir: null,
  irCurve: null,
  irCurveStale: false,
  irCurveOutdated: false,
  irMissingId: null,
  limiter: { ...DEFAULT_LIMITER },
  limiterGr: 0,
  loudness: { ...DEFAULT_LOUDNESS },
  bass: { ...DEFAULT_BASS },
  harmonics: DEFAULT_HARMONICS,
  harmonicsModel: null,
  harmonicsLatencyMs: null,
  harmonicsEased: null,
  compressor: DEFAULT_COMPRESSOR,
  stereo: { ...DEFAULT_STEREO },
  monoBass: { ...DEFAULT_MONO },
  phaseSmooth: PHASE_SMOOTH_OFF,
  phaseSmoothDraft: null,
  monoRuntime: null,
  monoPresetPrev: null,
  subsonicUndo: readSubsonicUndo(),
  subsonicEngineHz: null,
  subsonicLastHz: readSubsonicLastHz(),
  autogain: { ...DEFAULT_AUTOGAIN },
  outstage: { ...DEFAULT_OUTSTAGE },
  engineOutstage: null,
  outstageAutoOn: readOutstageAutoOn(),
  magic: { ...DEFAULT_MAGIC },
  magicDiag: null,

  multiout: null,
  wayEqOutputIndex: null,
  wayEqError: null,

  presetsDoc: loadLocalPresetsDoc(),
  presetNotice: null,
  chainOwner: null,
  chainNoticeOpen: false,
  closeChainNotice: () => set({ chainNoticeOpen: false }),

  selectedModule: "eq",
  moduleParamsOpen: false,
  stageMode: "curve",
  spectrogramTab: readBoolStorage(STORAGE_SPECTROGRAM_TAB, false),
  showEqCurve: true,
  showDelay: false,
  showPhase: false,
  eqDbRange: 12,
  eqDbCenter: 0,
  eqAutoFit: true,
  eqFitAttn: false,
  eqDraggingBand: false,
  eqZoomX: DEFAULT_EQ_ZOOM,
  eqPanCenterU: 0.5,
  eqFreqRange: loadFreqRange(),
  eqFreqRangePicked: false,
  eqHeldAxis: null,
  showBandLabelsEq: readBoolStorage(STORAGE_BAND_LABELS_EQ, true),
  eqExpanded: false,
  compareCurves: [],
  compareDiffMode: false,
  compareDiffTargetId: null,

  wfOn: readBoolStorage("aqulify_wf_on", true),
  wfLevel: readNumStorage("aqulify_wf_level4", 3, 1, 4) as 1 | 2 | 3 | 4,
  wfFlowUp: (() => {
    try {
      return localStorage.getItem("aqulify_wf_flow") === "up";
    } catch {
      return false;
    }
  })(),
  wfTimeSteps: 120,
  wfCamera: "iso",
  wfKeystone: readNumStorage("aqulify_wf_keystone", 0, -6, 12),
  wfFade: readNumStorage("aqulify_wf_fade", DEFAULT_WF_FADE, 0, 100),
  analogMachine: loadAnalogMachine(),
  analogStyles: loadAnalogStyles(),
  vuRef: loadVuRef(),
  visual: loadVisualSettings(),

  ingestServerMessage: (msg) => {
    if (msg.type === "harmonics_model") {
      const m = msg as HarmonicsModelMessage;
      if (Array.isArray(m.x) && Array.isArray(m.y) && m.x.length === m.y.length && m.x.length > 1)
        set({ harmonicsModel: { drive: m.drive, topology: m.topology, x: m.x, y: m.y, shifts: m.shifts, curves: m.curves, load: m.load ?? null } });
      return;
    }
    if (msg.type === "state") {
      const m = msg as EngineStateMessage;
      const prev = get();

      settleSwitches(m.reason, m.presets !== undefined);
      const nextModules: Record<DspModuleId, boolean> = { ...prev.modules };
      if (m.modules && typeof m.modules === "object") {
        for (const k of Object.keys(DEFAULT_MODULES) as DspModuleId[]) {
          if (k in m.modules) nextModules[k] = settledSwitch(k, toBool(m.modules[k], nextModules[k]));
        }
      }

      const nextAb: AbState = { ...prev.ab };
      if (m.ab && typeof m.ab === "object") {
        for (const k of Object.keys(DEFAULT_AB) as Array<keyof AbState>) {
          if (k in m.ab) nextAb[k] = settledSwitch(`ab.${k}`, toBool(m.ab[k], nextAb[k]));
        }
      }

      const nextBands: EqBandPayload[] = Array.isArray(m.bands)
        ? m.bands.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null)
        : prev.bands;

      const nextBandsR: EqBandPayload[] = Array.isArray(m.bandsR)
        ? m.bandsR.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null)
        : prev.bandsR;

      const eqSplit = m.eqSplit !== undefined ? toBool(m.eqSplit, prev.eqSplit) : prev.eqSplit;
      const activeList = eqSplit && prev.eqActiveChannel === "R" ? nextBandsR : nextBands;
      const selIdx =
        activeList.length === 0
          ? -1
          : prev.selectedBandIndex >= 0 && prev.selectedBandIndex < activeList.length
            ? prev.selectedBandIndex
            : 0;

      let nextPresets = m.presets !== undefined ? sanitizePresetsDoc(m.presets) : prev.presetsDoc;
      const savedOnSwitch =
        m.presets !== undefined && m.reason === "sync" ? mergePendingIntoSwitch(prev, nextPresets) : null;
      if (savedOnSwitch) {
        nextPresets = savedOnSwitch;
        sendEngineMessage({ type: "save_presets", data: JSON.stringify(savedOnSwitch) });
      }
      if (m.presets !== undefined) {
        persistLocalPresetsDoc(nextPresets);
      }

      // A motor töltött be profilt (láncos, automatikus vagy másik kliens): a késleltetés előtti állapotot itt jegyezzük meg
      if (m.presets !== undefined && prev.hasEngineState && nextPresets.active !== prev.presetsDoc.active) {
        const d = presetDelay(nextPresets.presets[nextPresets.active ?? ""]);
        writeDelayMemory(d ? rememberDelay(readDelayMemory(), { on: prev.modules.outstage, outstage: prev.outstage }, d) : null);
      }

      const nextPreamp = typeof m.preamp === "number" ? m.preamp : prev.preamp;
      const nextPreampOrigin =
        Math.abs(nextPreamp) < 0.01 ? "clean" : prev.preampOrigin === "clean" ? "manual" : prev.preampOrigin;

      // Ha a motor más klienstől (pl. telefon) új EQ-állapotot vagy split/zóna váltást küldött,
      // a függőben lévő sávtörlés-visszavonást érvénytelenítjük és a toastot eltüntetjük.
      const nextZone = typeof m.zone === "number" ? m.zone : m.reason === "zone" ? 0 : prev.editZone;
      const externalEqChanged =
        prev.hasEngineState &&
        (eqSplit !== prev.eqSplit ||
          nextZone !== prev.editZone ||
          (Array.isArray(m.bands) && bandsSignature(nextBands) !== bandsSignature(prev.bands)) ||
          (Array.isArray(m.bandsR) && bandsSignature(nextBandsR) !== bandsSignature(prev.bandsR)));
      if (externalEqChanged) {
        useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
      }

      const engineOutstage: DspState["engineOutstage"] =
        m.outstage && nextZone === 0
          ? {
              // A motor nyers állása, nem a kattintás után még tartott kapcsolóé: erre épül a visszaigazolás
              on: toBool(m.modules?.outstage, prev.engineOutstage?.on ?? nextModules.outstage),
              invertL: toBool(m.outstage.invertL, prev.engineOutstage?.invertL ?? false),
              invertR: toBool(m.outstage.invertR, prev.engineOutstage?.invertR ?? false),
              delayL: toNum(m.outstage.delayL, prev.engineOutstage?.delayL ?? 0),
              delayR: toNum(m.outstage.delayR, prev.engineOutstage?.delayR ?? 0),
              gainL: toNum(m.outstage.gainL, prev.engineOutstage?.gainL ?? 0),
              gainR: toNum(m.outstage.gainR, prev.engineOutstage?.gainR ?? 0),
              restNeutral:
                m.modules?.outstage === undefined || m.outstage.invertR === undefined ? null : outstageRestNeutral(m.outstage),
            }
          : prev.engineOutstage;
      const outstageAutoOn =
        m.outstage && nextZone === 0 && engineOutstage
          ? nextOutstageAutoOn(prev.outstageAutoOn, engineOutstage)
          : prev.outstageAutoOn;
      if (outstageAutoOn !== prev.outstageAutoOn) writeOutstageAutoOn(outstageAutoOn);

      set({
        hasEngineState: true,
        eqUndoEpoch: externalEqChanged ? prev.eqUndoEpoch + 1 : prev.eqUndoEpoch,
        caps: Array.isArray(m.caps) ? m.caps : prev.caps,
        admin: typeof m.admin === "boolean" ? m.admin : prev.admin,
        outputSinks: Array.isArray(m.outputSinks) ? m.outputSinks : prev.outputSinks,
        currentSink: typeof m.currentSink === "string" ? m.currentSink : prev.currentSink,
        editZone: nextZone,
        modules: nextModules,
        ab: nextAb,
        eqMode: typeof m.eqMode === "number" ? m.eqMode : prev.eqMode,
        eqLowBands:
          typeof m.eqLowBands === "number" ? (m.eqLowBands ? 1 : 0) : typeof m.eqMode === "number" ? null : prev.eqLowBands,
        decramp: typeof m.decramp === "number" ? m.decramp : prev.decramp,
        // A zóna-state-ben nincs maxQuality és quality (csak a fő láncra jönnek): ilyenkor marad az előző
        maxQuality: parseMaxQuality(m.maxQuality) ?? prev.maxQuality,
        quality: parseQualityState(m.quality) ?? prev.quality,
        // Megjött a motor quality-állapota: a választó innen veszi a kijelölést, a várakozás véget ér
        ...(parseQualityState(m.quality) ? { liveCapPending: null } : {}),
        preamp: nextPreamp,
        preampOrigin: nextPreampOrigin,
        eqSplit,
        bands: nextBands,
        bandsR: nextBandsR,
        selectedBandIndex: selIdx,
        crossfeedPreset:
          typeof m.crossfeedPreset === "number" ? m.crossfeedPreset : prev.crossfeedPreset,
        crossfeed: m.crossfeed
          ? {
              fcut: toNum(m.crossfeed.fcut, prev.crossfeed.fcut),
              feed: toNum(m.crossfeed.feed, prev.crossfeed.feed),
            }
          : prev.crossfeed,
        convolver: m.convolver
          ? {
              irWidth: toNum(m.convolver.irWidth, prev.convolver.irWidth),
              autogain: toBool(m.convolver.autogain, prev.convolver.autogain),
              dry: toNum(m.convolver.dry, prev.convolver.dry),
              wet: toNum(m.convolver.wet, prev.convolver.wet),
              inputGain: toNum(m.convolver.inputGain, prev.convolver.inputGain),
              outputGain: toNum(m.convolver.outputGain, prev.convolver.outputGain),
            }
          : prev.convolver,
        ir: m.ir !== undefined ? m.ir : prev.ir,
        irMissingId: m.ir ? null : prev.irMissingId,
        limiter: m.limiter
          ? {
              mode: toNum(m.limiter.mode, prev.limiter.mode),
              oversampling: toNum(m.limiter.oversampling, prev.limiter.oversampling),
              dither: toNum(m.limiter.dither, prev.limiter.dither),
              threshold: toNum(m.limiter.threshold, prev.limiter.threshold),
              lookahead: toNum(m.limiter.lookahead, prev.limiter.lookahead),
              attack: toNum(m.limiter.attack, prev.limiter.attack),
              release: toNum(m.limiter.release, prev.limiter.release),
              stereoLink: toNum(m.limiter.stereoLink, prev.limiter.stereoLink),
              boost: toBool(m.limiter.boost, prev.limiter.boost),
              inputGain: toNum(m.limiter.inputGain, prev.limiter.inputGain),
              outputGain: toNum(m.limiter.outputGain, prev.limiter.outputGain),
              alr: toBool(m.limiter.alr, prev.limiter.alr),
              alrAttack: toNum(m.limiter.alrAttack, prev.limiter.alrAttack),
              alrRelease: toNum(m.limiter.alrRelease, prev.limiter.alrRelease),
              alrKnee: toNum(m.limiter.alrKnee, prev.limiter.alrKnee),
              alrKneeSmooth: toNum(m.limiter.alrKneeSmooth, prev.limiter.alrKneeSmooth),
            }
          : prev.limiter,
        loudness: m.loudness
          ? {
              volume: toNum(m.loudness.volume, prev.loudness.volume),
              std: toNum(m.loudness.std, prev.loudness.std),
              mode: toNum(m.loudness.mode, prev.loudness.mode),
              approx: toNum(m.loudness.approx, prev.loudness.approx),
              hclip: toBool(m.loudness.hclip, prev.loudness.hclip),
              hclipRange: toNum(m.loudness.hclipRange, prev.loudness.hclipRange),
              inputGain: toNum(m.loudness.inputGain, prev.loudness.inputGain),
              outputGain: toNum(m.loudness.outputGain, prev.loudness.outputGain),
            }
          : prev.loudness,
        bass: m.bass
          ? {
              amount: toNum(m.bass.amount, prev.bass.amount),
              harmonics: toNum(m.bass.harmonics, prev.bass.harmonics),
              scope: toNum(m.bass.scope, prev.bass.scope),
              blend: toNum(m.bass.blend, prev.bass.blend),
              floorActive: toBool(m.bass.floorActive, prev.bass.floorActive),
              floor: toNum(m.bass.floor, prev.bass.floor),
              listen: toBool(m.bass.listen, prev.bass.listen),
              inputGain: toNum(m.bass.inputGain, prev.bass.inputGain),
              outputGain: toNum(m.bass.outputGain, prev.bass.outputGain),
            }
          : prev.bass,
        stereo: m.stereo
          ? {
              mode: toNum(m.stereo.mode, prev.stereo.mode),
              stereoBase: toNum(m.stereo.stereoBase, prev.stereo.stereoBase),
              stereoPhase: toNum(m.stereo.stereoPhase, prev.stereo.stereoPhase),
              balanceIn: toNum(m.stereo.balanceIn, prev.stereo.balanceIn),
              balanceOut: toNum(m.stereo.balanceOut, prev.stereo.balanceOut),
              delay: toNum(m.stereo.delay, prev.stereo.delay),
              softclip: toBool(m.stereo.softclip, prev.stereo.softclip),
              scLevel: toNum(m.stereo.scLevel, prev.stereo.scLevel),
              mutel: toBool(m.stereo.mutel, prev.stereo.mutel),
              muter: toBool(m.stereo.muter, prev.stereo.muter),
              phasel: toBool(m.stereo.phasel, prev.stereo.phasel),
              phaser: toBool(m.stereo.phaser, prev.stereo.phaser),
              slev: toNum(m.stereo.slev, prev.stereo.slev),
              sbal: toNum(m.stereo.sbal, prev.stereo.sbal),
              mlev: toNum(m.stereo.mlev, prev.stereo.mlev),
              mpan: toNum(m.stereo.mpan, prev.stereo.mpan),
              dry: toNum(m.stereo.dry, prev.stereo.dry),
              wet: toNum(m.stereo.wet, prev.stereo.wet),
              inputGain: toNum(m.stereo.inputGain, prev.stereo.inputGain),
              outputGain: toNum(m.stereo.outputGain, prev.stereo.outputGain),
            }
          : prev.stereo,
        monoBass: m.monoBass
          ? {
              subsonicHz: ((hz) => (settledSwitch("subsonic", hz > 0) === hz > 0 ? hz : prev.monoBass.subsonicHz))(
                toNum(m.monoBass.subsonicHz, prev.monoBass.subsonicHz)
              ),
              amount: toNum(m.monoBass.amount, prev.monoBass.amount),
              freqHz: toNum(m.monoBass.freqHz, prev.monoBass.freqHz),
              mode: typeof m.monoBass.mode === "number" ? m.monoBass.mode : undefined,
              subMode: typeof m.monoBass.subMode === "number" ? m.monoBass.subMode : undefined,
            }
          : prev.monoBass,
        monoRuntime: m.monoBass ? toMonoRuntime(m.monoBass) : prev.monoRuntime,
        subsonicEngineHz:
          m.monoBass && typeof m.monoBass.subsonicHz === "number" ? m.monoBass.subsonicHz : prev.subsonicEngineHz,
        subsonicLastHz: rememberSubsonic(toNum(m.monoBass?.subsonicHz, 0), prev.subsonicLastHz),
        // Ha a motor korábban már visszaigazolta a szobaméréssel beállított értéket, és azóta máshonnan (pl. távirányító)
        // más értékre állt át, a visszavonási pillanatkép érvénytelenné válik: a kézi beállítás az erősebb.
        subsonicUndo: (() => {
          const nextHz =
            m.monoBass && typeof m.monoBass.subsonicHz === "number" ? m.monoBass.subsonicHz : prev.subsonicEngineHz;
          if (
            prev.subsonicUndo?.appliedHz !== undefined &&
            prev.subsonicEngineHz === prev.subsonicUndo.appliedHz &&
            nextHz !== null &&
            nextHz !== prev.subsonicUndo.appliedHz
          ) {
            writeSubsonicUndo(null);
            return null;
          }
          return prev.subsonicUndo;
        })(),
        // S10-M3: csak a fő lánc state-jében jön; a zóna-state-ben hiányzik, ilyenkor marad az előző
        phaseSmooth: ((ps) => (ps && settledSwitch("phaseSmooth", ps.enabled) === ps.enabled ? ps : prev.phaseSmooth))(
          parsePhaseSmoothState(m.phase_smooth)
        ),
        autogain: m.autogain
          ? {
              target: toNum(m.autogain.target, prev.autogain.target),
              maxGain: toNum(m.autogain.maxGain, prev.autogain.maxGain),
            }
          : prev.autogain,
        outstage: m.outstage
          ? {
              delayL: toNum(m.outstage.delayL, prev.outstage.delayL),
              delayR: toNum(m.outstage.delayR, prev.outstage.delayR),
              gainL: toNum(m.outstage.gainL, prev.outstage.gainL),
              gainR: toNum(m.outstage.gainR, prev.outstage.gainR),
              invertL: toBool(m.outstage.invertL, prev.outstage.invertL),
              invertR: toBool(m.outstage.invertR, prev.outstage.invertR),
              dither: toNum(m.outstage.dither, prev.outstage.dither),
              bits: toNum(m.outstage.bits, prev.outstage.bits) === 16 ? 16 : 24,
            }
          : prev.outstage,
        engineOutstage,
        outstageAutoOn,
        magic: m.magic
          ? {
              amount: toNum(m.magic.amount, prev.magic.amount),
              character: toNum(m.magic.character, prev.magic.character),
              content: toNum(m.magic.content, prev.magic.content),
              compare: toBool(m.magic.compare, prev.magic.compare),
            }
          : prev.magic,
        harmonics: parseHarmonics(m.harmonics, prev.harmonics),
        compressor: parseCompressor(m.compressor, prev.compressor),
        presetsDoc: nextPresets,
      });

      // Az első állapot (csatlakozás) és a más klienstől jött EQ-váltás után a nézet a görbéhez igazodik („Auto”)
      if (!prev.hasEngineState || externalEqChanged) get().autoFitEqView();

      if (m.reason === "full" || m.reason === "zone" || Array.isArray(m.bands)) {
        const seq = nextEqSeq();
        set({ lastEqSeq: seq });
        sendEngineMessage({ type: "get_eq_response", seq });
      }
      if (m.reason === "full" && nextZone === 0) runStateWaiters();
      return;
    }

    if (msg.type === "profile_loaded") {
      const m = msg as ProfileLoadedMessage;
      if (profileLoadTimer) clearTimeout(profileLoadTimer);
      profileLoadTimer = null;
      const name = String(m.name ?? "");
      if (!m.ok) {
        const known = ["missing", "measuring", "ir_missing"].includes(m.error ?? "");
        profileToast(known ? `chainp.err.${m.error}` : "chainp.err.other", { name }, "error");
        return;
      }
      // A motor a válasz előtt már elküldte az új állapotot (`sync`): a sávok, a modulok és az aktív név onnan jöttek
      const p = get().presetsDoc.presets[name];
      set((s) => ({
        presetNotice: p ? overLimitNoticeOf(p) : null,
        preampOrigin: Math.abs(s.preamp) < 0.01 ? "clean" : "profile",
      }));
      profileToast(m.chain ? "chainp.loaded" : "chainp.loadedToneOnly", { name }, m.chain ? "ok" : "warn");
      return;
    }

    if (msg.type === "status") {
      const m = msg as EngineStatusMessage;
      const patch: Partial<DspState> = {};
      if (typeof m.gr === "number") patch.limiterGr = m.gr;
      if (m.magic && typeof m.magic === "object") patch.magicDiag = m.magic;
      const harmLatency = typeof m.harmonics?.latencyMs === "number" ? m.harmonics.latencyMs : null;
      if (harmLatency !== get().harmonicsLatencyMs) patch.harmonicsLatencyMs = harmLatency;
      if (Array.isArray(m.outputSinks)) patch.outputSinks = m.outputSinks;
      if (typeof m.currentSink === "string") patch.currentSink = m.currentSink;
      if (Object.keys(patch).length > 0) set(patch);
      return;
    }

    if (msg.type === "multiout") {
      const got = (msg as { status?: MultiOutStatus }).status;
      if (got && typeof got === "object") {
        const prev = get();
        const status = multioutIsLate() && prev.multiout ? { ...got, enabled: prev.multiout.enabled } : got;
        const resetZone =
          !status.enabled || status.mode !== "zones" || (status.outputs?.length ?? 0) <= 1;
        set({
          multiout: status,
          wayEqError: null,
          editZone: resetZone ? 0 : prev.editZone,
        });
        // A Kimenetek kapcsoló állapot nélkül megnyomva: a kért állás most megy ki (F6)
        const want = pendingMultioutEnable;
        pendingMultioutEnable = null;
        if (want !== null && Boolean(status.enabled) !== want) {
          get().updateMultiout({ ...status, enabled: want });
        }
      }
      return;
    }

    if (msg.type === "way_eq_error") {
      const errMsg = (msg as { message?: string; error?: string }).message || (msg as { error?: string }).error || "invalid_params";
      set({ wayEqError: errMsg });
      return;
    }

    // Az élő korlát üzemmódjának hibája: a választó nem mutat átállást (a kijelölés a state-ből jön), csak hibasort.
    // A távoli (nem admin) tiltásról a rendszer-store ad üzenetet; itt csak a várakozás ér véget.
    if (msg.type === "error" && get().liveCapPending) {
      const err = (msg as { error?: string }).error;
      if (err === "live_cap" || err === "live_cap_mode") set({ liveCapPending: null, liveCapError: true });
      else if (err === "remote") set({ liveCapPending: null });
      return;
    }

    if (msg.type === "ir_stored") {
      const m = msg as IrStoredMessage;
      settleIrProfiles(m.id, Boolean(m.ok));
      return;
    }

    if (msg.type === "ir_curve") {
      const curve = parseEngineIrCurve(msg);
      if (curve) {
          clearIrCurveReplyTimer();
          set({ irCurve: curve, irCurveStale: false, irCurveOutdated: false });
        }
      return;
    }

    if (msg.type === "ir_missing") {
      const id = String((msg as { id?: string }).id ?? "");
      set((s) => ({
        irMissingId: (heldSwitches.delete("convolver"), id),
        modules: { ...s.modules, convolver: false },
      }));
    }
  },

  resetEngineState: () => {
    releaseSwitches();
    forgetAsks();
    multioutAsks.open = 0;
    latestEqResponse = null;
    lastEqRespFitKey = "";
    useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
    set((s) => ({ hasEngineState: false, eqUndoEpoch: s.eqUndoEpoch + 1 }));
  },
  setSelectedModule: (mod) => set({ selectedModule: mod, moduleParamsOpen: true }),
  toggleModuleParams: (mod) =>
    set((s) =>
      s.selectedModule === mod
        ? { moduleParamsOpen: !s.moduleParamsOpen }
        : { selectedModule: mod, moduleParamsOpen: true }
    ),
  setStageMode: (mode) => set({ stageMode: mode }),
  setSpectrogramTab: (on) => {
    writeStorage(STORAGE_SPECTROGRAM_TAB, on ? "1" : "0");
    set((s) => ({ spectrogramTab: on, stageMode: on ? "spectrogram" : s.stageMode === "spectrogram" ? "curve" : s.stageMode }));
  },
  setSelectedBandIndex: (idx) => set({ selectedBandIndex: idx }),
  setEqActiveChannel: (ch) => {
    const before = get().eqActiveChannel;
    set((s) => {
      const list = ch === "R" && s.eqSplit ? s.bandsR : s.bands;
      return {
        eqActiveChannel: ch,
        selectedBandIndex: list.length > 0 ? 0 : -1,
      };
    });
    if (before !== ch) get().autoFitEqView();
  },
  setEqGraphOption: (patch) => {
    const wasAuto = get().eqAutoFit;
    const nextPatch =
      patch.eqZoomX !== undefined
        ? { ...patch, eqZoomX: clamp(patch.eqZoomX, 1, 8) }
        : patch;
    // Nagyítás kezdetén a most látott tengelyt tartjuk meg
    const s = get();
    const zoomStarts = s.eqZoomX <= 1.001 && (nextPatch.eqZoomX ?? 1) > 1.001;
    set(zoomStarts ? { ...nextPatch, eqHeldAxis: shownEqRange(s) } : nextPatch);
    // Az „Auto” bekapcsolásakor azonnal igazít (kivéve, ha ugyanez a hívás kifejezett tartományt is ad, pl. „Reset”)
    if (nextPatch.eqAutoFit === true && !wasAuto && nextPatch.eqDbRange === undefined) get().fitEqView();
  },

  setEqFreqRange: (range) => {
    saveFreqRange(range);
    set({ eqFreqRange: range, eqFreqRangePicked: true, eqHeldAxis: null, eqZoomX: 1, eqPanCenterU: 0.5 });
    get().autoFitEqView();
  },

  setShowBandLabelsEq: (show) => {
    writeStorage(STORAGE_BAND_LABELS_EQ, show ? "1" : "0");
    set({ showBandLabelsEq: show });
  },

  setEqFitAttn: (attn) => {
    if (get().eqFitAttn !== attn) set({ eqFitAttn: attn });
  },

  setEqDraggingBand: (dragging) => {
    const was = get().eqDraggingBand;
    if (was === dragging) return;
    // Húzás közben a tengely nem válthat a pötty alatt
    const hold = dragging && get().eqZoomX <= 1.001 ? { eqHeldAxis: shownEqRange(get()) } : {};
    set({ eqDraggingBand: dragging, ...hold });
    if (was && !dragging && get().eqAutoFit) {
      get().autoFitEqView();
    }
  },

  onEqResponse: (resp) => {
    latestEqResponse = resp;
    const mags = resp.mag ?? [];
    const magsR = resp.magR ?? [];
    const mid = mags.length > 0 ? mags[Math.floor(mags.length / 2)] : undefined;
    const midR = magsR.length > 0 ? magsR[Math.floor(magsR.length / 2)] : undefined;
    const key = `${resp.mode ?? ""}|${resp.sr ?? ""}|${resp.seq ?? ""}|${mags.length}|${mags[0]?.toFixed(2) ?? ""}|${mid?.toFixed(2) ?? ""}|${mags[mags.length - 1]?.toFixed(2) ?? ""}|${magsR.length}|${midR?.toFixed(2) ?? ""}`;
    if (key === lastEqRespFitKey) return;
    lastEqRespFitKey = key;
    if (!get().eqDraggingBand) get().autoFitEqView();
  },

  addComparePreset: (name) => {
    const s = get();
    if (s.compareCurves.length >= MAX_COMPARE_CURVES) return false;
    const entry = s.presetsDoc.presets[name];
    if (!entry) return false;
    const normL = entry.bands.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null);
    const normR =
      entry.eqSplit && Array.isArray(entry.bandsR)
        ? entry.bandsR.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null)
        : [];
    if (normL.length === 0 && normR.length === 0) return false;
    const id = `preset:${name}`;
    if (s.compareCurves.some((c) => c.id === id)) return false;
    const nextItem: CompareCurveEntry = {
      id,
      name,
      source: "preset",
      bands: normL,
      ...(entry.eqSplit && normR.length > 0 ? { eqSplit: true, bandsR: normR } : {}),
      preamp: typeof entry.preamp === "number" && Number.isFinite(entry.preamp) ? entry.preamp : 0,
      visible: true,
    };
    const nextList = [...s.compareCurves, nextItem];
    set({
      compareCurves: nextList,
      compareDiffTargetId: s.compareDiffTargetId ?? nextItem.id,
    });
    return true;
  },

  addCompareFile: (entry) => {
    const s = get();
    if (s.compareCurves.length >= MAX_COMPARE_CURVES) return false;
    if (entry.bands.length === 0 && (!entry.bandsR || entry.bandsR.length === 0)) return false;
    const id = `file:${Date.now()}:${Math.random().toString(36).slice(2, 7)}`;
    const nextItem: CompareCurveEntry = {
      ...entry,
      id,
      source: "file",
      visible: true,
    };
    const nextList = [...s.compareCurves, nextItem];
    set({
      compareCurves: nextList,
      compareDiffTargetId: s.compareDiffTargetId ?? nextItem.id,
    });
    return true;
  },

  removeCompareCurve: (id) => {
    set((s) => {
      const next = s.compareCurves.filter((c) => c.id !== id);
      const nextTarget =
        s.compareDiffTargetId === id ? (next[0]?.id ?? null) : s.compareDiffTargetId;
      return {
        compareCurves: next,
        compareDiffTargetId: nextTarget,
        compareDiffMode: next.length === 0 ? false : s.compareDiffMode,
      };
    });
  },

  toggleCompareCurveVisible: (id) => {
    set((s) => ({
      compareCurves: s.compareCurves.map((c) => (c.id === id ? { ...c, visible: !c.visible } : c)),
    }));
  },

  setCompareDiffMode: (on, targetId) => {
    set((s) => ({
      compareDiffMode: on && s.compareCurves.length > 0,
      compareDiffTargetId:
        targetId !== undefined ? targetId : (s.compareDiffTargetId ?? s.compareCurves[0]?.id ?? null),
    }));
  },

  clearCompareCurves: () => set({ compareCurves: [], compareDiffMode: false, compareDiffTargetId: null }),

  fitEqView: () => {
    const s = get();
    const axis = makeFreqAxis(shownEqRange(s));
    const { uMin, uMax } = visibleUBounds(s.eqZoomX, s.eqPanCenterU);
    const split = s.eqSplit;
    const activeR = split && s.eqActiveChannel === "R";
    const sr = engineSampleRate();
    const activeBands = activeR ? s.bandsR : s.bands;
    const ovState = useTargetOverlayStore.getState();
    const hpShown = headphoneMeasurementShown(ovState, useTargetLibrary.getState().items);
    const eqHidden = hpShown && !ovState.showEqWithMeasurement;
    let { lo, hi } = eqCurveExtent({
      activeBands,
      otherBands: split ? (activeR ? s.bands : s.bandsR) : null,
      preamp: s.preamp,
      axis,
      uMin,
      uMax,
      showCurve: hpShown || s.showEqCurve,
      sr,
      eqResponse: latestEqResponse,
      activeChannel: activeR ? "R" : "L",
      runMode: liveEqMode(s),
    });
    // J4 + J1: a látható célsáv (és várható görbe) terjedelmét is bevonjuk az `eqView.ts` módosítása nélkül
    if (hpShown || ovState.slots.some(Boolean)) {
      const overlay = computeEqTargetOverlay({
        slots: ovState.slots,
        activeSlot: ovState.activeSlot,
        tolerance: ovState.tolerance,
        norm: ovState.norm,
        tiltDbPerOct: ovState.tiltDbPerOct,
        libraryItems: useTargetLibrary.getState().items,
        remoteCurves: ovState.remoteCurves,
        room: readRoomMeasurementSnapshot(),
        ownHpCurve: ovState.ownHpCurve,
        activeEqBands: activeBands,
        eqSplit: split,
        eqActiveChannel: activeR ? "R" : "L",
        eqEnabled: s.modules.eq,
        sampleRate: sr,
        filterResponse: liveFilterResponse(s.modules.convolver, s.ir, s.irCurve, split ? (activeR ? "R" : "L") : "both"),
        soloMeasurement: true,
        smoothed: ovState.smoothed,
      });
      const ovExt = computeOverlayExtent(
        overlay,
        axis.toF(uMin),
        axis.toF(uMax),
        sr / 2,
        ovState.visibility,
        ovState.diffStyle
      );
      if (ovExt && eqHidden) {
        // Az EQ görbéje nincs a képen: a skála csak a látható görbékhez igazodik
        ({ lo, hi } = ovExt);
      } else if (ovExt) {
        if (ovExt.lo < lo) lo = ovExt.lo;
        if (ovExt.hi > hi) hi = ovExt.hi;
      }
    }
    const v = fitDbView(lo, hi);
    set({ eqDbRange: v.range, eqDbCenter: v.center, eqFitAttn: false });
  },

  autoFitEqView: () => {
    const s = get();
    if (s.eqAutoFit && !s.eqDraggingBand) s.fitEqView();
  },

  setWfOption: (patch) => {
    if (patch.wfOn !== undefined) writeStorage("aqulify_wf_on", patch.wfOn ? "1" : "0");
    if (patch.wfLevel !== undefined) writeStorage("aqulify_wf_level4", String(patch.wfLevel));
    if (patch.wfFlowUp !== undefined) writeStorage("aqulify_wf_flow", patch.wfFlowUp ? "up" : "down");
    if (patch.wfKeystone !== undefined) writeStorage("aqulify_wf_keystone", String(patch.wfKeystone));
    if (patch.wfFade !== undefined) writeStorage("aqulify_wf_fade", String(patch.wfFade));
    set(patch);
  },

  setAnalogMachine: (machine) => {
    saveAnalogMachine(machine);
    set({ analogMachine: machine });
  },
  setAnalogStyle: (machine, style) => {
    // csak a géphez választható stílus (a még nem kész „Fotó – élő” nem kerülhet be: nem lehet üres keret)
    if (!isAnalogStyleForMachine(machine, style)) return;
    const next = { ...get().analogStyles, [machine]: style };
    saveAnalogStyles(next);
    set({ analogStyles: next });
  },
  setVuRef: (ref) => {
    saveVuRef(ref);
    set({ vuRef: ref });
  },
  setVisualActive: (kind) => {
    const next: VisualSettings = { ...get().visual, active: kind };
    saveVisualSettings(next);
    set({ visual: next });
  },
  setVisualPalette: (kind, palette) => {
    const cur = get().visual;
    const next: VisualSettings = {
      ...cur,
      palettes: { ...cur.palettes, [kind]: palette },
    };
    saveVisualSettings(next);
    set({ visual: next });
  },
  setVisualOption: (patch) => {
    const next: VisualSettings = { ...get().visual, ...patch };
    saveVisualSettings(next);
    set({ visual: next });
  },

  setModuleEnabled: (mod, enabled) => {
    if (mod === "limiter") guardLog.limiterAt = 0; // a védelem utána jegyzi be magát
    if (mod === "mono") set({ monoRuntime: null }); // a régi késleltetés már nem érvényes
    if (mod === "outstage" && get().outstageAutoOn !== null) {
      set({ outstageAutoOn: null }); // innentől a felhasználó kapcsolója dönt
      writeOutstageAutoOn(null);
    }
    if (mod === "outputs") {
      const mo = get().multiout;
      if (!mo) {
        // Még nincs több kimenet állapot: lekérjük, és a kért állást a válasz (multiout) érkezésekor küldjük el,
        // így az első kattintás sem vész el (F6).
        pendingMultioutEnable = enabled;
        multioutSent();
        sendEngineMessage({ type: "get_multiout" });
        return;
      }
      pendingMultioutEnable = null;
      get().updateMultiout({ ...mo, enabled });
      return;
    }

    if (mod === "subsonic") {
      holdSwitch("subsonic", enabled);
      const { monoBass, subsonicLastHz, caps } = get();
      if (!enabled) get().setMono({ subsonicHz: 0 });
      else {
        if (monoBass.subsonicHz <= 0) get().setMono({ subsonicHz: subsonicOnHz(subsonicLastHz, caps) });
        // A módválasztó előtti motor csak bekapcsolt Mono mellett vág
        if (monoBass.subMode === undefined && !get().modules.mono) get().setModuleEnabled("mono", true);
      }
      // A motor a set_mono után nem küld állapotot; a késleltetés és a szobamérés „szól” felirata a válaszából jön
      askEngineState();
      return;
    }

    const magicCompareWas = mod === "magic" && !enabled && get().magic.compare;
    holdSwitch(mod, enabled);
    if (!enabled) holdSwitch(`ab.${mod === "convolver" ? "conv" : mod}`, false);
    if (enabled && (mod === "eq" || mod === "convolver")) {
      holdSwitch(mod === "eq" ? "convolver" : "eq", false);
      holdSwitch(mod === "eq" ? "ab.conv" : "ab.eq", false);
    }

    set((s) => {
      const nextModules = { ...s.modules, [mod]: enabled };
      const nextAb = { ...s.ab };
      let nextMagic = s.magic;
      let nextHarmonics = s.harmonics;
      let nextCompressor = s.compressor;
      let nextBass = s.bass;
      // EQ <-> Convolver kölcsönös kizárás
      if (mod === "eq" && enabled) {
        nextModules.convolver = false;
        nextAb.conv = false;
      } else if (mod === "convolver" && enabled) {
        nextModules.eq = false;
        nextAb.eq = false;
      }
      if (!enabled) {
        if (mod === "eq") nextAb.eq = false;
        if (mod === "convolver") nextAb.conv = false;
        if (mod === "bass") {
          nextAb.bass = false;
          nextBass = { ...s.bass, listen: false };
        }
        if (mod === "mono") nextAb.mono = false;
        if (mod === "loudness") nextAb.loudness = false;
        if (mod === "stereo") nextAb.stereo = false;
        if (mod === "magic") nextMagic = { ...s.magic, compare: false };
        if (mod === "harmonics") nextHarmonics = { ...s.harmonics, compare: false, solo: 0 };
        if (mod === "compressor") nextCompressor = { ...s.compressor, compare: false };
      }
      return { modules: nextModules, ab: nextAb, magic: nextMagic, harmonics: nextHarmonics, compressor: nextCompressor, bass: nextBass };
    });

    sendEngineMessage({
      type: `set_module_${mod}`,
      val: enabled ? 1 : 0,
    });
    if (isChainModule(mod)) noteChainEdit(get, set, { modules: { [mod]: enabled ? 1 : 0 } });

    // A motor a Magic kikapcsolásakor nem törli az A/B állását (a többi modulét igen: `ws_bridge.hpp`, a
    // `set_module_*` ág „kikapcsolt modulnál az A/B is kikapcsol” sorai). A felület ezért maga küldi ki a meglévő
    // set_magic üzenettel, a kikapcsolás UTÁN, hogy közben ne szólaljon meg a feldolgozott jel.
    if (magicCompareWas) get().setMagic({ compare: false });
  },

  setModuleCompare: (mod, compare) => {
    holdSwitch(`ab.${mod}`, compare);
    set((s) => ({ ab: { ...s.ab, [mod]: compare } }));
    const typeMap: Record<keyof AbState, `set_${string}_compare`> = {
      eq: "set_eq_compare",
      conv: "set_conv_compare",
      bass: "set_bass_compare",
      mono: "set_mono_compare",
      loudness: "set_loudness_compare",
      stereo: "set_stereo_compare",
    };
    sendEngineMessage({ type: typeMap[mod], compare: compare ? 1 : 0 } as never);
  },

  setEditZone: (zone) => {
    const z = clamp(Math.round(zone), 0, 3);
    useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
    // A fő kimenet még el nem mentett sáv- és késleltetésmódosítása a váltás előtt mentődik
    if (z > 0) flushPendingPresetEdits();
    releaseSwitches();
    set((s) => ({ editZone: z, eqUndoEpoch: s.eqUndoEpoch + 1 }));
    sendEngineMessage({ type: "set_edit_zone", zone: z });
  },

  setEqMode: (mode, lowBands, guard = true) => {
    const val = clamp(Math.round(mode), 0, 3);
    const seq = nextEqSeq();
    const { eqLowBands: known, preamp: prevPreamp } = get();
    // Régebbi motor (known null) nem ismeri a mezőt: nem küldjük, és a felületen sem él
    const low = known === null ? null : (lowBands ?? known);
    const sendLow = known !== null && lowBands !== undefined ? { eqLowBands: lowBands } : {};
    set({ eqMode: val, eqLowBands: low, lastEqSeq: seq });
    sendEngineMessage({ type: "set_eq_mode", val, ...sendLow, seq });
    sendEngineMessage({ type: "get_eq_response", seq });
    // „Végig lineáris” mellett a szóló görbe csúcsa is más lehet: az előerősítés ehhez igazodik
    const patch = guard && (known === 1 || low === 1) ? preampGuardPatch(get()) : null;
    if (patch) {
      set(patch);
      sendEngineMessage({ type: "set_preamp", val: get().preamp });
      armLimiterAfterGuard(get, prevPreamp);
      schedulePresetAutosave(get, set);
    }
    // Az EQ-mód nem a profil hangolása: importált profilnál sem készül miatta új profil
    storePresetsDoc(
      set,
      docWithActivePatch(get(), (cur) =>
        cur.eqMode === val && (low === null || (cur.eqLowBands ?? 0) === low)
          ? null
          : { eqMode: val, ...(low === null ? {} : { eqLowBands: low }) }
      )
    );
  },

  setEqLowBands: (lowBands) => get().setEqMode(get().eqMode, lowBands),

  setDecramp: (val) => {
    const v = clamp(Math.round(val), 0, 3);
    const seq = nextEqSeq();
    set({ decramp: v, lastEqSeq: seq });
    sendEngineMessage({ type: "set_decramp", val: v, seq });
    sendEngineMessage({ type: "get_eq_response", seq });
  },

  setQualityTier: (tier) => {
    if (!get().quality) return; // régebbi motor, nincs quality state
    // Az új quality-t a motor state-válaszból kapjuk vissza; addig optimista frissítés a tier-re
    set((prev) => ({
      quality: prev.quality ? { ...prev.quality, tier, undo: true } : prev.quality,
    }));
    sendEngineMessage({ type: "set_quality_tier", tier });
  },

  setLiveCapMode: (mode) => {
    const cap = get().quality?.liveCap;
    // régebbi motor, vagy ezen a platformon nincs élő korlát: nem küld
    if (!cap || cap.reason === "unavailable" || !LIVE_CAP_MODES.includes(mode)) return;
    set({ liveCapPending: mode, liveCapError: false });
    sendEngineMessage({ type: "set_live_cap_mode", mode });
  },

  setLiveCapApp: (app, kind) => {
    if (!get().quality?.liveCap?.sources?.some((s) => s.app === app)) return;
    sendEngineMessage({ type: "set_live_cap_app", app, kind });
  },

  undoQualityTier: () => {
    if (!get().quality?.undo) return; // ha quality null vagy undo false: nem küld
    set((prev) => ({
      quality: prev.quality ? { ...prev.quality, undo: false } : prev.quality,
    }));
    sendEngineMessage({ type: "undo_quality_tier" });
  },

  setPreamp: (val, origin = "manual") => {
    if (!Number.isFinite(val)) return; // gépelés közben (pl. csak „-”)
    guardLog.preampAt = 0;
    const prevPreamp = get().preamp;
    const clamped = Number(clamp(val, -36, 12).toFixed(2));
    set({
      preamp: clamped,
      preampOrigin: Math.abs(clamped) < 0.01 ? "clean" : origin,
    });
    // Kézi érték: amíg az EQ nem klippel, ez marad; ha klippelne, a védelem automatikusra vált (4.x)
    const guard = preampGuardPatch(get());
    if (guard) set(guard);
    sendEngineMessage({ type: "set_preamp", val: get().preamp });
    armLimiterAfterGuard(get, prevPreamp);
    schedulePresetAutosave(get, set);
  },

  setEqSplit: (split) => {
    useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
    const prevPreamp = get().preamp;
    set((s) => {
      const nextBandsR = split && s.bandsR.length === 0 ? s.bands.map((b) => ({ ...b })) : s.bandsR;
      const next = {
        eqSplit: split,
        bandsR: nextBandsR,
        eqActiveChannel: split ? s.eqActiveChannel : ("L" as const),
        eqUndoEpoch: s.eqUndoEpoch + 1,
      };
      return { ...next, ...preampGuardPatch({ ...s, ...next }) };
    });
    const seq = sendEqNow(get());
    set({ lastEqSeq: seq });
    armLimiterAfterGuard(get, prevPreamp);
    schedulePresetAutosave(get, set);
    get().autoFitEqView();
  },

  updateActiveBands: (updater, immediate = false) => {
    const { preamp: prevPreamp, preampOrigin: prevOrigin } = get();
    set((s) => {
      const patch =
        s.eqSplit && s.eqActiveChannel === "R" ? { bandsR: updater(s.bandsR) } : { bands: updater(s.bands) };
      // A preamp a sávokkal együtt (ugyanabban a set_eq üzenetben) megy a motornak
      return { ...patch, ...preampGuardPatch({ ...s, ...patch }) };
    });
    if (get().preamp !== prevPreamp || get().preampOrigin !== prevOrigin) {
      guardLog.preampAt = ++guardLog.seq;
      guardLog.preamp = get().preamp;
    }
    armLimiterAfterGuard(get, prevPreamp);

    const flush = () => {
      const seq = sendEqNow(get());
      set({ lastEqSeq: seq });
    };
    if (immediate) {
      if (eqSendTimer) clearTimeout(eqSendTimer);
      eqSendTimer = null;
      flush();
    } else if (!eqSendTimer) {
      // A már futó időzítő nem indul újra: különben a 40 ms-nál sűrűbb mozdulatok a húzás végéig visszatartanák a küldést
      eqSendTimer = setTimeout(() => {
        eqSendTimer = null;
        flush();
      }, EQ_SEND_INTERVAL_MS);
    }
    schedulePresetAutosave(get, set);
  },

  addEqBand: (freq, gain = DEFAULT_EQ_BAND.gain) => {
    const s = get();
    const list = s.eqSplit && s.eqActiveChannel === "R" ? s.bandsR : s.bands;
    if (list.length >= 32) return;

    const f = freq ?? emptiestFreq(list);

    const newBand: EqBandPayload = {
      ...DEFAULT_EQ_BAND,
      freq: clamp(Math.round(f), 10, 24000),
      gain: Number(clamp(gain, -24, 24).toFixed(1)),
    };

    const nextIdx = list.length;
    get().updateActiveBands((prev) => [...prev, newBand], true);
    set({ selectedBandIndex: nextIdx });
    if (!get().modules.eq) {
      get().setModuleEnabled("eq", true);
    }
  },

  deleteSelectedBand: () => {
    const s = get();
    const channel: "L" | "R" = s.eqSplit && s.eqActiveChannel === "R" ? "R" : "L";
    const list = channel === "R" ? s.bandsR : s.bands;
    if (s.selectedBandIndex < 0 || s.selectedBandIndex >= list.length) return null;
    const deletedBand = list[s.selectedBandIndex]!;
    const undo: EqDeletedBandUndo = {
      epoch: s.eqUndoEpoch,
      activePreset: s.presetsDoc.active,
      eqSplit: s.eqSplit,
      channel,
      deletedIndex: s.selectedBandIndex,
      deletedBand: { ...deletedBand },
      prevEqOn: s.modules.eq,
    };
    const nextList = list.filter((_, i) => i !== s.selectedBandIndex);
    get().updateActiveBands(() => nextList, true);
    set({
      selectedBandIndex:
        nextList.length === 0 ? -1 : Math.min(s.selectedBandIndex, nextList.length - 1),
    });
    if (nextList.length === 0 && !s.eqSplit) {
      get().setModuleEnabled("eq", false);
    }
    return undo;
  },

  restoreDeletedBand: (undo) => {
    const s = get();
    // Érvénytelen, ha közben profilváltás, split-váltás, zónaváltás vagy külső motor-frissítés történt
    if (
      s.eqUndoEpoch !== undo.epoch ||
      s.presetsDoc.active !== undo.activePreset ||
      s.eqSplit !== undo.eqSplit
    ) {
      useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
      return "stale";
    }

    const isR = undo.eqSplit && undo.channel === "R";
    const curList = isR ? s.bandsR : s.bands;
    // 32 sávos motor-korlát ellenőrzése: nem lépjük túl
    if (curList.length >= MOTOR_MAX_EQ_BANDS) {
      return "full";
    }

    const insertIdx = clamp(undo.deletedIndex, 0, curList.length);
    const nextList = [
      ...curList.slice(0, insertIdx),
      { ...undo.deletedBand },
      ...curList.slice(insertIdx),
    ];

    if (eqSendTimer) {
      clearTimeout(eqSendTimer);
      eqSendTimer = null;
    }

    const sameChannelVisible = !s.eqSplit || s.eqActiveChannel === undo.channel;
    set((prev) => {
      const patch = isR ? { bandsR: nextList } : { bands: nextList };
      return {
        ...patch,
        ...preampGuardPatch({ ...prev, ...patch }),
        selectedBandIndex: sameChannelVisible ? insertIdx : prev.selectedBandIndex,
        eqUndoEpoch: prev.eqUndoEpoch + 1,
      };
    });

    const seq = sendEqNow(get());
    set({ lastEqSeq: seq });
    armLimiterAfterGuard(get, s.preamp);
    if (undo.prevEqOn && !get().modules.eq) {
      get().setModuleEnabled("eq", true);
    }
    schedulePresetAutosave(get, set);
    return "restored";
  },

  reduceEqBands: (targetCount) => {
    const s = get();
    const list = s.eqSplit && s.eqActiveChannel === "R" ? s.bandsR : s.bands;
    if (list.length <= 5) return null;
    const k = clamp(Math.round(targetCount), 1, list.length);
    const ranked = list.map((b, i) => ({ b, i, mag: Math.abs(b.gain) }));
    ranked.sort((a, b) => b.mag - a.mag);
    const kept = ranked
      .slice(0, k)
      .map((x) => x.b)
      .sort((a, b) => a.freq - b.freq);
    const dropped = ranked.slice(k);
    const maxDiff = dropped.reduce((acc, x) => Math.max(acc, x.mag), 0);
    get().updateActiveBands(() => kept, true);
    set({ selectedBandIndex: kept.length > 0 ? 0 : -1 });
    return { kept: kept.length, maxDiff: Number(maxDiff.toFixed(1)) };
  },

  applyCrossfeedPreset: (presetId, params) => {
    const s = get();
    // Csak a javasolt beállításon kívüli („Egyéni”) állapotot mentjük; A → B váltáskor az A előtti marad
    if (s.crossfeedPresetPrev === null && s.crossfeedPreset === CROSSFEED_CUSTOM_PRESET) {
      set({ crossfeedPresetPrev: { ...s.crossfeed } });
    }
    get().setCrossfeed(params, presetId);
  },

  revertCrossfeedPreset: () => {
    const prev = get().crossfeedPresetPrev;
    set({ crossfeedPresetPrev: null });
    // Ismeretlen előző állapot: a Crossfeednek nincs hatástalan értéke (azt a modul BE/KI kapcsolója adja, ahhoz
    // nem nyúlunk), ezért az értékek maradnak, és a kijelölés „Egyéni” lesz.
    get().setCrossfeed(prev ?? {}, CROSSFEED_CUSTOM_PRESET);
  },

  setCrossfeedManual: (patch) => {
    set({ crossfeedPresetPrev: null });
    get().setCrossfeed(patch, CROSSFEED_CUSTOM_PRESET);
  },

  setCrossfeed: (patch, preset) => {
    const next = { ...get().crossfeed, ...patch };
    const p = preset ?? defaultCrossfeedPreset(next.fcut, next.feed);
    set({ crossfeed: next, crossfeedPreset: p });
    sendEngineMessage({
      type: "set_crossfeed",
      fcut: next.fcut,
      feed: next.feed,
      preset: p,
    });
    noteChainEdit(get, set, { crossfeed: chainSection("crossfeed", { ...patch, preset: p }) });
  },

  setConvolver: (patch) => {
    const next = { ...get().convolver, ...patch };
    set({ convolver: next });
    sendEngineMessage({
      type: "set_convolver",
      irWidth: next.irWidth,
      autogain: next.autogain ? 1 : 0,
      dry: next.dry,
      wet: next.wet,
      inputGain: next.inputGain,
      outputGain: next.outputGain,
    });
    noteChainEdit(get, set, { convolver: chainSection("convolver", patch) });
  },

  uploadIr: (ir, saveAsProfile = false) => {
    // A konvolver bekapcsolása megelőzi az IR-t (mint a profilválasztásnál): a motor az IR után a küldőnek is
    // szétszórja az állapotot (`ws_bridge.hpp`: broadcast(buildStateMessage("ir"))), és ha a bekapcsolás csak utána
    // érne oda, az a kép még kikapcsolt konvolvert mutatna, a felület kapcsolója pedig „KI” maradna.
    get().setModuleEnabled("convolver", true);
    holdIrForProfile(ir);
    const id = computeIrContentId(ir.sr, ir.channels);
    if (saveAsProfile) {
      const aeis = buildAeisFrame(id, ir);
      sendEngineBinary(aeis);
      sendEngineMessage({ type: "ir_select", id });
      flushPendingPresetEdits(); // innentől az IR-profil az aktív
      const s = get();
      const baseName = ir.name.replace(/\.(wav|irs)$/i, "") || "IR";
      const pname = uniquePresetName(baseName, s.presetsDoc.presets);
      const nowIso = new Date().toISOString();
      const entry: PresetEntry = {
        kind: "ir",
        bands: [],
        preamp: 0,
        eqMode: s.eqMode,
        ir: { id, name: ir.name, sr: ir.sr, ch: ir.channels.length, frames: ir.frames },
        created: nowIso,
        updated: nowIso,
      };
      const nextDoc: PresetsDoc = {
        ...s.presetsDoc,
        active: pname,
        presets: { ...s.presetsDoc.presets, [pname]: entry },
      };
      set({ presetsDoc: nextDoc });
      persistPresetsToEngine(nextDoc);
    } else {
      const aeir = buildAeirFrame(ir);
      sendEngineBinary(aeir);
    }
  },

  registerIrProfile: (ir) => {
    const s = get();
    for (const [name, p] of Object.entries(s.presetsDoc.presets)) {
      if (p.kind === "ir" && p.ir?.id === ir.id) return name;
    }
    const pname = uniquePresetName(ir.name || "IR", s.presetsDoc.presets);
    const nowIso = new Date().toISOString();
    const entry: PresetEntry = {
      kind: "ir",
      bands: [],
      preamp: 0,
      eqMode: s.eqMode,
      ir: { id: ir.id, name: ir.name, sr: ir.sr, ch: ir.ch, frames: ir.frames },
      created: nowIso,
      updated: nowIso,
    };
    const nextDoc: PresetsDoc = { ...s.presetsDoc, presets: { ...s.presetsDoc.presets, [pname]: entry } };
    set({ presetsDoc: nextDoc });
    persistPresetsToEngine(nextDoc);
    return pname;
  },

  clearIr: () => {
    holdIrForProfile(null);
    set({ ir: null, irMissingId: null });
    // A megerősítő ablak ígérete: „A Convolver kikapcsol.” A motor clear_ir-je csak az IR-t üríti, ezért a
    // kikapcsolást a felület küldi, a modulkapcsolóval azonos (meglévő) set_module_convolver üzenettel.
    // Mindig megy, a felület saját kapcsolóállásától függetlenül, és a clear_ir ELŐTT: a clear_ir-re a motor a
    // küldőnek is állapotot szór (`ws_bridge.hpp`: broadcast(buildStateMessage("ir"))), annak már a kikapcsolt
    // konvolvert kell mutatnia.
    get().setModuleEnabled("convolver", false);
    sendEngineMessage({ type: "clear_ir" });
  },

  setLimiter: (patch) => {
    const next = { ...get().limiter, ...patch };
    set({ limiter: next });
    sendEngineMessage({
      type: "set_limiter",
      mode: next.mode,
      oversampling: next.oversampling,
      dither: next.dither,
      threshold: next.threshold,
      lookahead: next.lookahead,
      attack: next.attack,
      release: next.release,
      boost: next.boost ? 1 : 0,
      stereoLink: next.stereoLink,
      alr: next.alr ? 1 : 0,
      alrAttack: next.alrAttack,
      alrRelease: next.alrRelease,
      alrKnee: next.alrKnee,
      alrKneeSmooth: next.alrKneeSmooth,
      inputGain: next.inputGain,
      outputGain: next.outputGain,
    });
    noteChainEdit(get, set, { limiter: chainSection("limiter", patch) });
  },

  setLoudness: (patch) => {
    const next = { ...get().loudness, ...patch };
    set({ loudness: next });
    sendEngineMessage({
      type: "set_loudness",
      volume: next.volume,
      inputGain: next.inputGain,
      outputGain: next.outputGain,
      std: next.std,
      mode: next.mode,
      hclip: next.hclip ? 1 : 0,
      hclipRange: next.hclipRange,
      approx: next.approx,
    });
    noteChainEdit(get, set, { loudness: chainSection("loudness", patch) });
  },

  setBass: (patch) => {
    const next = { ...get().bass, ...patch };
    set({ bass: next });
    sendEngineMessage({
      type: "set_bass",
      amount: next.amount,
      harmonics: next.harmonics,
      scope: next.scope,
      floor: next.floor,
      blend: next.blend,
      floorActive: next.floorActive ? 1 : 0,
      listen: next.listen ? 1 : 0,
      inputGain: next.inputGain,
      outputGain: next.outputGain,
    });
    noteChainEdit(get, set, { bass: chainSection("bass", patch) });
  },

  setHarmonics: (patch) => {
    const next = mergeHarmonics(get().harmonics, patch);
    set({ harmonics: next });
    sendEngineMessage({ type: "set_harmonics", ...harmonicsFields(patch) });
    noteChainEdit(get, set, { harmonics: harmonicsForProfile(next) });
  },

  setHarmonicsBehaviour: (dynamics) => {
    const s = get();
    const { patch, eased } = behaviourPatch(s.harmonics, dynamics, s.harmonicsEased, s.presetsDoc.active);
    set({ harmonicsEased: eased });
    s.setHarmonics(patch);
  },

  setCompressor: (patch) => {
    const next = { ...get().compressor, ...patch };
    set({ compressor: next });
    sendEngineMessage({ type: "set_compressor", ...compressorFields(patch) });
    noteChainEdit(get, set, { compressor: compressorFields(next) });
  },

  setCompressorCompare: (compare) => {
    set((s) => ({ compressor: { ...s.compressor, compare } }));
    sendEngineMessage({ type: "set_compressor_compare", compare: compare ? 1 : 0 });
  },

  setHarmonicsCompare: (compare) => {
    set((s) => ({ harmonics: { ...s.harmonics, compare } }));
    sendEngineMessage({ type: "set_harmonics_compare", compare: compare ? 1 : 0 });
  },

  setStereo: (patch) => {
    const next = { ...get().stereo, ...patch };
    set({ stereo: next });
    sendEngineMessage({
      type: "set_stereo",
      inputGain: next.inputGain,
      outputGain: next.outputGain,
      balanceIn: next.balanceIn,
      balanceOut: next.balanceOut,
      softclip: next.softclip ? 1 : 0,
      mutel: next.mutel ? 1 : 0,
      muter: next.muter ? 1 : 0,
      phasel: next.phasel ? 1 : 0,
      phaser: next.phaser ? 1 : 0,
      mode: next.mode,
      slev: next.slev,
      sbal: next.sbal,
      mlev: next.mlev,
      mpan: next.mpan,
      stereoBase: next.stereoBase,
      delay: next.delay,
      scLevel: next.scLevel,
      stereoPhase: next.stereoPhase,
      dry: next.dry,
      wet: next.wet,
    });
    noteChainEdit(get, set, { stereo: chainSection("stereo", patch) });
  },

  applyMonoPreset: (preset, captureCurrent) => {
    const s = get();
    if (s.monoPresetPrev === null && captureCurrent) {
      const cur = s.monoBass;
      set({
        monoPresetPrev: {
          amount: cur.amount,
          freqHz: cur.freqHz,
          ...(preset.mode !== undefined && cur.mode !== undefined ? { mode: cur.mode } : {}),
        },
      });
    }
    get().setMono(preset);
  },

  revertMonoPreset: () => {
    const prev = get().monoPresetPrev;
    set({ monoPresetPrev: null });
    // Ismeretlen előző állapot: 0 % keverés (a jel változatlanul megy át), a határ és a mód marad
    get().setMono(prev ?? { amount: 0 });
  },

  setMonoManual: (patch) => {
    set({ monoPresetPrev: null });
    get().setMono(patch);
  },

  setMono: (patch) => {
    const prev = get().monoBass;
    const next = { ...prev, ...patch };
    // Mélyvágás- vagy módváltás után a korábban jelentett futásidejű állapot elavult
    const stale = next.subsonicHz !== prev.subsonicHz || next.mode !== prev.mode || next.subMode !== prev.subMode;
    // Ha a felhasználó máshol (pl. a Mélyvágás sorában) átállítja a mélyvágást, a szobamérés visszavonása már
    // ne nyúljon hozzá: a friss kézi beállítás az erősebb.
    const manualSubChange = !subsonicInternal && (patch.subsonicHz !== undefined || patch.subMode !== undefined);
    if (manualSubChange && get().subsonicUndo !== null) writeSubsonicUndo(null);
    set({
      monoBass: next,
      subsonicLastHz: rememberSubsonic(next.subsonicHz, get().subsonicLastHz),
      ...(stale ? { monoRuntime: null } : {}),
      ...(manualSubChange && get().subsonicUndo !== null ? { subsonicUndo: null } : {}),
    });
    sendEngineMessage({
      type: "set_mono",
      subsonic: next.subsonicHz,
      amount: next.amount,
      freq: next.freqHz,
      ...(next.mode === undefined ? {} : { mode: next.mode }),
      ...(next.subMode === undefined ? {} : { subMode: next.subMode }),
    });
    noteChainEdit(get, set, { monoBass: chainSection("monoBass", patch) });
  },

  setSubsonicHz: (hz) => {
    if (get().monoBass.subsonicHz > 0) get().setMono({ subsonicHz: hz });
    else set({ subsonicLastHz: rememberSubsonic(clampSubsonicHz(hz), get().subsonicLastHz) });
  },

  applySubsonicRecommendation: (hz, opts) => {
    const cur = get().monoBass;
    const clamped = clampSubsonicHz(hz);
    const existing = get().subsonicUndo;
    const snap: SubsonicSnapshot = existing
      ? {
          ...existing,
          appliedHz: clamped,
          ...(opts?.withRoom ? { withRoom: true } : {}),
        }
      : {
          subsonicHz: cur.subsonicHz,
          ...(cur.subMode === undefined ? {} : { subMode: cur.subMode }),
          appliedHz: clamped,
          ...(opts?.withRoom ? { withRoom: true } : {}),
        };
    set({ subsonicUndo: snap });
    writeSubsonicUndo(snap);
    subsonicInternal = true;
    try {
      get().setMono({ subsonicHz: clamped });
    } finally {
      subsonicInternal = false;
    }
    // A motor a set_mono után nem küld állapotot; a „szól” felirat a motor válaszából jön
    askEngineState();
  },

  undoSubsonicRecommendation: () => {
    const snap = get().subsonicUndo;
    if (!snap) return;
    set({ subsonicUndo: null });
    writeSubsonicUndo(null);
    subsonicInternal = true;
    try {
      get().setMono({ subsonicHz: snap.subsonicHz, ...(snap.subMode === undefined ? {} : { subMode: snap.subMode }) });
    } finally {
      subsonicInternal = false;
    }
    askEngineState();
  },

  editPhaseSmooth: (cfg) => {
    set({ phaseSmoothDraft: { enabled: cfg.enabled, sections: cfg.sections.map((s) => ({ ...s })) } });
  },

  commitPhaseSmooth: (cfg) => {
    const s = get();
    const src = cfg ?? s.phaseSmoothDraft;
    if (!src) return;
    // Zónás módban a motor elutasítja (`reason: "zone"`), régi motor nem ismeri: ilyenkor a piszkozat elvész
    if (s.phaseSmooth.blocked === "zones" || !s.caps.includes(PHASE_SMOOTH_CAP)) {
      set({ phaseSmoothDraft: null });
      return;
    }
    const next: PhaseSmoothConfig = { enabled: src.enabled, sections: src.sections.slice(0, 4).map(clampSection) };
    if (next.enabled !== s.phaseSmooth.enabled) holdSwitch("phaseSmooth", next.enabled);
    set({ phaseSmooth: { ...next, blocked: null }, phaseSmoothDraft: null });
    sendEngineMessage({ type: "set_phase_smooth", enabled: next.enabled, sections: next.sections });
    schedulePresetAutosave(get, set);
  },

  setAutogain: (patch) => {
    const next = { ...get().autogain, ...patch };
    set({ autogain: next });
    sendEngineMessage({
      type: "set_autogain",
      target: next.target,
      maxGain: next.maxGain,
    });
    noteChainEdit(get, set, { autogain: chainSection("autogain", patch) });
  },

  setOutstage: (patch) => {
    const next = { ...get().outstage, ...patch };
    set({ outstage: next, outstageAutoOn: null });
    writeOutstageAutoOn(null);
    sendEngineMessage({
      type: "set_outstage",
      delayL: next.delayL,
      delayR: next.delayR,
      gainL: next.gainL,
      gainR: next.gainR,
      invertL: next.invertL ? 1 : 0,
      invertR: next.invertR ? 1 : 0,
      dither: next.dither,
      bits: next.bits,
    });
    noteChainEdit(get, set, { outstage: chainSection("outstage", patch) });
    if (patch.delayL !== undefined || patch.delayR !== undefined) schedulePresetDelaySave(get, set);
  },

  // A két üzenet sorrendje: mindig a kikapcsolt modul értéke változik, így közben nem szól köztes állapot, és csak a
  // modulkapcsoló hallható. Azt a motor úsztatva váltja (aether_chain.hpp: osActiveA != osActiveB).
  invertRightWithModule: () => {
    get().setOutstage({ invertR: true });
    get().setModuleEnabled("outstage", true);
    set({ outstageAutoOn: "pending" });
  },
  undoInvertRightWithModule: () => {
    get().setModuleEnabled("outstage", false);
    get().setOutstage({ invertR: false });
  },

  setMagic: (patch) => {
    const next = { ...get().magic, ...patch };
    set({ magic: next });
    sendEngineMessage({
      type: "set_magic",
      amount: next.amount,
      compare: next.compare ? 1 : 0,
      character: next.character,
      content: next.content,
    });
    noteChainEdit(get, set, { magic: chainSection("magic", patch) });
  },

  requestMultiout: () => {
    multioutSent();
    sendEngineMessage({ type: "get_multiout" });
  },

  updateMultiout: (next) => {
    set({ multiout: next });
    multioutSent();
    sendEngineMessage({
      type: "set_multiout",
      enabled: next.enabled,
      mode: next.mode,
      slope: next.slope,
      crossovers: next.crossovers,
      outputs: next.outputs.map((o) => ({
        sink: o.sink,
        band: o.band,
        gain: o.gain,
        delay: o.delay,
        invert: o.invert,
        enabled: o.enabled,
        ...(o.way ? { way: o.way } : {}),
      })),
    });
  },

  openWayEq: (outputIndex) => set({ wayEqOutputIndex: outputIndex, wayEqError: null }),
  closeWayEq: () => set({ wayEqOutputIndex: null, wayEqError: null }),

  sendWayEq: (outputIndex, on, bands) => {
    set({ wayEqError: null });
    sendEngineMessage({
      type: "set_way_eq",
      output: outputIndex,
      on,
      bands,
    });
  },

  selectPreset: (name) => {
    const s = get();
    const p = s.presetsDoc.presets[name];
    if (!p) return;
    // A9: a láncos profilt a motor tölti be egyetlen lépésben (hangszín és lánc együtt, lágy felfutással). A felület addig a
    // régi profilt mutatja: az új állapot és az aktív név a motortól jön, az üzenet a `profile_loaded` után. Zóna
    // szerkesztésekor és régebbi motornál csak a hangszín megy, a mai úton.
    const hasChain = readProfileChain(p) !== null;
    if (hasChain && s.editZone === 0 && s.caps.includes(PROFILE_CHAIN_CAP)) {
      releaseSwitches();
      const edits = takePendingPresetEdits(s);
      useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
      if (edits && name !== s.presetsDoc.active) {
        // Az importált profil függő állítása új, „– egyedi” profilba kerül; az aktív a betöltésig a régi marad
        storePresetsDoc(set, { ...edits, active: s.presetsDoc.active });
      }
      if (profileLoadTimer) clearTimeout(profileLoadTimer);
      const noReply = () => {
        profileLoadTimer = null;
        profileToast("chainp.err.other", { name }, "error");
      };
      profileLoadTimer = setTimeout(noReply, ENGINE_REPLY_MAX_MS);
      if (sendEngineMessage({ type: "load_profile", name }) === false) {
        clearTimeout(profileLoadTimer);
        noReply();
      }
      return;
    }
    if (hasChain) profileToast(s.editZone > 0 ? "chainp.zoneToneOnly" : "chainp.oldEngine", { name }, "warn");
    // A még el nem mentett állítás a régi profilba kerül (importáltnál új, „– egyedi” profilba), az aktív viszont a most
    // választott lesz. Ugyanannak a profilnak az újratöltése visszaállítás: ott az állítás eldobandó.
    const pending = takePendingPresetEdits(s);
    const baseDoc = pending && name !== s.presetsDoc.active ? pending : s.presetsDoc;
    // A függőben lévő sávtörlés-visszavonás profilváltáskor törlődik
    useSystemStore.getState().dismissToastsByTag(EQ_BAND_UNDO_TOAST_TAG);
    const nextDoc: PresetsDoc = { ...baseDoc, active: name };
    set({ presetsDoc: nextDoc, presetNotice: null, eqUndoEpoch: s.eqUndoEpoch + 1 });
    persistPresetsToEngine(nextDoc);

    // S10-M3 (M2b): a profil fázissimítása; hiányzó mezőnél kikapcsolt, 0 szakasz. IR-profilnál is (a motor
    // `autoprofile::applyPreset`-je is az IR-ág előtt alkalmazza). Zónás módban a motor nem fogadja.
    if (s.caps.includes(PHASE_SMOOTH_CAP) && s.phaseSmooth.blocked !== "zones") {
      const ps = profilePhaseSmooth(p.phase_smooth);
      set({ phaseSmooth: { ...ps, blocked: null }, phaseSmoothDraft: null });
      sendEngineMessage({ type: "set_phase_smooth", enabled: ps.enabled, sections: ps.sections });
    }

    // Csatornánkénti késleltetés (delayLMs / delayRMs) alkalmazása a 4.0 applyPresetData szerint
    // Ha az előző profil hozta a mostani késleltetést, a késleltetés nélküli profilnál az azelőtti jön vissza
    const delay = presetDelay(p);
    const outNow = { on: s.modules.outstage, outstage: s.outstage };
    const delayMemory = s.editZone > 0 ? null : readDelayMemory();
    const restore = delay ? null : delayToRestore(delayMemory, outNow);
    if (s.editZone === 0) writeDelayMemory(delay ? rememberDelay(delayMemory, outNow, delay) : null);
    if (restore) {
      if (restore.turnOff) get().setModuleEnabled("outstage", false);
      get().setOutstage({ delayL: restore.delayL, delayR: restore.delayR });
      // A visszaállított érték nem az új profil állítása: nem mentődhet bele
      if (presetDelayTimer) clearTimeout(presetDelayTimer);
      presetDelayTimer = null;
    } else if (p.delayLMs !== undefined || p.delayRMs !== undefined) {
      const dL = Number.isFinite(Number(p.delayLMs)) ? Math.max(0, Math.min(50, Number(p.delayLMs))) : 0;
      const dR = Number.isFinite(Number(p.delayRMs)) ? Math.max(0, Math.min(50, Number(p.delayRMs))) : 0;
      if (dL > 0 || dR > 0) {
        get().setModuleEnabled("outstage", true);
      }
      get().setOutstage({ delayL: dL, delayR: dR });
    }

    if (p.kind === "ir" && p.ir?.id) {
      // A konvolver bekapcsolása (set_module_convolver) megelőzi az ir_select üzenetet,
      // hogy a motor state-szórása után a felület ne mutasson kikapcsolt konvolvert.
      get().setModuleEnabled("convolver", true);
      hearProcessed(get());
      sendEngineMessage({ type: "ir_select", id: p.ir.id });
      return;
    }

    const eqSplit = Boolean(p.eqSplit && Array.isArray(p.bandsR));
    const normL = p.bands.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null);
    const normR =
      eqSplit && p.bandsR
        ? p.bandsR.map((b) => normBand(b)).filter((b): b is EqBandPayload => b !== null)
        : [];
    const overLimitNotice = overLimitNoticeOf({ ...p, bands: normL, bandsR: normR, eqSplit });

    const preampVal = typeof p.preamp === "number" && Number.isFinite(p.preamp) ? p.preamp : 0;
    const eqModeVal = normEqMode(p.eqMode);
    // A mély sávok kezelése is a profilé; hiányzó mezőnél pontos (mint a motor `applyPreset`-jében)
    const lowBandsVal = s.eqLowBands === null ? null : p.eqLowBands ? 1 : 0;

    // A profil preampja marad, amíg az EQ nem klippel; ha kevés, a védelem lejjebb viszi (4.x: applyPresetData + drawEq)
    const loaded = {
      bands: normL,
      bandsR: normR,
      eqSplit,
      preamp: preampVal,
      preampOrigin: (Math.abs(preampVal) < 0.01 ? "clean" : "profile") as DspState["preampOrigin"],
      eqMode: eqModeVal,
      eqLowBands: lowBandsVal as DspState["eqLowBands"],
    };
    set({
      ...loaded,
      ...preampGuardPatch({ ...s, ...loaded }),
      eqActiveChannel: "L",
      selectedBandIndex: normL.length > 0 ? 0 : -1,
      presetNotice: overLimitNotice,
    });
    const seq = sendEqNow(get());
    set({ lastEqSeq: seq });
    sendEngineMessage({
      type: "set_eq_mode",
      val: eqModeVal,
      ...(lowBandsVal === null ? {} : { eqLowBands: lowBandsVal }),
      seq,
    });
    const eqOn = normL.length > 0 || (eqSplit && normR.length > 0);
    get().setModuleEnabled("eq", eqOn);
    // A bekapcsolt EQ kizárja a Konvolvert; sáv nélküli profilnál külön kell kikapcsolni, különben az előző (IR-)profil
    // impulzusválasza szólna tovább az új profil neve alatt
    if (!eqOn) get().setModuleEnabled("convolver", false);
    hearProcessed(get());
    // Negatív preampnál a limiter bekapcsol (4.x: armLimiterForProfile)
    if (get().preamp < 0 && !get().modules.limiter) get().setModuleEnabled("limiter", true);
    get().autoFitEqView();
  },

  savePresetAs: (name, withChain = false) => {
    if (withChain) {
      const zone = get().editZone > 0 || !get().caps.includes(PROFILE_CHAIN_CAP);
      const fail = () => profileToast("chainp.saveFailed", { name }, "error");
      if (zone) fail();
      else afterFreshState(() => savePresetNow(get, set, name, buildProfileChain(get())), fail);
      return;
    }
    savePresetNow(get, set, name);
  },

  saveChainToActive: () => {
    const name = get().presetsDoc.active;
    if (!name || get().editZone > 0 || !get().caps.includes(PROFILE_CHAIN_CAP)) return;
    const fail = () => profileToast("chainp.saveFailed", { name }, "error");
    afterFreshState(() => {
      flushPendingPresetEdits();
      const s = get();
      if (!s.presetsDoc.presets[name]) return fail();
      storePresetsDoc(set, docWithChain(s.presetsDoc, name, buildProfileChain(s)));
      set({ chainOwner: null, chainNoticeOpen: false });
      profileToast("chainp.saved", { name }, "ok");
    }, fail);
  },

  removeChainFromActive: () => {
    const { active, presets } = get().presetsDoc;
    if (!active || presets[active]?.chain === undefined) return;
    dropChainEdit();
    storePresetsDoc(set, docWithChain(get().presetsDoc, active, null));
    profileToast("chainp.removed", { name: active }, "ok");
  },

  renamePreset: (oldName, newName, opts) => {
    const s = get();
    if (!oldName || !(oldName in s.presetsDoc.presets)) return { ok: false, reason: "missing" };
    const clean = newName.trim().slice(0, 120);
    if (!clean) return { ok: false, reason: "empty" };
    if (clean === oldName) return { ok: false, reason: "same" };
    if (!opts?.allowUniqueSuffix && clean in s.presetsDoc.presets) {
      return { ok: false, reason: "duplicate" };
    }
    const restWithoutOld: Record<string, PresetEntry> = {};
    for (const [k, v] of Object.entries(s.presetsDoc.presets)) {
      if (k !== oldName) restWithoutOld[k] = v;
    }
    const finalName = opts?.allowUniqueSuffix ? uniquePresetName(clean, restWithoutOld) : clean;
    // Megőrizzük a profilok eredeti sorrendjét a listában
    const ordered: Record<string, PresetEntry> = {};
    for (const [k, v] of Object.entries(s.presetsDoc.presets)) {
      if (k === oldName) {
        ordered[finalName] = { ...v, updated: new Date().toISOString() };
      } else {
        ordered[k] = v;
      }
    }
    if (pendingChain?.profile === oldName) pendingChain.profile = finalName;
    const nextActive = s.presetsDoc.active === oldName ? finalName : s.presetsDoc.active;
    const nextChainOwner = s.chainOwner === oldName ? finalName : s.chainOwner;
    const nextDoc: PresetsDoc = { ...s.presetsDoc, active: nextActive, presets: ordered };
    set({ presetsDoc: nextDoc, chainOwner: nextChainOwner });
    persistPresetsToEngine(nextDoc);
    // Gyorsváltó, eszközhöz rendelés és automatikus profilváltás hivatkozásai is követik
    useQuickProfiles.getState().renameQuickProfile(oldName, finalName);
    notifyProfileRenamed(oldName, finalName);
    return { ok: true, finalName };
  },

  renameActivePreset: (newName) => {
    const oldName = get().presetsDoc.active;
    if (!oldName) return;
    get().renamePreset(oldName, newName, { allowUniqueSuffix: true });
  },

  deleteActivePreset: () => {
    const active = get().presetsDoc.active;
    if (active) get().deletePreset(active);
  },

  deletePreset: (name) => {
    const s = get();
    if (!Object.hasOwn(s.presetsDoc.presets, name)) return;
    const removed = s.presetsDoc.presets[name]!;
    const rest = { ...s.presetsDoc.presets };
    delete rest[name];
    // Ha IR-profil és más profil nem hivatkozik rá, töröljük a motorból is
    if (removed.kind === "ir" && removed.ir?.id) {
      const stillUsed = Object.values(rest).some((p) => p.ir?.id === removed.ir?.id);
      if (!stillUsed) {
        sendEngineMessage({ type: "ir_delete", id: removed.ir.id });
      }
    }
    const active = s.presetsDoc.active === name ? null : s.presetsDoc.active;
    const nextDoc: PresetsDoc = { ...s.presetsDoc, active, presets: rest };
    set({ presetsDoc: nextDoc });
    persistPresetsToEngine(nextDoc);
  },

  clearPresetNotice: () => set({ presetNotice: null }),

  setActiveProfileTarget: (target) => {
    const s = get();
    const active = s.presetsDoc.active;
    // Zónaszerkesztéskor a grafikon a zónáé, az aktív profil a fő kimeneté: a cél ilyenkor nem íródik a profilba
    if (!active || s.editZone > 0) return;
    const cur = s.presetsDoc.presets[active];
    if (!cur || sameProfileTarget(readProfileTarget(cur), target)) return;
    const entry: PresetEntry = { ...cur, updated: new Date().toISOString() };
    if (target) entry.target = target;
    else delete entry.target;
    const nextDoc: PresetsDoc = { ...s.presetsDoc, presets: { ...s.presetsDoc.presets, [active]: entry } };
    set({ presetsDoc: nextDoc });
    persistPresetsToEngine(nextDoc);
  },
}));

/** Az EQ-grafikon most látható tengelye (lásd eqChartRange). */
export function shownEqRange(s: DspState): FreqRangeId {
  return eqChartRange(s, headphoneMeasurementShown(useTargetOverlayStore.getState(), useTargetLibrary.getState().items));
}

/**
 * A grafikonon most látható cél a profil mezőjének alakjában (G3d). A saját célgörbe fajtájához a céltár kell
 * (a felület saját tárolójából, hálózat nélkül).
 */
function overlayProfileTarget(known: ProfileTarget | null): ProfileTarget | null {
  const o = useTargetOverlayStore.getState();
  if (o.slots.some((id) => id?.startsWith("lib:")) && !useTargetLibrary.getState().loaded) {
    useTargetLibrary.getState().reload();
  }
  return profileTargetFromSlots(o.slots, o.activeSlot, useTargetLibrary.getState().items, known);
}

/** Új, ebből az állapotból mentett profil mezői: a most látható cél, és fejhallgatós célnál a mérés azonosítója. */
function curveFieldsForNewProfile(): { target?: ProfileTarget; measurement?: ProfileMeasurement } {
  const target = overlayProfileTarget(null);
  const { active, presets } = useDspStore.getState().presetsDoc;
  const own = useTargetOverlayStore.getState().ownHeadphone;
  const known = active ? readProfileMeasurement(presets[active]) : null;
  const measurement = known && known.path === own?.path ? known : own;
  return {
    ...(target ? { target } : {}),
    ...(measurement && target?.kind !== "room" ? { measurement } : {}),
  };
}

function storeEntry(name: string, entry: PresetEntry): void {
  const doc = useDspStore.getState().presetsDoc;
  storePresetsDoc(useDspStore.setState, {
    ...doc,
    presets: { ...doc.presets, [name]: { ...entry, updated: new Date().toISOString() } },
  });
}

/**
 * Az AutoEq-listából betöltött profil célja és mérése, amikor a letöltés megjött. Közben átnevezett, törölt vagy másra
 * cserélt profilhoz nem nyúl, és a felhasználó időközben választott célját nem írja felül.
 */
export function patchProfileCurves(name: string, item: IndexItemLike, curves: AutoEqCurveSet, eqFor?: EqFor): void {
  const cur = useDspStore.getState().presetsDoc.presets[name];
  const known = readProfileMeasurement(cur);
  if (!cur || known?.path !== item.path || (!curves.targetName && !eqFor)) return;
  const id = `autoeq:${curves.targetName}`;
  const entry: PresetEntry = {
    ...cur,
    ...(curves.targetName
      ? {
          measurement: {
            name: item.name,
            path: item.path,
            source: item.source,
            ...(curves.exact ? { target: id } : { recommended: true }),
            ...(known.byName ? { byName: true } : {}),
          },
        }
      : {}),
    ...(eqFor ? { eqFor } : {}),
  };
  const target = readProfileTarget(cur);
  // Az ajánlott célt a pontos leváltja (újrapróbálás után); a felhasználó választása marad
  const guessed = known.recommended && target?.id === `autoeq:${recommendedTargetName(item)}`;
  if (eqFor?.state === "ok" && eqFor.id) {
    // Az a cél látszik, amelyikhez az EQ készült
    const kind = targetKindOfId(eqFor.id, useTargetLibrary.getState().items);
    if ((!target || guessed) && kind) entry.target = { id: eqFor.id, kind };
  } else if (curves.targetName && (!eqFor || (eqFor.claim === "exact" && !eqFor.state))) {
    // Ha a forrás célja nem ellenőrizhető vagy nincs görbéje, másik célt nem teszünk a helyére
    if (!target || (guessed && curves.exact)) entry.target = { id, kind: autoEqTargetKind(curves.targetName) };
  }
  storeEntry(name, entry);
}

/** Más forrású (OPRA) beállításhoz név alapján talált AutoEq-mérés a profilba. */
export function pairProfileMeasurement(name: string, item: IndexItemLike, sameVariant = false): void {
  const cur = useDspStore.getState().presetsDoc.presets[name];
  if (!cur) return;
  // Ha a mérés éppen annak a változatnak a mérése, nincs miért „más kivitelről” beszélni
  const eqFor = readEqFor(cur);
  if (eqFor && sameVariant) delete eqFor.variant;
  storeEntry(name, {
    ...cur,
    measurement: { name: item.name, path: item.path, source: item.source, byName: true },
    ...(eqFor ? { eqFor } : {}),
  });
}

/** Mérés felvétele az aktív, mérés nélküli profilhoz (a „Cél” menü gombja). Hamis: nincs olyan profil, amibe kerülhetne. */
export function setActiveProfileMeasurement(item: IndexItemLike): boolean {
  const { presetsDoc, editZone } = useDspStore.getState();
  const cur = presetsDoc.active ? presetsDoc.presets[presetsDoc.active] : undefined;
  if (!cur || editZone > 0) return false;
  storeEntry(presetsDoc.active!, { ...cur, measurement: { name: item.name, path: item.path, source: item.source } });
  return true;
}

/** Egyszeri átvétel jelzője: a frissítés előtt beállított cél az akkor aktív profilé lesz, nem vész el. */
export const PROFILE_TARGET_ADOPTED_KEY = "aqulify_profile_target_v1";

function adoptionDone(): boolean {
  try {
    return localStorage.getItem(PROFILE_TARGET_ADOPTED_KEY) === "1";
  } catch {
    return true;
  }
}

function markAdoptionDone(): void {
  try {
    localStorage.setItem(PROFILE_TARGET_ADOPTED_KEY, "1");
  } catch {
    // Tár nélkül az átvétel kimarad; a cél ilyenkor a profil szerint áll be
  }
}

function activeProfileTargetKey(s: DspState): string | null {
  const active = s.presetsDoc.active;
  if (!active || !s.presetsDoc.presets[active]) return null;
  return `${active}\n${JSON.stringify(readProfileTarget(s.presetsDoc.presets[active]))}`;
}

/** Igaz, amíg a profil célja kerül a grafikonra: ez nem felhasználói célválasztás, nem íródik vissza a profilba. */
let applyingProfileTarget = false;

// G3d: a cél a profillal vált. Profilváltáskor (itt, a motorban vagy másik kliensen) és amikor a profil célja máshol
// megváltozik, a grafikon a profil célját kapja; ha a profilnak nincs célja, a grafikonon sincs.
useDspStore.subscribe((s, prev) => {
  if (!s.hasEngineState) return;
  const first = !prev.hasEngineState;
  const key = activeProfileTargetKey(s);
  if (key === null || (!first && key === activeProfileTargetKey(prev))) return;
  const target = readProfileTarget(s.presetsDoc.presets[s.presetsDoc.active!]);
  if (first && !adoptionDone()) {
    if (!target && profileMismatch(s)) return; // P15: nem az aktív profil szól, a mostani cél nem az övé; legközelebb
    markAdoptionDone();
    // Az első indulás az új mezővel: a korábban beállított cél az aktív profilé lesz
    if (!target) {
      s.setActiveProfileTarget(overlayProfileTarget(null));
      return;
    }
  }
  // A grafikon már ezt mutatja (a változás éppen innen ment a profilba): a célhelyek sorrendje nem rendeződik át
  const o = useTargetOverlayStore.getState();
  const shownId = o.slots[o.activeSlot] ?? o.slots.find(Boolean) ?? null;
  const shownCompare = o.slots.filter((id) => id && id !== shownId).join("\n");
  if ((target?.id ?? null) === shownId && (target?.compare ?? []).join("\n") === shownCompare) return;
  applyingProfileTarget = true;
  try {
    useTargetOverlayStore.getState().applyProfileSlots(slotsFromProfileTarget(target));
  } finally {
    applyingProfileTarget = false;
  }
});

// A mérés is a profillal vált: a grafikonon az aktív profil fejhallgatójának mérése áll, vagy semmilyen
useDspStore.subscribe((s, prev) => {
  if (!s.hasEngineState) return;
  const { active, presets } = s.presetsDoc;
  const entry = active ? presets[active] : undefined;
  if (!entry) return;
  if (prev.hasEngineState && prev.presetsDoc.active === active && prev.presetsDoc.presets[active!] === entry) return;
  useTargetOverlayStore.getState().applyProfileMeasurement(readProfileMeasurement(entry));
});

// A felhasználó célt választ, töröl vagy másik helyet tesz aktívvá: a változás az aktív profilba kerül
useTargetOverlayStore.subscribe((o, prev) => {
  if (applyingProfileTarget || (o.slots === prev.slots && o.activeSlot === prev.activeSlot)) return;
  const s = useDspStore.getState();
  const active = s.presetsDoc.active;
  // P15: ha nem az aktív profil szól, a cél a most szóló hangoláshoz tartozik, a profil célja nem változhat miatta
  if (!s.hasEngineState || !active || profileMismatch(s)) return;
  s.setActiveProfileTarget(overlayProfileTarget(readProfileTarget(s.presetsDoc.presets[active])));
});

// J4 + J1: ha a célsáv beállításai változnak és az Auto skálaigazítás aktív, a nézet igazodjon
registerTargetOverlayChangeHook(() => {
  useDspStore.getState().autoFitEqView();
});

// G4-1: a ténylegesen szóló szűrő görbéjének kérése a motortól (caps „ir_curve”). Ha a motor nem tudja, vagy nem
// válaszol, a felület a saját mintáiból számol (`liveFilterResponse`).
let irCurveAskedFor: string | null = null;
let irCurveFilterKey: string | null = null;
let irCurveTimer: ReturnType<typeof setTimeout> | null = null;
/** Ennyi nyugalom után kérjük újra a görbét, ha csak egy beállítás változott (csúszkahúzásnál csak a végén). */
export const IR_CURVE_SETTLE_MS = 400;
/** Ennyi ideig várunk az újrakért görbére; utána a felirat azt mondja, hogy a görbe a korábbi beállításé. */
export const IR_CURVE_REPLY_MS = 5000;
let irCurveReplyTimer: ReturnType<typeof setTimeout> | null = null;

function clearIrCurveReplyTimer(): void {
  if (irCurveReplyTimer !== null) clearTimeout(irCurveReplyTimer);
  irCurveReplyTimer = null;
}

function clearIrCurveTimer(): void {
  if (irCurveTimer !== null) clearTimeout(irCurveTimer);
  irCurveTimer = null;
}

function setIrCurveStale(stale: boolean): void {
  const s = useDspStore.getState();
  // Új várakozás vagy a jelölés törlése: a „korábbi beállításé” állapot is megszűnik
  if (s.irCurveStale !== stale || s.irCurveOutdated) useDspStore.setState({ irCurveStale: stale, irCurveOutdated: false });
}

/**
 * A motor nem szól, ha a szűrő görbéje a kimenet rátája, a Convolver szélessége vagy automatikus szintje miatt
 * változik, és a görbe azonosítói (name, sr, channels) ilyenkor ugyanazok maradnak. Ezért a kérés kulcsában ezek is
 * benne vannak. Másik szűrőnél azonnal kérünk; beállítás változásánál a nyugalom után, és a régi görbe addig
 * „frissítés” jelöléssel látszik (`irCurveStale`).
 */
function syncIrCurveRequest(): void {
  const s = useDspStore.getState();
  if (!s.hasEngineState || !s.ir || !s.modules.convolver || !s.caps.includes(IR_CURVE_CAP)) {
    clearIrCurveTimer();
    if (!s.hasEngineState) {
      irCurveAskedFor = null;
      irCurveFilterKey = null;
    }
    return;
  }
  const filterKey = `${s.ir.name}|${s.ir.sr}|${s.ir.channels}|${s.ir.frames}`;
  const key = `${filterKey}|${useAppStore.getState().sampleRate ?? 0}|${s.convolver.irWidth}|${s.convolver.autogain}`;
  if (irCurveAskedFor === key) {
    // Visszaállt arra, amire a görbét kértük (pl. a csúszka visszahúzva): nincs mit frissíteni
    if (irCurveTimer !== null) {
      clearIrCurveTimer();
      setIrCurveStale(false);
    }
    return;
  }
  if (irCurveFilterKey !== filterKey) {
    clearIrCurveTimer();
    irCurveFilterKey = filterKey;
    irCurveAskedFor = key;
    sendEngineMessage({ type: "ir_curve_get" });
    return;
  }
  clearIrCurveTimer();
  irCurveTimer = setTimeout(() => {
    irCurveTimer = null;
    const now = useDspStore.getState();
    if (!now.hasEngineState || !now.ir || !now.modules.convolver || !now.caps.includes(IR_CURVE_CAP)) return;
    irCurveAskedFor = `${irCurveFilterKey}|${useAppStore.getState().sampleRate ?? 0}|${now.convolver.irWidth}|${now.convolver.autogain}`;
    sendEngineMessage({ type: "ir_curve_get" });
    clearIrCurveReplyTimer();
    irCurveReplyTimer = setTimeout(() => {
      irCurveReplyTimer = null;
      if (useDspStore.getState().irCurveStale) useDspStore.setState({ irCurveOutdated: true });
    }, IR_CURVE_REPLY_MS);
  }, IR_CURVE_SETTLE_MS);
  clearIrCurveReplyTimer();
  setIrCurveStale(true);
}
useDspStore.subscribe(syncIrCurveRequest);
useAppStore.subscribe((s, prev) => {
  if (s.sampleRate !== prev.sampleRate) syncIrCurveRequest();
});

/**
 * A9: melyik láncos profil után szól lánc nélküli profil („Zene: csak hangszín…” sáv). Az aktív név változását nézi, ezért a
 * telefon, egy másik gép vagy a motor (automatikus profil) váltását is követi. Az első állapot (csatlakozás) nem váltás.
 */
useDspStore.subscribe((s, prev) => {
  const active = s.presetsDoc.active;
  const before = prev.presetsDoc.active;
  if (active === before || !prev.hasEngineState) return;
  const { presets } = s.presetsDoc;
  if (!active || presets[active]?.chain !== undefined) {
    if (s.chainOwner !== null || s.chainNoticeOpen) useDspStore.setState({ chainOwner: null, chainNoticeOpen: false });
    return;
  }
  const renamed = before !== null && !(before in presets);
  if (renamed && prev.presetsDoc.presets[before]?.chain === undefined) return; // átnevezés: a sáv állapota marad
  const owner = before && prev.presetsDoc.presets[before]?.chain !== undefined ? before : s.chainOwner;
  if (owner) useDspStore.setState({ chainOwner: owner, chainNoticeOpen: true });
});
