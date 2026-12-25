import { useId, useState, type ReactNode } from "react";
import { ChevronDown, ChevronRight } from "lucide-react";
import { SeriesSwatch } from "@/components/chart/ChartLegend";
import { EXCESS_COMMON_CAP } from "@/dsp/excessCommon";
import { FDW_CYCLES, PHASE_WINDOWS_MS, ROOM_PHASE_CAP } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { engineEqActive } from "@/store/roomAppliedPersist";
import { useToolsStore } from "@/store/toolsStore";
import {
  CommonBandHiSelect,
  commonBandHiSummary,
  commonHelpLines,
  CommonSummary,
  SpreadRequest,
} from "@/views/measure/CommonPhaseInspector";
import { BassJointPanel, useBassJointAvailable } from "@/views/measure/BassJointPanel";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { LrPolarityCard, useHasLrPolarity } from "@/views/measure/LrPolarityCard";
import { PHASE_SMOOTH_CAP } from "@/dsp/phaseSmooth";
import {
  PhaseSmoothPanel,
  phaseSmoothHelpLines,
  phaseSmoothSummary,
  usePhaseSmoothShown,
} from "@/views/measure/PhaseSmoothPanel";
import { useMeasureStore } from "@/views/measure/measureStore";
import { PointList } from "@/views/measure/PointList";
import { hasVerifyData, VerifyPanel } from "@/views/measure/VerifyPanel";
import { useMeasureModel, useT, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

/** Összecsukható inspektor-rész: a fejléc a jelenlegi értéket is mutatja (terv 3.4). */
function Section({
  id,
  title,
  summary,
  open,
  onToggle,
  children,
}: {
  id: string;
  title: string;
  summary?: string;
  open: boolean;
  onToggle?: () => void;
  children: ReactNode;
}) {
  const bodyId = useId();
  return (
    <section className="flex flex-col border-t border-border pt-2 first:border-t-0 first:pt-0" data-testid={`meas-sec-${id}`}>
      <h2 className="m-0 text-[12px]">
        {onToggle ? (
          <button
            type="button"
            className="aq-btn aq-btn-ghost justify-start w-full h-[28px] px-1 text-[12px] font-semibold text-ink"
            aria-expanded={open}
            aria-controls={bodyId}
            onClick={onToggle}
            data-testid={`meas-sec-${id}-toggle`}
          >
            {open ? <ChevronDown size={13} aria-hidden="true" /> : <ChevronRight size={13} aria-hidden="true" />}
            <span className="shrink-0">{title}</span>
            {summary && <span className="ms-auto ps-2 font-normal text-[11px] text-ink-muted truncate" title={summary}>{summary}</span>}
          </button>
        ) : (
          <span className="flex items-center h-[28px] px-1 font-semibold text-ink">
            <span className="shrink-0">{title}</span>
            {summary && <span className="ms-auto ps-2 font-normal text-[11px] text-ink-muted truncate" title={summary}>{summary}</span>}
          </span>
        )}
      </h2>
      {open && (
        <div id={bodyId} className="pt-1 pb-1 px-1 flex flex-col gap-2">
          {children}
        </div>
      )}
    </section>
  );
}

/** A nézet görbéi: a mért mindig; a Fázis és a Csoportkésleltetés nézetben a minimál- és a többletfázis választható. */
function Curves({ model, t }: { model: MeasureModel; t: T }) {
  const m = useMeasureStore();
  const colorIndex = Math.max(0, model.points.findIndex((p) => p.id === model.selectedId));
  const phaseView = model.view === "phase" || model.view === "group_delay" ? model.view : null;
  const minKey = phaseView === "phase" ? "phaseMin" : "gdMin";
  const exKey = phaseView === "phase" ? "phaseExcess" : "gdExcess";
  return (
    <div className="flex flex-col gap-1.5 text-[12px]" data-testid="meas-curves">
      <div className="flex items-center gap-2">
        <input type="checkbox" checked disabled aria-label={t("room.an.curve.measured")} />
        <SeriesSwatch colorIndex={colorIndex} kind="measured" />
        <span className="text-ink">{t(model.view === "response" ? "meas.curvesResponse" : "room.an.curve.measured")}</span>
        <span className="ms-auto text-[11px] text-ink-muted">{t("meas.always")}</span>
      </div>
      {phaseView &&
        (
          [
            { key: minKey, curve: "min", kind: "minimum", pattern: "meas.dashed" },
            { key: exKey, curve: "excess", kind: "excess", pattern: "meas.dotted" },
          ] as const
        ).map((c) => (
          <label key={c.curve} className="flex items-center gap-2 cursor-pointer">
            <input
              type="checkbox"
              checked={m[c.key]}
              onChange={(e) => m.setPref(c.key, e.target.checked)}
              data-testid={`room-an-curve-${c.curve}`}
            />
            <SeriesSwatch colorIndex={colorIndex} kind={c.kind} />
            <span className="text-ink">{t(`room.an.curve.${c.curve}`)}</span>
            <span className="ms-auto text-[11px] text-ink-muted">{t(c.pattern)}</span>
          </label>
        ))}
      {model.view === "response" && <p className="m-0 text-[11px] text-ink-muted">{t("meas.curvesResponseHint")}</p>}
    </div>
  );
}

/** A ritkán állított nézetbeállítások; `null`, ha a nézetnek nincs ilyenje. */
function viewSettings(
  model: MeasureModel,
  t: T,
  common: { bandHi: number; lang: string }
): { summary: string; body: ReactNode } | null {
  const { view, params } = model;
  // B2c: a Közös fázis vizsgált sávjának felső határa (terv 6.)
  if (view === "excess_common")
    return { summary: commonBandHiSummary(common.bandHi, t, common.lang), body: <CommonBandHiSelect t={t} /> };
  if (view === "phase" || view === "group_delay")
    return {
      summary: params.windowMs === 0 ? t("room.an.window.full") : t("meas.windowMs", { ms: params.windowMs }),
      body: <WindowSelect t={t} />,
    };
  if (view === "fdw") return { summary: t("meas.cycles", { n: params.cycles }), body: <CyclesSelect t={t} /> };
  return null;
}

function WindowSelect({ t }: { t: T }) {
  const windowMs = useMeasureStore((s) => s.windowMs);
  const setPref = useMeasureStore((s) => s.setPref);
  return (
    <label className="flex flex-col gap-1 text-[12px]">
      <span className="text-ink-muted">{t("room.an.window")}</span>
      <select
        className="aq-select w-full"
        value={windowMs}
        onChange={(e) => setPref("windowMs", Number(e.target.value))}
        data-testid="room-an-window"
      >
        {PHASE_WINDOWS_MS.map((ms) => (
          <option key={ms} value={ms}>
            {ms === 0 ? t("room.an.window.full") : t("room.an.window.ms", { ms })}
          </option>
        ))}
      </select>
      <span className="text-[11px] text-ink-muted">{t("meas.windowHint")}</span>
    </label>
  );
}

function CyclesSelect({ t }: { t: T }) {
  const cycles = useMeasureStore((s) => s.cycles);
  const setPref = useMeasureStore((s) => s.setPref);
  return (
    <label className="flex flex-col gap-1 text-[12px]">
      <span className="text-ink-muted">{t("room.an.cycles")}</span>
      <select
        className="aq-select w-full"
        value={cycles}
        onChange={(e) => setPref("cycles", Number(e.target.value))}
        data-testid="room-an-cycles"
      >
        {FDW_CYCLES.map((n) => (
          <option key={n} value={n}>
            {n}
          </option>
        ))}
      </select>
    </label>
  );
}

/** S10-M3: a „Fázissimítás” rész; a fejléc a jelenlegi állapotot mutatja. */
function PhaseSmoothSection({ model, t }: { model: MeasureModel; t: T }) {
  const cfg = usePhaseSmoothShown();
  return (
    <Section id="phase-smooth" title={t("phase.smooth.title")} summary={phaseSmoothSummary(cfg, t)} open>
      <PhaseSmoothPanel model={model} t={t} />
    </Section>
  );
}

/** Súgó: hogyan olvasd a nézetet (a szabványos nevek csak itt szerepelnek). */
function MeasureHelp({ model, t }: { model: MeasureModel; t: T }) {
  const hasPhaseCap = model.caps.includes(ROOM_PHASE_CAP);
  const lines: string[] = [t(`meas.help.${model.view}`)];
  if (model.view === "excess_common") {
    const ps = model.caps.includes(PHASE_SMOOTH_CAP);
    lines.push(...commonHelpLines(t, ps));
    if (ps) lines.push(...phaseSmoothHelpLines(t));
  }
  // B2c (terv 2.3): régi motornál a Fázis nézet súgója kimondja, hogy a közös fázis itt nincs
  if (model.view === "phase" && !model.caps.includes(EXCESS_COMMON_CAP)) lines.push(t("phase.common.help.noCap"));
  if (model.view === "phase" || model.view === "group_delay") lines.push(t("room.an.phaseNote"));
  if (model.view === "group_delay") lines.push(t("room.an.gdNote"));
  if (model.view === "acoustics" || model.view === "etc" || model.view === "step" || model.view === "csd")
    lines.push(t("room.an.hint"));
  if (hasPhaseCap && model.view === "fdw") lines.push(t("room.an.hintPhase"));
  lines.push(t("meas.help.cursor"));
  return (
    <div className="flex flex-col gap-1.5 text-[11px] text-ink-muted" data-testid="meas-help">
      {lines.map((l, i) => (
        <p key={i} className="m-0">
          {l}
        </p>
      ))}
    </div>
  );
}

/**
 * F3 inspektor (terv 3.4): Mérések (pontlista, csatorna), Görbék, Nézet beállításai (összecsukva, a fejléc mutatja
 * az értéket), Szobakorrekció (összecsukva, de a Frekvenciamenet nézetben magától nyitva), Ellenőrzés (U3d, csak
 * ellenőrző pont mellett) és Súgó.
 */
export function MeasureInspector() {
  const t = useT();
  const model = useMeasureModel();
  const m = useMeasureStore();
  const applied = useToolsStore((s) => s.room.applied);
  // Újratöltés vagy másik eszköz után a felület nem tudja, melyik korrekció él, de azt igen, hogy a motorban él EQ
  const engineEq = useDspStore(engineEqActive);
  const hasResult = useToolsStore((s) => s.room.result !== null);
  const hasVerify = useToolsStore((s) => hasVerifyData(s.room.result));
  const verifyRound = useToolsStore((s) => s.room.result?.verify_round);
  // Alapból nyitva (az ellenőrzés eredménye miatt nyitják meg az inspektort); a munkamenetben összecsukható
  const [verifyOpen, setVerifyOpen] = useState(true);
  const lang = useAppStore((s) => s.lang);
  const settings = viewSettings(model, t, { bandHi: m.commonBandHi, lang });
  const bassJoint = useBassJointAvailable();
  const lrPolarity = useHasLrPolarity();
  const eqOpen = m.eqOpen ?? model.view === "response";
  // Az elemezhető pontok száma: a motor pontlistájának `has_ir` jelzése (pontos adat, nem becslés). A csatornánkénti
  // IR-szám a motor pontlistájából nem derül ki, ezért nem írjuk ki (F4: vegyes csatornás sorozatnál a régi „K IR” csak becslés volt).
  const analysable = model.points.filter((p) => p.has_ir).length;

  return (
    <div className="flex flex-col gap-2" data-testid="meas-inspector">
      <Section
        id="points"
        title={t("meas.pointsTitle")}
        summary={model.points.length > 0 ? t("meas.pointsSummary", { n: model.points.length, k: analysable }) : undefined}
        open
      >
        <PointList model={model} t={t} />
        {model.view === "excess_common" && model.caps.includes(EXCESS_COMMON_CAP) && <SpreadRequest model={model} t={t} />}
      </Section>

      {/* S5-2: bal–jobb ellenőrzés (csak ha a motor küldi a mezőket; régebbi motornál a színpad „Részletek” sora marad) */}
      {lrPolarity && (
        <Section id="lrpol" title={t("lrpol.title")} open>
          <LrPolarityCard t={t} />
        </Section>
      )}

      {/* B2c: a Közös fázis összegzése (terv B2c) */}
      {model.view === "excess_common" && model.caps.includes(EXCESS_COMMON_CAP) && (
        <Section id="common" title={t("phase.common.insp.title")} open>
          <CommonSummary model={model} t={t} />
        </Section>
      )}

      {/* S10-M3: kézi fázissimítás (csak ha a motor ismeri a blokkot) */}
      {model.view === "excess_common" &&
        model.caps.includes(EXCESS_COMMON_CAP) &&
        model.caps.includes(PHASE_SMOOTH_CAP) && <PhaseSmoothSection model={model} t={t} />}

      {/* B2b: a Közös fázis görbéje nem pontonkénti „mért” görbe; a grafikon jelmagyarázata mutatja, a fenti rész összegzi.
          A „Zaj vagy zengés” és a Spektrogram nézetben nincs görbe */}
      {model.view !== "excess_common" && model.view !== "noise" && model.view !== "spectrogram" && (
        <Section id="curves" title={t("meas.curvesTitle")} open>
          <Curves model={model} t={t} />
        </Section>
      )}

      {settings && (
        <Section
          id="settings"
          title={t("meas.settingsTitle")}
          summary={settings.summary}
          open={m.settingsOpen}
          onToggle={() => m.setSettingsOpen(!m.settingsOpen)}
        >
          {settings.body}
        </Section>
      )}

      <Section
        id="eq"
        title={t("meas.eqTitle")}
        summary={
          !hasResult ? undefined : applied ? t("meas.eqApplied") : engineEq ? t("meas.eqEngineActive") : t("meas.eqNotApplied")
        }
        open={eqOpen}
        onToggle={() => m.setEqOpen(!eqOpen)}
      >
        <CorrectionPanel t={t} />
      </Section>

      {/* L3: „Basszus-összhang” (csak `state.caps` „bass_joint” mellett; a feltételeket a panel írja ki) */}
      {bassJoint && (
        <Section
          id="bassjoint"
          title={t("bj.title")}
          open={m.bassJointOpen}
          onToggle={() => m.setBassJointOpen(!m.bassJointOpen)}
        >
          <BassJointPanel t={t} />
        </Section>
      )}

      {/* U3d: „Ellenőrzés” (a Szobakorrekció alatt; ellenőrző pont nélkül rejtve) */}
      {hasVerify && (
        <Section
          id="verify"
          title={t("verify.sectionTitle")}
          summary={typeof verifyRound === "number" ? t("verify.roundOnly", { round: verifyRound }) : undefined}
          open={verifyOpen}
          onToggle={() => setVerifyOpen(!verifyOpen)}
        >
          <VerifyPanel t={t} />
        </Section>
      )}

      <Section id="help" title={t("meas.helpTitle")} open={m.helpOpen} onToggle={() => m.setHelpOpen(!m.helpOpen)}>
        <MeasureHelp model={model} t={t} />
      </Section>
    </div>
  );
}
