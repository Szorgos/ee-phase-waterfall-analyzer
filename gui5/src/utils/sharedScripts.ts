/**
 * Közös (a 4.0 és 5.0 felület által megosztott) szkriptek betöltése a `../` mappából,
 * másolás és újraírás nélkül:
 * - `import_parser.js` -> `window.AqulifyImport`
 * - `autoeq_index.js`  -> `window.AUTOEQ_GLOBAL_INDEX`
 */

export interface SharedImportBand {
  type: number;
  mode: number;
  slope: number;
  freq: number;
  gain: number;
  q: number;
  width: number;
}

export interface SharedParsedConfig {
  preamp: number;
  bandsL: SharedImportBand[];
  bandsR: SharedImportBand[];
  eqSplit: boolean;
  delayLMs: number;
  delayRMs: number;
  convL: string | null;
  convR: string | null;
  /** GraphicEQ pontok `[frekvencia Hz, erősítés dB]` párokként (import_parser.js: `config.points.push([f, g])`) */
  points: Array<[number, number]>;
  /**
   * Kihagyott sorok (import_parser.js: `[sor, magyar ok, kód?, paraméterek?]`). Ha van kód, a felület a
   * `skip.<kód>` fordítást mutatja, különben a magyar okot.
   */
  skipped: Array<[string, string, string?, Record<string, string | number>?]>;
  format?: string;
}

/** Az import_parser.js `reduceBands` visszatérési értéke */
export interface SharedReduceResult {
  bands: SharedImportBand[];
  peakErr: number;
  rmsErr: number;
}

export interface SharedMicCalResult {
  ok: boolean;
  error?: string;
  errorDetail?: string;
  points?: Array<{ freq: number; db: number; phase?: number }>;
  minFreq?: number;
  maxFreq?: number;
  calAngle?: number | null;
  angle?: number | null;
  sensitivity?: number | null;
}

export interface AqulifyImportApi {
  parseApoText: (text: string, opts?: Record<string, unknown>) => SharedParsedConfig;
  parseCamillaDspYaml: (text: string) => SharedParsedConfig;
  parseCsvPoints?: (text: string) => SharedParsedConfig;
  parseMicCalibration: (text: string, fileName?: string) => SharedMicCalResult;
  detectMicCalAngle?: (text: string, fileName?: string) => number | null;
  reduceBands: (points: ReadonlyArray<readonly number[]>, maxBands?: number) => SharedReduceResult;
  exportApoConfig?: (opts: Record<string, unknown>) => string;
}

export interface AutoEqIndexItem {
  name: string;
  path: string;
  source: string;
}

function loadScriptFromCandidates(
  candidates: readonly string[],
  isReady: () => boolean
): Promise<boolean> {
  if (typeof window === "undefined") return Promise.resolve(false);
  if (isReady()) return Promise.resolve(true);

  return new Promise((resolve) => {
    let idx = 0;
    const tryNext = () => {
      if (isReady()) {
        resolve(true);
        return;
      }
      if (idx >= candidates.length) {
        resolve(false);
        return;
      }
      const script = document.createElement("script");
      script.src = candidates[idx++]!;
      script.onload = () => resolve(isReady());
      script.onerror = () => tryNext();
      document.head.appendChild(script);
    };
    tryNext();
  });
}

let importParserPromise: Promise<AqulifyImportApi | null> | null = null;
let autoEqIndexPromise: Promise<AutoEqIndexItem[] | null> | null = null;

/** Közös `import_parser.js` betöltése (`../import_parser.js` telepítve, `../../import_parser.js` forrásfából) */
export function ensureImportParserLoaded(): Promise<AqulifyImportApi | null> {
  if (typeof window !== "undefined" && window.AqulifyImport) {
    return Promise.resolve(window.AqulifyImport);
  }
  if (!importParserPromise) {
    importParserPromise = loadScriptFromCandidates(
      ["../import_parser.js", "../../import_parser.js"],
      () => Boolean(window.AqulifyImport)
    ).then((ok) => (ok && window.AqulifyImport ? window.AqulifyImport : null));
  }
  return importParserPromise;
}

/** Közös offline `autoeq_index.js` (8 850+ modell) lusta betöltése kizárólag helyi fájlból */
export function ensureLocalAutoEqIndexLoaded(): Promise<AutoEqIndexItem[] | null> {
  if (
    typeof window !== "undefined" &&
    Array.isArray(window.AUTOEQ_GLOBAL_INDEX) &&
    window.AUTOEQ_GLOBAL_INDEX.length > 0
  ) {
    return Promise.resolve(window.AUTOEQ_GLOBAL_INDEX);
  }
  if (!autoEqIndexPromise) {
    autoEqIndexPromise = loadScriptFromCandidates(
      ["../autoeq_index.js", "../../autoeq_index.js"],
      () => Array.isArray(window.AUTOEQ_GLOBAL_INDEX) && window.AUTOEQ_GLOBAL_INDEX.length > 0
    ).then((ok) =>
      ok && Array.isArray(window.AUTOEQ_GLOBAL_INDEX) ? window.AUTOEQ_GLOBAL_INDEX : null
    );
  }
  return autoEqIndexPromise;
}
