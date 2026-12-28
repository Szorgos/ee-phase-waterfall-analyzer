import { translate, type LangCode } from "@/i18n";
import type { PreloadStatus } from "@/ws/protocol";

const REASON_KEYS = new Map([
  ["direct", "ao.preloadDirect"],
  ["late", "ao.preloadLate"],
  ["too_big", "ao.preloadTooBig"],
  ["no_space", "ao.preloadNoSpace"],
  ["read_error", "ao.preloadReadError"],
  ["write_error", "ao.preloadWriteError"],
  ["sacd", "ao.preloadSacd"],
  ["cue", "ao.preloadCue"],
  ["live", "ao.preloadLive"],
]);

/**
 * A hallott szám előre készített másolatának állapota szövegként. null: nincs mit kiírni (régi motor, kikapcsolva, nem
 * szól szám, vagy olyan állapot / ok, amit ez a felület nem ismer).
 */
export function preloadStatusText(lang: LangCode, status: PreloadStatus | undefined): string | null {
  if (status?.state === "loading") {
    const text = translate(lang, "quiet.ramLoading", { pct: Math.round(Number(status.pct) || 0) });
    return text.charAt(0).toLocaleUpperCase(lang) + text.slice(1);
  }
  const key =
    status?.state === "copied"
      ? "ao.preloadCopied"
      : status?.state === "memory"
        ? "quiet.ram"
        : status?.state === "skipped"
          ? REASON_KEYS.get(status.reason ?? "")
          : undefined;
  if (!key) return null;
  const mb = Number(status?.mb) || 0;
  return translate(lang, key, { mb: mb.toLocaleString(lang, { maximumFractionDigits: mb < 10 ? 1 : 0 }) });
}
