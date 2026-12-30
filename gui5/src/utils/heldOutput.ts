/**
 * Kiesett kimenet: a kért ASIO vagy kizárólagos mód nem indult el, és a motor a számot hangerő-védelemből a helyén
 * szünetelteti (magától nem vált hangosabb útra). Külön mező erre nincs, az állapot meglévő mezőiből derül ki.
 */
import { translate, type LangCode } from "@/i18n";
import type { EngineStatusMessage } from "@/ws/protocol";

export interface HeldOutput {
  kind: "asio" | "exclusive";
  /** A motor hibakódja (pl. "no_driver", illetve "busy") */
  reason: string;
}

/** Az Aqulify lejátszója szól-e most (más program zenéje közben a kiesett szám ettől még szünetel). */
function playerPlaying(st: EngineStatusMessage): boolean {
  return st.media?.playing === true && (!st.media.app || st.media.app === "Aqulify");
}

/** A kizárólagos mód kiesésének kódja, ha kérték, és most nem az szól; csak Windowson. */
function exclusiveFailure(st: EngineStatusMessage): string {
  const excl = st.path?.exclusive;
  if (st.platform !== "windows" || typeof excl !== "object" || excl === null) return "";
  return excl.want !== false && !excl.active && excl.fallback ? excl.fallback : "";
}

/**
 * Szünetel-e a szám azért, mert a kért kimenet kiesett. `hwVolume`: a felhasználó a DAC hardveres hangerejét kérte.
 * A megosztott módban szóló, a felhasználó által szüneteltetett számnál is ott az `exclusive.fallback`: a védelem ott áll
 * fenn, ahol a hangerő digitális maradt, hardveres hangerőnél pedig ahol a láncot a megosztott út nem adná.
 */
export function heldOutput(st: EngineStatusMessage | null, hwVolume = false): HeldOutput | null {
  const path = st?.path;
  if (!st || !path || st.platform !== "windows" || playerPlaying(st)) return null;
  const asio = path.asio;
  if (asio) {
    // "not_open": bekapcsolva, de még nem próbálta megnyitni – ez nem hiba
    return !asio.active && asio.error && asio.error !== "not_open" ? { kind: "asio", reason: asio.error } : null;
  }
  const reason = exclusiveFailure(st);
  const held = path.digitalVolume === true || (hwVolume && path.dspTransparent === false && st.source !== "EQ APO plugin");
  return reason && held ? { kind: "exclusive", reason } : null;
}

/** A kizárólagos mód nem indult el, és a zene megosztott módban szól: az ok kódja, különben üres. */
export function sharedInstead(st: EngineStatusMessage | null): string {
  return st && !st.path?.asio && playerPlaying(st) ? exclusiveFailure(st) : "";
}

/**
 * Az ASIO-hibakód lefordított oka (`ao.asioErr_<kód>`); ismeretlen kódnál általános
 * szöveg a kóddal (`ao.asioErr_other`), nem a nyers fordítási kulcs.
 */
export function asioErrorReason(lang: LangCode, code: string): string {
  const key = `ao.asioErr_${code}`;
  const translated = translate(lang, key, { code });
  if (translated !== key) return translated;
  const fallbackKey = "ao.asioErr_other";
  const fallback = translate(lang, fallbackKey, { code });
  return fallback !== fallbackKey ? fallback : code;
}

const EXCLUSIVE_REASONS: Record<string, string> = {
  busy: "ao.exclBusy",
  notAllowed: "ao.exclNotAllowed",
  format: "ao.exclFormat",
};

export function exclusiveErrorReason(lang: LangCode, code: string): string {
  return translate(lang, EXCLUSIVE_REASONS[code] ?? "ao.exclError");
}

export function heldOutputText(lang: LangCode, held: HeldOutput): string {
  return held.kind === "asio"
    ? translate(lang, "ao.asioFallback", { reason: asioErrorReason(lang, held.reason) })
    : translate(lang, "ao.exclHeld", { reason: exclusiveErrorReason(lang, held.reason) });
}
