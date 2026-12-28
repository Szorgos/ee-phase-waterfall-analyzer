/**
 * Teljes hanglánc a profilban (A9): a profil elhagyható `chain` mezője. A motor olvassa (`include/auto_profile.hpp`,
 * applyChain), a felület írja. A mezőnevek a `state` üzenet nevei. Ami közös marad (hangminőségi fokozat módjai, dither, A/B, a
 * Bass „csak a hatás”), az szándékosan nincs itt; az EQ és a Convolver kapcsolóját a profil fajtája dönti el.
 */
import { compressorFields, DEFAULT_COMPRESSOR, parseCompressor, type CompressorParams } from "@/dsp/compressor";
import { harmonicsForProfile, parseHarmonics, DEFAULT_HARMONICS, type HarmonicsParams } from "@/dsp/harmonics";
import type { PresetEntry } from "@/dsp/presets";
import { isSubsonicOn } from "@/dsp/subsonic";
import type {
  AutogainParams,
  BassParams,
  ConvolverParams,
  CrossfeedParams,
  DspModuleId,
  LimiterParams,
  LoudnessParams,
  MagicParams,
  MonoParams,
  OutstageParams,
  StereoParams,
} from "@/ws/protocol";

/** A motor képessége: `load_profile` → `profile_loaded`, és a `chain` mező alkalmazása. */
export const PROFILE_CHAIN_CAP = "profile_chain";
export const PROFILE_CHAIN_VERSION = 1;

/** A láncba kerülő modulok, a DSP-lánc panel sorrendjében; a felirat ugyanaz, mint ott. */
export const CHAIN_MODULES = [
  { id: "loudness", labelKey: "mod.loudness" },
  { id: "magic", labelKey: "mod.magic" },
  { id: "crossfeed", labelKey: "mod.crossfeed" },
  { id: "stereo", labelKey: "mod.stereo" },
  { id: "bass", labelKey: "mod.bass" },
  { id: "harmonics", labelKey: "mod.harmonics" },
  { id: "compressor", labelKey: "mod.compressor" },
  { id: "mono", labelKey: "mod.mono" },
  { id: "autogain", labelKey: "mod.autogain" },
  { id: "limiter", labelKey: "mod.limiter" },
  { id: "outstage", labelKey: "os.tab" },
] as const satisfies ReadonlyArray<{ id: DspModuleId; labelKey: string }>;

/** Részobjektumonként a profilba kerülő mezők. */
const SECTION_FIELDS = {
  autogain: ["target", "maxGain"],
  limiter: [
    "mode", "threshold", "lookahead", "attack", "release", "boost", "stereoLink", "alr", "alrAttack", "alrRelease", "alrKnee",
    "alrKneeSmooth", "inputGain", "outputGain",
  ],
  loudness: ["volume", "inputGain", "outputGain", "std", "hclip", "hclipRange", "approx"],
  crossfeed: ["fcut", "feed", "preset"],
  bass: ["amount", "harmonics", "scope", "floor", "blend", "floorActive", "inputGain", "outputGain"],
  stereo: [
    "inputGain", "outputGain", "balanceIn", "balanceOut", "softclip", "mutel", "muter", "phasel", "phaser", "mode", "slev", "sbal",
    "mlev", "mpan", "stereoBase", "delay", "scLevel", "stereoPhase", "dry", "wet",
  ],
  monoBass: ["subsonicHz", "amount", "freqHz"],
  magic: ["amount", "character", "content"],
  convolver: ["irWidth", "autogain", "dry", "wet", "inputGain", "outputGain"],
  outstage: ["delayL", "delayR", "gainL", "gainR", "invertL", "invertR"],
} as const;

export type ChainSectionId = keyof typeof SECTION_FIELDS;
const SECTION_IDS = Object.keys(SECTION_FIELDS) as ChainSectionId[];
const MODULE_IDS = CHAIN_MODULES.map((m) => m.id) as readonly DspModuleId[];

type Section = Record<string, number>;
/** Csak a megváltozott mezők (a felhasználó egy állítása). */
export type ProfileChainPatch = {
  modules?: Section;
  /** A `state.harmonics` és a `state.compressor` mezői, tömbökkel; ezért külön, nem `Section`. */
  harmonics?: Record<string, unknown>;
  compressor?: Record<string, unknown>;
} & { [K in ChainSectionId]?: Section };
export type ProfileChain = { v: number } & ProfileChainPatch;

/** A tároló azon része, amelyből a lánc összeáll. */
export interface ChainSource {
  modules: Record<DspModuleId, boolean>;
  autogain: AutogainParams;
  limiter: LimiterParams;
  loudness: LoudnessParams;
  crossfeed: CrossfeedParams;
  crossfeedPreset: number;
  bass: BassParams;
  harmonics: HarmonicsParams;
  compressor: CompressorParams;
  stereo: StereoParams;
  monoBass: MonoParams;
  magic: MagicParams;
  convolver: ConvolverParams;
  outstage: OutstageParams;
}

export function isChainModule(mod: string): boolean {
  return (MODULE_IDS as readonly string[]).includes(mod);
}

function numeric(v: unknown): number | null {
  if (typeof v === "boolean") return v ? 1 : 0;
  return typeof v === "number" && Number.isFinite(v) ? +v.toFixed(4) : null;
}

/** Egy részobjektum profilba kerülő mezői számként; a többi (közös vagy ismeretlen) mező kimarad. */
export function chainSection(id: ChainSectionId, values: object): Section {
  const rec = values as Record<string, unknown>;
  const out: Section = {};
  for (const f of SECTION_FIELDS[id]) {
    const n = numeric(rec[f]);
    if (n !== null) out[f] = n;
  }
  return out;
}

/** A teljes lánc a tároló állapotából. */
export function buildProfileChain(s: ChainSource): ProfileChain {
  const modules: Section = {};
  for (const id of MODULE_IDS) modules[id] = s.modules[id] ? 1 : 0;
  return {
    v: PROFILE_CHAIN_VERSION,
    modules,
    autogain: chainSection("autogain", s.autogain),
    limiter: chainSection("limiter", s.limiter),
    loudness: chainSection("loudness", s.loudness),
    crossfeed: chainSection("crossfeed", { ...s.crossfeed, preset: s.crossfeedPreset }),
    bass: chainSection("bass", s.bass),
    harmonics: harmonicsForProfile(s.harmonics),
    compressor: compressorFields(s.compressor),
    stereo: chainSection("stereo", s.stereo),
    monoBass: chainSection("monoBass", s.monoBass),
    magic: chainSection("magic", s.magic),
    convolver: chainSection("convolver", s.convolver),
    outstage: chainSection("outstage", s.outstage),
  };
}

function isRecord(v: unknown): v is Record<string, unknown> {
  return Boolean(v) && typeof v === "object" && !Array.isArray(v);
}

/** A profil lánca; `null`: nincs, vagy a motor sem ismeri a változatát (akkor csak a hangszín töltődik be). */
export function readProfileChain(p: PresetEntry | undefined): ProfileChain | null {
  const c = p?.chain;
  return isRecord(c) && c.v === PROFILE_CHAIN_VERSION ? (c as unknown as ProfileChain) : null;
}

export function mergeChainPatch(a: ProfileChainPatch, b: ProfileChainPatch): ProfileChainPatch {
  const out: Record<string, unknown> = { ...a };
  for (const [k, sec] of Object.entries(b)) {
    if (!isRecord(sec) || Object.keys(sec).length === 0) continue;
    out[k] = { ...(isRecord(out[k]) ? (out[k] as object) : {}), ...sec };
  }
  return out as ProfileChainPatch;
}

/** A profil a módosított lánccal; `null`: nincs lánca, vagy semmi nem változott. A nem érintett és ismeretlen mezők maradnak. */
export function patchedChain(p: PresetEntry, patch: ProfileChainPatch): ProfileChain | null {
  const cur = readProfileChain(p);
  if (!cur) return null;
  const next = mergeChainPatch(cur, patch) as ProfileChain;
  return JSON.stringify(next) === JSON.stringify(cur) ? null : next;
}

/** A motor a `state`-ben mezőnként 0–3 tizedesre kerekít: ekkora eltérés még ugyanaz a beállítás. */
const SAME_TOLERANCE = 0.06;

/**
 * Ugyanaz-e a két lánc a hallható beállításokban. Hiányzó mező nem eltérés: azt a betöltés sem változtatja meg.
 * A kikapcsolt modulok beállítása sem számít, és a Convolveré sem: az a hangszínnel együtt vált.
 */
export function sameChain(a: ProfileChain, b: ProfileChain): boolean {
  const on = (c: ProfileChain, id: string) => c.modules?.[id];
  for (const id of MODULE_IDS) {
    const x = on(a, id), y = on(b, id);
    if (x !== undefined && y !== undefined && Boolean(x) !== Boolean(y)) return false;
  }
  // A Felharmonikusokat, illetve a Kompresszort nem ismerő lánc betöltéskor kikapcsolja a modult (auto_profile.hpp)
  for (const id of ["harmonics", "compressor"]) if (Boolean(on(a, id)) !== Boolean(on(b, id))) return false;
  if (on(b, "compressor") && !sameCompressor(a.compressor, b.compressor)) return false;
  if (on(b, "harmonics") && !sameHarmonics(a.harmonics, b.harmonics)) return false;
  for (const id of SECTION_IDS) {
    if (id === "convolver" || (id !== "monoBass" && !on(b, id))) continue;
    const x: Section = a[id] ?? {}, y: Section = b[id] ?? {};
    for (const f of SECTION_FIELDS[id]) {
      if (id === "monoBass" && f !== "subsonicHz" && !on(b, "mono")) continue;
      if (x[f] !== undefined && y[f] !== undefined && Math.abs(x[f]! - y[f]!) > SAME_TOLERANCE) return false;
    }
  }
  return true;
}

/** Ugyanaz-e a két Felharmonikusok-beállítás (hiányzó mező: alapérték), a motor kerekítésén belül. */
function sameHarmonics(a: unknown, b: unknown): boolean {
  const flat = (v: unknown) => {
    const p = parseHarmonics(v, DEFAULT_HARMONICS);
    return [p.mode, p.amount, p.bands, ...p.xover, ...p.on.map(Number), ...p.pct.flat(), p.dynamics, Number(p.match), ...Object.values(p.tube)];
  };
  const x = flat(a);
  return flat(b).every((v, i) => Math.abs(v - x[i]!) <= SAME_TOLERANCE);
}

function sameCompressor(a: unknown, b: unknown): boolean {
  const flat = (v: unknown) => {
    const { match: _match, compare: _compare, on, ...p } = parseCompressor(v, DEFAULT_COMPRESSOR);   // az azonos hangerő csak az A/B-re hat
    return [...on.map(Number), ...Object.values(p).flat()];
  };
  const x = flat(a);
  return flat(b).every((v, i) => Math.abs(v - x[i]!) <= SAME_TOLERANCE);
}

/** A bekapcsolt modulok felirata (a mentési ablakhoz); a Mélyvágás a Mono után, mint a DSP-láncban. */
export function activeChainLabels(s: Pick<ChainSource, "modules" | "monoBass">): string[] {
  return CHAIN_MODULES.flatMap((m) => [
    ...(s.modules[m.id] ? [m.labelKey] : []),
    ...(m.id === "mono" && isSubsonicOn(s) ? ["ctl.monoSubsonic"] : []),
  ]);
}

/** Emel-e valamelyik bekapcsolt modul a jel szintjén, miközben a Limiter ki van kapcsolva (figyelmeztetés mentéskor). */
export function chainBoostsWithoutLimiter(s: ChainSource): boolean {
  const { modules: m } = s;
  if (m.limiter) return false;
  return (
    (m.autogain && s.autogain.maxGain > 0) ||
    m.harmonics ||
    (m.compressor && s.compressor.maxUp > 0) ||
    (m.bass && (s.bass.amount > 0 || s.bass.inputGain > 0 || s.bass.outputGain > 0)) ||
    (m.loudness && (s.loudness.inputGain > 0 || s.loudness.outputGain > 0)) ||
    (m.stereo && [s.stereo.inputGain, s.stereo.outputGain, s.stereo.slev, s.stereo.mlev, s.stereo.wet].some((g) => g > 0)) ||
    (m.outstage && (s.outstage.gainL > 0 || s.outstage.gainR > 0)) ||
    (m.convolver && [s.convolver.inputGain, s.convolver.outputGain, s.convolver.dry, s.convolver.wet].some((g) => g > 0))
  );
}
