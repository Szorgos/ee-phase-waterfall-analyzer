import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { AlertTriangle, ArrowLeft, CheckCircle2, Info, Loader2, RotateCcw, Save } from "lucide-react";
import { ParamSlider } from "@/components/ParamControls";
import { HpFitChart, type HpChartSeries } from "@/components/dialogs/HpFitChart";
import type { FrCurve } from "@/dsp/headphoneTarget";
import type { PresetsDoc } from "@/dsp/presets";
import {
  classifyLoadError,
  loadAutoEqMeasurement,
  loadAutoEqTarget,
  type CurveOrigin,
  type HpLoadErrorInfo,
} from "@/dsp/hpCurveCache";
import { getHpFitRunner, type HpFitVia } from "@/dsp/hpFitRunner";
import { applyImportedConfig, type NormalizedImportResult } from "@/dsp/importApply";
import type {
  ChannelMode,
  HeadphoneCorrectionInput,
  HeadphoneCorrectionResult,
  HpFitWarning,
} from "@/dsp/peqFit";
import {
  classifyIndexItem,
  FLAT_TARGET_ID,
  targetsForRig,
  type FormFactor,
  type MeasurementRig,
  type TargetChoice,
} from "@/dsp/rigMap";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { AutoEqIndexItem } from "@/utils/sharedScripts";

/** A csúszkák utáni várakozás a számítás előtt (ms). */
export const HP_FIT_DEBOUNCE_MS = 250;
/** Ha a motor mintavétele nem ismert, erre számolunk (és ezt ki is írjuk). */
export const HP_FIT_DEFAULT_RATE = 48000;

const TILT_DEFAULT = 0;
const BASS_DEFAULT = 0;
const TREBLE_DEFAULT = 0;
const BASS_SHELF_HZ = 105;
const TREBLE_SHELF_HZ = 10000;
const SHELF_Q = 0.7;

const RIG_LABEL: Record<Exclude<MeasurementRig, "unknown">, string> = {
  "5128": "B&K 5128",
  gras: "GRAS / KEMAR",
  "711": "IEC 60318-4 (711)",
  hms: "HMS II.3",
  innerfidelity: "Innerfidelity",
  headphonecom: "Headphone.com Legacy",
};

const FORM_KEY: Record<FormFactor, string> = {
  "over-ear": "hpc.formOver",
  "in-ear": "hpc.formIn",
  earbud: "hpc.formBud",
  unknown: "hpc.unknown",
};

type LoadState =
  | { status: "idle" }
  | { status: "loading" }
  | { status: "ready"; curve: FrCurve | null; origin: CurveOrigin | "builtin"; savedAt: string }
  | { status: "error"; err: HpLoadErrorInfo };

interface FitState {
  result: HeadphoneCorrectionResult | null;
  error: string | null;
  busy: boolean;
  count: number;
  /** Hol futott az utolsó számítás (Worker vagy fő szál). */
  via: HpFitVia | null;
}

/**
 * Késleltetett (debounce) számítás a közös futtatóval (Worker vagy fő szál). Egyszerre egy számítás fut; ha közben
 * új bemenet jön, csak a legutolsó fut le utána, a régi eredményeket eldobja.
 */
function useHeadphoneFit(input: HeadphoneCorrectionInput | null): FitState {
  const [state, setState] = useState<FitState>({ result: null, error: null, busy: false, count: 0, via: null });
  const latestRef = useRef(0);
  const runningRef = useRef(false);
  const queuedRef = useRef<{ id: number; input: HeadphoneCorrectionInput } | null>(null);
  const aliveRef = useRef(true);

  useEffect(() => {
    aliveRef.current = true;
    return () => {
      aliveRef.current = false;
    };
  }, []);

  const start = useCallback((id: number, inp: HeadphoneCorrectionInput) => {
    runningRef.current = true;
    void getHpFitRunner()
      .run(inp)
      .then((o) => {
        runningRef.current = false;
        if (!aliveRef.current) return;
        if (id === latestRef.current) {
          setState((s) => ({
            result: o.ok ? o.result : null,
            error: o.ok ? null : o.error,
            busy: false,
            count: s.count + 1,
            via: o.via,
          }));
        }
        const q = queuedRef.current;
        if (q) {
          queuedRef.current = null;
          start(q.id, q.input);
        }
      });
  }, []);

  useEffect(() => {
    const id = ++latestRef.current;
    if (!input) {
      queuedRef.current = null;
      setState((s) => ({ ...s, result: null, error: null, busy: false }));
      return;
    }
    setState((s) => ({ ...s, busy: true }));
    const timer = setTimeout(() => {
      if (runningRef.current) queuedRef.current = { id, input };
      else start(id, input);
    }, HP_FIT_DEBOUNCE_MS);
    return () => clearTimeout(timer);
  }, [input, start]);

  return state;
}

/**
 * Profilnév, amely nem ír felül egy eltérő tartalmú, azonos nevű profilt: ilyenkor sorszámot kap. Ha a meglévő
 * profil sávjai azonosak (ugyanazt alkalmazzák újra), a név marad.
 */
export function freePresetName(base: string, doc: PresetsDoc, result: HeadphoneCorrectionResult): string {
  const sig = (l: unknown, r: unknown) => JSON.stringify([l, r]);
  const wanted = sig(result.bands, result.eqSplit ? result.bandsR : []);
  for (let n = 1; ; n++) {
    const suffix = n === 1 ? "" : ` (${n})`;
    const name = `${base.slice(0, 120 - suffix.length).trim()}${suffix}`;
    const old = doc.presets[name];
    if (!old || sig(old.bands, old.bandsR ?? []) === wanted) return name;
  }
}

function fmtDb(v: number, dec = 1): string {
  return `${v > 0 ? "+" : ""}${v.toFixed(dec)}`;
}

/**
 * Fejhallgató-korrekció saját célhoz (az AutoEq nyers mérése alapján): célgörbe-választó, dőlés és polcok,
 * grafikon, figyelmeztetések, és alkalmazás a meglévő import úton (`applyImportedConfig`).
 */
export function HeadphoneFitPanel({ item, onBack }: { item: AutoEqIndexItem; onBack: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const appSampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const statusRate = useSystemStore((s) => s.lastStatus?.sr);
  const showToast = useSystemStore((s) => s.showToast);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const rigInfo = useMemo(() => classifyIndexItem(item), [item]);
  const targets = useMemo(() => targetsForRig(rigInfo.rig, rigInfo.form), [rigInfo]);
  const rigKnown = rigInfo.rig !== "unknown";

  const [target, setTarget] = useState<TargetChoice | "">(rigKnown ? targets[0]! : "");
  const [tilt, setTilt] = useState(TILT_DEFAULT);
  const [bass, setBass] = useState(BASS_DEFAULT);
  const [treble, setTreble] = useState(TREBLE_DEFAULT);
  const [channelMode, setChannelMode] = useState<ChannelMode>("average");
  const [view, setView] = useState<"curves" | "deviation">("curves");
  const [meas, setMeas] = useState<LoadState>({ status: "idle" });
  const [tgt, setTgt] = useState<LoadState>({ status: "idle" });
  const [measReq, setMeasReq] = useState(0);
  const [tgtReq, setTgtReq] = useState(0);
  const [applying, setApplying] = useState(false);
  const [feedback, setFeedback] = useState<{ ok: boolean; text: string } | null>(null);

  const rawRate = statusRate ?? outputRate ?? appSampleRate ?? null;
  const rateKnown = typeof rawRate === "number" && rawRate >= 8000;
  const sampleRate = rateKnown ? rawRate : HP_FIT_DEFAULT_RATE;

  // A mérés betöltése: a panel a „saját célhoz igazítás” kattintására nyílik meg (vagy az Újrapróbálásra).
  useEffect(() => {
    let alive = true;
    setMeas({ status: "loading" });
    loadAutoEqMeasurement(item).then(
      (r) => alive && setMeas({ status: "ready", curve: r.curve, origin: r.origin, savedAt: r.savedAt }),
      (e: unknown) => alive && setMeas({ status: "error", err: classifyLoadError(e) })
    );
    return () => {
      alive = false;
    };
  }, [item, measReq]);

  // A célgörbe betöltése a felhasználó választására (a lapos cél beépített).
  useEffect(() => {
    let alive = true;
    if (target === "") {
      setTgt({ status: "idle" });
    } else if (target === FLAT_TARGET_ID) {
      setTgt({ status: "ready", curve: null, origin: "builtin", savedAt: "" });
    } else {
      setTgt({ status: "loading" });
      loadAutoEqTarget(target).then(
        (r) => alive && setTgt({ status: "ready", curve: r.curve, origin: r.origin, savedAt: r.savedAt }),
        (e: unknown) => alive && setTgt({ status: "error", err: classifyLoadError(e) })
      );
    }
    return () => {
      alive = false;
    };
  }, [target, tgtReq]);

  const measCurve = meas.status === "ready" ? meas.curve : null;
  // Az AutoEq nyers mérése egycsatornás (átlag), ezért itt csak `L` van; a csatornaválasztó csak R adatnál látszik.
  const measurement = useMemo<{ L: FrCurve; R?: FrCurve } | null>(
    () => (measCurve ? { L: measCurve } : null),
    [measCurve]
  );
  const hasR = Boolean(measurement?.R);

  const fitInput = useMemo<HeadphoneCorrectionInput | null>(() => {
    if (!measurement || tgt.status !== "ready") return null;
    return {
      measurement,
      baseTarget: tgt.curve,
      composite: {
        tiltDbPerOct: tilt,
        bassShelf: { gainDb: bass, freqHz: BASS_SHELF_HZ, q: SHELF_Q },
        trebleShelf: { gainDb: treble, freqHz: TREBLE_SHELF_HZ, q: SHELF_Q },
      },
      sampleRate,
      form: rigInfo.form === "unknown" ? "over-ear" : rigInfo.form,
      channelMode: hasR ? channelMode : "average",
    };
  }, [measurement, tgt, tilt, bass, treble, sampleRate, rigInfo.form, channelMode, hasR]);

  const fit = useHeadphoneFit(fitInput);
  const result = fit.result;

  const targetLabel = (c: TargetChoice | ""): string =>
    c === "" ? "" : c === FLAT_TARGET_ID ? t("hpc.targetFlat") : c;

  const originText = (s: LoadState): string => {
    if (s.status !== "ready") return "";
    if (s.origin === "builtin") return t("hpc.originBuiltin");
    if (s.origin === "download") return t("hpc.originDownload");
    let date = s.savedAt;
    try {
      if (s.savedAt) date = new Date(s.savedAt).toLocaleDateString(lang);
    } catch {
      // marad az ISO dátum
    }
    return t("hpc.originCache", { date });
  };

  const errorText = (err: HpLoadErrorInfo, what: string): string => {
    if (err.kind === "no_raw") return t("hpc.errNoRaw");
    if (err.kind === "http") return t("hpc.errHttp", { what, status: err.status ?? 0 });
    if (err.kind === "parse") return t("hpc.errParse", { what });
    return t("hpc.errNetwork", { what });
  };

  const warningText = (w: HpFitWarning): string => {
    const body = t(`hpc.w.${w.code}`, {
      hz: w.hz !== undefined ? Math.round(w.hz) : "",
      db: w.db !== undefined ? w.db.toFixed(1) : "",
    });
    // Egycsatornás (átlagolt) mérésnél a csatornajelölés félrevezető lenne.
    if (!w.channel || (result?.channels.length ?? 0) < 2) return body;
    return `${w.channel === "R" ? t("hpc.chR") : t("hpc.chL")}: ${body}`;
  };

  const tuned = tilt !== TILT_DEFAULT || bass !== BASS_DEFAULT || treble !== TREBLE_DEFAULT;
  const resetTuning = () => {
    setTilt(TILT_DEFAULT);
    setBass(BASS_DEFAULT);
    setTreble(TREBLE_DEFAULT);
  };

  const bandCount = result ? result.bands.length + (result.eqSplit ? result.bandsR.length : 0) : 0;
  const preampDb = result ? (result.preamp.peakDb > 0.05 ? result.preamp.recommendedPreamp : 0) : 0;

  const baseName = `${item.name} (${item.source}) · ${targetLabel(target)}${tuned ? ` · ${t("hpc.presetTuned")}` : ""}`;

  const handleApply = async () => {
    if (!result || fit.busy) return;
    setFeedback(null);
    if (useAppStore.getState().connectionPhase !== "connected") {
      setFeedback({ ok: false, text: t("hpc.needEngine") });
      return;
    }
    setApplying(true);
    try {
      const parsed: NormalizedImportResult = {
        preamp: preampDb,
        bandsL: result.bands,
        bandsR: result.eqSplit ? result.bandsR : [],
        eqSplit: result.eqSplit,
        delayLMs: 0,
        delayRMs: 0,
        convL: null,
        convR: null,
        skipped: [],
        format: "AutoEq",
      };
      const presetName = freePresetName(baseName, useDspStore.getState().presetsDoc, result);
      const res = await applyImportedConfig(parsed, { resetOtherModules: false, kind: "autoeq", presetName });
      if (!res.ok) {
        setFeedback({ ok: false, text: t("hpc.applyFail", { err: res.error ?? "?" }) });
        return;
      }
      const saved = res.savedPresetName ?? presetName;
      // A profil csak akkor számít mentettnek, ha tényleg ez a tartalom került a profiltárba (12 MB-os korlát).
      const stored = useDspStore.getState().presetsDoc.presets[saved]?.bands === parsed.bandsL;
      const text = stored
        ? t("hpc.applied", { name: saved, n: bandCount, pre: res.finalPreamp.toFixed(1) })
        : t("hpc.appliedNotSaved", { name: saved });
      setFeedback({ ok: stored, text });
      if (stored) showToast(text, "ok");
    } catch (e) {
      setFeedback({ ok: false, text: t("hpc.applyFail", { err: e instanceof Error ? e.message : "?" }) });
    } finally {
      setApplying(false);
    }
  };

  // Grafikon-sorozatok
  const series: HpChartSeries[] = [];
  if (result) {
    const tgtDb = result.targetDb;
    const dev = view === "deviation";
    const sub = (a: readonly number[]) => (dev ? a.map((v, i) => v - tgtDb[i]!) : a);
    const many = result.channels.length > 1;
    result.channels.forEach((ch, ci) => {
      const suffix = many ? ` (${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")})` : "";
      series.push({
        key: `meas-${ci}`,
        label: t("hpc.legMeas") + suffix,
        values: sub(ch.measurementDb),
        color: "var(--ink-subtle)",
        dash: ci > 0 ? "2 3" : undefined,
        width: 1.25,
      });
    });
    if (!dev) {
      series.push({ key: "target", label: t("hpc.legTarget"), values: tgtDb, color: "var(--ink)", dash: "5 4", width: 1.25 });
    }
    result.channels.forEach((ch, ci) => {
      const suffix = many ? ` (${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")})` : "";
      series.push({
        key: `corr-${ci}`,
        label: t("hpc.legCorr") + suffix,
        values: sub(ch.correctedDb),
        color: "var(--accent-text)",
        dash: ci > 0 ? "6 3" : undefined,
        width: 2,
      });
    });
  }

  const loadingAny = meas.status === "loading" || tgt.status === "loading";
  const loadFailed = meas.status === "error" || tgt.status === "error";

  return (
    <div className="flex flex-col gap-3 min-w-0" data-testid="hpc-panel">
      {/* Fejléc: vissza + modell */}
      <div className="flex items-center gap-2 min-w-0">
        <button type="button" className="aq-btn h-[28px] text-[12px] shrink-0" onClick={onBack} data-testid="hpc-back">
          <ArrowLeft size={13} aria-hidden="true" />
          <span>{t("hpc.back")}</span>
        </button>
        <div className="min-w-0 flex-1">
          <div className="text-[13px] font-semibold text-ink truncate" title={item.name}>
            {item.name}
          </div>
          <div className="text-[11px] text-ink-subtle truncate" data-testid="hpc-rig">
            {t("hpc.rig", {
              rig: rigKnown ? RIG_LABEL[rigInfo.rig as Exclude<MeasurementRig, "unknown">] : t("hpc.unknown"),
              form: t(FORM_KEY[rigInfo.form]),
            })}
          </div>
        </div>
      </div>

      {/* Adatforrás és állapot */}
      <div
        className="flex flex-col gap-0.5 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted"
        data-testid="hpc-sources"
      >
        <span data-testid="hpc-src-meas">
          {t("hpc.srcMeas", { source: item.source })}
          {meas.status === "ready" && <> · {originText(meas)}</>}
          {meas.status === "loading" && <> · {t("hpc.loading")}</>}
        </span>
        {target !== "" && (
          <span data-testid="hpc-src-target">
            {t("hpc.srcTarget", { name: targetLabel(target) })}
            {tgt.status === "ready" && <> · {originText(tgt)}</>}
            {tgt.status === "loading" && <> · {t("hpc.loading")}</>}
          </span>
        )}
        <span className="text-ink-subtle">{t("hpc.attribution")}</span>
      </div>

      {/* Letöltési hibák (igaz szöveggel, újrapróbálással) */}
      {meas.status === "error" && (
        <div role="alert" className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink" data-testid="hpc-error-meas">
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span className="flex-1">{errorText(meas.err, item.name)}</span>
          {meas.err.kind !== "no_raw" && (
            <button type="button" className="aq-btn h-[24px] text-[11px] shrink-0" onClick={() => setMeasReq((n) => n + 1)}>
              <RotateCcw size={11} aria-hidden="true" />
              <span>{t("hpc.retry")}</span>
            </button>
          )}
        </div>
      )}
      {tgt.status === "error" && (
        <div role="alert" className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink" data-testid="hpc-error-target">
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span className="flex-1">{errorText(tgt.err, targetLabel(target))}</span>
          <button type="button" className="aq-btn h-[24px] text-[11px] shrink-0" onClick={() => setTgtReq((n) => n + 1)}>
            <RotateCcw size={11} aria-hidden="true" />
            <span>{t("hpc.retry")}</span>
          </button>
        </div>
      )}

      <div className="flex flex-wrap gap-3 items-start">
        {/* Grafikon és eredmény */}
        <div className="flex-1 min-w-[300px] flex flex-col gap-2">
          <div className="flex items-center justify-between gap-2">
            <div className="aq-seg" role="group" aria-label={t("hpc.chartAria")}>
              <button
                type="button"
                aria-pressed={view === "curves"}
                data-active={view === "curves" ? "true" : "false"}
                onClick={() => setView("curves")}
                data-testid="hpc-view-curves"
              >
                {t("hpc.viewCurves")}
              </button>
              <button
                type="button"
                aria-pressed={view === "deviation"}
                data-active={view === "deviation" ? "true" : "false"}
                onClick={() => setView("deviation")}
                data-testid="hpc-view-deviation"
              >
                {t("hpc.viewDeviation")}
              </button>
            </div>
            {(fit.busy || loadingAny) && (
              <span className="inline-flex items-center gap-1 text-[11px] text-ink-muted" role="status" data-testid="hpc-busy">
                <Loader2 size={12} className="animate-spin" aria-hidden="true" />
                {loadingAny ? t("hpc.loading") : t("hpc.computing")}
              </span>
            )}
          </div>

          {result ? (
            <HpFitChart
              grid={result.grid}
              series={series}
              symmetric={view === "deviation"}
              ariaLabel={view === "deviation" ? t("hpc.chartAriaDev") : t("hpc.chartAria")}
            />
          ) : loadFailed ? null : ( // letöltési hibánál a fenti hibaüzenet mondja az állapotot
            <div className="h-[180px] rounded-sm border border-border bg-surface-0 flex items-center justify-center px-4 text-center text-[12px] text-ink-muted">
              {target === ""
                ? t("hpc.targetPick")
                : fit.error
                  ? t("hpc.computeFail", { err: fit.error })
                  : loadingAny
                    ? t("hpc.loading")
                    : t("hpc.computing")}
            </div>
          )}

          {result && (
            <div
              className="flex flex-col gap-0.5 text-[11px] text-ink-muted font-mono tabular-nums"
              data-testid="hpc-result"
              data-compute-count={fit.count}
              data-via={fit.via ?? undefined}
              data-bands={bandCount}
            >
              {result.channels.map((ch, i) => (
                <span key={i}>
                  {result.channels.length > 1 ? `${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")}: ` : ""}
                  {t("hpc.stats", { rms: ch.residualRmsDb.toFixed(2), peak: ch.residualPeakDb.toFixed(2) })}
                </span>
              ))}
              <span data-testid="hpc-bands">{t("hpc.bandsPre", { n: bandCount, pre: fmtDb(preampDb) })}</span>
            </div>
          )}

          {result && result.warnings.length > 0 && (
            <ul className="m-0 p-0 list-none flex flex-col gap-1" data-testid="hpc-warnings">
              {result.warnings.map((w, i) => (
                <li key={`${w.code}-${w.channel ?? ""}-${i}`} className="flex items-start gap-1.5 text-[11px] text-ink-muted" data-code={w.code}>
                  <Info size={12} className="text-warn-text shrink-0 mt-0.5" aria-hidden="true" />
                  <span>{warningText(w)}</span>
                </li>
              ))}
            </ul>
          )}
        </div>

        {/* Vezérlők */}
        <div className="w-[260px] max-w-full shrink-0 flex flex-col gap-2.5 rounded-sm border border-border bg-surface-2 px-2.5 py-2">
          <label className="flex flex-col gap-1 text-[12px]">
            <span className="text-ink-muted">{t("hpc.target")}</span>
            <select
              className="aq-select w-full"
              value={target}
              onChange={(e) => {
                setFeedback(null);
                setTarget(e.target.value as TargetChoice | "");
              }}
              data-testid="hpc-target-select"
            >
              {!rigKnown && <option value="">{t("hpc.targetPick")}</option>}
              {targets.map((c, i) => (
                <option key={c} value={c}>
                  {i === 0 && rigKnown ? t("hpc.targetRecommended", { name: targetLabel(c) }) : targetLabel(c)}
                </option>
              ))}
            </select>
            {!rigKnown && <span className="text-[11px] text-ink-subtle">{t("hpc.targetUnknownRig")}</span>}
          </label>

          {hasR && (
            <div className="flex flex-col gap-1 text-[12px]">
              <span className="text-ink-muted">{t("hpc.chMode")}</span>
              <div className="aq-seg" role="group" aria-label={t("hpc.chMode")}>
                <button type="button" aria-pressed={channelMode === "average"} data-active={channelMode === "average" ? "true" : "false"} onClick={() => setChannelMode("average")}>
                  {t("hpc.chAvg")}
                </button>
                <button type="button" aria-pressed={channelMode === "separate"} data-active={channelMode === "separate" ? "true" : "false"} onClick={() => setChannelMode("separate")}>
                  {t("hpc.chSep")}
                </button>
              </div>
            </div>
          )}

          <ParamSlider label={t("hpc.tilt")} value={tilt} min={-1.5} max={1.5} step={0.1} unit="dB/oct" sign onChange={setTilt} testId="hpc-tilt" />
          <ParamSlider label={t("hpc.bass", { hz: BASS_SHELF_HZ })} value={bass} min={-6} max={12} step={0.5} unit="dB" sign onChange={setBass} testId="hpc-bass" />
          <ParamSlider label={t("hpc.treble", { khz: TREBLE_SHELF_HZ / 1000 })} value={treble} min={-6} max={6} step={0.5} unit="dB" sign onChange={setTreble} testId="hpc-treble" />
          <button type="button" className="aq-btn h-[28px] text-[12px] w-full" onClick={resetTuning} disabled={!tuned} data-testid="hpc-reset">
            <RotateCcw size={12} aria-hidden="true" />
            <span>{t("hpc.reset")}</span>
          </button>

          <p className="m-0 text-[11px] leading-snug text-ink-subtle" data-testid="hpc-rate">
            {rateKnown ? t("hpc.rateKnown", { rate: (sampleRate / 1000).toFixed(sampleRate % 1000 === 0 ? 0 : 1) }) : t("hpc.rateDefault")}
          </p>

          {!connected && <p className="m-0 text-[11px] leading-snug text-warn-text">{t("hpc.needEngine")}</p>}
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[30px] text-[12px] w-full"
            disabled={!result || fit.busy || applying || !connected}
            onClick={() => void handleApply()}
            data-testid="hpc-apply"
          >
            <Save size={13} aria-hidden="true" />
            <span className="truncate">{t("hpc.apply")}</span>
          </button>
        </div>
      </div>

      {feedback && (
        <div
          role={feedback.ok ? "status" : "alert"}
          className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
            feedback.ok ? "border-ok/60 bg-ok/15 text-ink" : "border-danger/60 bg-danger/15 text-ink"
          }`}
          data-testid="hpc-feedback"
        >
          {feedback.ok ? (
            <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" />
          ) : (
            <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          )}
          <span>{feedback.text}</span>
        </div>
      )}
    </div>
  );
}
