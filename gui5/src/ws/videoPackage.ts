/**
 * A videóhoz kellő külső könyvtár beszerzése (a windowsos és a maces ablakban). A fájl nevét, változatát, méretét és címeit a natív rész
 * adja, ott, ahol az elfogadott összegek is állnak: a felületben ezekből semmi nincs beégetve.
 */
export interface VideoPackageInfo {
  /** `damaged`: van fájl a helyén, de nem az elfogadott */
  state: "missing" | "ready" | "damaged";
  file: string;
  version: string;
  bytes: number;
  source: string;
  license: string;
  pageUrl: string;
  helpUrl: string;
  /** Csak a maces ablaknál: ott csomagkezelő adja a könyvtárat, letölthető fájl nincs */
  mac: MacPackage | null;
}

export interface MacPackage {
  /** A két gépadat csak a magyarázó mondathoz kell; hogy innen telepíthető-e, azt a `canInstall` mondja meg */
  cpu: string;
  osMajor: number;
  /** Fent van-e az a csomagkezelő, amelyikről a `source` szól */
  manager: boolean;
  managerUrl: string;
  command: string;
  canInstall: boolean;
  other: { source: string; pageUrl: string } | null;
  /** Hol van a megtalált könyvtár */
  dir: string;
  /** Miért nem használható a megtalált könyvtár */
  reason: "unsafe" | "load_failed" | "";
}

export const PACKAGE_RESULTS = ["ok", "wrong", "truncated", "unreadable", "write_failed", "load_failed", "offline", "cancelled", "not_found", "unsafe", "install_failed"] as const;
export type VideoPackageResult = (typeof PACKAGE_RESULTS)[number];

type Fn = "aqVideoPackageInfo" | "aqVideoPackagePick" | "aqVideoPackageInstall" | "aqVideoPackageDownload" | "aqVideoPackageCancel" | "aqVideoPackageSearch";

/** Ismeretlen hívás vagy hiba: null. */
async function call(name: Fn): Promise<Record<string, unknown> | null> {
  const f = typeof window === "undefined" ? undefined : window[name];
  if (typeof f !== "function") return null;
  try {
    const r = await f();
    return r && typeof r === "object" ? (r as Record<string, unknown>) : null;
  } catch {
    return null;
  }
}

/** null: ez az ablak nem kínál csomagot (más rendszer, böngésző, videó nélkül fordított ablak, üres lista). */
export async function videoPackageInfo(): Promise<VideoPackageInfo | null> {
  const r = await call("aqVideoPackageInfo");
  if (!r || typeof r.file !== "string" || !r.file || typeof r.pageUrl !== "string" || !r.pageUrl) return null;
  return {
    state: r.state === "ready" || r.state === "damaged" ? r.state : "missing",
    file: r.file,
    version: s(r.version),
    bytes: typeof r.bytes === "number" && r.bytes > 0 ? r.bytes : 0,
    source: s(r.source),
    license: s(r.license),
    pageUrl: r.pageUrl,
    helpUrl: s(r.helpUrl),
    mac: r.system === "mac" ? macPackage(r) : null,
  };
}

const s = (v: unknown) => (typeof v === "string" ? v : "");

function macPackage(r: Record<string, unknown>): MacPackage {
  const other = (r.other ?? {}) as Record<string, unknown>;
  return {
    cpu: s(r.cpu),
    osMajor: typeof r.osMajor === "number" ? r.osMajor : 0,
    manager: r.manager === true,
    managerUrl: s(r.managerUrl),
    command: s(r.command),
    canInstall: r.canInstall === true && canDownloadVideoPackage(),
    other: s(other.source) && s(other.pageUrl) ? { source: s(other.source), pageUrl: s(other.pageUrl) } : null,
    dir: s(r.dir),
    reason: r.reason === "unsafe" || r.reason === "load_failed" ? r.reason : "",
  };
}

/** A kiválasztott fájl neve; null: a felhasználó megszakította. Az útvonalat csak a natív rész ismeri. */
export async function pickVideoPackage(): Promise<string | null> {
  const r = await call("aqVideoPackagePick");
  return r && typeof r.name === "string" && r.name ? r.name : null;
}

/** Az utoljára kiválasztott fájl ellenőrzése és beállítása. Ismeretlen válasz nem számít sikernek. */
export async function installVideoPackage(): Promise<VideoPackageResult> {
  const r = await call("aqVideoPackageInstall");
  return PACKAGE_RESULTS.find((x) => x === r?.result) ?? "unreadable";
}

/** Tud-e az ablak maga letölteni; régebbi ablaknál marad a kézi út. */
export const canDownloadVideoPackage = () => typeof window !== "undefined" && typeof window.aqVideoPackageDownload === "function";

/** Letöltés a kiadótól (Macen telepítés a csomagkezelővel), ellenőrzés és beállítás; a haladás a „package” eseményekben jön (videoStore). */
export async function downloadVideoPackage(unknown: "offline" | "install_failed"): Promise<VideoPackageResult> {
  const r = await call("aqVideoPackageDownload");
  return PACKAGE_RESULTS.find((x) => x === r?.result) ?? unknown;
}

/** Macen: a kézzel telepített csomag megkeresése és kipróbálása. Ismeretlen válasz nem számít sikernek. */
export async function searchVideoPackage(): Promise<VideoPackageResult> {
  const r = await call("aqVideoPackageSearch");
  return PACKAGE_RESULTS.find((x) => x === r?.result) ?? "not_found";
}

export function cancelVideoPackageDownload(): void {
  void call("aqVideoPackageCancel");
}
