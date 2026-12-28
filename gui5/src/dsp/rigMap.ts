/**
 * AutoEq-index → mérőfej és forma, mérőfejenként a választható célgörbék, valamint a letöltési címek.
 *
 * A célgörbék és a mérések NEM részei a programnak: csak a nevük és a címük. Letöltés csak a felhasználó kattintására
 * történik, ugyanarról a helyről, ahonnan ma a `ParametricEQ.txt` jön.
 */
import { parseAutoEqCsv, type FrCurve } from "@/dsp/headphoneTarget";

/** Az AutoEq tároló nyers fájljainak alapcíme (a `results` alatta az `importApply.ts` AUTOEQ_RAW_BASE-e). */
export const AUTOEQ_REPO_RAW = "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master";

export type MeasurementRig =
  | "5128" // Brüel & Kjær 5128
  | "gras" // GRAS / KEMAR (43AG-7, RA0045)
  | "711" // IEC 60318-4 (711) fülszimulátor, B&K 4620 is
  | "hms" // HEAD acoustics HMS II.3
  | "innerfidelity"
  | "headphonecom" // Headphone.com Legacy
  | "unknown";

/** A mérőfej-szűrő választható értékei az AutoEq-listában. */
export const RIG_FILTER_KEYS = ["all", "5128", "711", "gras", "hms", "other"] as const;
export type RigFilterKey = (typeof RIG_FILTER_KEYS)[number];

/** A mérőfejet a szűrő kategóriájába sorolja (minden más az „other” csoportba esik). */
export function rigFilterGroup(rig: MeasurementRig): Exclude<RigFilterKey, "all"> {
  if (rig === "5128" || rig === "711" || rig === "gras" || rig === "hms") return rig;
  return "other";
}

export type FormFactor = "over-ear" | "in-ear" | "earbud" | "unknown";

export interface IndexItemLike {
  name: string;
  path: string;
  source: string;
}

export interface RigInfo {
  rig: MeasurementRig;
  form: FormFactor;
}

function decodeSegment(s: string): string {
  try {
    return decodeURIComponent(s);
  } catch {
    return s;
  }
}

/** A mérő neve az AutoEq-útvonal első tagjából (URL-dekódolva). */
export function ownerFromIndexItem(item: IndexItemLike): string {
  return decodeSegment(item.path.split("/")[0] ?? "");
}

/** A forma a mérés útvonalának 2. tagjából (pl. `711 in-ear`, `over-ear`). */
export function formFromPath(path: string): FormFactor {
  const seg = decodeSegment(path.split("/")[1] ?? "").toLowerCase();
  if (/\bover-ear\b/.test(seg)) return "over-ear";
  if (/\bin-ear\b/.test(seg)) return "in-ear";
  if (/\bearbud\b/.test(seg)) return "earbud";
  return "unknown";
}

/**
 * Mérőfej a `source` mezőből (`<mérő> on <mérőfej>`) és az útvonal 2. tagjából. Ahol a forrás nem nevezi meg a
 * mérőfejet, csak az AutoEq által ismert mérők kapnak mérőfejet (oratory1990: GRAS; Innerfidelity; Headphone.com
 * Legacy); minden más „ismeretlen”, ott a felhasználó választ célgörbét.
 */
export function rigFromIndexItem(item: IndexItemLike): MeasurementRig {
  const src = item.source.toLowerCase();
  const seg = decodeSegment(item.path.split("/")[1] ?? "").toLowerCase();
  const owner = ownerFromIndexItem(item).toLowerCase();
  const rigText = `${src.includes(" on ") ? src.slice(src.indexOf(" on ") + 4) : ""} ${seg}`;

  // Összetett mérőfej (pl. „EARS + 711”): nem soroljuk be, a felhasználó választ.
  if (/\+/.test(rigText)) return "unknown";
  if (/\b5128\b/.test(rigText)) return "5128";
  if (/hms\s*ii\.?3/.test(rigText)) return "hms";
  if (/\bgras\b|kemar|43ag|ra0045/.test(rigText)) return "gras";
  if (/\b711\b|\b4620\b/.test(rigText)) return "711";
  if (owner === "oratory1990") return "gras";
  if (owner === "innerfidelity") return "innerfidelity";
  if (owner === "headphone.com legacy") return "headphonecom";
  return "unknown";
}

export function classifyIndexItem(item: IndexItemLike): RigInfo {
  return { rig: rigFromIndexItem(item), form: formFromPath(item.path) };
}

/** Az AutoEq `targets/` mappájának választható célgörbéi (a fájlnév `.csv` nélkül, pontosan). */
export const AUTOEQ_TARGET_NAMES = [
  "Diffuse field 5128",
  "Diffuse field 5128 -1dB per octave",
  "Diffuse field GRAS KEMAR",
  "Diffuse field ISO 11904-1",
  "Harman over-ear 2018",
  "Harman over-ear 2018 without bass",
  "Harman in-ear 2019",
  "Harman in-ear 2019 without bass",
  "AutoEq in-ear",
  "HMS II.3 Harman over-ear 2018 without bass",
  "HMS II.3 Harman in-ear 2019 without bass",
  "HMS II.3 AutoEq in-ear",
  "Innerfidelity Harman over-ear 2018",
  "Innerfidelity Harman over-ear 2018 without bass",
  "Innerfidelity Harman in-ear 2019",
  "Innerfidelity Harman in-ear 2019 without bass",
  "Innerfidelity AutoEq in-ear",
  "Headphone.com Legacy Harman over-ear 2018",
  "Headphone.com Legacy Harman over-ear 2018 without bass",
  "Headphone.com Legacy Harman in-ear 2019",
  "Headphone.com Legacy Harman in-ear 2019 without bass",
  "Headphone.com Legacy AutoEq in-ear",
] as const;

export type AutoEqTargetName = (typeof AUTOEQ_TARGET_NAMES)[number];

/** A beépített lapos cél azonosítója (nem letöltött görbe). */
export const FLAT_TARGET_ID = "flat";
export type TargetChoice = AutoEqTargetName | typeof FLAT_TARGET_ID;

type FormKey = "over-ear" | "in-ear";

const RIG_TARGETS: Record<MeasurementRig, Record<FormKey, readonly AutoEqTargetName[]>> = {
  "5128": {
    "over-ear": ["Diffuse field 5128", "Diffuse field 5128 -1dB per octave"],
    "in-ear": ["Diffuse field 5128", "Diffuse field 5128 -1dB per octave"],
  },
  gras: {
    "over-ear": ["Harman over-ear 2018", "Harman over-ear 2018 without bass", "Diffuse field GRAS KEMAR"],
    "in-ear": ["Harman in-ear 2019", "Harman in-ear 2019 without bass", "AutoEq in-ear", "Diffuse field GRAS KEMAR"],
  },
  "711": {
    "over-ear": ["Harman over-ear 2018", "Harman over-ear 2018 without bass"],
    "in-ear": ["Harman in-ear 2019", "Harman in-ear 2019 without bass", "AutoEq in-ear"],
  },
  hms: {
    "over-ear": ["HMS II.3 Harman over-ear 2018 without bass"],
    "in-ear": ["HMS II.3 Harman in-ear 2019 without bass", "HMS II.3 AutoEq in-ear"],
  },
  innerfidelity: {
    "over-ear": ["Innerfidelity Harman over-ear 2018", "Innerfidelity Harman over-ear 2018 without bass"],
    "in-ear": [
      "Innerfidelity Harman in-ear 2019",
      "Innerfidelity Harman in-ear 2019 without bass",
      "Innerfidelity AutoEq in-ear",
    ],
  },
  headphonecom: {
    "over-ear": [
      "Headphone.com Legacy Harman over-ear 2018",
      "Headphone.com Legacy Harman over-ear 2018 without bass",
    ],
    "in-ear": [
      "Headphone.com Legacy Harman in-ear 2019",
      "Headphone.com Legacy Harman in-ear 2019 without bass",
      "Headphone.com Legacy AutoEq in-ear",
    ],
  },
  // Ismeretlen mérőfej: a mérőfejtől nem függő (általános) célgörbék, a felhasználó választ.
  unknown: {
    "over-ear": [
      "Harman over-ear 2018",
      "Harman over-ear 2018 without bass",
      "Diffuse field GRAS KEMAR",
      "Diffuse field ISO 11904-1",
      "Diffuse field 5128",
      "Diffuse field 5128 -1dB per octave",
    ],
    "in-ear": [
      "Harman in-ear 2019",
      "Harman in-ear 2019 without bass",
      "AutoEq in-ear",
      "Diffuse field GRAS KEMAR",
      "Diffuse field ISO 11904-1",
      "Diffuse field 5128",
      "Diffuse field 5128 -1dB per octave",
    ],
  },
};

/**
 * A mérőfejhez és formához választható célgörbék; az első elem az ajánlott. A fülhallgató (earbud) az in-ear
 * listát kapja, ismeretlen forma az over-ear és az in-ear lista unióját. A lapos cél (`flat`) mindig választható,
 * ezért a lista végére kerül.
 */
export function targetsForRig(rig: MeasurementRig, form: FormFactor): TargetChoice[] {
  const t = RIG_TARGETS[rig];
  let list: readonly AutoEqTargetName[];
  if (form === "over-ear") list = t["over-ear"];
  else if (form === "in-ear" || form === "earbud") list = t["in-ear"];
  else list = [...t["over-ear"], ...t["in-ear"].filter((n) => !t["over-ear"].includes(n))];
  return [...list, FLAT_TARGET_ID];
}

/**
 * Az AutoEq saját célja egy adott méréshez: a mérésfájl `target` oszlopa. Fülhallgatónál rendszerint egyik választható
 * célfájllal sem egyezik (mélykiemelés is van benne), ezért a mérés útvonalával azonosítjuk.
 */
const FILE_TARGET_PREFIX = "file/";

export function fileTargetName(item: IndexItemLike): string {
  return FILE_TARGET_PREFIX + item.path;
}

export function isFileTargetName(name: string): boolean {
  return name.startsWith(FILE_TARGET_PREFIX);
}

/** Egy AutoEq-cél fajtája: a fájlcélnál a mérés formájából, a többinél a nevéből. */
export function autoEqTargetKind(name: string): "headphone" | "iem" {
  if (isFileTargetName(name)) {
    const form = formFromPath(name.slice(FILE_TARGET_PREFIX.length));
    return form === "in-ear" || form === "earbud" ? "iem" : "headphone";
  }
  return name.toLowerCase().includes("in-ear") ? "iem" : "headphone";
}

/** A célgörbe-CSV címe (`targets/<név>.csv`). */
export function autoEqTargetUrl(name: AutoEqTargetName): string {
  return `${AUTOEQ_REPO_RAW}/targets/${encodeURIComponent(name)}.csv`;
}

/**
 * A nyers mérés CSV címe: `results/<path>/<név>.csv`. A `path` az indexben már URL-kódolt, a fájlnév az útvonal
 * utolsó tagja (ugyanúgy, mint a `ParametricEQ.txt` letöltésénél).
 */
export function autoEqMeasurementUrl(item: IndexItemLike): string {
  const folder = item.path.split("/").pop() || "";
  return `${AUTOEQ_REPO_RAW}/results/${item.path}/${folder}.csv`;
}

/**
 * Van-e az AutoEq-ben nyers mérés (CSV) ehhez az elemhez. A crinacle-mérések mappáiban csak EQ-fájlok, kép és
 * README van, CSV nincs (ellenőrizve 2026-12-07: forráscsoportonként 2 elem HEAD-kéréssel; a crinacle mind a 4
 * csoportja 404, minden más csoport 200). Ezeknél a mérés-alapú korrekció nem kínálható.
 */
export function rawMeasurementAvailable(item: IndexItemLike): boolean {
  const owner = ownerFromIndexItem(item).toLowerCase();
  return owner !== "crinacle";
}

/** A letöltés hibája: `no_raw_measurement` (nincs CSV ehhez a forráshoz) vagy `http_<státusz>`. */
export class AutoEqDownloadError extends Error {
  readonly code: string;
  constructor(code: string) {
    super(code);
    this.name = "AutoEqDownloadError";
    this.code = code;
  }
}

async function fetchText(url: string): Promise<string> {
  const resp = await fetch(url, { cache: "no-store" });
  if (!resp.ok) throw new AutoEqDownloadError(`http_${resp.status}`);
  return resp.text();
}

/** Nyers mérés letöltése és elemzése (`raw` oszlop). Csak felhasználói kattintásra hívandó. */
export async function downloadAutoEqMeasurement(item: IndexItemLike): Promise<FrCurve> {
  if (!rawMeasurementAvailable(item)) throw new AutoEqDownloadError("no_raw_measurement");
  return parseAutoEqCsv(await fetchText(autoEqMeasurementUrl(item)));
}

/** A mérésfájl nyers mérése és az AutoEq célja (`target` oszlop; régebbi fájlnál hiányozhat). Csak kattintásra. */
export async function downloadAutoEqMeasurementFile(
  item: IndexItemLike
): Promise<{ measurement: FrCurve; target: FrCurve | null }> {
  if (!rawMeasurementAvailable(item)) throw new AutoEqDownloadError("no_raw_measurement");
  const text = await fetchText(autoEqMeasurementUrl(item));
  const measurement = parseAutoEqCsv(text);
  try {
    return { measurement, target: parseAutoEqCsv(text, "target") };
  } catch {
    return { measurement, target: null };
  }
}

/** Célgörbe letöltése és elemzése. Csak felhasználói kattintásra hívandó. */
export async function downloadAutoEqTarget(name: AutoEqTargetName): Promise<FrCurve> {
  return parseAutoEqCsv(await fetchText(autoEqTargetUrl(name)));
}
