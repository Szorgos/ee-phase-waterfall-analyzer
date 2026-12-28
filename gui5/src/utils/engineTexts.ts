/**
 * A motor ismert, beégetett (magyar vagy angol) szövegeinek lefordított megfelelője. A protokoll nem változik: a felület
 * az ismert értékeket fordítja, az ismeretlen szöveg az eredeti alakjában marad.
 */
import { translate, type LangCode } from "@/i18n";

/** A `status.source` értékei. Ami hiányzik (ASIO, PipeWire, Core Audio, EQ APO plugin, eszköznév), az név: minden nyelven azonos. */
const SOURCES: Record<string, (t: (key: string) => string) => string> = {
  "System audio bridge": (t) => t("analog.src.system"),
  "WASAPI loopback": (t) => `${t("analog.src.system")} (WASAPI)`,
  "Core Audio Tap": (t) => `${t("analog.src.system")} (Core Audio)`,
  "WASAPI exclusive": (t) => `WASAPI · ${t("engine.exclusive")}`,
  "WASAPI exclusive (DoP)": (t) => `WASAPI (DoP) · ${t("engine.exclusive")}`,
  "ALSA (kizárólagos)": (t) => `ALSA · ${t("engine.exclusive")}`,
  "ALSA exclusive (DoP)": (t) => `ALSA (DoP) · ${t("engine.exclusive")}`,
  "Core Audio (hog mode)": (t) => `Core Audio · ${t("engine.exclusive")}`,
};

export function engineSourceText(lang: LangCode, source: string): string {
  const make = Object.hasOwn(SOURCES, source) ? SOURCES[source] : undefined;
  return make ? make((key) => translate(lang, key)) : source;
}

/** A `way_eq_error` hibaszövege, vagy ha az hiányzik, a hibakódja. */
const WAY_EQ_ERRORS: Record<string, string> = {
  "Nincs jogosultság.": "rmic.verdict.start.unauthorized",
  remote: "rmic.verdict.start.unauthorized",
  "Hiányzó vagy hibás kimenetszám.": "subalign.err.badParams",
  "Érvénytelen kimenet index.": "subalign.err.badParams",
  invalid_output: "subalign.err.badParams",
  "Hiányzó vagy hibás 'on' kapcsoló.": "subalign.err.badParams",
  "Hiányzó vagy túl sok sáv a 'bands' listában (max 10).": "way.limitNote",
  "A sáv nem JSON objektum.": "subalign.err.badParams",
  "Hiányzó sávtípus.": "subalign.err.badParams",
  "A frekvencia, erősítés vagy Q nem érvényes szám.": "way.rangeErr",
  invalid_params: "subalign.err.badParams",
};
const UNKNOWN_BAND_TYPE = "Ismeretlen sávtípus: ";

export function wayEqErrorText(lang: LangCode, message: string): string {
  if (message.startsWith(UNKNOWN_BAND_TYPE)) {
    return `${translate(lang, "subalign.err.badParams")} (${message.slice(UNKNOWN_BAND_TYPE.length)})`;
  }
  const key = Object.hasOwn(WAY_EQ_ERRORS, message) ? WAY_EQ_ERRORS[message] : undefined;
  return key ? translate(lang, key) : message;
}

/** A `relay_error` oka: a célgép nincs a listában vagy visszavonta a párosítást; „failed”: nem érhető el. */
export function relayErrorText(lang: LangCode, reason: string): string {
  if (reason === "unauthorized" || reason === "not_found") return translate(lang, "target.errRemoteUnpaired");
  const text = translate(lang, "target.errRemoteConnect");
  return reason === "failed" || reason === "relay" ? text : `${text} (${reason})`;
}

const REPORT_REASONS = ["network", "not_configured", "rate_limited", "too_large"];

/** A hibajelentés küldésének (`error_report_result`) vagy fájlba mentésének (`save_failed`) hibája. */
export function reportErrorText(lang: LangCode, code: string): string {
  if (code === "save_failed") return translate(lang, "er.saveFailed");
  const reason = !code
    ? translate(lang, "er.err_other")
    : REPORT_REASONS.includes(code)
      ? translate(lang, `er.err_${code}`)
      : code;
  return translate(lang, "er.sendFailed", { reason });
}
