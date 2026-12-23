/**
 * K2: telefonos mérőmikrofon – tiszta segédek (mikrofonkulcs, lista rendezése, útvonal-ítélet szöveges kulcsai).
 * A motor üzenetei: ws-protokoll.md 7–8. fejezet; a mezőket a motor forrása igazolja (`remote_mic_capture.hpp`
 * `inputsJson`, `measurement_session.hpp` `runPathTest`, `ws_bridge.hpp` `handleStartMicPathTest`).
 */
import type { AudioInputDeviceInfo, MicPathCheck, MicPathResultMessage } from "@/ws/protocol";

/** A telefonos bemenet azonosítójának előtagja (`input_device`): `remote:<mic_key>`. */
export const REMOTE_PREFIX = "remote:";

/** Az útvonal-próba becsült hossza (a motor a K1-bemelegítéssel együtt kb. 25 s-ot jelez; közben nincs haladásüzenet). */
export const PATH_TEST_ESTIMATE_SEC = 25;

/** Ennyi idő után a felület feladja a választ (a próba + a feltöltés legfeljebb 15 s-os ideje bőven belefér). */
export const PATH_TEST_TIMEOUT_MS = 75_000;

/** Az út érvényességi ideje a motorban (7 nap): ennyi idő után újra `untested`. */
export const PATH_VALID_SEC = 7 * 24 * 3600;

export function isRemoteInput(dev: Pick<AudioInputDeviceInfo, "id" | "remote">): boolean {
  return dev.remote === true || dev.id.startsWith(REMOTE_PREFIX);
}

/**
 * A kalibrációtár kulcsa egy bemenetből: telefonosnál a `mic_key` (a `remote:` előtag nélkül), helyinél `pc:<id>`
 * (a motor `applyToMeasureConfig`-ja ugyanígy képezi: `"pc:" + input_device`).
 */
export function micKeyForInput(inputId: string): string {
  return inputId.startsWith(REMOTE_PREFIX) ? inputId.slice(REMOTE_PREFIX.length) : `pc:${inputId || "default"}`;
}

/** K12: a kiválasztott mikrofon utoljára látott neve (a felület a saját tárában jegyzi meg). */
export interface LastSeenMic {
  id: string;
  name: string;
  name_en?: string;
  mic_key?: string;
}

/** A megjegyzendő név; `null`, ha a motor nem adott valódi nevet (üres, vagy maga az azonosító). */
export function lastSeenMic(dev: AudioInputDeviceInfo): LastSeenMic | null {
  if (!dev.name || dev.name === dev.id) return null;
  return {
    id: dev.id,
    name: dev.name,
    ...(dev.name_en ? { name_en: dev.name_en } : {}),
    ...(dev.mic_key ? { mic_key: dev.mic_key } : {}),
  };
}

/**
 * K12: az eszközlistából eltűnt mikrofon neve: a gépen tárolt (átnevezett) név, különben az utoljára látott.
 * `null`, ha egyik sem ismert. Az azonosítót (Windowson hosszú kódsor) soha nem adja vissza.
 */
export function missingMicName(
  id: string,
  seen: LastSeenMic | null,
  names: Record<string, string>,
  lang: string
): string | null {
  const same = seen && seen.id === id ? seen : null;
  const custom = names[same?.mic_key ?? micKeyForInput(id)];
  if (custom) return custom;
  if (!same) return null;
  return lang === "hu" ? same.name : (same.name_en ?? same.name);
}

/** A mikrofonkulcs hossza a motor szabálya szerint (≤ 200 bájt UTF-8) – a motor ezen túl `invalid`-ot ad. */
export function micKeyFits(key: string): boolean {
  return new TextEncoder().encode(key).length <= 200;
}

/** A kalibrációs fájl legnagyobb mérete a motorban (256 KB szöveg). */
export const MIC_CAL_MAX_BYTES = 256 * 1024;

export function remoteInputs(inputs: readonly AudioInputDeviceInfo[]): AudioInputDeviceInfo[] {
  return inputs.filter((d) => isRemoteInput(d));
}

export function localInputs(inputs: readonly AudioInputDeviceInfo[]): AudioInputDeviceInfo[] {
  return inputs.filter((d) => !isRemoteInput(d));
}

/** Az útvonal állapota, ismeretlen értéknél `untested`. */
export function pathOf(dev: Pick<AudioInputDeviceInfo, "path">): "untested" | "verified" | "verified_behavior" | "blocked" {
  const p = dev.path;
  return p === "verified" || p === "verified_behavior" || p === "blocked" ? p : "untested";
}

/** Igazolt út: ezzel a motor mérést indít (ha az igazolás 7 napnál nem régebbi, azt a motor már `untested`-re állítja). */
export function isVerifiedPath(dev: Pick<AudioInputDeviceInfo, "path">): boolean {
  const p = pathOf(dev);
  return p === "verified" || p === "verified_behavior";
}

/**
 * Az ajánlott telefonos mikrofon: amit a motor `recommended`-nek jelölt (igazolt, kalibrált külső mikrofon).
 * Tiltott (`blocked`) elemet a felület soha nem választ ki magától.
 */
export function recommendedRemote(inputs: readonly AudioInputDeviceInfo[]): AudioInputDeviceInfo | null {
  return remoteInputs(inputs).find((d) => d.recommended === true && pathOf(d) !== "blocked") ?? null;
}

/** Ez a bemenet mérésre használható-e (a tiltott telefonos mikrofon nem; a próbát még nem futtatott igen, a mérés előtt a próbával). */
export function isSelectable(dev: AudioInputDeviceInfo): boolean {
  return !(isRemoteInput(dev) && pathOf(dev) === "blocked");
}

/** A próba utáni ítélet: milyen szöveg jár hozzá. A `params` a szövegbe kerülő számok. */
export interface PathVerdict {
  /** `ok` = igazolt, `blocked` = tiltás, `undecided` = nem eldönthető, `notStarted` = el sem indult */
  kind: "ok" | "blocked" | "undecided" | "notStarted";
  /** fordítási kulcsok (a `rmic.verdict.*` család), mind külön mondat */
  keys: string[];
  /** a tiltó ellenőrzések azonosítói (J1…JG) */
  failed: string[];
  /** a J8 (óraeltérés) tiltott: a felület a próba megismétlését ajánlja */
  offerRetry: boolean;
}

const CHECK_KEYS: Record<string, string> = {
  J1: "rmic.verdict.J1",
  J2: "rmic.verdict.J2",
  J3: "rmic.verdict.J3",
  J5: "rmic.verdict.J5",
  J6: "rmic.verdict.J6",
  J7: "rmic.verdict.J7",
  J8: "rmic.verdict.J8",
  JG: "rmic.verdict.JG",
};

const UNDECIDED = new Set(["too_quiet", "clipping", "incomplete", "pilot_missing"]);

/**
 * A `mic_path_result` ítélete szöveges kulcsokká (a `reason` értékei: ws-protokoll.md 8.4). A tiltó ellenőrzések a
 * `reason`-ből jönnek (`J1,J3`); ha a motor `checks`-ben `ok:false`-t jelöl, de a `reason` más (pl. platformhiba), a
 * `reason` dönt.
 */
export function pathVerdict(res: Pick<MicPathResultMessage, "ok" | "reason" | "checks">): PathVerdict {
  const reason = String(res.reason ?? "");
  if (res.ok) {
    return {
      kind: "ok",
      keys: [reason === "verified_behavior" ? "rmic.verdict.verifiedBehavior" : "rmic.verdict.verified"],
      failed: [],
      offerRetry: false,
    };
  }
  if (reason === "platform" || reason.startsWith("platform:")) {
    return { kind: "blocked", keys: ["rmic.verdict.platform"], failed: [], offerRetry: false };
  }
  if (UNDECIDED.has(reason)) {
    return { kind: "undecided", keys: [`rmic.verdict.${reason}`], failed: [], offerRetry: true };
  }
  const failed = reason
    .split(",")
    .map((s) => s.trim())
    .filter((s) => /^J(?:[1-8]|G)$/.test(s));
  if (failed.length > 0) {
    return {
      kind: "blocked",
      keys: failed.map((id) => CHECK_KEYS[id] ?? "rmic.verdict.Jother"),
      failed,
      offerRetry: failed.includes("J8"),
    };
  }
  return { kind: "notStarted", keys: [`rmic.verdict.start.${reason}`], failed: [], offerRetry: false };
}

/** A „platform: …” ítélet részlete (a telefon saját oka, amit a felület szó szerint ír ki), vagy üres. */
export function platformDetail(reason: string): string {
  return reason.startsWith("platform:") ? reason.slice("platform:".length).trim() : "";
}

/** A mért érték egy ellenőrzéshez (vagy null); a telefon-oldali egységek: J1/J2/J3/J6/J7/JG dB, J8 ppm. */
export function checkValue(checks: Record<string, MicPathCheck> | undefined, id: string): number | null {
  const v = checks?.[id]?.value;
  return typeof v === "number" && Number.isFinite(v) ? v : null;
}

/** Az `audio_devices` telefonos eleme a kiválasztott azonosító szerint. */
export function findInput(inputs: readonly AudioInputDeviceInfo[], id: string): AudioInputDeviceInfo | null {
  return inputs.find((d) => d.id === id) ?? null;
}
