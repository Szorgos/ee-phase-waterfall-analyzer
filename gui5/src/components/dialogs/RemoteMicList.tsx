import { useEffect, useState } from "react";
import { AlertTriangle, CheckCircle2, HelpCircle, Loader2, Play, RefreshCw, ShieldAlert, Smartphone, Square } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { hasRemoteMicCap, useMicStore } from "@/store/micStore";
import { useToolsStore } from "@/store/toolsStore";
import {
  PATH_TEST_ESTIMATE_SEC,
  PATH_TEST_TIMEOUT_MS,
  checkValue,
  micKeyForInput,
  pathOf,
  pathVerdict,
  platformDetail,
  remoteInputs,
  type PathVerdict,
} from "@/utils/remoteMic";
import type { AudioInputDeviceInfo, MicPathResultMessage } from "@/ws/protocol";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** A mikrofon kiírt neve: a gépen tárolt (átnevezett) név, különben a motor neve a nyelvnek megfelelően. */
export function micDisplayName(
  dev: Pick<AudioInputDeviceInfo, "id" | "name" | "name_en" | "mic_key">,
  names: Record<string, string>,
  lang: LangCode
): string {
  const key = dev.mic_key ?? micKeyForInput(dev.id);
  const custom = names[key];
  if (custom) return custom;
  return lang === "hu" ? dev.name : (dev.name_en ?? dev.name);
}

const CHECK_UNIT: Record<string, "dB" | "ppm"> = { J1: "dB", J2: "dB", J3: "dB", J6: "dB", J7: "dB", J8: "ppm", JG: "dB" };

function measuredText(t: T, id: string, value: number | null): string {
  const unit = CHECK_UNIT[id];
  if (value === null || !unit) return "";
  const val = unit === "ppm" ? `${Math.round(value)} ppm` : `${value.toFixed(1)} dB`;
  return ` (${t("rmic.measured", { val })})`;
}

/**
 * Az ítélet mondatai (magyarul és angolul is): a tiltásnál a mért érték a mondat végén; a J8-nál a megismétlés
 * ajánlása külön mondat. A `reason` a motoré (`mic_path_result.reason` vagy az `audio_devices` `path_reason`-je).
 */
export function verdictSentences(
  t: T,
  res: Pick<MicPathResultMessage, "ok" | "reason" | "checks">,
  verdict: PathVerdict = pathVerdict(res)
): string[] {
  const out: string[] = [];
  const reason = String(res.reason ?? "");
  if (verdict.kind === "blocked" && verdict.failed.length === 0) {
    const detail = platformDetail(reason);
    out.push(detail ? t("rmic.verdict.platformWith", { detail }) : t("rmic.verdict.platform"));
    return out;
  }
  if (verdict.kind === "notStarted") {
    const key = verdict.keys[0]!;
    const text = t(key);
    out.push(text !== key ? text : t("rmic.verdict.start.other", { code: reason || "?" }));
    return out;
  }
  verdict.keys.forEach((key, i) => {
    const id = verdict.failed[i];
    out.push(t(key) + (id ? measuredText(t, id, checkValue(res.checks, id)) : ""));
  });
  if (verdict.kind === "undecided") out.push(t("rmic.verdict.undecided"));
  if (verdict.offerRetry && verdict.kind === "blocked") out.push(t("rmic.verdict.J8retry"));
  return out;
}

/**
 * A mérés eredményének telefonos mikrofonra utaló sora (`remote_mic`, `remote_mic_drift_ppm`, `remote_mic_path`;
 * ws-protokoll.md 8.6), vagy null, ha a mérés helyi mikrofonnal készült.
 */
export function remoteMicResultText(
  t: T,
  r: { remote_mic?: boolean; remote_mic_drift_ppm?: number; remote_mic_path?: string }
): string | null {
  if (r.remote_mic !== true) return null;
  const parts = [t("rmic.result.title")];
  if (typeof r.remote_mic_drift_ppm === "number" && Number.isFinite(r.remote_mic_drift_ppm)) {
    parts.push(t("rmic.result.drift", { ppm: r.remote_mic_drift_ppm.toFixed(1) }));
  }
  const path = r.remote_mic_path;
  if (path) {
    const key = `rmic.result.path.${path}`;
    const text = t(key);
    parts.push(text !== key ? text : t("rmic.result.path.other", { path }));
  }
  return parts.join(" · ");
}

function formatDate(epochSec: number): string {
  const d = new Date(epochSec * 1000);
  const p = (n: number) => String(n).padStart(2, "0");
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`;
}

/**
 * K2: a telefonos mérőmikrofonok listája (ws-protokoll.md 8.5 `audio_devices` telefonos elemei).
 * - Név, fajta, az út állapota (igazolt / viselkedés alapján igazolt / még nincs próba / tiltva, okkal), ráta, kötött
 *   kalibráció. A motor által ajánlott mikrofon előre ki van választva (csak amíg a felhasználó nem választott).
 * - A tiltott mikrofon látszik, az okával, de nem választható. A mérés csak igazolt úton indul.
 * - Útvonal-próba: kb. 25 s, közben nincs haladásüzenet, ezért a felület maga számol; az ítélet érthető mondatokban,
 *   a J8 (óraeltérés) tiltásnál a megismétlés felajánlásával.
 */
export function RemoteMicList() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const caps = useDspStore((s) => s.caps);
  const room = useToolsStore((s) => s.room);
  const selectRoomMic = useToolsStore((s) => s.selectRoomMic);
  const names = useMicStore((s) => s.names);
  const items = useMicStore((s) => s.items);
  const bindings = useMicStore((s) => s.bindings);
  const pathTest = useMicStore((s) => s.pathTest);
  const pathResults = useMicStore((s) => s.pathResults);
  const pathTimedOut = useMicStore((s) => s.pathTimedOut);
  const startPathTest = useMicStore((s) => s.startPathTest);
  const stopPathTest = useMicStore((s) => s.stopPathTest);
  const t: T = (key, vars) => translate(lang, key, vars);

  const remotes = remoteInputs(room.inputs);
  const capable = hasRemoteMicCap(caps);

  // A próba közben másodpercenként frissülő számláló (a motor nem küld haladásüzenetet)
  const [now, setNow] = useState(() => Date.now());
  useEffect(() => {
    if (!pathTest) return;
    setNow(Date.now());
    const timer = window.setInterval(() => setNow(Date.now()), 500);
    return () => window.clearInterval(timer);
  }, [pathTest]);

  if (!capable && remotes.length === 0) return null;

  const busyOther = room.sweepRunning || room.levelCheckRunning;
  const testRunning = pathTest !== null;
  const nameOf = (d: AudioInputDeviceInfo) => micDisplayName(d, names, lang);

  const verifiedOthers = (excludeId: string) => remotes.filter((d) => d.id !== excludeId && pathOf(d) !== "blocked" && (pathOf(d) === "verified" || pathOf(d) === "verified_behavior"));

  return (
    <div className="rounded-sm border border-border bg-surface-0 p-3 flex flex-col gap-2" data-testid="rmic-panel">
      <div className="flex items-center gap-1.5 text-ink font-medium">
        <Smartphone size={13} aria-hidden="true" />
        <span>{t("rmic.title")}</span>
        <span
          className="px-1.5 rounded-sm border border-border text-[11px] font-normal text-ink-muted"
          data-testid="rmic-experimental"
        >
          {t("rmic.experimental")}
        </span>
      </div>
      <p className="m-0 text-[11px] text-ink-muted" data-testid="rmic-experimental-why">
        {t("rmic.experimentalWhy")}
      </p>

      {remotes.length === 0 ? (
        <div className="text-[11px] text-ink-muted" data-testid="rmic-none">
          <div className="text-ink">{t("rmic.none")}</div>
          <div>{t("rmic.noneHint")}</div>
        </div>
      ) : (
        <ul className="m-0 p-0 list-none flex flex-col gap-2" data-testid="rmic-list">
          {remotes.map((dev) => {
            const micKey = dev.mic_key ?? micKeyForInput(dev.id);
            const path = pathOf(dev);
            const blocked = path === "blocked";
            const selected = room.selectedMicId === dev.id;
            const running = pathTest?.micKey === micKey;
            const lastResult = pathResults[micKey];
            const calId = bindings[micKey] ?? dev.cal_id;
            const cal = calId ? items.find((i) => i.id === calId) : null;
            // K26: a mentett tiltás utáni, azt nem változtató eredmény (túl halk, el sem indult…) is látsszon
            const fresh = blocked && lastResult && pathVerdict(lastResult).kind !== "blocked" ? lastResult : null;
            const blockedRes = { ok: false, reason: dev.path_reason ?? lastResult?.reason ?? "", checks: fresh ? {} : (lastResult?.checks ?? {}) };
            const verdict = blocked ? pathVerdict(blockedRes) : null;
            // Tiltott úthoz mindig tiltási szöveg jár (üres vagy ismeretlen okból az általános mondat)
            const sentences = blocked
              ? verdict!.kind === "notStarted" || verdict!.kind === "undecided"
                ? [t("rmic.verdict.Jother")]
                : verdictSentences(t, blockedRes, verdict!)
              : [];
            const date = typeof dev.path_date === "number" ? formatDate(dev.path_date) : "";
            const suggestId = lastResult?.suggest_input ?? null;
            const suggest =
              (suggestId ? remotes.find((d) => d.id === suggestId) : null) ?? verifiedOthers(dev.id)[0] ?? null;
            const elapsed = running && pathTest ? Math.max(0, (now - pathTest.startedAt) / 1000) : 0;
            const progress = Math.min(0.95, elapsed / PATH_TEST_ESTIMATE_SEC);
            const timedOut = pathTimedOut === micKey;
            const nonRecBuiltin = dev.kind === "builtin" && !blocked && (path === "verified" || path === "verified_behavior") && dev.recommended !== true;
            const showRetry = blocked && (fresh ? pathVerdict(fresh) : verdict)?.offerRetry === true;

            return (
              <li
                key={dev.id}
                className={`rounded-sm border p-2.5 flex flex-col gap-1.5 ${selected ? "border-accent bg-accent/10" : "border-border bg-surface-1"}`}
                data-testid="rmic-row"
                data-mic-key={micKey}
                data-path={path}
              >
                <div className="flex items-start gap-2">
                  <label className="flex items-start gap-2 flex-1 min-w-0 cursor-pointer">
                    <input
                      type="radio"
                      name="room-mic-remote"
                      className="mt-0.5"
                      checked={selected}
                      disabled={blocked || testRunning}
                      onChange={() => selectRoomMic(dev.id)}
                      data-testid="rmic-radio"
                    />
                    <span className="flex flex-col gap-0.5 min-w-0">
                      <span className="flex flex-wrap items-center gap-2">
                        <span className="text-ink font-medium break-words" data-testid="rmic-name">
                          {nameOf(dev)}
                        </span>
                        {dev.recommended === true && !blocked && (
                          <span
                            className="px-1.5 py-px rounded-sm bg-accent/20 text-accent text-[10px] font-semibold uppercase tracking-wide"
                            title={t("rmic.recommendedWhy")}
                            data-testid="rmic-recommended"
                          >
                            {t("rmic.recommended")}
                          </span>
                        )}
                      </span>
                      <span className="flex items-start gap-1.5 text-[11px] text-ink" data-testid="rmic-status">
                        {path === "verified" || path === "verified_behavior" ? (
                          <CheckCircle2 size={12} className="text-ok shrink-0 mt-0.5" aria-hidden="true" />
                        ) : blocked ? (
                          <ShieldAlert size={12} className="text-danger shrink-0 mt-0.5" aria-hidden="true" />
                        ) : (
                          <HelpCircle size={12} className="text-warn shrink-0 mt-0.5" aria-hidden="true" />
                        )}
                        <span>
                          {path === "verified"
                            ? t("rmic.pathVerified", { date })
                            : path === "verified_behavior"
                              ? t("rmic.pathVerifiedBehavior", { date })
                              : blocked
                                ? t("rmic.pathBlocked", { reason: sentences[0] ?? "" })
                                : t("rmic.pathUntested")}
                        </span>
                      </span>
                      <span className="text-[11px] text-ink-muted tabular-nums" data-testid="rmic-meta">
                        {typeof dev.rate === "number" && dev.rate > 0 ? `${t("rmic.rate", { rate: +(dev.rate / 1000).toFixed(1) })} · ` : ""}
                        {cal
                          ? cal.angle === 0 || cal.angle === 90
                            ? t("rmic.calBoundAngle", { file: cal.file_name, angle: cal.angle })
                            : t("rmic.calBound", { file: cal.file_name })
                          : t("rmic.calNone")}
                      </span>
                      {nonRecBuiltin && <span className="text-[11px] text-ink-muted">{t("rmic.builtinNote")}</span>}
                    </span>
                  </label>

                  <div className="flex items-center gap-1.5 shrink-0">
                    {running ? (
                      <button
                        type="button"
                        className="aq-btn aq-btn-danger-led"
                        onClick={stopPathTest}
                        data-testid="rmic-cancel"
                      >
                        <Square size={11} aria-hidden="true" />
                        <span>{t("rmic.testCancel")}</span>
                      </button>
                    ) : (
                      <ReasonButton
                        className={`aq-btn ${showRetry ? "aq-btn-primary" : ""}`}
                        reason={!connected ? t("mcal.err.not_sent") : testRunning ? t("why.busy") : busyOther ? t("why.sweepRunning") : null}
                        onClick={() => startPathTest(dev.id, room.channel, room.levelDb)}
                        data-testid="rmic-test"
                      >
                        {showRetry ? <RefreshCw size={11} aria-hidden="true" /> : <Play size={11} aria-hidden="true" />}
                        <span>
                          {showRetry ? t("rmic.testRetry") : path === "untested" ? t("rmic.testNow") : t("rmic.testAgain")}
                        </span>
                      </ReasonButton>
                    )}
                  </div>
                </div>

                {running && (
                  <div className="flex flex-col gap-1" role="status" aria-live="polite" data-testid="rmic-running">
                    <div className="aq-meter-track">
                      <div className="aq-meter-fill" style={{ transform: `scaleX(${progress})`, backgroundColor: "var(--accent)" }} />
                    </div>
                    <div className="flex items-center justify-between gap-2 text-[11px] text-ink-muted tabular-nums">
                      <span className="flex items-center gap-1.5">
                        <Loader2 size={12} className="motion-safe:animate-spin" aria-hidden="true" />
                        {t("rmic.testRunning", { sec: PATH_TEST_ESTIMATE_SEC })}
                      </span>
                      <span className="font-mono">{t("rmic.testElapsed", { sec: Math.floor(elapsed) })}</span>
                    </div>
                    <div className="text-[11px] text-ink-muted">{t("rmic.testRunningHint")}</div>
                  </div>
                )}

                {timedOut && !running && (
                  <div className="flex items-center gap-2 text-[11px] text-ink" role="alert" data-testid="rmic-timeout">
                    <AlertTriangle size={12} className="text-warn shrink-0" aria-hidden="true" />
                    <span>{t("rmic.testTimeout", { sec: Math.round(PATH_TEST_TIMEOUT_MS / 1000) })}</span>
                  </div>
                )}

                {fresh && !running && (
                  <div className="flex flex-col gap-1 text-[11px] text-ink font-medium" role="status" data-testid="rmic-fresh">
                    {verdictSentences(t, fresh).map((s, i) => (
                      <span key={i}>{s}</span>
                    ))}
                  </div>
                )}
                {blocked && !running && sentences.length > 0 && (
                  <div className="flex flex-col gap-1 text-[11px] text-ink" data-testid="rmic-verdict">
                    {sentences.slice(1).map((s, i) => (
                      <span key={i}>{s}</span>
                    ))}
                    <span className="text-ink-muted" data-testid="rmic-suggest">
                      {suggest ? t("rmic.suggest", { name: nameOf(suggest) }) : t("rmic.noSuggest")}
                    </span>
                  </div>
                )}

                {!blocked && !running && lastResult && lastResult.ok && (
                  <div className="text-[11px] text-ink-muted" data-testid="rmic-verdict">
                    {verdictSentences(t, lastResult).join(" ")}
                  </div>
                )}
                {!blocked && !running && lastResult && !lastResult.ok && (
                  <div className="flex flex-col gap-1 text-[11px] text-ink" role="status" data-testid="rmic-verdict">
                    {verdictSentences(t, lastResult).map((s, i) => (
                      <span key={i}>{s}</span>
                    ))}
                  </div>
                )}
              </li>
            );
          })}
        </ul>
      )}

      {remotes.some((d) => room.selectedMicId === d.id && pathOf(d) === "blocked") && (
        <div className="flex items-center gap-2 p-2 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]" role="alert">
          <AlertTriangle size={13} className="text-warn shrink-0" aria-hidden="true" />
          <span>{t("rmic.selectedBlocked")}</span>
        </div>
      )}

      <div className="flex flex-col gap-0.5 text-[11px] text-ink-muted" data-testid="rmic-notes">
        <span>{t("rmic.insecure")}</span>
        <span>{t("rmic.btNote")}</span>
      </div>
    </div>
  );
}
