/**
 * Aqulify 5.0 WebSocket protokoll típusok (2. fázis + 3a Hangzás teljes szerződés)
 * Forrás: _eszkozok/ui5/ws-protokoll.md (a motorral való egyeztetés nélkül nem változhat)
 */

export type ConnectionPhase = "connecting" | "connected" | "disconnected";

export type DspModuleId =
  | "eq"
  | "convolver"
  | "loudness"
  | "magic"
  | "crossfeed"
  | "stereo"
  | "bass"
  | "mono"
  | "autogain"
  | "limiter"
  | "outstage";

export type ChainModuleId = DspModuleId | "outputs";

export interface TargetInfo {
  id: string;
  name: string;
  host?: string;
  port?: number;
  platform?: string;
  version?: string;
  online?: boolean;
  local?: boolean;
}

export interface EqBandPayload {
  type: number; // 0..11
  mode: number; // 0..6
  slope: number; // 0..3
  freq: number;
  gain: number;
  q: number;
  width: number;
}

export interface CrossfeedParams {
  fcut: number;
  feed: number;
}

export interface ConvolverParams {
  irWidth: number;
  autogain: boolean;
  dry: number;
  wet: number;
  inputGain: number;
  outputGain: number;
}

export interface LimiterParams {
  mode: number;
  oversampling: number;
  dither: number;
  threshold: number;
  lookahead: number;
  attack: number;
  release: number;
  stereoLink: number;
  boost: boolean;
  inputGain: number;
  outputGain: number;
  alr: boolean;
  alrAttack: number;
  alrRelease: number;
  alrKnee: number;
  alrKneeSmooth: number;
}

export interface LoudnessParams {
  volume: number;
  std: number;
  mode: number;
  approx: number;
  hclip: boolean;
  hclipRange: number;
  inputGain: number;
  outputGain: number;
}

export interface BassParams {
  amount: number;
  harmonics: number;
  scope: number;
  blend: number;
  floorActive: boolean;
  floor: number;
  listen: boolean;
  inputGain: number;
  outputGain: number;
}

export interface StereoParams {
  mode: number;
  stereoBase: number;
  stereoPhase: number;
  balanceIn: number;
  balanceOut: number;
  delay: number;
  softclip: boolean;
  scLevel: number;
  mutel: boolean;
  muter: boolean;
  phasel: boolean;
  phaser: boolean;
  slev: number;
  sbal: number;
  mlev: number;
  mpan: number;
  dry: number;
  wet: number;
  inputGain: number;
  outputGain: number;
}

export interface MonoParams {
  subsonicHz: number;
  amount: number;
  freqHz: number;
}

export interface AutogainParams {
  target: number;
  maxGain: number;
}

export interface OutstageParams {
  delayL: number;
  delayR: number;
  gainL: number;
  gainR: number;
  invertL: boolean;
  invertR: boolean;
  dither: number;
  bits: 16 | 24;
}

export interface MagicParams {
  amount: number;
  character: number;
  content: number;
  compare: boolean;
}

export interface MagicDiagStatus {
  valid?: boolean;
  silent?: boolean;
  lufs?: number;
  lra?: number;
  crest?: number;
  lowMid?: number;
  cut?: number;
  lowMidHz?: number;
  air?: number;
  airGain?: number;
  harsh?: number;
  sib?: number;
  deess?: number;
  deessNow?: number;
  hiss?: number;
  lfCorr?: number;
  mono?: number;
  sideMid?: number;
  width?: number;
  makeup?: number;
  content?: number;
  contentAuto?: boolean;
  speech?: number;
  bw?: number;
  trans?: number;
  transNow?: number;
  up?: number;
  upNow?: number;
  exciter?: number;
  warmth?: number;
  body?: number;
  lowCut?: number;
  presence?: number;
  level?: number;
  nrMode?: number;
  humHz?: number;
  humCount?: number;
  humCut?: number;
  nr?: number;
  nrNow?: number;
  clickRate?: number;
  clicks?: number;
  latency?: number;
}

export interface IrMetadata {
  name: string;
  id?: string;
  sr: number;
  channels: number;
  frames: number;
  preview?: number[];
}

export interface AbState {
  eq: boolean;
  conv: boolean;
  bass: boolean;
  mono: boolean;
  loudness: boolean;
  stereo: boolean;
}

export interface WayEqBand {
  type: "bell" | "lowshelf" | "highshelf";
  freq: number;
  gain: number;
  q: number;
}

export interface MultiOutWay {
  on: boolean;
  bands: WayEqBand[];
}

export interface MultiOutOutput {
  sink: string;
  band: number;
  gain: number;
  delay: number;
  invert: boolean;
  enabled: boolean;
  way?: MultiOutWay;
}

export interface MultiOutZoneRuntime {
  output: number;
  target?: string;
  streaming?: boolean;
  underruns?: number;
  fillMin?: number;
  fillMax?: number;
  reads?: number;
  quantum?: number;
}

export interface MultiOutResponse {
  freqs: number[];
  ways: number[][];
  sum: number[];
}

export interface SinkInfo {
  name: string;
  desc?: string;
  kind?: string;
  label?: string;
  active?: boolean;
}

export interface MultiOutStatus {
  enabled: boolean;
  mode: "zones" | "crossover";
  slope: 12 | 24 | 48;
  crossovers: number[];
  outputs: MultiOutOutput[];
  zones?: MultiOutZoneRuntime[];
  response?: MultiOutResponse;
  sinks?: SinkInfo[];
}

export interface EngineStatusMessage {
  type: "status";
  version?: string;
  engine_version?: string;
  sr?: number;
  sample_rate?: number;
  input_rate?: number;
  output_rate?: number;
  buffer_size?: number;
  cpu_load?: number;
  gr?: number;
  peak_l?: number;
  peak_r?: number;
  bypass?: boolean;
  dspActive?: boolean;
  active_sink?: string;
  currentSink?: string;
  outputSinks?: SinkInfo[];
  platform?: string;
  magic?: MagicDiagStatus;
  media?: {
    available?: boolean;
    app?: string;
    title?: string;
    artist?: string;
    album?: string;
    playing?: boolean;
    position?: number;
    duration?: number;
    can?: {
      play?: boolean;
      pause?: boolean;
      next?: boolean;
      prev?: boolean;
      previous?: boolean;
      seek?: boolean;
    };
  };
  volume?: { level?: number; muted?: boolean };
  [key: string]: unknown;
}

export interface EngineStateMessage {
  type: "state";
  reason?: string;
  version?: string;
  engine_version?: string;
  app_version?: string;
  platform?: string;
  language?: string;
  zone?: number;
  caps?: string[];
  admin?: boolean;
  owner?: boolean;
  initialized?: boolean;
  master_bypass?: boolean;
  bypass?: boolean;
  sr?: number;
  sample_rate?: number;
  output_rate?: number;
  preamp?: number;
  modules?: Partial<Record<DspModuleId, number | boolean>>;
  ab?: Partial<Record<keyof AbState, number | boolean>>;
  eqMode?: number;
  decramp?: number;
  eqSplit?: number | boolean;
  bands?: EqBandPayload[];
  bandsR?: EqBandPayload[];
  crossfeedPreset?: number;
  crossfeed?: Partial<CrossfeedParams>;
  convolver?: Partial<Record<string, number | boolean>>;
  limiter?: Partial<Record<string, number | boolean>>;
  loudness?: Partial<Record<string, number | boolean>>;
  bass?: Partial<Record<string, number | boolean>>;
  stereo?: Partial<Record<string, number | boolean>>;
  monoBass?: Partial<MonoParams>;
  autogain?: Partial<AutogainParams>;
  outstage?: Partial<Record<string, number | boolean>>;
  magic?: Partial<Record<string, number | boolean>>;
  ir?: IrMetadata | null;
  irLibrary?: Array<{ id: string; name?: string; sr?: number; channels?: number; frames?: number }>;
  presets?: string | Record<string, unknown>;
  outputSinks?: SinkInfo[];
  currentSink?: string;
  [key: string]: unknown;
}

export interface SpectrumMessage {
  type: "spectrum";
  sr?: number;
  f0?: number;
  levels?: number[];
  phase?: number[];
  peak?: number;
  gr?: number;
  bh?: number;
  [key: string]: unknown;
}

export interface EqResponseMessage {
  type: "eq_response";
  sr?: number;
  mode?: number;
  latency?: number;
  split?: number;
  channel?: string;
  seq?: number;
  freq?: number[];
  mag?: number[];
  phase?: number[];
  magR?: number[];
  phaseR?: number[];
}

export interface TargetsMessage {
  type: "targets";
  targets?: TargetInfo[];
  active?: string;
  [key: string]: unknown;
}

export interface MultiOutMessage {
  type: "multiout";
  status?: MultiOutStatus;
  outputs?: unknown[];
  [key: string]: unknown;
}

export interface WayEqErrorMessage {
  type: "way_eq_error";
  error?: string;
  message?: string;
}

export interface IrStoredMessage {
  type: "ir_stored";
  id: string;
  ok: boolean;
}

export interface IrMissingMessage {
  type: "ir_missing";
  id: string;
}

export interface AudioOptsMessage {
  type: "audio_opts";
  [key: string]: unknown;
}

export interface PlayerStatusMessage {
  type: "player" | "player_status" | "now_playing";
  playing?: boolean;
  paused?: boolean;
  state?: string;
  title?: string;
  artist?: string;
  album?: string;
  duration?: number;
  position?: number;
  volume?: number;
  muted?: boolean;
  [key: string]: unknown;
}

export interface UnknownServerMessage {
  type: string;
  [key: string]: unknown;
}

export type ServerMessage =
  | EngineStatusMessage
  | EngineStateMessage
  | SpectrumMessage
  | EqResponseMessage
  | TargetsMessage
  | MultiOutMessage
  | WayEqErrorMessage
  | IrStoredMessage
  | IrMissingMessage
  | AudioOptsMessage
  | PlayerStatusMessage
  | UnknownServerMessage;

// Kliens -> Motor parancsok (ws-protokoll.md szerint)
export type ClientMessage =
  | {
      type: "hello";
      client: "gui5";
      app_version: string;
      platform: "desktop";
    }
  | { type: "targets" }
  | { type: "get_multiout" }
  | { type: "get_audio_opts" }
  | { type: "set_language"; val: string }
  | { type: "set_edit_zone"; zone: number }
  | { type: "set_preamp"; val: number }
  | { type: `set_module_${DspModuleId}`; val: 0 | 1 }
  | {
      type: "set_eq";
      bands: EqBandPayload[];
      bandsR?: EqBandPayload[];
      split?: 0 | 1;
      preamp: number;
      seq?: number;
    }
  | { type: "get_eq_response"; seq?: number; channel?: "L" | "R" }
  | { type: "set_eq_mode"; val: number; seq?: number }
  | { type: "set_decramp"; val: number; seq?: number }
  | { type: "set_eq_compare"; compare: 0 | 1 }
  | { type: "set_conv_compare"; compare: 0 | 1 }
  | { type: "set_bass_compare"; compare: 0 | 1 }
  | { type: "set_mono_compare"; compare: 0 | 1 }
  | { type: "set_loudness_compare"; compare: 0 | 1 }
  | { type: "set_stereo_compare"; compare: 0 | 1 }
  | { type: "set_crossfeed"; fcut: number; feed: number; preset: number }
  | {
      type: "set_convolver";
      irWidth: number;
      autogain: 0 | 1;
      dry: number;
      wet: number;
      inputGain: number;
      outputGain: number;
    }
  | { type: "clear_ir" }
  | { type: "ir_select"; id: string; zone?: number }
  | { type: "ir_delete"; id: string }
  | {
      type: "set_limiter";
      mode: number;
      oversampling: number;
      dither: number;
      threshold: number;
      lookahead: number;
      attack: number;
      release: number;
      boost: 0 | 1;
      stereoLink: number;
      alr: 0 | 1;
      alrAttack: number;
      alrRelease: number;
      alrKnee: number;
      alrKneeSmooth: number;
      inputGain: number;
      outputGain: number;
    }
  | {
      type: "set_loudness";
      volume: number;
      inputGain: number;
      outputGain: number;
      std: number;
      mode: number;
      hclip: 0 | 1;
      hclipRange: number;
      approx: number;
    }
  | {
      type: "set_bass";
      amount: number;
      harmonics: number;
      scope: number;
      floor: number;
      blend: number;
      floorActive: 0 | 1;
      listen: 0 | 1;
      inputGain: number;
      outputGain: number;
    }
  | {
      type: "set_stereo";
      inputGain: number;
      outputGain: number;
      balanceIn: number;
      balanceOut: number;
      softclip: 0 | 1;
      mutel: 0 | 1;
      muter: 0 | 1;
      phasel: 0 | 1;
      phaser: 0 | 1;
      mode: number;
      slev: number;
      sbal: number;
      mlev: number;
      mpan: number;
      stereoBase: number;
      delay: number;
      scLevel: number;
      stereoPhase: number;
      dry: number;
      wet: number;
    }
  | { type: "set_mono"; subsonic: number; amount: number; freq: number }
  | { type: "set_autogain"; target: number; maxGain: number }
  | {
      type: "set_outstage";
      delayL: number;
      delayR: number;
      gainL: number;
      gainR: number;
      invertL: 0 | 1;
      invertR: 0 | 1;
      dither: number;
      bits: 16 | 24;
    }
  | { type: "set_magic"; amount: number; compare: 0 | 1; character: number; content: number }
  | { type: "save_presets"; data: string }
  | {
      type: "set_multiout";
      enabled: boolean;
      mode: "zones" | "crossover";
      slope: 12 | 24 | 48;
      crossovers: number[];
      outputs: Array<{
        sink: string;
        band: number;
        gain: number;
        delay: number;
        invert: boolean;
        enabled: boolean;
        way?: MultiOutWay;
      }>;
    }
  | { type: "set_way_eq"; output: number; on: boolean; bands: WayEqBand[] }
  | { type: "media"; action: "play" | "pause" | "toggle" | "stop" | "next" | "previous" | "seek"; position?: number };
