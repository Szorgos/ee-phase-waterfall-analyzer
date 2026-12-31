/**
 * AutoEq online letöltés és kézi EQ/IR import alkalmazási logika (F-061, F-062).
 * 100%-osan a régi `gui_integrated_system.html` (L12031–12045, L12915–13285, L15855–16091)
 * szabályait és WS-üzenetsorrendjét követi:
 * - Zéró Dupla-Preamp védelem (explicit Preamp közvetlenül, hiányzó esetén 600-pontos auto-guard)
 * - Automatikus Limiter-védelem (-1.0 dB threshold, oversampling 22, boost 0; negatív preampnál BE)
 * - Delay/Outstage bekapcsolás, Split L/R EQ, IR-hivatkozás (AEIR/AEIS), 12 MB profiltár-korlát.
 */
import { readDelayMemory, rememberDelay, writeDelayMemory } from "@/dsp/profileDelay";
import { computeAutoPreamp, computePreampGuard } from "@/dsp/eqMath";
import {
  buildAeirFrame,
  buildAeisFrame,
  computeIrContentId,
  decodeWavBuffer,
  IrChannelCountError,
  type DecodedIr,
} from "@/dsp/irBinary";
import { normBand, type PresetEntry, type PresetKind, type PresetsDoc } from "@/dsp/presets";
import {
  ownerFromIndexItem,
  rigFilterGroup,
  rigFromIndexItem,
  type RigFilterKey,
} from "@/dsp/rigMap";
import { readRoomMeasurementSnapshot } from "@/dsp/eqTargetOverlay";
import type { EqFor } from "@/dsp/eqFor";
import { roomMeasurementTarget, type ProfileMeasurement, type ProfileTarget } from "@/dsp/profileTarget";
import { useAppStore } from "@/store/appStore";
import {
  flushPendingPresetEdits,
  holdIrForProfile,
  lowBandsForProfile,
  useDspStore,
  withoutChainAutosave,
} from "@/store/dspStore";
import { waitForIrStored } from "@/store/toolsStore";
import type {
  AqulifyImportApi,
  AutoEqIndexItem,
  SharedParsedConfig,
} from "@/utils/sharedScripts";
import type { DspModuleId, EqBandPayload } from "@/ws/protocol";
import { sendEngineBinary, sendEngineMessage } from "@/ws/session";

export const PRESET_DOC_MAX_BYTES = 12 * 1024 * 1024;
export const AUTOEQ_RAW_BASE =
  "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results";
export const IMPORT_EQ_RE = /\.(txt|csv|yml|yaml)$/i;
export const IMPORT_IR_RE = /\.(wav|irs)$/i;

export interface NormalizedImportResult {
  preamp: number | null; // null ha a fájlban nem volt explicit Preamp (vagy 0)
  bandsL: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  delayLMs: number;
  delayRMs: number;
  convL: string | null;
  convR: string | null;
  skipped: ImportSkippedLine[];
  format: string;
}

/** Egy kihagyott sor: a sor szövege, a parser magyar oka, és ha van, a fordítási kód a paramétereivel. */
export interface ImportSkippedLine {
  line: string;
  reason: string;
  code?: string;
  params?: Record<string, string | number>;
}

/** A kihagyás oka a felület nyelvén: kódnál a `skip.<kód>` fordítás, különben a parser (magyar) szövege. */
export function skippedReasonText(
  s: ImportSkippedLine,
  tr: (key: string, params?: Record<string, string | number>) => string
): string {
  return s.code ? tr(`skip.${s.code}`, s.params ?? {}) : s.reason;
}

/**
 * Több fájl kihagyott sorainak összesítése (mappás / kötegelt import): darabszám és az első ok – ugyanaz a jelzés,
 * mint az egyfájlos importnál (`fmt.skipped`). Üres szöveg, ha nem maradt ki semmi.
 */
export function skippedSummaryNote(
  lists: ReadonlyArray<readonly ImportSkippedLine[]>,
  tr: (key: string, params?: Record<string, string | number>) => string
): string {
  let n = 0;
  let first: ImportSkippedLine | undefined;
  for (const l of lists) {
    n += l.length;
    if (!first && l.length > 0) first = l[0];
  }
  return first ? tr("fmt.skipped", { n, reason: skippedReasonText(first, tr) }) : "";
}

function normalizeSkipped(raw: unknown): ImportSkippedLine[] {
  if (!Array.isArray(raw)) return [];
  const out: ImportSkippedLine[] = [];
  for (const s of raw) {
    if (!Array.isArray(s)) continue;
    const item: ImportSkippedLine = { line: String(s[0] ?? ""), reason: String(s[1] ?? "") };
    if (typeof s[2] === "string" && s[2]) item.code = s[2];
    if (s[3] && typeof s[3] === "object") item.params = s[3] as Record<string, string | number>;
    out.push(item);
  }
  return out;
}

export interface ApplyImportOptions {
  resetOtherModules: boolean;
  kind: PresetKind;
  presetName: string;
  fileCache?: Map<string, File>;
  /** Az EQ-hoz tartozó AutoEq-mérés azonosítója és a cél, amelyikre az EQ készült: a profillal együtt mentődik. */
  measurement?: ProfileMeasurement;
  target?: ProfileTarget;
  /** Melyik célhoz készült az EQ (kész fejhallgató-EQ-nál). */
  eqFor?: EqFor;
}

export interface ApplyImportOutcome {
  ok: boolean;
  error?: string;
  finalPreamp: number;
  preampSource: "factory" | "guard" | "clean";
  /**
   * A fájl saját preampja, ha a túlvezérlés elleni védelem ennél lejjebb állította (a görbecsúcs nagyobb volt);
   * különben null. A visszajelzés ilyenkor a beállított értéket és az eredetit is megnevezi (`imp.noteGuardFile`).
   */
  guardedFilePreamp: number | null;
  limiterArmed: boolean;
  savedPresetName?: string;
  missingConvFiles: string[];
  irLoaded: boolean;
}

export function importBaseName(fileName: string): string {
  return fileName
    .replace(/^.*[\\/]/, "")
    .replace(/\.(txt|csv|yml|yaml|wav|irs)$/i, "")
    .replace(/[\s_-]+ParametricEQ$/i, "")
    .trim();
}

/**
 * Szöveg elemzése a közös `window.AqulifyImport` (`../import_parser.js`) segítségével.
 * Megfelel a régi `parseApoParametric` (gui_integrated_system.html L12985–13033) függvénynek.
 */
export function parseImportText(
  text: string,
  api: AqulifyImportApi
): NormalizedImportResult {
  const isYaml =
    text.includes("pipeline:") ||
    (text.includes("filters:") && /\btype\s*:/.test(text));
  const raw: SharedParsedConfig = isYaml
    ? api.parseCamillaDspYaml(text)
    : api.parseApoText(text);

  let rawBandsL = Array.isArray(raw.bandsL) ? raw.bandsL : [];
  const rawBandsR = Array.isArray(raw.bandsR) ? raw.bandsR : [];

  // GraphicEQ pontok automatikus redukciója max 10 parametrikus sávra (L12996–13001).
  // A `reduceBands` objektumot ad vissza ({ bands, peakErr, rmsErr }), a sávok a `bands` mezőben vannak
  // (a régi felület is így használja: gui_integrated_system.html L9461–9462).
  if (rawBandsL.length === 0 && Array.isArray(raw.points) && raw.points.length > 0) {
    const reduced = api.reduceBands(raw.points, 10);
    rawBandsL = Array.isArray(reduced?.bands) ? reduced.bands : [];
  }

  const bandsL = rawBandsL
    .map((b) => normBand(b))
    .filter((b): b is EqBandPayload => b !== null);
  const bandsR = rawBandsR
    .map((b) => normBand(b))
    .filter((b): b is EqBandPayload => b !== null);

  // Explicit Preamp felismerése (L13029: 0.0 -> null, kivéve ha expliciten szerepelt szövegben)
  const hasExplicitPreamp = /(?:^|\n)\s*Preamp\s*:/i.test(text) || raw.preamp !== 0;
  const preamp =
    hasExplicitPreamp && Number.isFinite(raw.preamp)
      ? Math.max(-36, Math.min(24, Number(raw.preamp)))
      : null;

  return {
    preamp: preamp !== 0 ? preamp : hasExplicitPreamp ? 0 : null,
    bandsL,
    bandsR,
    eqSplit: Boolean(raw.eqSplit && (bandsR.length > 0 || rawBandsR.length > 0)),
    delayLMs: Number.isFinite(raw.delayLMs) && raw.delayLMs > 0 ? Number(raw.delayLMs) : 0,
    delayRMs: Number.isFinite(raw.delayRMs) && raw.delayRMs > 0 ? Number(raw.delayRMs) : 0,
    convL: raw.convL || null,
    convR: raw.convR || null,
    skipped: normalizeSkipped(raw.skipped),
    format: raw.format || (isYaml ? "CamillaDSP YAML" : "APO Parametric EQ"),
  };
}

/** Az AutoEq-indexben szereplő mérők és elemszámaik (elemszám szerint csökkenő, azon belül névsorrendben). */
export interface AutoEqOwnerCount {
  owner: string;
  count: number;
}

export function collectAutoEqOwners(index: readonly AutoEqIndexItem[]): AutoEqOwnerCount[] {
  const counts = new Map<string, number>();
  for (const hp of index) {
    const owner = ownerFromIndexItem(hp);
    if (!owner) continue;
    counts.set(owner, (counts.get(owner) ?? 0) + 1);
  }
  return Array.from(counts.entries())
    .map(([owner, count]) => ({ owner, count }))
    .sort((a, b) => b.count - a.count || a.owner.localeCompare(b.owner, "en", { sensitivity: "base" }));
}

/**
 * AutoEq kereső és szűrő logika:
 * - név szerinti részszöveg-keresés,
 * - mérő szerinti szűrés az útvonal első tagja (`ownerFromIndexItem`) alapján,
 * - mérőfej szerinti szűrés a `rigFromIndexItem` / `rigFilterGroup` alapján.
 * Azonos modellnevű sorok (ha több mérőnél is megvannak) egymás alatt maradnak, az első előfordulás sorrendjében.
 */
export function filterAutoEqItems(
  index: readonly AutoEqIndexItem[],
  query: string,
  ownerFilter = "all",
  rigFilter: RigFilterKey = "all"
): AutoEqIndexItem[] {
  const q = query.trim().toLowerCase();
  const ownerNorm = ownerFilter.trim().toLowerCase();
  const matched = index.filter((hp) => {
    if (q && !hp.name.toLowerCase().includes(q)) return false;
    if (ownerNorm && ownerNorm !== "all") {
      if (ownerFromIndexItem(hp).toLowerCase() !== ownerNorm) return false;
    }
    if (rigFilter !== "all") {
      if (rigFilterGroup(rigFromIndexItem(hp)) !== rigFilter) return false;
    }
    return true;
  });

  // Modellnév szerinti stabil csoportosítás: az azonos nevű mérések egymás alatt jelennek meg.
  const firstPos = new Map<string, number>();
  for (let i = 0; i < matched.length; i++) {
    const key = matched[i]!.name.trim().toLowerCase();
    if (!firstPos.has(key)) firstPos.set(key, i);
  }
  return matched
    .map((item, idx) => ({ item, idx, group: firstPos.get(item.name.trim().toLowerCase())! }))
    .sort((a, b) => a.group - b.group || a.idx - b.idx)
    .map((entry) => entry.item);
}

/**
 * Online AutoEq profil letöltése KIZÁRÓLAG felhasználói kérésre (L12915–12962).
 * Ugyanazt a 2 URL-t próbálja sorrendben, `{ cache: "no-store" }`-ral.
 */
export async function downloadAutoEqProfileText(hp: AutoEqIndexItem): Promise<string> {
  const base = `${AUTOEQ_RAW_BASE}/${hp.path}`;
  const folderName = hp.path.split("/").pop() || "";
  const urls = [`${base}/${folderName}%20ParametricEQ.txt`, `${base}/README.md`];

  let lastErr = "HTTP";
  for (const url of urls) {
    try {
      const resp = await fetch(url, { cache: "no-store" });
      if (!resp.ok) {
        lastErr = String(resp.status);
        continue;
      }
      const text = await resp.text();
      if (/Filter\s*\d+:/i.test(text)) {
        return text;
      }
    } catch (e) {
      lastErr = e instanceof Error ? e.message : "network";
    }
  }
  throw new Error(lastErr);
}

/** Tartalék online INDEX.md letöltés CSAK ha a felhasználó kifejezetten kéri */
export async function downloadAutoEqIndexFallback(): Promise<AutoEqIndexItem[]> {
  const resp = await fetch(`${AUTOEQ_RAW_BASE}/INDEX.md`, { cache: "no-store" });
  if (!resp.ok) throw new Error(String(resp.status));
  const md = await resp.text();
  const re = /^- \[(.*?)\]\(\.\/(.*?)\) by (.*)$/gm;
  const items: AutoEqIndexItem[] = [];
  let m: RegExpExecArray | null;
  while ((m = re.exec(md)) !== null) {
    items.push({ name: m[1]!, path: m[2]!, source: m[3]! });
  }
  return items;
}

function lookupFileInCache(cache: Map<string, File>, refPath: string): File | null {
  const norm = refPath.replace(/\\/g, "/").trim().toLowerCase();
  const base = norm.split("/").pop() || norm;
  return cache.get(norm) ?? cache.get(base) ?? null;
}

async function decodeIrFromFile(file: File): Promise<DecodedIr | null> {
  const buf = await file.arrayBuffer();
  try {
    return decodeWavBuffer(buf, file.name);
  } catch (err) {
    // 3 vagy 5+ csatornás IR: nem kerül be (a hívó sikertelennek jelzi), nem csonkoljuk csendben
    if (err instanceof IrChannelCountError) return null;
    throw err;
  }
}

function savePresetDocEntry(name: string, entry: PresetEntry): { savedName: string; full: boolean } {
  const dsp = useDspStore.getState();
  const prevDoc: PresetsDoc = dsp.presetsDoc;
  const cleanName = (name || "Import").trim().slice(0, 120) || "Import";
  const nowIso = new Date().toISOString();
  const nextDoc: PresetsDoc = {
    ...prevDoc,
    version: prevDoc.version || 1,
    active: cleanName,
    presets: {
      ...prevDoc.presets,
      [cleanName]: {
        ...entry,
        created: prevDoc.presets[cleanName]?.created ?? nowIso,
        updated: nowIso,
      },
    },
  };
  const json = JSON.stringify(nextDoc);
  if (json.length > PRESET_DOC_MAX_BYTES) {
    return { savedName: cleanName, full: true };
  }
  try {
    localStorage.setItem("aether_presets", json);
  } catch {
    // Figyelmen kívül hagyható
  }
  useDspStore.setState({ presetsDoc: nextDoc });
  sendEngineMessage({ type: "save_presets", data: json });
  return { savedName: cleanName, full: false };
}

/**
 * Importált EQ/Delay/IR konfiguráció alkalmazása pontos 4.0-s sorrendben (`L13184–13268`).
 */
export async function applyImportedConfig(
  parsed: NormalizedImportResult,
  opts: ApplyImportOptions
): Promise<ApplyImportOutcome> {
  const hasEq = parsed.bandsL.length > 0 || parsed.bandsR.length > 0;
  const hasDelay = parsed.delayLMs > 0 || parsed.delayRMs > 0;
  const hasConv = Boolean(parsed.convL || parsed.convR);

  if (!hasEq && !hasDelay && !hasConv) {
    return {
      ok: false,
      error: "empty",
      finalPreamp: 0,
      preampSource: "clean",
      guardedFilePreamp: null,
      limiterArmed: false,
      missingConvFiles: [],
      irLoaded: false,
    };
  }

  // A régi profil még el nem mentett állítása az import előtt mentődik: utána már az importált profil az aktív
  flushPendingPresetEdits();
  const dsp = useDspStore.getState();

  // 1. Zéró Dupla-Preamp védelem (L13201–13223)
  let finalPreamp = 0;
  let preampSource: "factory" | "guard" | "clean" = "clean";
  let guardedFilePreamp: number | null = null;
  const sr = useAppStore.getState().sampleRate ?? 48000;
  if (parsed.preamp !== null) {
    finalPreamp = parsed.preamp;
    preampSource = "factory";
    // A fájl preampja marad, ha elég; ha a görbecsúcs nagyobb, a túlvezérlés elleni védelem lejjebb viszi
    // (4.x: drawEq + imp.noteGuardFile, gui_integrated_system.html L13298–13304)
    if (hasEq) {
      const g = computePreampGuard(parsed.bandsL, parsed.bandsR, parsed.eqSplit, finalPreamp, "profile", sr);
      if (g.changed && g.preamp < finalPreamp) {
        guardedFilePreamp = finalPreamp;
        finalPreamp = g.preamp;
        preampSource = "guard";
      }
    }
  } else if (hasEq) {
    const auto = computeAutoPreamp(parsed.bandsL, parsed.bandsR, parsed.eqSplit, sr);
    if (auto.peakDb > 0.05) {
      finalPreamp = auto.recommendedPreamp;
      preampSource = "guard";
    }
  }

  // 2. Kézi importnál a többi kiegészítő modul kikapcsolása (L13225–13231). Az import kapcsolásai nem az addig aktív
  // profil láncának módosításai
  if (opts.resetOtherModules) {
    const resetList: readonly DspModuleId[] = [
      "crossfeed",
      "convolver",
      "bass",
      "mono",
      "autogain",
    ];
    for (const mod of resetList) {
      withoutChainAutosave(() => dsp.setModuleEnabled(mod, false));
    }
  }

  // 3. EQ modul kapcsolása (L13233)
  dsp.setModuleEnabled("eq", hasEq);

  // 4. Delay / Outstage (L13236–13239)
  // A késleltetést a most készülő profil hozza: a következő, késleltetés nélküli profilnál a mostani állapot jön vissza
  writeDelayMemory(
    hasDelay
      ? rememberDelay(readDelayMemory(), { on: dsp.modules.outstage, outstage: dsp.outstage }, [parsed.delayLMs, parsed.delayRMs])
      : null
  );
  if (hasDelay) {
    withoutChainAutosave(() => dsp.setModuleEnabled("outstage", true));
  }
  const os = {
    ...dsp.outstage,
    delayL: parsed.delayLMs,
    delayR: parsed.delayRMs,
  };
  useDspStore.setState({ outstage: os });
  sendEngineMessage({
    type: "set_outstage",
    delayL: os.delayL,
    delayR: os.delayR,
    gainL: os.gainL,
    gainR: os.gainR,
    invertL: os.invertL ? 1 : 0,
    invertR: os.invertR ? 1 : 0,
    dither: os.dither,
    bits: os.bits === 16 ? 16 : 24,
  });

  // 5. Konvolúció (IR-hivatkozású import, L13242 / L13164–13181)
  const missingConvFiles: string[] = [];
  let irLoaded = false;
  if (hasConv) {
    const cache = opts.fileCache ?? new Map<string, File>();
    const fL = parsed.convL ? lookupFileInCache(cache, parsed.convL) : null;
    const fR = parsed.convR ? lookupFileInCache(cache, parsed.convR) : null;
    if (parsed.convL && !fL) missingConvFiles.push(parsed.convL);
    if (parsed.convR && !fR && parsed.convR !== parsed.convL) missingConvFiles.push(parsed.convR);

    if (missingConvFiles.length === 0 && (fL || fR)) {
      const decL = fL ? await decodeIrFromFile(fL) : null;
      const decR = fR && fR !== fL ? await decodeIrFromFile(fR) : decL;
      let merged: DecodedIr | null = null;
      if (decL && decR && fR && fR !== fL) {
        const frames = Math.max(decL.frames, decR.frames);
        const ch0 = new Float32Array(frames);
        const ch1 = new Float32Array(frames);
        ch0.set(decL.channels[0] ?? new Float32Array(0));
        ch1.set(decR.channels[decR.channels.length > 1 ? 1 : 0] ?? new Float32Array(0));
        merged = { name: `${decL.name} + ${decR.name}`, sr: decL.sr, channels: [ch0, ch1], frames };
      } else if (decL) {
        merged = decL;
      } else if (decR) {
        const frames = decR.frames;
        const zeros = new Float32Array(frames);
        const ch1 = new Float32Array(frames);
        ch1.set(decR.channels[0] ?? new Float32Array(0));
        merged = { name: decR.name, sr: decR.sr, channels: [zeros, ch1], frames };
      }

      if (merged) {
        sendEngineBinary(buildAeirFrame(merged));
        holdIrForProfile(merged);
        dsp.setModuleEnabled("convolver", true);
        dsp.setModuleEnabled("eq", false);
        irLoaded = true;
      }
    }
  }

  // 6. Automatikus Limiter-védelem (`armLimiterForProfile(finalPreamp, true)`, L12031–12045)
  const nextLimiter = {
    ...dsp.limiter,
    threshold: -1.0,
    oversampling: 22,
    boost: false,
  };
  useDspStore.setState({ limiter: nextLimiter });
  sendEngineMessage({
    type: "set_limiter",
    mode: nextLimiter.mode,
    oversampling: 22,
    dither: nextLimiter.dither,
    threshold: -1.0,
    lookahead: nextLimiter.lookahead,
    attack: nextLimiter.attack,
    release: nextLimiter.release,
    stereoLink: nextLimiter.stereoLink,
    boost: 0,
    inputGain: nextLimiter.inputGain,
    outputGain: nextLimiter.outputGain,
    alr: nextLimiter.alr ? 1 : 0,
    alrAttack: nextLimiter.alrAttack,
    alrRelease: nextLimiter.alrRelease,
    alrKnee: nextLimiter.alrKnee,
    alrKneeSmooth: nextLimiter.alrKneeSmooth,
  });
  let limiterArmed = false;
  if (finalPreamp < 0) {
    withoutChainAutosave(() => dsp.setModuleEnabled("limiter", true));
    limiterArmed = true;
  }

  // 7. EQ mód IIR (0) + atomi `set_eq` küldése (L13245–13250)
  sendEngineMessage({ type: "set_eq_mode", val: 0 });
  useDspStore.setState({
    eqMode: 0,
    preamp: finalPreamp,
    preampOrigin:
      Math.abs(finalPreamp) < 0.01
        ? "clean"
        : preampSource === "factory"
          ? "profile"
          : preampSource === "guard"
            ? "auto"
            : "clean",
    eqSplit: parsed.eqSplit,
    bands: parsed.bandsL,
    bandsR: parsed.eqSplit ? parsed.bandsR : [],
    selectedBandIndex: 0,
  });
  sendEngineMessage({
    type: "set_eq",
    bands: parsed.bandsL,
    preamp: finalPreamp,
    split: parsed.eqSplit ? 1 : 0,
    ...(parsed.eqSplit ? { bandsR: parsed.bandsR } : {}),
  });
  // Bekapcsolt „Auto” mellett a függőleges nézet a betöltött görbéhez igazodik (4.x: scheduleEqAutoFit)
  if (hasEq) useDspStore.getState().autoFitEqView();

  // 8. Profil mentése (`save_presets`, L13253)
  const entry: PresetEntry = {
    kind: opts.kind,
    bands: parsed.bandsL,
    preamp: finalPreamp,
    eqMode: 0,
    ...(parsed.eqSplit ? { eqSplit: true, bandsR: parsed.bandsR } : {}),
    ...(hasDelay ? { delayLMs: parsed.delayLMs, delayRMs: parsed.delayRMs } : {}),
    ...(opts.measurement ? { measurement: opts.measurement } : {}),
    ...(opts.target ? { target: opts.target } : {}),
    ...(opts.eqFor ? { eqFor: opts.eqFor } : {}),
  };
  const { savedName } = savePresetDocEntry(opts.presetName, entry);

  return {
    ok: true,
    finalPreamp,
    preampSource,
    guardedFilePreamp,
    limiterArmed,
    savedPresetName: savedName,
    missingConvFiles,
    irLoaded,
  };
}

/**
 * Kötegelt / mappás IR fájl eltárolása `AEIS` bináris kerettel és profilként mentése (L16030–16091).
 */
export async function importSingleIrPreset(file: File): Promise<{ ok: boolean; duplicate?: boolean; name: string }> {
  const name = importBaseName(file.name) || file.name;
  const decoded = await decodeIrFromFile(file);
  if (!decoded) return { ok: false, name };
  const id = computeIrContentId(decoded.sr, decoded.channels);
  const existing = Object.values(useDspStore.getState().presetsDoc.presets).some(
    (p) => p.kind === "ir" && p.ir?.id === id
  );
  if (existing) return { ok: true, duplicate: true, name };

  const ok = sendEngineBinary(buildAeisFrame(id, decoded));
  if (!ok) return { ok: false, name };
  const stored = await waitForIrStored(id, 20000);
  if (!stored) return { ok: false, name };

  flushPendingPresetEdits(); // a mentés után az IR-profil az aktív
  savePresetDocEntry(name, {
    kind: "ir",
    bands: [],
    preamp: 0,
    eqMode: 0,
    ir: { id, name: decoded.name, sr: decoded.sr, ch: decoded.channels.length, frames: decoded.frames },
  });
  return { ok: true, name };
}

/** A Részletes korrekció mentése profilként: a tárban lévő szűrőfájl (`"ir"` profil), a mérés szobai céljával. */
export function saveDetailedRoomAsProfile(profileName: string, ir: { id: string; name: string; sr: number; frames: number }): string {
  flushPendingPresetEdits(); // a mentés után az IR-profil az aktív
  const room = readRoomMeasurementSnapshot();
  const target = room?.result ? roomMeasurementTarget(room) : null;
  const { savedName } = savePresetDocEntry(profileName, {
    kind: "ir",
    bands: [],
    preamp: 0,
    eqMode: useDspStore.getState().eqMode,
    ...(target ? { target } : {}),
    ir: { id: ir.id, name: ir.name, sr: ir.sr, ch: 2, frames: ir.frames },
  });
  return savedName;
}

/** Szobakorrekció eredményének mentése `"room"` profilként (F-067, L21206–21212) */
export function saveCurrentRoomAsProfile(profileName: string): string {
  const dsp = useDspStore.getState();
  // G3d pótlás: a korrekció célja ismert, a profil ezzel a szobai céllal indul (ha a „Cél” menüben megnevezhető)
  const room = readRoomMeasurementSnapshot();
  const target = room?.result ? roomMeasurementTarget(room) : null;
  const entry: PresetEntry = {
    kind: "room",
    bands: dsp.bands,
    preamp: dsp.preamp,
    eqMode: dsp.eqMode,
    ...lowBandsForProfile(dsp),
    ...(target ? { target } : {}),
    ...(dsp.eqSplit ? { eqSplit: true, bandsR: dsp.bandsR } : {}),
    ...(dsp.modules.outstage && (dsp.outstage.delayL > 0 || dsp.outstage.delayR > 0)
      ? { delayLMs: dsp.outstage.delayL, delayRMs: dsp.outstage.delayR }
      : {}),
  };
  const { savedName } = savePresetDocEntry(profileName, entry);
  return savedName;
}
