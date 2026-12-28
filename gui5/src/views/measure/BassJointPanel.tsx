import { useMemo } from "react";
import { CheckCircle2, RotateCcw } from "lucide-react";
import { MeasureChart } from "@/components/chart/MeasureChart";
import { ReasonButton } from "@/components/ReasonButton";
import type { ChartSeries } from "@/components/chart/chartModel";
import {
  BASS_JOINT_F_HI,
  BASS_JOINT_F_LO,
  EQ_MAX_BANDS,
  alignedTarget,
  bassJointErrorKey,
  bassJointGate,
  bassJointYRange,
  chosenModel,
  compareSumCheck,
  hasBassJointCap,
  hasMeasureSumCap,
  appliedState,
  looVerdict,
  planBassJointApply,
  planIsEmpty,
} from "@/dsp/bassJoint";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { currentEqState, useBassJointStore } from "@/store/bassJointStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { T } from "@/views/measure/useMeasureModel";
import type { AnalysisBassJointResult, BassJointMode, BassJointModel } from "@/ws/protocol";

const MODES: ReadonlyArray<{ id: BassJointMode; key: string }> = [
  { id: "auto", key: "bj.mode.auto" },
  { id: "min_phase", key: "bj.mode.min" },
  { id: "linear_phase", key: "bj.mode.lin" },
];
const BOOSTS = [0, 3, 6, 9] as const;
/** A motor 1–30 sávot fogad csatornánként; a lista a gyakori értékeket adja. */
const BAND_COUNTS = [4, 6, 8, 10, 15, 20, 30] as const;

const fmt = (v: number, d = 1) => (Number.isFinite(v) ? v.toFixed(d) : "–");

/** Ha a panel látszik: a motor tudja-e (`state.caps` „bass_joint”). A felület ennél többet nem feltételez. */
export function useBassJointAvailable(): boolean {
  return useDspStore((s) => hasBassJointCap(s.caps));
}

function ResultChart({ r, m, t }: { r: AnalysisBassJointResult; m: BassJointModel; t: T }) {
  const series = useMemo<ChartSeries[]>(() => {
    const out: ChartSeries[] = [];
    m.points.forEach((p, i) => {
      out.push({
        id: `p${p.point_id}-before`,
        label: t("bj.curve.before", { n: p.point_id }),
        colorIndex: i,
        kind: "measured",
        alpha: 0.45,
        x: r.freq,
        y: p.before_db,
      });
      out.push({
        id: `p${p.point_id}-after`,
        label: t("bj.curve.after", { n: p.point_id }),
        colorIndex: i,
        kind: "corrected",
        x: r.freq,
        y: p.after_db,
      });
    });
    out.push({
      id: "target",
      label: t("bj.curve.target"),
      colorIndex: 5,
      kind: "target",
      x: r.freq,
      y: alignedTarget(r, m),
    });
    return out;
  }, [r, m, t]);
  const range = bassJointYRange(r);
  return (
    <MeasureChart
      testId="bj-chart"
      label={t("bj.chartLabel")}
      xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [Math.max(10, r.f_lo * 0.8), r.f_hi * 1.25] }}
      yAxis={{ title: t("chart.axis.level"), unit: "dB", range, decimals: 1 }}
      series={series}
      exportName="aq_basszus_osszhang"
      imageTitle={t("bj.title")}
      heightClass="h-[220px]"
    />
  );
}

/**
 * Basszus-összhang (L3): a két hangfal basszusszűrői egy hallgatóhelyre, a megtartott IR-ű „both” mérésekből.
 * Kérés → eredmény (előtte / utána görbe, mindkét modell RMS-e, kihagyásos ellenőrzés) → „Alkalmaz” gombnyomásra a
 * meglévő külön bal / jobb EQ-ba, pontos „Vissza”-val. Magától semmit nem állít be.
 */
export function BassJointPanel({ t }: { t: T }) {
  const bj = useBassJointStore();
  const resultChannel = useToolsStore((s) => s.room.result?.channel ?? null);
  const phoneSeries = useToolsStore((s) => s.room.result !== null && seriesUsesPhoneMic(s.room.result));
  const pointsWithIr = useToolsStore((s) => s.room.points.filter((p) => p.has_ir).length);
  const editZone = useDspStore((s) => s.editZone);
  const sumCap = useDspStore((s) => hasMeasureSumCap(s.caps));
  // A terv és az „él-e még” felirat a motor tükréből (bands, eqMode, modulok) számol
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const preamp = useDspStore((s) => s.preamp);
  const eqMode = useDspStore((s) => s.eqMode);
  const eqLowBands = useDspStore((s) => s.eqLowBands);
  const eqOn = useDspStore((s) => s.modules.eq);
  const convOn = useDspStore((s) => s.modules.convolver);
  const gate = bassJointGate(resultChannel, pointsWithIr, phoneSeries);
  const r = bj.result;
  const m = r ? chosenModel(r) : null;
  const cur = useMemo(
    () => currentEqState(),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [bands, bandsR, eqSplit, preamp, eqMode, eqLowBands, eqOn, convOn]
  );
  const plan = r ? planBassJointApply(r, cur) : null;
  const applied = bj.undo ? appliedState(bj.undo.applied, cur) : null;
  const empty = !!(r && plan && planIsEmpty(plan, r));
  const running = bj.status === "running";
  const s = bj.settings;

  return (
    <div className="flex flex-col gap-2 text-[12px]" data-testid="bj-panel">
      <p className="m-0 text-[11px] text-ink-muted">{t("bj.intro")}</p>

      {!gate.ok && (
        <p className="m-0 text-ink-muted" role="status" data-testid="bj-gate">
          {t(`bj.gate.${gate.reason}`, { n: gate.points })}
        </p>
      )}

      {gate.ok && (
        <>
          <div className="grid grid-cols-2 gap-1.5">
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("bj.fLo")}</span>
              <select
                className="aq-select w-full"
                value={s.fLo}
                disabled={running}
                onChange={(e) => bj.setSettings({ fLo: Number(e.target.value) })}
                data-testid="bj-flo"
              >
                {BASS_JOINT_F_LO.map((f) => (
                  <option key={f} value={f}>
                    {f} Hz
                  </option>
                ))}
              </select>
            </label>
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("bj.fHi")}</span>
              <select
                className="aq-select w-full"
                value={s.fHi}
                disabled={running}
                onChange={(e) => bj.setSettings({ fHi: Number(e.target.value) })}
                data-testid="bj-fhi"
              >
                {BASS_JOINT_F_HI.map((f) => (
                  <option key={f} value={f}>
                    {f} Hz
                  </option>
                ))}
              </select>
            </label>
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("bj.maxBands")}</span>
              <select
                className="aq-select w-full"
                value={s.maxBands}
                disabled={running}
                onChange={(e) => bj.setSettings({ maxBands: Number(e.target.value) })}
                data-testid="bj-maxbands"
              >
                {BAND_COUNTS.map((n) => (
                  <option key={n} value={n}>
                    {n}
                  </option>
                ))}
              </select>
            </label>
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("bj.maxBoost")}</span>
              <select
                className="aq-select w-full"
                value={s.maxBoostDb}
                disabled={running}
                onChange={(e) => bj.setSettings({ maxBoostDb: Number(e.target.value) })}
                data-testid="bj-maxboost"
              >
                {BOOSTS.map((b) => (
                  <option key={b} value={b}>
                    {b} dB
                  </option>
                ))}
              </select>
            </label>
          </div>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("bj.modeLabel")}</span>
            <select
              className="aq-select w-full"
              value={s.mode}
              disabled={running}
              onChange={(e) => bj.setSettings({ mode: e.target.value as BassJointMode })}
              data-testid="bj-mode"
            >
              {MODES.map((md) => (
                <option key={md.id} value={md.id}>
                  {t(md.key)}
                </option>
              ))}
            </select>
            <span className="text-[11px] text-ink-muted">{t("bj.modeHint")}</span>
          </label>

          <button
            type="button"
            className="aq-btn h-[30px]"
            disabled={running}
            onClick={() => bj.request()}
            data-testid="bj-run"
          >
            {running ? t("bj.running") : r ? t("bj.rerun") : t("bj.run")}
          </button>
          {running && (
            <p className="m-0 text-ink-muted" role="status" data-testid="bj-running">
              {t("bj.runningHint")}
            </p>
          )}
          {bj.status === "error" && bj.error && (
            <p className="m-0 text-ink" role="alert" data-testid="bj-error">
              {t(bassJointErrorKey(bj.error), { point: bj.errorPointId ?? "–" })}
            </p>
          )}
        </>
      )}

      {r && m && <BassJointResultView r={r} m={m} t={t} />}

      {r && plan && (
        <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="bj-apply-box">
          {empty ? (
            <p className="m-0 text-ink" role="status" data-testid="bj-nothing">
              {t("bj.plan.nothing")}
            </p>
          ) : (
          <ul className="m-0 ps-4 flex flex-col gap-0.5 text-[11px] text-ink-muted" data-testid="bj-plan">
            <li>{t("bj.plan.bands", { l: plan.bandsL.length - plan.keptL, r: plan.bandsR.length - plan.keptR, hi: r.f_hi })}</li>
            {(plan.keptL > 0 || plan.keptR > 0) && <li>{t("bj.plan.kept", { l: plan.keptL, r: plan.keptR, hi: r.f_hi })}</li>}
            {(plan.replacedL > 0 || plan.replacedR > 0) && (
              <li>{t("bj.plan.replaced", { l: plan.replacedL, r: plan.replacedR, hi: r.f_hi })}</li>
            )}
            <li>{t("bj.plan.preamp", { db: fmt(plan.preamp) })}</li>
            {plan.turnsEqOn && <li>{t("bj.plan.eqOn")}</li>}
            {plan.turnsConvOff && <li>{t("bj.plan.convOff")}</li>}
          </ul>
          )}
          {!empty && plan.modeChanges && (
            <p className="m-0 rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink" role="note" data-testid="bj-mode-warn">
              {t(r.chosen === "linear_phase" ? "bj.plan.modeToFft" : "bj.plan.modeToIir", { hi: r.f_hi })}
            </p>
          )}
          {/* Módváltásnál a fenti szöveg a mély sávokat is kimondja */}
          {!empty && plan.lowBandsChange && !plan.modeChanges && (
            <p
              className="m-0 rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink"
              role="note"
              data-testid="bj-low-bands-warn"
            >
              {t("bj.plan.lowBandsLinear")}
            </p>
          )}
          {plan.overLimit && (
            <p className="m-0 text-ink" role="alert" data-testid="bj-over">
              {t("bj.plan.overLimit", { max: EQ_MAX_BANDS })}
            </p>
          )}
          {editZone !== 0 && (
            <p className="m-0 text-ink" role="alert" data-testid="bj-zone">
              {t("bj.plan.zone")}
            </p>
          )}
          <div className="grid grid-cols-2 gap-1.5">
            <button
              type="button"
              className="aq-btn h-[30px]"
              disabled={empty || plan.overLimit || editZone !== 0 || running || phoneSeries}
              onClick={() => bj.apply()}
              data-testid="bj-apply"
            >
              <CheckCircle2 size={14} aria-hidden="true" />
              {t("bj.apply")}
            </button>
            <ReasonButton
              className="aq-btn h-[30px]"
              reason={editZone !== 0 ? t("bj.plan.zone") : !bj.undo ? t("why.nothingToUndo") : null}
              onClick={() => bj.revert()}
              data-testid="bj-undo"
            >
              <RotateCcw size={14} aria-hidden="true" />
              {t("bj.undo")}
            </ReasonButton>
          </div>
        </div>
      )}

      {bj.undo && (
        <p
          className={
            applied === "active"
              ? "m-0 rounded-sm border border-ok/60 bg-ok/15 p-2 text-ink"
              : "m-0 rounded-sm border border-border p-2 text-ink-muted"
          }
          role="status"
          data-testid="bj-applied"
          data-state={applied}
        >
          {t(applied === "active" ? "bj.appliedActive" : applied === "none" ? "bj.appliedNone" : "bj.appliedChanged")}
        </p>
      )}

      {r && m && applied === "active" && sumCap && <SumCheckView r={r} m={m} t={t} />}
    </div>
  );
}

/**
 * L4: ellenőrzés méréssel. Az alkalmazott szűrőkkel a két hangfal együtt szól (összeg-mérés, ellenőrző pontként); a
 * felület a mért görbét a hallgatóhely előrejelzésével veti össze, szintre igazítva. Csak mért számokat ír ki.
 */
function SumCheckView({ r, m, t }: { r: AnalysisBassJointResult; m: BassJointModel; t: T }) {
  const sum = useBassJointStore((s) => s.sum);
  const startSumCheck = useBassJointStore((s) => s.startSumCheck);
  const busy = useToolsStore((s) => s.room.sweepRunning || s.room.levelCheckRunning);
  const mine = sum.status !== "idle" && sum.forReq === (r.req ?? null);
  const running = mine && sum.status === "running";
  const cmp = useMemo(
    () => (mine && sum.status === "ok" ? compareSumCheck(r, m, sum.freqs, sum.measuredDb) : null),
    [mine, sum, r, m]
  );
  const point = r.point_ids[0] ?? 1;
  return (
    <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="bj-sum">
      <p className="m-0 text-ink">{t("bj.sum.title")}</p>
      <p className="m-0 text-[11px] text-ink-muted">{t("bj.sum.hint", { point })}</p>
      <button
        type="button"
        className="aq-btn h-[30px]"
        disabled={running || busy}
        onClick={() => startSumCheck()}
        data-testid="bj-sum-run"
      >
        {running ? t("bj.sum.running") : t("bj.sum.run")}
      </button>
      {mine && sum.status === "error" && (
        <p className="m-0 text-ink" role="alert" data-testid="bj-sum-error">
          {t("bj.sum.err", { code: sum.error ?? "–" })}
        </p>
      )}
      {mine && sum.status === "ok" && !cmp && (
        <p className="m-0 text-ink" role="status" data-testid="bj-sum-nodata">
          {t("bj.sum.noData")}
        </p>
      )}
      {cmp && (
        <div className="flex flex-col gap-1" data-testid="bj-sum-result">
          <p className="m-0 text-ink tabular-nums" data-testid="bj-sum-dev">
            {t("bj.sum.deviation", { db: fmt(cmp.deviationRmsDb), lo: cmp.fLo, hi: cmp.fHi })}
          </p>
          <p className="m-0 text-[11px] text-ink-muted tabular-nums" data-testid="bj-sum-residual">
            {t("bj.sum.residual", { meas: fmt(cmp.measuredResidualDb), pred: fmt(cmp.predictedResidualDb) })}
          </p>
          {cmp.spreadDb !== null && (
            <p className="m-0 text-[11px] text-ink-muted tabular-nums" data-testid="bj-sum-spread">
              {t("bj.sum.spread", { db: fmt(cmp.spreadDb) })}
            </p>
          )}
          {cmp.worse && (
            <p className="m-0 rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink" role="note" data-testid="bj-sum-worse">
              {t("bj.sum.worse", { diff: fmt(cmp.measuredResidualDb - cmp.predictedResidualDb) })}
            </p>
          )}
        </div>
      )}
    </div>
  );
}

function ModelRow({ name, m, chosen, t }: { name: string; m: BassJointModel | null; chosen: boolean; t: T }) {
  if (!m) return null;
  return (
    <tr data-testid={`bj-row-${name}`}>
      <td className="py-0.5 pe-2 text-ink">
        {t(name === "min_phase" ? "bj.mode.min" : "bj.mode.lin")}
        {chosen && <span className="ms-1 text-[11px] text-ink-muted">({t("bj.chosen")})</span>}
      </td>
      <td className="py-0.5 pe-2 text-end tabular-nums">{fmt(m.rms_before_db)}</td>
      <td className="py-0.5 pe-2 text-end tabular-nums">{fmt(m.rms_after_db)}</td>
      <td className="py-0.5 text-end tabular-nums">{fmt(m.preamp_db)}</td>
    </tr>
  );
}

function BassJointResultView({ r, m, t }: { r: AnalysisBassJointResult; m: BassJointModel; t: T }) {
  const loo = looVerdict(m.loo);
  const linear = r.chosen === "linear_phase" || r.linear_phase !== null;
  return (
    <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="bj-result">
      <p className="m-0 text-ink" data-testid="bj-chosen">
        {t("bj.chosenLine", {
          mode: t(r.chosen === "linear_phase" ? "bj.mode.lin" : "bj.mode.min"),
          n: r.point_ids.length,
        })}
      </p>
      <ResultChart r={r} m={m} t={t} />
      <table className="w-full text-[11px]" data-testid="bj-rms">
        <thead>
          <tr className="text-ink-muted">
            <th className="text-start font-normal pe-2">{t("bj.col.model")}</th>
            <th className="text-end font-normal pe-2">{t("bj.col.before")}</th>
            <th className="text-end font-normal pe-2">{t("bj.col.after")}</th>
            <th className="text-end font-normal">{t("bj.col.preamp")}</th>
          </tr>
        </thead>
        <tbody>
          <ModelRow name="min_phase" m={r.min_phase} chosen={r.chosen === "min_phase"} t={t} />
          <ModelRow name="linear_phase" m={r.linear_phase} chosen={r.chosen === "linear_phase"} t={t} />
        </tbody>
      </table>
      <p className="m-0 text-[11px] text-ink-muted">{t("bj.rmsHint")}</p>
      {loo === "fail" ? (
        <p className="m-0 rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink" role="note" data-testid="bj-loo-fail">
          {t("bj.looFail", { mean: fmt(m.loo.mean_change_db), worst: fmt(m.loo.worst_change_db) })}
        </p>
      ) : loo === "improves" ? (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="bj-loo-ok">
          {t("bj.looOk", { db: fmt(-m.loo.mean_change_db) })}
        </p>
      ) : (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="bj-loo-neutral">
          {t("bj.looNeutral", { mean: fmt(m.loo.mean_change_db) })}
        </p>
      )}
      {linear && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="bj-latency">
          {t("bj.latency", { ms: fmt(r.linear_latency_ms) })}
          {!r.fir_spm_modelled && <> {t("bj.firSpmNote")}</>}
        </p>
      )}
    </div>
  );
}
