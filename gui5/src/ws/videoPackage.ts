/**
 * A videóhoz kellő külső könyvtár beszerzése (windowsos ablak). A fájl nevét, változatát, méretét és címeit a natív rész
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
}

export const PACKAGE_RESULTS = ["ok", "wrong", "truncated", "unreadable", "write_failed", "load_failed", "offline", "cancelled"] as const;
export type VideoPackageResult = (typeof PACKAGE_RESULTS)[number];

type Fn = "aqVideoPackageInfo" | "aqVideoPackagePick" | "aqVideoPackageInstall" | "aqVideoPackageDownload" | "aqVideoPackageCancel";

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
  const s = (v: unknown) => (typeof v === "string" ? v : "");
  return {
    state: r.state === "ready" || r.state === "damaged" ? r.state : "missing",
    file: r.file,
    version: s(r.version),
    bytes: typeof r.bytes === "number" && r.bytes > 0 ? r.bytes : 0,
    source: s(r.source),
    license: s(r.license),
    pageUrl: r.pageUrl,
    helpUrl: s(r.helpUrl),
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

/** Letöltés a kiadótól, ellenőrzés és beállítás; a haladás a „package” eseményekben jön (videoStore). */
export async function downloadVideoPackage(): Promise<VideoPackageResult> {
  const r = await call("aqVideoPackageDownload");
  return PACKAGE_RESULTS.find((x) => x === r?.result) ?? "offline";
}

export function cancelVideoPackageDownload(): void {
  void call("aqVideoPackageCancel");
}
