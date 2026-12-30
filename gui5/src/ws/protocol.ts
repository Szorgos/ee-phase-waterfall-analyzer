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
  | "harmonics"
  | "compressor"
  | "mono"
  | "autogain"
  | "limiter"
  | "outstage";

/** A DSP-lánc sorai. A „subsonic” (Mélyvágás) kapcsolója a `set_mono` üzenet `subsonic` mezője (0 = ki), nincs `set_module_*` párja. */
export type ChainModuleId = DspModuleId | "outputs" | "subsonic";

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
  /** A beállított szűrőmód (0 IIR, 1 FIR). Régebbi motornál hiányzik. */
  mode?: number;
  subMode?: number;
}

/** A futó lánc állapota; a motor kihagyja, amíg a lánc nem vette át a beállítást. */
export interface MonoRuntime {
  modeActive: number;
  subModeActive: number;
  latencyMs: number;
  subLatencyMs: number;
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
  /** A betöltött szűrőből nem készült konvolver, a jel nélküle megy tovább (csak hibánál van jelen). */
  failed?: boolean;
}

/** Az élő út / lejátszó futó modulmódjai (state.quality.live.modes, player.modes). */
export interface QualityModes {
  eq: number; // 0=IIR, 1=FIR, 2=FFT, 3=SPM
  loudness: number;
  mono: number; // 0=IIR, 1=FIR
  subsonic: number; // 0=IIR, 1=FIR
  limiterOversampling: number;
}

/** Az élő korlát üzemmódja (AudioOptions::liveCapMode; set_live_cap_mode). */
export type LiveCapMode = "auto" | "short" | "long";

/** Miért ez a döntés (live_source.hpp Reason; "unavailable": a platformon nincs élő korlát). */
export type LiveCapReason =
  | "manual_short"
  | "manual_long"
  | "no_detection"
  | "idle"
  | "video"
  | "unknown"
  | "settling"
  | "music"
  | "browser"
  | "unavailable";

/** Egy felismert hangforrás (live_source_cap.hpp statusJson); "browser" csak Windowson és macOS-en jön. */
export interface LiveCapSource {
  app: string;
  name: string;
  kind: "music" | "video" | "unknown" | "browser";
  override: "auto" | "music" | "video";
}

/** state.quality.liveCap (ws_bridge.hpp buildLiveCapJson): az élő korlát üzemmódja, a döntés és oka. */
export interface LiveCapState {
  mode: LiveCapMode;
  active: boolean;
  reason: LiveCapReason;
  /** Van-e hangforrás-felismerés (régebbi macOS-en nincs). */
  detection: boolean;
  /** A felismert hangforrások; hiányzik, ha nincs ilyen. */
  sources?: LiveCapSource[];
}

/** state.quality: fokozat, visszaállíthatóság, élő út és lejátszó késleltetése (Hangminőség M1). */
export interface QualityState {
  tier: "low" | "balanced" | "best" | "custom";
  undo: boolean;
  liveCapMs: number;
  /** Régebbi motor (vagy hibás mező) esetén hiányzik. */
  liveCap?: LiveCapState;
  live: {
    ms: number;
    overrides: string[];
    modes: QualityModes;
  };
  player: {
    ms: number;
    ownChain: boolean;
    modes: QualityModes;
  };
  notImplemented: string[];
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
  /** Az alapértelmezett ("default") elem tényleges eszközfajtája; más elemnél nincs. */
  devKind?: string;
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
  bypass?: boolean;
  dspActive?: boolean;
  active_sink?: string;
  currentSink?: string;
  outputSinks?: SinkInfo[];
  platform?: string;
  magic?: MagicDiagStatus;
  /** Csak ha a Felharmonikusok hat: a modul késése. */
  harmonics?: { latencyMs?: number };
  media?: {
    available?: boolean;
    live?: boolean;
    app?: string;
    title?: string;
    artist?: string;
    album?: string;
    playing?: boolean;
    position?: number;
    duration?: number;
    art?: string;
    /** A dalszöveg azonosítója (get_media_lyrics); hiányzik, ha a számhoz nincs szöveg */
    lyrics?: string;
    fmt?: { rate?: number; bits?: number; dsd?: number };
    can?: {
      play?: boolean;
      pause?: boolean;
      next?: boolean;
      prev?: boolean;
      previous?: boolean;
      seek?: boolean;
    };
  };
  /** `digital: true`: a hangerőt a program szorozza a jelbe; ha hiányzik, a kimeneti eszközé (hogy ki halkít, nem derül ki) */
  volume?: { level?: number; muted?: boolean; digital?: boolean };
  /** Részlet ismétlése (caps „loop”), másodpercben; `b` hiányzik: csak a kezdete van meg; nincs mező: nincs ismétlés */
  loop?: { a: number; b?: number };
  /** Megállás a tétel végén vagy időre (caps „stop_after”); `left` másodperc, csak "time" mellett */
  stopAfter?: { mode: "off" | "item" | "time"; left?: number };
  queue?: { rev?: number; index?: number; repeat?: "off" | "all" | "one"; shuffle?: boolean; count?: number; /** A szóló film végén magától induló következő rész sorszáma; hiányzik: nem indul semmi */ nextEpisode?: number };
  library?: { rev?: number; scanning?: boolean; scanned?: number; tracks?: number; albums?: number; videos?: number; films?: number; errorCount?: number; skipped?: number };
  playlists?: { rev?: number; stats?: number };
  radio?: { rev?: number; state?: string; station?: string; error?: string; codec?: string; bitrate?: number; catalog?: boolean; url?: string; browse?: boolean };
  path?: {
    transparent?: boolean;
    mixer?: boolean;
    dop?: boolean | { active?: boolean; native?: boolean; dsd?: string; format?: string; reason?: string };
    exclusive?: boolean | { want?: boolean; active?: boolean; fallback?: string; hwVolume?: boolean; error?: string; rate?: number; bits?: number; truncated?: boolean };
    asio?: { want?: boolean; active?: boolean; driver?: string; format?: string; dsd?: string; error?: string };
    /** Windows: a hangerőt a program szorozza a jelbe (kieséskor is, amíg a szám a helyén szünetel) */
    digitalVolume?: boolean;
    dspTransparent?: boolean;
    player?: { active?: boolean; srcRate?: number; dstRate?: number; resampled?: boolean };
    /** A beépített lejátszó kimenő rátája (a motor `filePlayer.streamRate()` értéke); 0: a lejátszó nem szól */
    playerRate?: number;
    rate?: number;
    bits?: number;
    dsd?: number;
    bufferSamples?: number;
    dspLatencyMs?: number;
    /** A lánc teljes saját késleltetése (ms, a motor path.dspMs mezője; a Windows megosztott útján 0, ott nem ismert) */
    dspMs?: number;
    totalLatencyMs?: number;
    loadPct?: number;
    peakPct?: number;
    overruns?: number;
    awake?: boolean;
    label?: string;
  };
  exe?: string;
  problem?: string;
  source?: string;
  device?: string;
  tray?: boolean;
  install?: string;
  pluginExpected?: boolean;
  dspState?: string;
  apoDevice?: string;
  apoConfigurator?: boolean;
  update_available?: { ver?: string; url?: string };
  update?: { version?: string; phase?: string; got?: number; total?: number; error?: string };
  error_report?: { has_previous?: boolean; configured?: boolean };
  dualInstall?: { reason?: string; running?: string; other?: string; removeCmd?: string };
  loadAdvisor?: LoadAdvisorState;
  upsample?: UpsampleStatus;
  liveUpsample?: LiveUpsampleState;
  /** A kimenet puffere az élő úton (ms); Linuxon a rendszer által jelzett kimeneti késés. Hiányzik: a motor nem ismeri. */
  liveOutputMs?: number;
  preload?: PreloadStatus;
  quiet?: QuietStatus;
  [key: string]: unknown;
}

/**
 * A hallott szám előre készített másolatának állapota (`status.preload`; a motor `FilePlayer::preloadJson()`-ja). Régi
 * motornál a mező hiányzik.
 */
export interface PreloadStatus {
  /**
   * `off`: kikapcsolva vagy nem szól szám; `skipped`: az eredetiről szól; `loading`: a szám töltődik a memóriába
   * (`pct`); `memory`: teljesen a memóriában van. `copied`: csak régi motornál, a lemezre készült másolatból szól.
   */
  state?: string;
  /** `skipped` oka: direct, too_big, no_space, read_error, sacd, cue, live; csak régi motornál: late, write_error */
  reason?: string;
  pct?: number;
  /** A hallott fájl mérete (2^20 bájt); 0: nem ismert */
  mb?: number;
}

/**
 * Az „Audiofil úri huncutság” (`audio_opts.quietPlayback`) tényleges hatása (`status.quiet`). Régi motornál hiányzik. Amit
 * a motor nem tud igazul megmondani, azt kihagyja, és a felület sem írja ki.
 */
export interface QuietStatus {
  /** A saját lejátszó szól, és a mód tényleg hat (védett memória; a felület erre állítja le a grafikonokat) */
  active?: boolean;
  /** Miért nem hat: off, idle, live, other_source, measuring */
  reason?: string;
  /** A zene memóriájának rögzítése */
  memory?: "full" | "partial" | "failed" | "off";
  /** Csak mlock és virtuallock mellett */
  lockedMb?: number;
  wantMb?: number;
  /** `noswap`: a motor szolgáltatásának lapozása van tiltva (nem mlock) */
  lockBy?: "mlock" | "virtuallock" | "noswap" | "";
  /** A hangszál visszaolvasott elsőbbsége */
  rt?: "realtime" | "normal" | "unknown";
  /** A valós idejű ütemezés módja; a szintje csak sched_fifo és sched_rr mellett */
  rtBy?: "sched_fifo" | "sched_rr" | "mmcss" | "";
  rtPrio?: number;
  underruns?: number;
}

/**
 * A beépített lejátszó felmintavételezésének állapota (`status.upsample`). A mezők a motor üzenetéből valók
 * (`src/pipewire_plugin.cpp`, `windows/engine/aether_engine.cpp`, `macos/app/main.mm`: `"upsample":{…}`).
 * `reason`: "" | "off" | "filter_only" | "dac_unsupported" | "dsd" | "source_rate" | "bypass".
 */
export interface UpsampleStatus {
  active?: boolean;
  srcRate?: number;
  targetRate?: number;
  actualDacRate?: number;
  resampleWarning?: boolean;
  reason?: string;
  clippedSamples?: number;
  processedFrames?: number;
  delayMs?: number;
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
  /** Mély sávok FIR / FFT EQ-módban: 0 = pontos, 1 = végig lineáris (régebbi motornál hiányzik) */
  eqLowBands?: number;
  decramp?: number;
  /** „Legjobb minőség” (csak a fő lánc state-jében; régebbi motornál hiányzik) – KIVEZETVE M1-ben */
  maxQuality?: { on?: number | boolean; overrides?: string[] };
  /** Hangminőség fokozat és élő út késés (M1+; régebbi motornál hiányzik) */
  quality?: QualityState;
  eqSplit?: number | boolean;
  bands?: EqBandPayload[];
  bandsR?: EqBandPayload[];
  crossfeedPreset?: number;
  crossfeed?: Partial<CrossfeedParams>;
  convolver?: Partial<Record<string, number | boolean>>;
  limiter?: Partial<Record<string, number | boolean>>;
  loudness?: Partial<Record<string, number | boolean>>;
  bass?: Partial<Record<string, number | boolean>>;
  /** Felharmonikusok (caps „harmonics”, `include/harmonics_json.hpp` stateJson); értelmezés: `@/dsp/harmonics`. */
  harmonics?: Record<string, unknown>;
  /** Kompresszor (caps „compressor”, `include/compressor_json.hpp` stateJson); értelmezés: `@/dsp/compressor`. */
  compressor?: Record<string, unknown>;
  stereo?: Partial<Record<string, number | boolean>>;
  monoBass?: Partial<MonoParams> & Partial<MonoRuntime>;
  /**
   * S10-M2 (caps „phase_smooth”, `include/ws_bridge.hpp` buildPhaseSmoothJson): csak a fő lánc state-jében.
   * `blocked: "zones"`: zónás módban a blokk nem hat.
   */
  phase_smooth?: { enabled?: boolean; sections?: Array<{ f0?: number; q?: number }>; blocked?: "zones" | null };
  autogain?: Partial<AutogainParams>;
  outstage?: Partial<Record<string, number | boolean>>;
  magic?: Partial<Record<string, number | boolean>>;
  ir?: IrMetadata | null;
  irLibrary?: Array<{ id: string; name?: string; sr?: number; channels?: number; frames?: number }>;
  presets?: string | Record<string, unknown>;
  outputSinks?: SinkInfo[];
  currentSink?: string;
  loadAdvisor?: LoadAdvisorState;
  liveUpsample?: LiveUpsampleState;
  /** Kis kijelző (Pi) állapota (caps „pi_display”): van-e élő Pi-nézet és melyik gép van kint */
  display?: { pi?: boolean; pi_machine?: string };
  [key: string]: unknown;
}

export type LoadAdvisorPhase =
  | "ok"
  | "watch"
  | "overload"
  | "applying"
  | "observe"
  | "resolved"
  | "snoozed";

export type LoadAdvisorWhere =
  | "decoder"
  | "bridge"
  | "dsp"
  | "helper"
  | "io"
  | "system"
  | "mixed";

export type LoadAdvisorStepId =
  | "two_threads"
  | "engine"
  | "precision"
  | "max_rate"
  | "live_off"
  | "tier"
  | "upsample_off"
  | "preload";

export interface LoadAdvisorStep {
  id: LoadAdvisorStepId | string;
  from?: number | string;
  to?: number | string;
}

export interface LoadAdvisorReserve {
  decoder?: number;
  bridge?: number;
  dsp?: number;
}

/** A motor `loadAdvisor` mezője (`state` és `status`). A v2 mezők régebbi motoron hiányoznak. */
export interface LoadAdvisorState {
  warn?: boolean;
  recentUnderruns?: number;
  underruns?: number;
  cpu?: number;
  sustainedSec?: number;
  threshold?: number;
  step?: string;
  dspBypassed?: boolean;
  affinity?: boolean;
  cores?: number;
  threads?: number;
  coreApplied?: number;
  v?: number;
  phase?: LoadAdvisorPhase;
  where?: LoadAdvisorWhere;
  badSec30?: number;
  reserve?: LoadAdvisorReserve;
  sustained?: boolean;
  helperFallback?: boolean;
  options?: LoadAdvisorStep[];
  applied?: LoadAdvisorStep[];
  appliedAt?: number;
  observeSec?: number;
}

/** A motor `liveUpsample` mezője (`state` és `status`). A `safetyOff` csak védőháló-lekapcsolásnál szerepel. */
export interface LiveUpsampleState {
  active?: boolean;
  ownEngine?: boolean;
  inRate?: number;
  outRate?: number;
  srcRate?: number;
  targetRate?: number;
  actualDacRate?: number;
  dspRate?: number;
  engine?: number | string;
  latencyMs?: number;
  driftPpm?: number;
  underruns?: number;
  reason?: string;
  dacRatesKnown?: boolean;
  converter?: string;
  /** Windows (`windows/engine/win_live_bridge.hpp`): honnan jön a rendszerhang ("exclusive" | "capture" | más: kábel) */
  captureMode?: string;
  captureDevice?: string;
  safetyOff?: boolean;
  /** Csak ha igaz: a híd most kis késésű úton szól (libsoxr, lineáris fázis), mert böngésző vagy videó szól. */
  shortPath?: boolean;
  /** Csak ha igaz: a rövid út ezen a gépen elakadt, ezért ilyenkor is a beállított szűrő szól. */
  shortFailed?: boolean;
}

export interface SpectrumMessage {
  type: "spectrum";
  sr?: number;
  f0?: number;
  levels?: number[];
  /** Külön bal és jobb csatorna spektruma (csak `subscribe { stereo: 1 }` esetén, caps „spectrum_stereo”). */
  levels_l?: number[];
  levels_r?: number[];
  phase?: number[];
  /** A két csatorna közös csúcsa, dBFS (alsó határ -90). */
  peak?: number;
  /**
   * Csatornánkénti szint (Analóg fül, VU-mérő), dBFS, alsó határ -120 (csend; soha nem -inf).
   * rms_*: a legutóbbi spektrumüzenet óta beérkezett minták RMS-e; peak_*: ugyanaz az ablak, mint a `peak`-é.
   * Régebbi motor nem küldi: hiányzó mező = nincs adat.
   */
  rms_l?: number;
  rms_r?: number;
  peak_l?: number;
  peak_r?: number;
  gr?: number;
  bh?: number;
  /** A Felharmonikusok végfok-modellje, ha fut: bemenő csúcs a névlegeshez képest, és a görbe H2–H5 értéke (dB). */
  hx?: { in: number; db: Array<number | null>; shift?: number };
  /** A Kompresszor, ha fut (dB): be- és kimenő szint, a felvétel átlaga, sávonként a változtatás és a bemenő szint. */
  cx?: { in: number; out: number; ref: number; gain: number[]; level: number[] };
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

/** A futó jelleggörbe (`get_harmonics_model` válasza) és a hangszóró visszahatása. */
export interface HarmonicsModelMessage {
  type: "harmonics_model";
  seq?: number;
  topology: number;
  drive: number;
  mismatch: number;
  x: number[];
  y: number[];
  /** Csak ellenüteműnél: a munkapont eltolódásai (V), és a hozzájuk tartozó görbék. */
  shifts?: number[];
  curves?: number[][];
  load: { freq: number[]; db: number[] } | null;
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

/**
 * Caps „ir_curve”: a ténylegesen szóló szűrő nagyságmenete (válasz az `ir_curve_get` kérésre), legfeljebb 241 ponton.
 * A felület a `parseEngineIrCurve`-vel ellenőrzi; hibás adatnál a saját számítását használja.
 */
export interface IrCurveMessage {
  type: "ir_curve";
  name: string;
  sr: number;
  channels: number;
  freqs: number[];
  left_dbs: number[];
  right_dbs: number[];
}

/** A motor elutasított egy AEIR keretet (pl. 3 vagy 5+ csatornás IR); az előző IR marad. */
export interface IrErrorMessage {
  type: "ir_error";
  error: "invalid_ir" | string;
}

export interface AudioOptsData {
  buffer?: number;
  rateMode?: "system" | "follow" | "fixed";
  fixedRate?: number;
  resampleQuality?: number;
  keepAwake?: boolean;
  errorReports?: boolean;
  errorReportsAsked?: boolean;
  netRecv?: boolean;
  netRecvName?: string;
  upnp?: boolean;
  upnpName?: string;
  upnpFixedVolume?: boolean;
  upnpAllow?: string;
  replayGain?: "off" | "track" | "album";
  rgPreamp?: number;
  rgClip?: boolean;
  preload?: boolean;
  /** „Audiofil úri huncutság”; csak az a motor ismeri, amelyik a `caps.quietPlayback`-et küldi */
  quietPlayback?: boolean;
  loadAdvisor?: boolean;
  upsampleRule?: number;
  upsampleEngine?: number;
  downsampleEngine?: number;
  upsampleSystemAudio?: boolean;
  systemCaptureDevice?: string;
  systemCableRate?: number;
  upsamplePreset?: number;
  upsamplePassbandEnd?: number;
  upsampleStopbandBegin?: number;
  upsamplePrecision?: number;
  upsamplePhase?: number;
  upsampleHeadroomDb?: number;
  upsampleTaps?: number;
  upsampleCustom?: Record<string, number>;
  upsampleThreads?: number;
  upsampleMaxRate?: number;
  dedicatedCore?: number;
  exclusive?: boolean;
  exclHwVolume?: boolean;
  asio?: boolean;
  asioDriver?: string;
  dsdDop?: boolean;
  [key: string]: unknown;
}

export interface AudioOptsCaps {
  buffer?: boolean;
  rate?: boolean;
  resample?: boolean;
  keepAwake?: boolean;
  netRecv?: boolean;
  upnp?: boolean;
  player?: boolean;
  upsample?: boolean;
  systemUpsample?: boolean;
  virtualCables?: Array<{ id: string; name: string }>;
  exclusive?: boolean;
  exclusiveKind?: "wasapi" | "alsa" | "hog" | string;
  asio?: boolean;
  asioDrivers?: Array<{ id: string; name: string }>;
  dop?: boolean;
  quietPlayback?: boolean;
  [key: string]: unknown;
}

export interface AudioOptsMessage {
  type: "audio_opts";
  opts?: AudioOptsData;
  caps?: AudioOptsCaps;
  netRecvState?: { state?: string; detail?: string; running?: boolean; error?: string };
  upnpState?: {
    state?: string;
    name?: string;
    addresses?: string[];
    port?: number;
    detail?: string;
    running?: boolean;
    error?: string;
    renderer?: { peer?: string; action?: string; error?: string };
  };
  [key: string]: unknown;
}

export interface SmartRuleCondition {
  field: "artist" | "album" | "title" | "genre" | "year" | "duration" | "plays" | "added" | "lastPlayed";
  op:
    | "contains"
    | "notContains"
    | "is"
    | "isNot"
    | "startsWith"
    | "eq"
    | "ne"
    | "gt"
    | "ge"
    | "lt"
    | "le"
    | "inLast"
    | "notInLast"
    | "never";
  value?: string | number;
}

/** Több forrás egy üzenetben (caps „playlist_edit”); `deep`: a mappa almappái, `films`: a mappa filmjei is. */
export interface LibrarySource {
  source: "album" | "folder" | "tracks" | "videos" | "playlist";
  id?: string;
  ids?: string[];
  deep?: boolean;
  films?: boolean;
}

/** Egy lista utolsó visszavonható változása (caps „playlist_edit”). */
export interface PlaylistUndo {
  step: number;
  op: "add" | "remove" | "move";
  count: number;
}

export interface SmartPlaylistRules {
  match: "all" | "any";
  sort: "added" | "lastPlayed" | "plays" | "year" | "artist" | "album" | "title" | "duration" | "random";
  desc: boolean;
  limit: number;
  conditions: SmartRuleCondition[];
}

export interface RestoreParts {
  chain: boolean;
  multi: boolean;
  audio: boolean;
}

export interface RemoteDeviceInfo {
  id: string;
  name: string;
  online?: boolean;
  last?: number;
  ver?: string;
  platform?: string;
  admin?: boolean;
  owner?: boolean;
}

export interface RemoteStateMessage {
  type: "remote";
  enabled: boolean;
  listening?: boolean;
  port?: number;
  addresses?: string[];
  code?: string;
  codeSeconds?: number;
  locked?: boolean;
  hostPlatform?: string;
  bluetooth?: { supported?: boolean; enabled?: boolean; listening?: boolean };
  devices?: RemoteDeviceInfo[];
  latest?: { android?: string };
}

export interface AutoProfileMappings {
  headphones: string;
  speakers: string;
  usb_dac: string;
  /** BT-EQ A2 (2026-12-09): negyedik kategória; a régi motor figyelmen kívül hagyja. */
  bluetooth: string;
}

export interface AutoProfileConfig {
  enabled: boolean;
  mappings: AutoProfileMappings;
  /**
   * BT-EQ A2: eszközre szóló profil, a nyelő azonosítója (outputSinks[].name) → profilnév; erősebb a kategóriánál.
   * Windowson a leírás (név) is kulcs lehet, mert a BT-végpont azonosítója újrapárosításkor megváltozhat.
   */
  devices: Record<string, string>;
}

export interface AutoProfileConfigMessage {
  type: "auto_profile_config";
  enabled: boolean;
  mappings: Partial<AutoProfileMappings>;
  devices?: Record<string, string>;
}

export interface AutoProfileSwitchedMessage {
  type: "auto_profile_switched";
  sink: string;
  profile: string;
  /** Ami a váltás előtt szólt, nem volt elmentve: a motor ezen a néven új profilként megőrizte. */
  kept?: string;
  /** Mi volt az: szűrő (Convolver) vagy EQ-sávok. */
  keptKind?: "ir" | "eq";
}

/**
 * A9: válasz a `load_profile` kérésre (csak a kérő kapja; siker esetén előtte mindenki `state`-et kap, `reason: "sync"`).
 * `chain`: a teljes hanglánc is betöltődött. Hibánál semmi nem változik.
 */
export interface ProfileLoadedMessage {
  type: "profile_loaded";
  ok: boolean;
  name: string;
  chain: boolean;
  error?: "missing" | "measuring" | "ir_missing";
}

/** K2: a telefonos mikrofon útvonalának állapota (`audio_devices` telefonos eleme, ws-protokoll.md 8.5). */
export type RemoteMicPath = "untested" | "verified" | "verified_behavior" | "blocked";

/** K2: a telefon bejelentett mikrofonfajtája (`remote_mic_announce.kind`). */
export type RemoteMicKind = "builtin" | "jack" | "usb" | "usb_adapter" | "line";

export interface AudioInputDeviceInfo {
  id: string;
  name: string;
  default?: boolean;
  /** K2: csak a telefonos elemeken (a helyi bemeneteken nincs): `remote: true`, `id` = `remote:<mic_key>` */
  remote?: boolean;
  mic_key?: string;
  name_en?: string;
  kind?: RemoteMicKind | string;
  path?: RemoteMicPath | string;
  path_reason?: string;
  /** epoch másodperc; csak ha van tárolt próbaeredmény */
  path_date?: number;
  /** a választott mintavételi ráta (Hz) */
  rate?: number;
  recommended?: boolean;
  /** a kalibrációtár saját kötése erre a `mic_key`-re */
  cal_id?: string;
}

export interface AudioDevicesMessage {
  type: "audio_devices";
  inputs: AudioInputDeviceInfo[];
  available: boolean;
}

export interface MicLevelMessage {
  type: "mic_level";
  peak_db: number;
  hold_db?: number;
  remaining?: number;
  agc_warning?: boolean;
  agc_drop_db?: number;
  /** K2: a szint a telefon `remote_mic_level` üzeneteiből jön */
  remote_mic?: boolean;
  /** S3: a helyi mikrofon nyers (RAW) felvételi módja; csak Windowson, helyi mikrofonnál */
  mic_raw?: MicRawState;
  /** S3: a mikrofon hangjavításai; csak ha `mic_raw` nem „active” */
  mic_fx?: MicFxState;
}

/** S3: a nyers felvételi mód állapota (`mic_raw`) és a hangjavítások állapota (`mic_fx`) */
export type MicRawState = "active" | "unsupported" | "failed";
export type MicFxState = "on" | "off" | "unknown";

/** K2: egy útvonal-ellenőrzés eredménye (J1–J8, JG); `ok: null` = nem értékelhető */
export interface MicPathCheck {
  value?: number | null;
  ok: boolean | null;
}

export interface MicPathResultMessage {
  type: "mic_path_result";
  mic_key: string;
  ok: boolean;
  checks: Record<string, MicPathCheck>;
  reason: string;
  suggest_input: string | null;
}

/** K2: a kalibrációtár (`mic_cal_*`, ws-protokoll.md 7. fejezet) */
export interface MicCalItem {
  id: string;
  file_name: string;
  angle: number | null;
  sensitivity_db: number | null;
  serial: string | null;
  points_n: number;
  min_hz: number;
  max_hz: number;
  added: number;
}

export interface MicCalListMessage {
  type: "mic_cal_list";
  rev: number;
  items: MicCalItem[];
  bindings: Array<{ mic_key: string; cal_id: string }>;
  names: Array<{ mic_key: string; name: string }>;
}

export interface MicCalSavedMessage {
  type: "mic_cal_saved";
  id: string;
  dup: boolean;
  rev: number;
  file_name: string;
  serial: string | null;
  warnings: string[];
}

export interface MicCalErrorMessage {
  type: "mic_cal_error";
  /** `invalid` | `too_large` | `too_many` | `conflict` | `unknown` | `unauthorized` | `io` | `unavailable` */
  error: string;
  op?: string;
  detail?: string;
}

export interface MeasurementProgressMessage {
  type: "measurement_progress";
  step_id?: string;
  progress: number;
  level_db?: number;
}

export interface MeasurementBand {
  type: number;
  freq: number;
  gainDb: number;
  q: number;
  /**
   * U2: opcionális szűrőmód, meredekség és szélesség az `apply_measurement` sávjában (`ws_bridge.hpp`,
   * handleApplyMeasurement). Hiányukban a motor RLC BT, x1, mint eddig.
   */
  mode?: number;
  slope?: number;
  width?: number;
}

/**
 * U2: a finomító kör teljes, alkalmazható sávlistája (`refine_bands*`): a motor a mode, a slope és a width mezőt is
 * küldi, hogy a finomítás által nem állított (pl. kézi) sávok változatlanul térjenek vissza. Változatlanul kell
 * továbbküldeni.
 */
export interface RefineBand extends MeasurementBand {
  mode: number;
  slope: number;
  width: number;
}

/** U1: egy ellenőrző pont (`verify_points` elem). Az ellenőrző pontnál nincs `has_ir` (F0, P2: a B lépésnél). */
export interface VerifyPointSummary {
  id: number;
  snr_db: number;
  peak_db: number;
  /** N8: a mérés ideje (Unix-másodperc); régebbi motornál vagy ismeretlen időnél hiányzik */
  measured_at?: number;
  /**
   * A pont saját bal–jobb különbsége (pozitív: a jobb érkezik később, ill. a jobb a hangosabb). Hiányzik régebbi motornál, egycsatornás
   * mérésnél, és ha a sor első pontját (a hallgatóhelyet) törölték.
   */
  lr_delay_ms?: number;
  lr_level_diff_db?: number;
  lr_polarity_differs?: boolean;
}

/** N8: a mérések lemezre mentésének állapota; amíg a mentés tart (és régebbi motornál), a mező hiányzik. */
export type MeasurementSaveState = "saved" | "failed" | "full" | "newer_version" | "corrupt";

/** U2: a finomító kör leállási oka (`refine_eq.hpp`, refineStopName). */
export type RefineStopReason =
  | "no_improvement"
  | "below_spread"
  | "max_rounds"
  | "nothing_to_refine"
  | "chain_changed"
  | "channel_mismatch";

export interface MeasurementPointSummary {
  id: number;
  snr_db: number;
  peak_db: number;
  /** R0: a pont hosszú IR-je megvan a motorban (csak `keep_ir` mérésnél, legfeljebb 10 pontnál) */
  has_ir?: boolean;
  /** N8 (caps „measurement_persist”): mikor (Unix-másodperc) és mivel készült; ami nem ismert, hiányzik */
  measured_at?: number;
  mic_id?: string;
  mic_name?: string;
  /** a kalibrációtár azonosítója; kézzel küldött kalibrációnál és kalibráció nélkül is hiányzik */
  cal_id?: string;
  /**
   * A pont saját bal–jobb különbsége (pozitív: a jobb érkezik később, ill. a jobb a hangosabb). Hiányzik régebbi motornál, egycsatornás
   * mérésnél, és ha a sor első pontját (a hallgatóhelyet) törölték.
   */
  lr_delay_ms?: number;
  lr_level_diff_db?: number;
  lr_polarity_differs?: boolean;
}

/** A mért IR csatornája: "both" mérésnél bal és jobb, egycsatornásnál "left" / "right" */
export type MeasurementIrChannel = "left" | "right" | "mono";

/** R3a: a mért IR változata a mentésnél / letöltésnél (csak `state.caps` „room_phase” esetén küldhető) */
export type MeasurementIrVariant = "min_phase";

/** Részletes korrekció (caps „room_detailed”): a két szűrőfájl változata; a mentésre a motor "channel": "both"-szal felel */
export type DetailedIrVariant = "detailed" | "simple";
export interface DetailedIrSavedMessage {
  type: "measurement_ir_saved";
  variant: DetailedIrVariant;
  id: string;
  sr: number;
  frames: number;
  existed: boolean;
}

/** Brumm-védelem: ahol a javaslat nem változtat (`measurement_result`: csak ha van; Részletes válasz: üres is lehet) */
export interface GuardZone {
  lo_hz: number;
  hi_hz: number;
  /** A hálózati vonal (50, 60, 100 … Hz); összevont sávnál a legalsó */
  line_hz?: number;
  /** Ma csak "hum"; ismeretlen ok sávja is kirajzolandó */
  reason?: string;
}

/** R0: a mért IR a motor IR-tárába került (az `ir_select` ezzel az azonosítóval tölti a konvolverbe) */
export interface MeasurementIrSavedMessage {
  type: "measurement_ir_saved";
  point_id: number;
  channel: MeasurementIrChannel;
  /** R3a: a minimálfázisú változat mentése (`variant: "min_phase"` kérésre) */
  variant?: MeasurementIrVariant;
  id: string;
  sr: number;
  frames: number;
  /** true: bitre ugyanez az IR már a tárban volt (a motor nem írt) */
  existed: boolean;
}

/** R0: komplex frekvenciamenet a pont hosszú IR-jéből (1/48 oktáv, 10 Hz – 20 kHz, késés levonva) */
export interface MeasurementResponseMessage {
  type: "measurement_response";
  point_id: number;
  channel: MeasurementIrChannel;
  sr: number;
  delay_ms: number;
  f: number[];
  db: number[];
  ph: number[];
  ph_unwrap: number[];
}

/** S5-2: a polaritás-ellenőrzés szintje: egyik, csak a mélyhang-, csak a szélessávú, vagy mindkét jel eltérést mutat. */
export type LrPolarityLevel = "none" | "bass_only" | "broadband_only" | "both";

export interface MeasurementResultMessage {
  type: "measurement_result";
  /** L4 (caps „measure_sum”): "sum" csak az összeg-mérés ellenőrző eredményében (a tároló a nyers csatornát őrzi) */
  channel: "both" | "left" | "right" | "sum";
  snr_db: number;
  peak_db: number;
  recommended_preamp_db: number;
  speaker_low_cutoff_hz: number;
  point_count: number;
  recomputed?: boolean;
  points: MeasurementPointSummary[];
  skipped_dips?: number[];
  guard_zones?: GuardZone[];
  freqs: number[];
  measured_dbs: number[];
  /** J4a: opcionális simítatlan mért görbe ugyanazon a `freqs`-rácson, a `measured_dbs`-szel azonos 0 dB-es igazítással */
  measured_raw_dbs?: number[];
  /**
   * A mérés előtti csend zajgörbéje ugyanazon a `freqs`-rácson, skálán és simítással, mint a `measured_dbs` (caps
   * „room_resonances”); `null`, ahol nem megbízható. Hiányzik, ha a pontok között zajadat nélküli (régebbi) is van.
   */
  noise_dbs?: Array<number | null>;
  target_dbs: number[];
  bands: MeasurementBand[];
  measured_left_dbs?: number[];
  measured_right_dbs?: number[];
  /** J4a: opcionális csatornánkénti simítatlan mért görbék „both” mérésnél */
  measured_raw_left_dbs?: number[];
  measured_raw_right_dbs?: number[];
  bands_left?: MeasurementBand[];
  bands_right?: MeasurementBand[];
  skipped_dips_left?: number[];
  skipped_dips_right?: number[];
  speaker_low_cutoff_left_hz?: number;
  speaker_low_cutoff_right_hz?: number;
  /** S2b: javasolt védő mélyvágás (Hz; 0 = nincs javaslat); régebbi motornál hiányzik */
  recommended_subsonic_hz?: number;
  lr_level_diff_db?: number;
  delay_ms?: number;
  inverted?: boolean;
  lr_delay_ms?: number;
  lr_polarity_differs?: boolean;
  /**
   * S5-2: a bal–jobb polaritás-ellenőrzés egy pontból (a sor első pontja; `verify: true` eredményben az első ellenőrző
   * pont). Csak megtartott impulzusválaszú „both” mérésnél; régebbi motornál mind a négy hiányzik. A két J érték 0–1:
   * mennyire adódik össze a két hangfal hangja a sávban most, illetve megfordított polaritással.
   */
  lr_bass_j_normal?: number;
  lr_bass_j_inverted?: number;
  lr_polarity_level?: LrPolarityLevel;
  lr_bass_band_hz?: [number, number];
  human_summary_hu?: string;
  human_summary_en?: string;
  cal_file?: string | null;
  /** K2: a tárbeli kalibráció azonosítója és szöge (csak ha a mérés a tárat használta; `cal_points`-nál nincs) */
  cal_id?: string;
  cal_angle?: number | null;
  /** K2: telefonos mikrofonnál `true`, az óraeltérés (ppm, a motor korrigálta) és az út állapota a mérés idején */
  remote_mic?: boolean;
  remote_mic_drift_ppm?: number;
  remote_mic_path?: string;
  /** S3: a legutóbbi mérés mikrofonjának nyers módja és hangjavításai (mint a `mic_level`-ben) */
  mic_raw?: MicRawState;
  mic_fx?: MicFxState;
  /** S3: hálózati brumm a legutóbbi mérésben; csak ha volt (50 vagy 60), különben a `hum_*` mezők hiányoznak */
  hum_hz?: number;
  /** S3: a brumm legnagyobb hatása a mért görbén (dB), a mérés útján becsülve */
  hum_effect_db?: number;
  /** S3: a brummot a motor kivonta (`remove_hum` és átment a kapun) */
  hum_removed?: boolean;
  /** S3: a brumm nem állandó (a szintje vagy a fázisa változott): nem vonható ki */
  hum_rejected?: boolean;
  /** R0: ennél a mérésnél ennek a pontnak az IR-je törlődött (legfeljebb 10 pont IR-je marad) */
  ir_dropped_point_id?: number;

  // N8 (caps „measurement_persist”): a megőrzött mérés adatai; régebbi motornál mind hiányzik
  /** A legutóbbi pont kimenetének olvasható neve. */
  output_name?: string;
  /** Ebben a futásban lemezről visszatöltött pont is van benne. */
  restored?: boolean;
  /** Régebbi számítással készült pont van benne. */
  algo_old?: boolean;
  save_state?: MeasurementSaveState;
  /** A motor által használt célgörbe és simítás, a kérések mezőneveivel. */
  tune?: {
    target?: string;
    target_bass_db?: number;
    target_treble_db?: number;
    target_knee_hz?: number;
    smoothing?: "var" | number;
  };
  /** Mérések tára (M1, caps „measurement_archive”): a megnyitott vagy elmentett tárbeli mérés azonosítója. */
  archive_id?: string;

  // U1: ellenőrző mérés (`measurement_session.hpp`, appendVerify). Csak ha van ellenőrző pont.
  /** `true`: ezt az eredményt egy friss ellenőrző mérés adta (újraszámolásnál a `verify_*` mezők e nélkül jönnek). */
  verify?: boolean;
  verify_point_count?: number;
  verify_points?: VerifyPointSummary[];
  /** Az ellenőrző pontok (korrekcióval mért) görbéje, a korrekció simításával; nyers változat nincs (P3). */
  verify_measured_dbs?: number[];
  /** Csak ha minden ellenőrző pont „both”. */
  verify_measured_left_dbs?: number[];
  verify_measured_right_dbs?: number[];
  verify_residual_rms_db?: number;
  verify_before_residual_rms_db?: number;
  verify_residual_rms_left_db?: number;
  verify_residual_rms_right_db?: number;
  verify_before_residual_rms_left_db?: number;
  verify_before_residual_rms_right_db?: number;
  /** Az RMS sávja [alsó, felső] Hz-ben. */
  verify_residual_band_hz?: [number, number];
  verify_snr_db?: number;
  verify_snr_drop_db?: number;
  /** A lánc előerősítése az ellenőrző mérés idején. */
  verify_preamp_db?: number;
  verify_low_snr?: boolean;

  // U2: a finomító kör (`measurement_session.hpp`, appendRefine)
  /** A mostani (ellenőrzött) kör száma: 1 = az első korrekció. */
  verify_round?: number;
  refine_rms_db?: number;
  refine_prev_rms_db?: number;
  refine_spread_db?: number;
  refine_damping?: number;
  refine_max_rounds?: number;
  /** Ha van, nincs javaslat (`refine_round` és a sávlisták hiányoznak). */
  refine_stop_reason?: RefineStopReason;
  /** A javasolt kör száma (`verify_round` + 1). */
  refine_round?: number;
  refine_bands?: RefineBand[];
  refine_bands_left?: RefineBand[];
  refine_bands_right?: RefineBand[];
  /** −(a teljes EQ legnagyobb összegzett emelése), tartalék nélkül (G7: a felület a kisebbiket küldi). */
  refine_preamp_db?: number;
  refine_predicted_rms_db?: number;
  /** A finomítás által nem javított völgyek (Hz). */
  refine_skipped_dips?: number[];
}

export interface MeasurementPointsUpdatedMessage {
  type: "measurement_points_updated";
  point_count: number;
  points: MeasurementPointSummary[];
}

export interface MeasurementErrorMessage {
  type: "measurement_error";
  step_id?: string;
  /**
   * Mikrofonhibák (`step_id: "microphone"`): `MIC_no_device` | `MIC_busy` | `MIC_permission` | `MIC_format` |
   * `MIC_backend` | `MIC_timeout` (J2: az eszköz 10 s alatt nem indult el) | `MIC_STOPPED`.
   */
  error: string;
  message?: string;
  /** R0 IR-műveleteknél (step_id: "ir_save" | "ir_get" | "ir_response"), R1 elemzésnél ("analysis_<fajta>") */
  point_id?: number;
  channel?: string;
  /** R1: az elemzés fajtája és a kérés azonosítója (`analysis_request`) */
  kind?: string;
  req?: string;
  /** R3a: a minimálfázisú IR-művelet hibája */
  variant?: string;
  /** N8: `NO_POINTS` mellett, ha a mentett mérés nem tölthető be vagy a mentés nem sikerült */
  save_state?: MeasurementSaveState;
  /** 2.1 mélynyomó-illesztés (`step_id: "sub_align_isolation"`): némítás-ellenőrzés adatai */
  mid_drop_db?: number;
  deep_bass_diff_db?: number;
  mains_snr_db?: number;
  sub_snr_db?: number;
}

/**
 * Az elemzés fajtája (`analysis_request.kind`). R1: acoustics, etc, step, csd. R3a (`state.caps` „room_phase”):
 * phase, group_delay, min_phase, excess, fdw. Zaj vagy zengés: resonances („room_resonances”), spectrogram („room_spectrogram”).
 */
export type AnalysisKind =
  | "acoustics"
  | "etc"
  | "step"
  | "csd"
  | "phase"
  | "group_delay"
  | "min_phase"
  | "excess"
  | "fdw"
  | "resonances"
  | "spectrogram";
/** R1: az `acoustics` sávfelbontása */
export type AnalysisBands = "octave" | "third";

/** R1: egy lecsengési idő (EDT / T20 / T30) a sávban; `s` 60 dB-re vetített másodperc, nem „ok”-nál null */
export interface AnalysisDecay {
  status: "ok" | "low_inr" | "no_range" | "no_decay";
  s: number | null;
  r: number | null;
  xi: number | null;
}

/** R1: egy sáv (vagy a szélessávú) akusztikai mutatói; `fc: null` a szélessávú */
export interface AnalysisBand {
  fc: number | null;
  bw_hz: number | null;
  edt: AnalysisDecay;
  t20: AnalysisDecay;
  t30: AnalysisDecay;
  curvature_pct: number | null;
  inr_db: number | null;
  crosspoint_ms: number | null;
  c50: number | null;
  c80: number | null;
  d50: number | null;
  ts_ms: number | null;
  /** B·T < 16: a sávszűrő saját lecsengése torzíthatja az értéket */
  filter_limited: boolean;
}

interface AnalysisResultBase {
  type: "analysis_result";
  point_id: number;
  channel: MeasurementIrChannel;
  req?: string;
  sr: number;
}

export interface AnalysisAcousticsResult extends AnalysisResultBase {
  kind: "acoustics";
  bands: AnalysisBands;
  onset_ms: number | null;
  broadband: AnalysisBand;
  items: AnalysisBand[];
}

export interface AnalysisEtcResult extends AnalysisResultBase {
  kind: "etc";
  t0_ms: number;
  dt_ms: number;
  db: Array<number | null>;
  peaks: Array<{ t_ms: number; db: number }>;
}

export interface AnalysisStepResult extends AnalysisResultBase {
  kind: "step";
  t0_ms: number;
  dt_ms: number;
  v: Array<number | null>;
}

export interface AnalysisCsdResult extends AnalysisResultBase {
  kind: "csd";
  window_ms: number;
  t_ms: number[];
  f: number[];
  /** `[szelet][frekvencia]`, az első szelet maximuma 0 dB, alul −150 dB */
  db: Array<Array<number | null>>;
}

/**
 * R3a: fázis a log-frekvenciás rácson (1/48 oktáv, 10 Hz – 20 kHz), a fő csúcshoz igazítva. `window_ms` 0: a teljes
 * IR; érvénytelen pontnál null.
 */
export interface AnalysisPhaseResult extends AnalysisResultBase {
  kind: "phase";
  window_ms: number;
  f: number[];
  db: Array<number | null>;
  ph: Array<number | null>;
  ph_unwrap: Array<number | null>;
}

/** R3a: mért csoportkésleltetés (ms, a fő csúcshoz képest) */
export interface AnalysisGroupDelayResult extends AnalysisResultBase {
  kind: "group_delay";
  window_ms: number;
  f: number[];
  gd_ms: Array<number | null>;
}

/** R3a: minimálfázis (a valós kepsztrumból, kibontva) vagy többletfázis (mért − minimál), és a csoportkésleltetésük */
export interface AnalysisMinExcessResult extends AnalysisResultBase {
  kind: "min_phase" | "excess";
  window_ms: number;
  f: number[];
  ph: Array<number | null>;
  gd_ms: Array<number | null>;
}

/** R3a: frekvenciafüggő ablakozás; `win_ms` az ablak hossza a fő csúcs után (cycles / f, legfeljebb az IR végéig) */
export interface AnalysisFdwResult extends AnalysisResultBase {
  kind: "fdw";
  cycles: number;
  f: number[];
  db: Array<number | null>;
  ph: Array<number | null>;
  ph_unwrap: Array<number | null>;
  win_ms: number[];
}

/** Miért bizonytalan egy zengés (a motor kódjai, `include/room/room_resonances.hpp`). */
export type RoomResonanceFlag = "weak_fit" | "short_window" | "low_snr" | "overlap" | "near_noise" | "unstable" | "no_decay";

/** A szoba egy zengése; `t60_s` null: a lecsengési ideje nem határozható meg (a helye és a szintje ekkor is igaz). */
export interface RoomResonance {
  hz: number;
  hz_err: number;
  /** Ennyivel emelkedik ki a környezetéből (dB) */
  level_db: number;
  t60_s: number | null;
  t60_err_s: number | null;
  snr_db: number | null;
  /** `false`: bizonytalan; az ok a `flags`-ben */
  reliable: boolean;
  flags: RoomResonanceFlag[];
}

/** Egy állandó zaj, ami nem a szoba zengése; hálózati eredetnél `mains_hz` 50 vagy 60, `harmonic` a többszöröse. */
export interface RoomSteadyNoise {
  hz: number;
  hz_err: number;
  mains_hz: number | null;
  harmonic: number | null;
  /** A mérőjel előtt, illetve után is szólt-e */
  before: "yes" | "no" | "unknown";
  after: "yes" | "no" | "unknown";
  uncertain: boolean;
}

/** A szoba zengései (20–200 Hz) és az állandó zajok, frekvencia szerint; mindkét lista lehet üres. */
export interface AnalysisResonancesResult extends AnalysisResultBase {
  kind: "resonances";
  window_ms: number;
  pre_ms: number;
  pre_min_hz: number | null;
  items: RoomResonance[];
  noises: RoomSteadyNoise[];
}

/**
 * Idő–frekvencia kép. `db[idő][frekvencia]`: 0 dB a kép legnagyobb értéke a hang megérkezésétől, legalul −120 dB; `null` a
 * megérkezés előtt, `pre_min_hz` alatt: ott nem dönthető el, volt-e zaj. `noise_db`: a mérés előtti csend szintje ugyanezen
 * a skálán (hiányozhat). A méretet a motor levághatja: mindig a tömbök hossza számít.
 */
export interface AnalysisSpectrogramResult extends AnalysisResultBase {
  kind: "spectrogram";
  pre_ms: number;
  pre_min_hz: number | null;
  t_ms: number[];
  f: number[];
  /** Frekvenciánként az elemzés ablaka (ms): ennél finomabb időbeli részlet nincs */
  win_ms: number[];
  db: Array<Array<number | null>>;
  noise_db?: Array<number | null>;
}

export type AnalysisResultMessage =
  | AnalysisAcousticsResult
  | AnalysisEtcResult
  | AnalysisStepResult
  | AnalysisCsdResult
  | AnalysisPhaseResult
  | AnalysisGroupDelayResult
  | AnalysisMinExcessResult
  | AnalysisFdwResult
  | AnalysisResonancesResult
  | AnalysisSpectrogramResult;

/** B1b: a motor ténylegesen használt (vágott) sávja és ciklusszáma, valamint a küszöbei (`params`). */
export interface ExcessCommonParamsMsg {
  band_lo: number;
  band_hi: number;
  cycles: number;
  coh_lo: number;
  coh_hi: number;
  coh_split_hz: number;
  min_gd_ms: number;
  min_span_oct: number;
}

/** B1: egy frekvenciasáv `[alsó, felső]` Hz-ben (két tizedesre kerekítve, rácspontok). */
export type ExcessCommonBand = [number, number];

/**
 * B1: több korrekció nélküli pont közös többletfázisa (`kind: "excess_common"`, `state.caps` „room_phase_common”;
 * `include/room/room_analysis.hpp`, excessCommonResultJson). A rács 96 pont/oktáv, 10 Hz – 20 kHz; az érvénytelen
 * rácspont `null`. A `correctable` a kihagyásos (leave-one-out) próba után megmaradt javítható sávok.
 * A B1b-mezők (`dip_bands`, `raw_correctable`, `loo_fail_ids`, `params`) opcionálisak: a régebbi motor nem küldi őket.
 * Ez az eredmény nem tartozik egy ponthoz, ezért nincs az `AnalysisResultMessage` uniójában (a `room.analysis`
 * ponthoz kötött kulcsai helyett a `room.excessCommon` tárolja).
 */
export interface AnalysisExcessCommonResult {
  type: "analysis_result";
  kind: "excess_common";
  point_id: number;
  channel: MeasurementIrChannel;
  req?: string;
  sr: number;
  freq: number[];
  /** Közös többletfázis (fok, kibontva) */
  excess_deg: Array<number | null>;
  /** Közös többlet-csoportkésleltetés (ms) */
  excess_gd_ms: Array<number | null>;
  /** Körszórás a pontok között (fok) */
  spread_deg: Array<number | null>;
  /** A pontok egyezése: r = |a fázorok átlaga|, 0..1 */
  coherence: Array<number | null>;
  correctable: ExcessCommonBand[];
  point_ids: number[];
  /** true: a kihagyásos próba egyetlen javítható sávrészt sem vett el */
  loo_ok: boolean;
  /** B1b: a völgymaszk összes szakasza a teljes rácson (10 Hz – 20 kHz; a felület a vizsgált sávra vágja) */
  dip_bands?: ExcessCommonBand[];
  /** B1b: a javítható sávok a kihagyásos próba előtt (⊇ `correctable`) */
  raw_correctable?: ExcessCommonBand[];
  /**
   * B1b: azok a pontok, amelyek KIHAGYÁSAKOR egy javítható sávrész eltűnt. Nem „a rossz pont”: ha egy pont eltér,
   * a jó pontok kihagyásakor tűnik el a sáv (a felirat ezért „a N. pont nélkül nem áll meg”, soha nem „hibás”).
   */
  loo_fail_ids?: number[];
  params?: ExcessCommonParamsMsg;
}

/** Basszus-összhang (L2, `state.caps` „bass_joint”): a lejátszási mód a kérésben és a válaszban. */
export type BassJointMode = "auto" | "min_phase" | "linear_phase";

/** Basszus-összhang: egy csatorna javaslata. A sávok a meglévő EQ-sáv alakjában (width nélkül). */
export interface BassJointChannel {
  level_db: number;
  max_boost_db: number;
  above_band_max_db: number;
  bands: Array<{ type: number; mode: number; slope: number; freq: number; gain: number; q: number }>;
}

/** Basszus-összhang: egy modell (minimálfázisú vagy lineáris fázisú) eredménye. */
export interface BassJointModel {
  rms_before_db: number;
  rms_after_db: number;
  rms_together_before_db: number;
  rms_together_after_db: number;
  preamp_db: number;
  q_max_used: number;
  left: BassJointChannel;
  right: BassJointChannel;
  /** Pontonként az „együtt” szól görbe szűrő nélkül és szűrővel (a `freq` rácson, simítva, dB) */
  points: Array<{ point_id: number; before_db: number[]; after_db: number[] }>;
  /** Kihagyásos ellenőrzés: a kihagyott pont RMS-e szűrő nélkül és a többin tanított szűrővel */
  loo: {
    before_db: number[];
    after_db: number[];
    mean_change_db: number;
    worst_change_db: number;
    passed: boolean;
    restarts: number;
  };
}

/** Basszus-összhang: `analysis_result` `kind: "bass_joint"` (ws_bridge.hpp, room/bass_joint_json.hpp). */
export interface AnalysisBassJointResult {
  type: "analysis_result";
  kind: "bass_joint";
  point_id: number;
  channel: string;
  req?: string;
  mode: BassJointMode;
  chosen: "min_phase" | "linear_phase";
  sr: number;
  f_lo: number;
  f_hi: number;
  max_bands: number;
  max_boost_db: number;
  subsonic_hz: number;
  mono_amount: number;
  mono_freq_hz: number;
  decramp: number;
  current_eq_mode: number;
  /** A lineáris fázis az FFT EQ-módot jelenti (2); a FIR / SPM mód saját modellje nincs (`fir_spm_modelled: false`) */
  linear_eq_mode: number;
  fir_spm_modelled: boolean;
  linear_kernel_rank: number;
  linear_latency_samples: number;
  linear_latency_ms: number;
  point_ids: number[];
  freq: number[];
  target_db: number[];
  min_phase: BassJointModel | null;
  linear_phase: BassJointModel | null;
  preamp_db: number;
}

/** 2.1 mélynyomó-illesztés (A út, `state.caps` „sub_align”): a mérés szerepe (`start_measurement.sub_role`). */
export type SubAlignRole = "mains" | "sub" | "together_0" | "together_180";

/** 2.1 mélynyomó-illesztés: a mélynyomón beállítható meredekség (dB/oktáv). */
export type SubAlignSlope = 12 | 24 | 48;

/** 2.1 mélynyomó-illesztés: `sub_align_measured` válasz a motorból (measurement_session.hpp). */
export interface SubAlignMeasuredMessage {
  type: "sub_align_measured";
  role: SubAlignRole;
  ok: boolean;
  snr_db: number;
  peak_db: number;
  /** Csak `role === "mains"` esetén */
  speaker_low_cutoff_hz?: number;
  speaker_slope_db_per_oct?: number;
  speaker_steep_rolloff?: boolean;
  /** Csak `role === "sub"` esetén */
  isolation?: "ok";
  mid_drop_db?: number;
  deep_bass_diff_db?: number;
}

/** 2.1 mélynyomó-illesztés: egy javaslat a motor válaszában (`sub_align_json.hpp`). */
export interface SubAlignProposal {
  id: "recommended" | "alt_low" | "alt_high" | string;
  crossover_hz: number;
  sub_slope_db_per_oct: SubAlignSlope | number;
  sub_gain_delta_db: number;
  rms_db: number;
  baseline_rms_db: number;
  cost: number;
  /** Ennyivel áll a mért szint a cél fölött (dB): ezt levonva a görbék a célhoz illeszkednek. */
  offset_db?: number;
  energy_sum_db: number[];
  band_worst_db: number[];
  band_best_db: number[];
}

/** 2.1 mélynyomó-illesztés: `analysis_result` `kind: "sub_align"` (`sub_align_json.hpp`). */
export interface AnalysisSubAlignResult {
  type: "analysis_result";
  kind: "sub_align";
  point_id: number;
  channel: string;
  req?: string;
  max_hz: number;
  speaker_low_cutoff_hz: number;
  speaker_slope_db_per_oct: number;
  speaker_steep_rolloff: boolean;
  estimated_sub_cutoff_hz: number;
  eval_lo_hz: number;
  eval_hi_hz: number;
  baseline_rms_db: number;
  no_better: boolean;
  cutoff_above_limit: boolean;
  freq: number[];
  target_db: number[];
  baseline_energy_sum_db: number[];
  /** A kiindulás szinteltolása a célhoz képest (dB) */
  baseline_offset_db?: number;
  proposals: SubAlignProposal[];
  /** Opcionális: ha a motor küldi a két külön mért görbét a 20–250 Hz rácson */
  sat_db?: number[];
  sub_db?: number[];
}

/** 2.1 mélynyomó-illesztés: 0° / 180° polaritás-döntés (`sub_align_json.hpp`). */
export type SubAlignPolarityDecision = "deg0" | "deg180" | "undecided";

/** 2.1 mélynyomó-illesztés: `analysis_result` `kind: "sub_align_polarity"` (`sub_align_json.hpp`). */
export interface AnalysisSubAlignPolarityResult {
  type: "analysis_result";
  kind: "sub_align_polarity";
  point_id: number;
  channel: string;
  req?: string;
  crossover_hz: number;
  decision: SubAlignPolarityDecision;
  diff_db: number;
  mean_0_db: number;
  mean_180_db: number;
  min_diff_db: number;
  /** Opcionális: ha a motor küldi a két együtt mért görbét a 20–250 Hz rácson */
  freq?: number[];
  together_0_db?: number[];
  together_180_db?: number[];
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

/** A hálózati lejátszó egy felismert protokollja; a `kind` gépi azonosító, a felületre nem kerül ki. */
export interface StreamerProtocol {
  kind:
    | "upnp-renderer"
    | "openhome"
    | "heos"
    | "sonos"
    | "lms"
    | "bluos"
    | "raop"
    | "airplay"
    | "cast"
    | "spotify"
    | "tidal";
  /** 0: nincs saját portja */
  port: number;
  controllable: boolean;
  /** A lejátszó fogadóképessége (ws-protokoll.md 5.3), ha a motor már lekérdezte. */
  sink?: {
    known?: boolean;
    any?: boolean;
    maxRate?: number;
    rateBasis?: "stated" | "profile" | "none";
    maxBits?: number;
    formats?: Array<{ mime?: string }>;
  };
}

/** A lejátszás célja (ws-protokoll.md 5.2). `id` "" = ez a gép. */
export interface StreamerTargetMessage {
  type: "streamer_target";
  id: string;
  name?: string;
  mode?: "file";
  status?: string;
  error?: string;
  canSeek?: boolean;
  gapless?: boolean;
  /** 0..1; ha a lejátszó nem közli, nincs mező */
  volume?: number;
  /** a lejátszó megerősített némítása; ha ismeretlen, nincs mező */
  muted?: boolean;
  fixedVolume?: boolean;
  posSec?: number;
  durSec?: number;
  /**
   * Az utolsó átugrott szám; nincs mező, ha ennél a célnál még nem volt. `seq` minden átugrott számnál nő; `count`: ennyi
   * maradt ki egymás után; `title`, `reason` ("format" | "resource" | "file"): az utolsó kimaradté.
   */
  skipped?: { seq?: number; count?: number; reason?: string; title?: string };
}

export interface VideoTrack {
  id: number;
  kind: "audio" | "sub" | "video";
  lang?: string;
  title?: string;
  codec?: string;
  channels?: number;
  /** false: ezen a gépen nincs hozzá dekóder (különben a mező hiányzik) */
  playable?: false;
}

export interface VideoScreen {
  id: string;
  name: string;
  width: number;
  height: number;
  primary: boolean;
  hdr?: boolean;
  /** A kijelző helye az asztalon (csak a natív ablaktól) */
  x?: number;
  y?: number;
  /** Ezen van az Aqulify ablaka */
  here?: boolean;
}

/** A sorból szóló videó állapota; útvonal nincs benne. A hely a `status.media` mezőben halad. */
export interface VideoStateMessage {
  type: "video_state";
  /** Van-e nyitott, videót lejátszani tudó Aqulify-ablak */
  host: boolean;
  ready: boolean;
  token: number;
  status: "idle" | "opening" | "playing" | "paused" | "ended" | "error";
  error?: string;
  codec?: string;
  id?: string;
  title?: string;
  duration?: number;
  position?: number;
  playing?: boolean;
  resumedAt?: number;
  width?: number;
  height?: number;
  fps?: number;
  vcodec?: string;
  acodec?: string;
  hdr?: boolean;
  /** Üres: a processzor dekódol */
  hwdec?: string;
  /** A dekódoló videókártya neve (Windows) */
  gpu?: string;
  /** A most szóló hangsáv, illetve látszó felirat (0: nincs) */
  aid?: number;
  sid?: number;
  tracks?: VideoTrack[];
  /** A hang a DSP-lánc előtt túlment a teljes kivezérlésen (a mostani hangsávval és lekeveréssel) */
  tooLoud?: boolean;
  chapters?: Array<{ t: number; title: string }>;
  settings?: Record<string, unknown>;
  /** Mit tud az ablak a képpel, a felirattal és a hanggal a 2. körből (video-2-kor-mezok); hiányzik: régi ablak vagy motor */
  features?: string[];
  /** Az egész programra szóló videóbeállítások (feliratstílus, éjszakai mód); ha van, teljes */
  prefs?: Record<string, unknown>;
  /** A Limitert most az éjszakai mód kapcsolta be (a felhasználóé ki van kapcsolva) */
  nightLimiter?: boolean;
  /** A megtartott kép a csíkok levágásakor; w: 0 = nincs levágható csík; hiányzik `settings.crop` = "auto" mellett: még keres */
  crop?: { x?: number; y?: number; w: number; h?: number };
  /** Külön hangfájl a filmhez: csak a neve, és csak a helyi felületnek; missing: már nincs meg, a film saját hangja szól */
  audioFile?: { name: string; missing?: boolean };
  /** Az ablak a kép javítását a gép lassúsága miatt kikapcsolta */
  repairOff?: boolean;
  /** A film a kisablakban megy (csak a „mini” képességnél van ott) */
  mini?: boolean;
  /** false: a kisablak nyitva van, de ezen az asztalon nem maradhat a többi ablak fölött */
  miniTop?: boolean;
  fullscreen?: boolean;
  screen?: string;
  decoders?: string[];
  resume?: boolean;
}

export interface StreamerDevice {
  id: string;
  name: string;
  manufacturer: string;
  model: string;
  addrs: string[];
  protocols: StreamerProtocol[];
}

/** A `discover_streamers` válasza. */
export interface StreamersMessage {
  type: "streamers";
  devices: StreamerDevice[];
  error?: "remote" | "failed";
}

export interface UnknownServerMessage {
  type: string;
  [key: string]: unknown;
}

export type MeasurementArchiveErrorCode =
  | "UNAUTHORIZED"
  | "NOT_FOUND"
  | "BAD_PARAMS"
  | "BUSY"
  | "ARCHIVE_FULL"
  | "LOW_SPACE"
  | "BROKEN"
  | "NEWER_VERSION"
  | "NO_POINTS"
  | "FAILED";

/** Mérések tára (M1, `state.caps` „measurement_archive”): egy bejegyzés a listában. */
export interface MeasurementArchiveItem {
  id: string;
  name: string;
  auto: boolean;
  measured_at: number;
  saved_at: number;
  points: number;
  verify_points: number;
  channels: string;
  output_name: string;
  mic_name: string;
  cal: boolean;
  bytes: number;
  broken: boolean;
}

/** Mérések tára (M1): a tárolt mérések listája (`measurement_archive`). */
export interface MeasurementArchiveMessage {
  type: "measurement_archive";
  items: MeasurementArchiveItem[];
  total_bytes: number;
  max_bytes: number;
  current_id: string | null;
}

/** Mérések tára (M1): összevető görbe és opcionális T20 lecsengés megnyitás nélkül (`measurement_archive_curve`). */
export interface MeasurementArchiveCurveMessage {
  type: "measurement_archive_curve";
  id: string;
  req: string;
  freq: number[];
  left_db: number[] | null;
  right_db: number[] | null;
  avg_db: number[];
  decay?: {
    bands_hz: [125, 250, 500, 1000, 2000, 4000];
    t_s: Array<number | null>;
  };
}

/** Mérések tára (M1): műveleti hiba (`measurement_archive_error`). */
export interface MeasurementArchiveErrorMessage {
  type: "measurement_archive_error";
  op: "list" | "save" | "open" | "rename" | "delete" | "curve" | "auto_save" | string;
  id: string;
  error: MeasurementArchiveErrorCode;
}

export type ServerMessage =
  | EngineStatusMessage
  | EngineStateMessage
  | SpectrumMessage
  | EqResponseMessage
  | HarmonicsModelMessage
  | TargetsMessage
  | MultiOutMessage
  | WayEqErrorMessage
  | IrStoredMessage
  | IrMissingMessage
  | IrCurveMessage
  | IrErrorMessage
  | AudioOptsMessage
  | AutoProfileConfigMessage
  | AutoProfileSwitchedMessage
  | ProfileLoadedMessage
  | AudioDevicesMessage
  | MicLevelMessage
  | MicPathResultMessage
  | MicCalListMessage
  | MicCalSavedMessage
  | MicCalErrorMessage
  | MeasurementProgressMessage
  | MeasurementResultMessage
  | MeasurementPointsUpdatedMessage
  | MeasurementErrorMessage
  | MeasurementIrSavedMessage
  | MeasurementResponseMessage
  | AnalysisResultMessage
  | AnalysisExcessCommonResult
  | AnalysisBassJointResult
  | SubAlignMeasuredMessage
  | AnalysisSubAlignResult
  | AnalysisSubAlignPolarityResult
  | MeasurementArchiveMessage
  | MeasurementArchiveCurveMessage
  | MeasurementArchiveErrorMessage
  | PlayerStatusMessage
  | StreamersMessage
  | StreamerTargetMessage
  | VideoStateMessage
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
  | { type: "get_state" }
  | { type: "subscribe"; spectrum: 0 | 1; fps?: number; stereo?: 0 | 1; bands?: 160 | 320 }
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
  | { type: "set_eq_mode"; val: number; eqLowBands?: 0 | 1; seq?: number }
  | { type: "set_decramp"; val: number; seq?: number }
  | { type: "set_quality_tier"; tier: "low" | "balanced" | "best"; zone?: number }
  // Az élő korlát üzemmódja (ws_bridge.hpp handleLiveCap); hibánál error: "live_cap" / "live_cap_mode" / "remote"
  | { type: "set_live_cap_mode"; mode: LiveCapMode }
  | { type: "set_live_cap_app"; app: string; kind: "music" | "video" | "auto" }
  | { type: "undo_quality_tier"; zone?: number }
  | { type: "set_eq_compare"; compare: 0 | 1 }
  | { type: "set_conv_compare"; compare: 0 | 1 }
  | { type: "set_bass_compare"; compare: 0 | 1 }
  | { type: "set_harmonics_compare"; compare: 0 | 1 }
  | { type: "set_mono_compare"; compare: 0 | 1 }
  /** Részleges is lehet; hibánál „error” típusú válasz jön (`error: "harmonics"`, `reason`: a mező neve) */
  | {
      type: "set_harmonics";
      mode?: number;
      amount?: number;
      bands?: number;
      xover?: number[];
      on?: number[];
      pct?: number[][];
      dynamics?: number;
      match?: number;
      solo?: number;
      tube?: { topology?: number; drive?: number; mismatch?: number; load?: number };
    }
  | { type: "get_harmonics_model"; seq?: number }
  | { type: "set_compressor_compare"; compare: 0 | 1 }
  /** Részleges is lehet; hibánál „error” típusú válasz jön (`error: "compressor"`, `reason`: a mező neve) */
  | {
      type: "set_compressor";
      amount?: number;
      bands?: number;
      xover?: number[];
      on?: number[];
      pct?: number[];
      attack?: number;
      release?: number;
      maxUp?: number;
      maxDown?: number;
      floor?: number;
      sidechain?: number;
      match?: number;
    }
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
  | { type: "set_mono"; subsonic: number; amount: number; freq: number; mode?: number; subMode?: number }
  /** S10-M2 (caps „phase_smooth”): sikeres válasz nincs; hibánál „error” típusú válasz jön (`error: "phase_smooth"`, `reason`) */
  | { type: "set_phase_smooth"; enabled: boolean; sections: Array<{ f0: number; q: number }> }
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
  /** A9 (caps „profile_chain”): a profil betöltése a motorban, a láncával együtt; válasz: `profile_loaded` */
  | { type: "load_profile"; name: string }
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
  | { type: "set_output_sink"; sink: string }
  | { type: "set_volume"; level?: number; muted?: boolean }
  | { type: "set_audio_opts"; opts: AudioOptsData }
  | { type: "engine_quit" }
  | { type: "discover" }
  | { type: "discover_streamers"; timeoutMs?: number }
  | { type: "streamer_select"; id: string; mode?: "file" }
  | { type: "video_host"; ready: boolean; mpv: string; decoders: string[]; screens: VideoScreen[]; features?: string[]; token?: number }
  | { type: "video_event"; token: number; event: string; fullscreen?: boolean; screen?: string }
  | { type: "video_list" }
  | { type: "video_set"; key: string; value: number | string | boolean }
  | { type: "target_pair"; host: string; port: number; code: string; name?: string }
  | { type: "target_forget"; id: string }
  | { type: "get_remote" }
  | { type: "set_remote"; enabled?: 0 | 1; port?: number; bluetooth?: 0 | 1 }
  | { type: "remote_new_code"; admin?: 0 | 1 }
  | { type: "remote_set_admin"; id: string; admin: 0 | 1 }
  | { type: "remote_revoke"; id: string }
  | { type: "pair_approve"; requestId: string; approve: boolean }
  | { type: "restore_choice"; choice: "restore" | "default"; parts: RestoreParts; remember: boolean }
  | { type: "restore_mode"; mode: "ask" | "always" | "never"; parts: RestoreParts }
  | { type: "update_install"; version: string }
  | { type: "error_log"; lines: number }
  | { type: "error_report_preview"; kind: "manual" | "previous"; symptom: string; note: string }
  | { type: "error_report_send"; kind: "manual" | "previous"; symptom: string; note: string }
  | { type: "error_report_save"; kind: "manual" | "previous"; symptom: string; note: string }
  | { type: "error_report_dismiss_previous" }
  | { type: "load_advisor_apply"; id: string; to?: number | string }
  | { type: "load_advisor_undo" }
  | { type: "load_advisor_snooze" }
  | { type: "live_upsample_retry" }
  | { type: "get_auto_profile_config" }
  | { type: "set_auto_profile_config"; config: AutoProfileConfig }
  | { type: "list_audio_devices" }
  | {
      type: "start_level_check";
      input_device: string;
      level_db: number;
      channel: "both" | "left" | "right";
    }
  | { type: "stop_level_check" }
  | {
      /** K2: útvonal-próba telefonos mikrofonra (caps „remote_mic”); a válasz `mic_path_result`, közben nincs haladásüzenet */
      type: "start_mic_path_test";
      input_device: string;
      channel: "both" | "left" | "right";
      level_db: number;
    }
  | { type: "mic_cal_list" }
  | {
      /** K2 (caps „mic_cal_store”): `text` (a fájl szövege) vagy `points`; kötéssel (`bind_mic_key`) `base_rev` kötelező */
      type: "mic_cal_put";
      file_name: string;
      text?: string;
      points?: Array<{ freq: number; db: number }>;
      sensitivity_db?: number;
      angle?: 0 | 90;
      bind_mic_key?: string;
      base_rev?: number;
      source?: "migrated";
    }
  | { type: "mic_cal_get"; id: string }
  | { type: "mic_cal_bind"; mic_key: string; cal_id: string | null; base_rev: number }
  | { type: "mic_cal_rename"; mic_key: string; name: string | null; base_rev: number }
  | { type: "mic_cal_delete"; id: string; base_rev: number }
  | {
      type: "start_measurement";
      /** "sum" (L4, caps „measure_sum”): a két hangszóró együtt, csak `verify: true` mellett */
      channel: "both" | "left" | "right" | "sum";
      level_db: number;
      duration: number;
      target: "room_balanced" | "room_warm" | "flat" | "room_preserve";
      target_bass_db: number;
      target_treble_db: number;
      target_knee_hz: number;
      smoothing: "var" | 1 | 3 | 6 | 12;
      append: boolean;
      /** helyi bemenet azonosítója, vagy K2: `remote:<mic_key>` (telefonos mikrofon) */
      input_device: string;
      /** régi út (kalibráció a böngészőből); ha van, a motor ezt használja */
      cal_points?: Array<{ freq: number; db: number }>;
      /** K2 (caps „mic_cal_store”): a tárbeli kalibráció; `null` = kifejezetten nincs */
      cal_id?: string | null;
      /** U1: ellenőrző mérés a korrekcióval (a motor `verify` mezője) */
      verify?: boolean;
      /** R0: a mérőjel utáni felvétel (1,5–4 s); "zengés" mód: hosszabb */
      tail_sec?: number;
      /** R0: a hosszú IR megtartása pontonként */
      keep_ir?: boolean;
      /** S3: a hálózati brumm kivonása (csak ha a kapu átengedi); a régi motor figyelmen kívül hagyja */
      remove_hum?: boolean;
      /** 2.1 mélynyomó-illesztés (A út, caps „sub_align”): a mérés szerepe */
      sub_role?: SubAlignRole;
    }
  | { type: "stop_measurement" }
  | {
      type: "measurement_ir_save";
      point_id: number;
      channel: MeasurementIrChannel;
      name: string;
      /** R3a (caps „room_phase”): a minimálfázisú változat */
      variant?: MeasurementIrVariant;
    }
  | { type: "measurement_ir_get"; point_id: number; channel: MeasurementIrChannel; variant?: MeasurementIrVariant }
  /** Caps „ir_curve”: a ténylegesen szóló szűrő nagyságmenetének kérése (válasz: `ir_curve`). */
  | { type: "ir_curve_get" }
  | { type: "measurement_response_get"; point_id: number; channel: MeasurementIrChannel }
  | {
      /** R1: elemzés a megtartott IR-ből; a válasz `analysis_result` (csak a kérőnek) */
      type: "analysis_request";
      point_id: number;
      channel: MeasurementIrChannel;
      kind: AnalysisKind;
      req?: string;
      bands?: AnalysisBands;
      ms?: number;
      /** R3a fázisfajták: 0 / hiányzik = a teljes IR, különben 5..2000 ms-os ablak a fő csúcs után */
      window_ms?: number;
      /** R3a fdw: az ablak hossza ciklusban (1..200, alap 15) */
      cycles?: number;
      /** spectrogram, csd: a hang utáni rész hossza, a rács mérete és a sáv; mind elhagyható, a motor a határokra vág */
      range_ms?: number;
      slices?: number;
      points?: number;
      f_min?: number;
      f_max?: number;
    }
  | {
      /**
       * B1 (caps „room_phase_common”): közös többletfázis a csatorna korrekció nélküli, megtartott IR-es pontjaiból.
       * A motor a `band_lo` / `band_hi` értéket 20–5000 Hz közé, a `cycles`-t 1–200 közé vágja; `point_ids` nélkül az
       * összes pontból számol. Távoli kliensnél csak admin kérheti.
       */
      type: "analysis_request";
      kind: "excess_common";
      channel: MeasurementIrChannel;
      req?: string;
      point_ids?: number[];
      band_lo?: number;
      band_hi?: number;
      cycles?: number;
    }
  | {
      /** Részletes korrekció (`state.caps` „room_detailed”); válasz: `analysis_result` `detailed` objektummal */
      type: "analysis_request";
      kind: "detailed_correction";
      req: string;
      point_ids?: number[];
    }
  | {
      /** Részletes korrekció: a kliens utolsó „detailed_correction” válaszának szűrőfájlja a Convolver tárába */
      type: "measurement_ir_save";
      variant: DetailedIrVariant;
      name: string;
    }
  | {
      /**
       * Basszus-összhang (`state.caps` „bass_joint”): a két hangfal basszusszűrőinek együttes számítása a „both”
       * pontokból. A mono-keverést, a mélyvágást és a mintavételt a motor a saját állapotából veszi.
       */
      type: "analysis_request";
      kind: "bass_joint";
      req: string;
      point_ids?: number[];
      f_lo?: number;
      f_hi?: number;
      max_bands?: number;
      max_boost_db?: number;
      mode?: BassJointMode;
    }
  | {
      /**
       * 2.1 mélynyomó-illesztés (A út, `state.caps` „sub_align”): javaslatok számítása a `mains` és `sub`
       * felvételekből (`ws_bridge.hpp`, handleSubAlignRequest).
       */
      type: "analysis_request";
      kind: "sub_align";
      req: string;
      max_hz: number;
      current_cutoff_hz?: number;
      current_slope_db_per_oct?: SubAlignSlope;
      sub_slopes?: SubAlignSlope[];
      target?: "room_balanced" | "room_warm" | "flat" | "room_preserve";
      target_bass_db?: number;
      target_treble_db?: number;
      target_knee_hz?: number;
    }
  | {
      /**
       * 2.1 mélynyomó-illesztés (A út, `state.caps` „sub_align”): 0° / 180° polaritás-döntés a két együtt mért
       * felvételből (`ws_bridge.hpp`, handleSubAlignPolarityRequest).
       */
      type: "analysis_request";
      kind: "sub_align_polarity";
      req: string;
      crossover_hz: number;
    }
  | {
      /**
       * Újraszámolás. F3: mező nélkül is küldhető; ilyenkor a motor a legutóbbi beállítással számol, és a
       * `measurement_result`-ot (pontlistával) újra elküldi; pont nélkül `measurement_error` `NO_POINTS` jön.
       */
      type: "measurement_recompute";
      target?: "room_balanced" | "room_warm" | "flat" | "room_preserve";
      target_bass_db?: number;
      target_treble_db?: number;
      target_knee_hz?: number;
      smoothing?: "var" | 1 | 3 | 6 | 12;
    }
  | {
      type: "measurement_delete_point";
      point_id: number;
      target: "room_balanced" | "room_warm" | "flat" | "room_preserve";
      target_bass_db: number;
      target_treble_db: number;
      target_knee_hz: number;
      smoothing: "var" | 1 | 3 | 6 | 12;
    }
  | { type: "measurement_clear_points"; forget?: boolean }
  | { type: "measurement_archive_list" }
  | { type: "measurement_archive_save"; name?: string }
  | { type: "measurement_archive_open"; id: string }
  | { type: "measurement_archive_rename"; id: string; name: string }
  | { type: "measurement_archive_delete"; id: string }
  | { type: "measurement_archive_curve"; id: string; req?: string }
  | {
      type: "apply_measurement";
      channel: "both" | "left" | "right";
      delay_ms: number;
      invert: boolean;
      preamp_db: number;
      split?: boolean;
      bands: MeasurementBand[];
      bands_r?: MeasurementBand[];
      xover_band?: number;
    }
  | { type: "media"; action: "play" | "pause" | "toggle" | "stop" | "next" | "previous" | "seek"; position?: number }
  /** Kis kijelző (Pi) bejelentkezése / gépváltása (caps „pi_display”) */
  | { type: "set_display"; pi?: boolean; pi_machine?: "vu" | "reel" | "tt" }
  | { type: "get_media_art"; id: string }
  | { type: "get_media_lyrics"; id: string }
  | { type: "library_info" }
  | { type: "library_set_roots"; roots: string[] }
  | { type: "library_browse"; path: string }
  | { type: "library_rescan" }
  | { type: "library_albums"; offset: number; limit: number }
  | { type: "library_album"; id: string }
  | { type: "library_folder"; id: string; videos?: boolean }
  /** Az összes film, lapozva (caps „films”) */
  | { type: "library_films"; offset: number; limit: number }
  /** Filmek megnézettnek jelölése, illetve a jelölés levétele (caps „films”) */
  | { type: "library_films_watched"; ids: string[]; on: boolean }
  | { type: "video_paths"; ids: string[] }
  /** Részlet ismétlése (caps „loop”); a: -1 = vége */
  | { type: "loop_set"; a: number; b?: number }
  /** caps „stop_after”; minutes: 1…240, mostantól */
  | { type: "stop_after"; mode: "off" | "item" | "time"; minutes?: number; /** "item" mellett: csak a most szóló filmre */ only?: boolean }
  /** Saját jelölések (caps „marks”); a válasz mind a négyre `marks` */
  | { type: "marks_get"; id: string }
  | { type: "mark_add"; id: string; t: number; title: string }
  | { type: "mark_rename"; id: string; n: number; title: string }
  | { type: "mark_remove"; id: string; n: number }
  | { type: "library_art"; id: string }
  | { type: "queue_get" }
  | { type: "queue_play"; source: "album" | "folder" | "playlist" | "tracks" | "files" | "videos" | "url"; url?: string; id?: string; ids?: string[]; start?: string; paths?: string[] }
  | { type: "queue_play"; sources: LibrarySource[]; start?: string; fromStart?: boolean }
  | { type: "player_open"; path: string }
  | { type: "queue_load"; source: "album" | "folder" | "playlist"; id: string }
  | { type: "queue_jump"; index: number }
  | { type: "queue_add"; next: boolean; source: "album" | "folder" | "playlist" | "tracks" | "files" | "videos"; id?: string; ids?: string[]; paths?: string[] }
  | { type: "queue_add"; next: boolean; sources: LibrarySource[] }
  | { type: "queue_remove"; index: number }
  | { type: "queue_move"; from: number; to: number }
  | { type: "queue_clear" }
  | { type: "queue_repeat"; mode: "off" | "all" | "one" }
  | { type: "queue_shuffle"; on: boolean }
  | { type: "playlist_list" }
  | { type: "playlist_get"; id: string }
  | {
      type: "playlist_create";
      name: string;
      source?: "queue" | "album" | "folder" | "tracks";
      id?: string;
      ids?: string[];
      sources?: LibrarySource[];
      /** Rövid válasz (`playlist_result`) a teljes lista helyett */
      brief?: boolean;
      rules?: SmartPlaylistRules;
    }
  | { type: "playlist_update"; id: string; name?: string; rules?: SmartPlaylistRules }
  | { type: "playlist_delete"; id: string }
  /** `id` a lista azonosítója, ezért album és mappa csak a `sources` elemeként adható hozzá */
  | { type: "playlist_add"; id: string; source: "tracks"; ids: string[]; position?: number }
  | { type: "playlist_add"; id: string; sources: LibrarySource[]; position?: number; rev?: number; brief?: boolean }
  | { type: "playlist_undo"; id: string; step?: number; brief?: boolean }
  | { type: "playlist_remove"; id: string; indices: number[]; rev?: number }
  | { type: "playlist_move"; id: string; from: number; to: number }
  /** caps „playlist_edit”: `before` a mozgatás előtti sorszám (az elemszám: a lista vége) */
  | { type: "playlist_move"; id: string; indices: number[]; before: number; rev?: number }
  | { type: "radio_list" }
  | { type: "radio_play"; id: string }
  | { type: "radio_stop" }
  | { type: "radio_search"; q?: string; tag?: string; country?: string; bitrateMin?: number; offset?: number; limit?: number; req: string }
  /** Belehallgatás a listára vétel nélkül (helyi gép / admin); az állapotban `station: "try"` és a cím (`url`) */
  | { type: "radio_try"; name: string; url: string }
  | { type: "radio_catalog"; on: boolean }
  | { type: "radio_add"; name: string; url: string }
  | { type: "radio_update"; id: string; name?: string; url?: string }
  | { type: "radio_remove"; id: string }
  | { type: "radio_move"; from: number; to: number };
