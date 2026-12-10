/**
 * Frissítés-keresés az 5.0-s felületen: a legutóbbi GitHub-kiadás lekérdezése, a verziók összevetése és a napi egy
 * automatikus keresés. A viselkedés és a tárolt kulcsok a régi felületével (gui_integrated_system.html, UPD_*)
 * közösek, így a „ki van kapcsolva” és a „kihagyom ezt a verziót” választás mindkét felületen érvényes.
 * Azonosítót nem küld.
 */
import { create } from "zustand";
import { useAppStore } from "@/store/appStore";

/** Egyeznie kell az include/update_logic.hpp kRepo értékével (teszt ellenőrzi). */
export const UPD_REPO = "Szorgos/ee-phase-waterfall-analyzer";
export const UPD_API = `https://api.github.com/repos/${UPD_REPO}/releases/latest`;
export const UPD_PAGE = `https://github.com/${UPD_REPO}/releases/latest`;

export const UPD_KEYS = {
  auto: "aqulify_upd_auto",
  last: "aqulify_upd_last",
  skip: "aqulify_upd_skip",
} as const;
// Az 5.0.0–5.0.2 felület saját kulcsai: a bennük tárolt választás is érvényes marad
const LEGACY_AUTO = "aq_upd_auto";
const LEGACY_SKIP = "aq_upd_skip";

export const UPD_INTERVAL_MS = 24 * 3600 * 1000;
/** Ennyivel az indulás után keres először (addigra a motor verziója is megérkezik). */
export const UPD_AUTO_DELAY_MS = 4000;

export type Release = { ver: string; url: string };

export const useUpdateStore = create<{
  /** A felület által utoljára lekérdezett legfrissebb kiadás (lehet régebbi is a futó verziónál). */
  latest: Release | null;
  /** Az automatikus keresés újabb verziót talált, és az ablak még nem jelent meg. */
  popupPending: boolean;
}>(() => ({ latest: null, popupPending: false }));

function read(key: string): string | null {
  try {
    return localStorage.getItem(key);
  } catch {
    return null;
  }
}

function write(key: string, value: string | null): void {
  try {
    if (value === null) localStorage.removeItem(key);
    else localStorage.setItem(key, value);
  } catch {
    // Figyelmen kívül hagyható
  }
}

export function readUpdAuto(): boolean {
  return read(UPD_KEYS.auto) !== "0" && read(LEGACY_AUTO) !== "0";
}

export function writeUpdAuto(on: boolean): void {
  write(UPD_KEYS.auto, on ? "1" : "0");
  write(LEGACY_AUTO, null);
}

export function isSkipped(ver: string): boolean {
  return read(UPD_KEYS.skip) === ver || read(LEGACY_SKIP) === ver;
}

export function skipVersion(ver: string): void {
  write(UPD_KEYS.skip, ver);
}

/** X.Y.Z, részenként 1–4 számjegy (mint a motorban: update::validVersion). */
function parseVersion(v: string): number[] | null {
  return /^\d{1,4}\.\d{1,4}\.\d{1,4}$/.test(v) ? v.split(".").map(Number) : null;
}

/** Igaz, ha mindkettő érvényes, és a latest szigorúan újabb a current-nél. */
export function isNewer(latest: string, current: string): boolean {
  const a = parseVersion(latest);
  const b = parseVersion(current);
  if (!a || !b) return false;
  for (let i = 0; i < 3; i++) {
    if (a[i] !== b[i]) return a[i]! > b[i]!;
  }
  return false;
}

/** A futó verzió: a motoré, ha ismert, különben a felületé. */
export function currentVersion(engineVersion: string | null = useAppStore.getState().engineVersion): string {
  return engineVersion && parseVersion(engineVersion) ? engineVersion : __AQULIFY_APP_VERSION__;
}

/** Csak a saját tároló kiadási oldala nyitható meg; minden más cím helyett üres. */
export function ownReleaseUrl(url: unknown): string {
  return typeof url === "string" && url.startsWith(`https://github.com/${UPD_REPO}/releases/`) ? url : "";
}

/** A legutóbbi kiadás lekérdezése; hálózati vagy tartalmi hibánál kivételt dob. */
export async function fetchLatestRelease(): Promise<Release> {
  const r = await fetch(UPD_API, { headers: { Accept: "application/vnd.github+json" }, cache: "no-store" });
  if (!r.ok) throw new Error(String(r.status));
  const rel = (await r.json()) as { tag_name?: string; html_url?: string };
  const ver = String(rel.tag_name ?? "").replace(/^v/, "");
  if (!parseVersion(ver)) throw new Error("tag");
  const release = { ver, url: ownReleaseUrl(rel.html_url) || UPD_PAGE };
  write(UPD_KEYS.last, String(Date.now()));
  useUpdateStore.setState({ latest: release });
  return release;
}

/**
 * Napi legfeljebb egy keresés, ha be van kapcsolva. Újabb, ki nem hagyott verziónál ablakot kér (popupPending);
 * hiba esetén csendben marad. Távoli gép vezérlése közben nem keres.
 */
export async function runAutoUpdateCheck(): Promise<void> {
  if (!readUpdAuto() || useAppStore.getState().activeTargetId !== "local") return;
  const last = Number(read(UPD_KEYS.last)) || 0;
  if (Date.now() - last < UPD_INTERVAL_MS) return;
  try {
    const release = await fetchLatestRelease();
    if (isNewer(release.ver, currentVersion()) && !isSkipped(release.ver)) {
      useUpdateStore.setState({ popupPending: true });
    }
  } catch {
    // Nincs hálózat: a következő indításkor újra próbálja
  }
}
