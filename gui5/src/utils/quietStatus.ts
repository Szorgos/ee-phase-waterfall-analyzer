import { translate, type LangCode } from "@/i18n";
import type { PreloadStatus, QuietStatus } from "@/ws/protocol";

const IDLE_KEYS = new Map([
  ["idle", "quiet.offIdle"],
  ["live", "quiet.offLive"],
  ["other_source", "quiet.offOther"],
  ["measuring", "quiet.offMeasuring"],
]);
const LOCK_NAMES = new Map([
  ["mlock", "mlock"],
  ["virtuallock", "VirtualLock"],
]);
const RT_NAMES = new Map([
  ["sched_fifo", "SCHED_FIFO"],
  ["sched_rr", "SCHED_RR"],
  ["mmcss", "MMCSS"],
]);

/**
 * Az „Audiofil úri huncutság” tényleges állapota egy sorban. Csak azt írja ki, amit a motor visszaigazolt: a hiányzó
 * vagy ismeretlen rész kimarad. null: nincs mit kiírni (régi motor vagy kikapcsolva).
 */
export function quietStatusText(lang: LangCode, quiet: QuietStatus | undefined, preload: PreloadStatus | undefined): string | null {
  if (!quiet) return null;
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const mb = (v: unknown) => {
    const n = Number(v) || 0;
    return n.toLocaleString(lang, { maximumFractionDigits: n < 10 ? 1 : 0 });
  };
  if (quiet.active !== true) {
    if (quiet.reason === "off") return null;
    return t(IDLE_KEYS.get(quiet.reason ?? "") ?? "quiet.offOtherReason");
  }

  const parts: string[] = [];
  if (preload?.state === "memory") parts.push(t("quiet.ram", { mb: mb(preload.mb) }));
  else if (preload?.state === "loading") parts.push(t("quiet.ramLoading", { pct: Math.round(Number(preload.pct) || 0) }));
  else if (preload?.state === "skipped") parts.push(t("quiet.ramNo"));

  const how = LOCK_NAMES.get(quiet.lockBy ?? "");
  if (quiet.memory === "full") {
    if (quiet.lockBy === "noswap") parts.push(t("quiet.noswap"));
    else parts.push(how ? t("quiet.lockedBy", { how }) : t("quiet.locked"));
  } else if (quiet.memory === "partial") {
    parts.push(t("quiet.lockPartial", { a: mb(quiet.lockedMb), b: mb(quiet.wantMb) }));
  } else if (quiet.memory === "failed") {
    parts.push(t("quiet.lockFailed"));
  }

  if (quiet.rt === "realtime") {
    const by = RT_NAMES.get(quiet.rtBy ?? "");
    const prio = by !== "MMCSS" && Number(quiet.rtPrio) > 0 ? `, ${Number(quiet.rtPrio)}` : "";
    parts.push(by ? `${t("quiet.rtOn")} (${by}${prio})` : t("quiet.rtOn"));
  } else if (quiet.rt === "normal") parts.push(t("quiet.rtOff"));
  const line = parts.length > 0 ? parts.join(" · ") : t("quiet.on");
  return line.charAt(0).toLocaleUpperCase(lang) + line.slice(1);
}