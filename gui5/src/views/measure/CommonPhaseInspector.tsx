import { Plus } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { classifyExcessCommon, EXCESS_CONST, excessSummary, pointNumbers } from "@/dsp/excessCommon";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { useCommonPhaseState, useOpenMeasurement } from "@/views/measure/CommonPhaseView";
import { fmtHz, hzRange, numberList, withoutText } from "@/views/measure/excessCommonText";
import { COMMON_BAND_HI, useMeasureStore, type CommonBandHi } from "@/views/measure/measureStore";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

/**
 * B2c: a Közös fázis nézet inspektor-részei (terv 2.3, 5., 6., B2c):
 *  - „Közös fázis”: összegzés (a motor `correctable` listája; üresen „Nincs javítható sáv”), kihagyás-sor, pontok;
 *  - a „Mérési pontok” alá: szórás-kérés (0–2 pontnál ábrával és gombbal, 3-nál a szigorú-próba sor, 4–5-nél
 *    összecsukott emlékeztető);
 *  - „Nézet beállításai”: a vizsgált sáv felső határa (500 Hz / 1 / 2 / 5 kHz, az 500 Hz fölöttiek kísérletiek);
 *  - súgó: a három állapot és az okok (Ó1–Ó6) egy-egy mondatban.
 * A „kihagyáskor eltűnt” felirata „a N. pont nélkül nem áll meg” (sorszám a pontlistából), soha „hibás pont”.
 */

const MIN_POINTS = EXCESS_CONST.minPoints;

/** A „Közös fázis” rész: összegzés, egyenkénti kihagyás, a számoló pontok. */
export function CommonSummary({ model, t }: { model: MeasureModel; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const st = useCommonPhaseState(model);
  // A „csak kijelzés” mondat csak akkor igaz, ha a fázissimítás most nem dolgozik a hangúton
  const smoothing = useDspStore(
    (s) => s.phaseSmooth.enabled && s.phaseSmooth.sections.length > 0 && s.phaseSmooth.blocked === null
  );
  if (!st.shown) {
    return (
      <p className="m-0 text-[12px] text-ink-muted" data-testid="common-insp-empty">
        {st.ids.length < MIN_POINTS ? t("phase.common.insp.needPoints", { n: MIN_POINTS }) : t("phase.common.insp.wait")}
      </p>
    );
  }
  const res = st.shown.result;
  const sum = excessSummary(res, classifyExcessCommon(res, st.shown.entry.request));
  const nos = (ids: readonly number[]) => pointNumbers(ids, model.points);
  const ranges = sum.correctable.map(([lo, hi]) => hzRange(lo, hi, t, lang));
  const loo = sum.looOk
    ? t("phase.common.loo.ok")
    : ((sum.looFailIds && sum.looFailIds.length > 0 ? withoutText(nos(sum.looFailIds), t) : null) ??
      t("phase.common.loo.fail"));
  const usedNos = nos(sum.pointIds).filter((n): n is number => n !== null);
  return (
    <div
      className={`flex flex-col gap-1.5 text-[12px] ${st.stale ? "opacity-60" : ""}`.trim()}
      data-testid="common-insp"
      data-stale={st.stale ? "1" : "0"}
    >
      <p className="m-0 text-ink" data-testid="common-insp-summary">
        {sum.correctable.length > 0
          ? t("phase.common.insp.corr", { n: sum.correctable.length, list: ranges.join(", ") })
          : t("phase.common.insp.none")}
      </p>
      <p className="m-0 text-[11px] text-ink-muted" data-testid="common-insp-note">
        {t("phase.common.insp.note")}
        {!smoothing && ` ${t("phase.common.insp.noteOff")}`}
      </p>
      <p className="m-0 text-ink" data-testid="common-insp-loo">
        {t("phase.common.insp.loo", { text: loo })}
      </p>
      <p className="m-0 text-ink" data-testid="common-insp-points">
        {t("phase.common.insp.points", { list: numberList(usedNos, t) })}
      </p>
      {st.stale && <p className="m-0 text-[11px] text-ink-muted">{t("phase.common.insp.previous")}</p>}
    </div>
  );
}

/** Felülnézeti ábra: a hallgatási hely és körülötte 4 javasolt pont, 30–50 cm-re (utasítás, nem adat; terv 5.1). */
function SpreadFigure({ t }: { t: T }) {
  const pts: Array<[number, number]> = [
    [80, 52],
    [80, 14],
    [80, 90],
    [42, 52],
    [118, 52],
  ];
  return (
    <svg
      viewBox="0 0 160 120"
      className="w-full max-w-[220px] h-auto text-ink-muted"
      role="img"
      aria-label={t("phase.common.fig.label")}
      data-testid="common-spread-figure"
    >
      <circle cx="80" cy="52" r="30" fill="none" stroke="currentColor" strokeDasharray="3 3" opacity="0.6" />
      {pts.map(([x, y], i) => (
        <circle key={i} cx={x} cy={y} r={i === 0 ? 5 : 4} fill="var(--accent)" />
      ))}
      <text x="80" y="70" textAnchor="middle" fontSize="9" fill="currentColor">
        {t("phase.common.fig.seat")}
      </text>
      <line x1="80" y1="108" x2="118" y2="108" stroke="currentColor" />
      <line x1="80" y1="104" x2="80" y2="112" stroke="currentColor" />
      <line x1="118" y1="104" x2="118" y2="112" stroke="currentColor" />
      <text x="124" y="111" fontSize="9" fill="currentColor">
        {t("phase.common.fig.scale")}
      </text>
    </svg>
  );
}

/** A „Mérési pontok” alatti szórás-kérés a pontok száma szerint (terv 5.1). */
export function SpreadRequest({ model, t }: { model: MeasureModel; t: T }) {
  const st = useCommonPhaseState(model);
  const open = useOpenMeasurement();
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  const canMeasure = model.connected && !sweepRunning;
  const n = st.ids.length;

  if (st.irCount < MIN_POINTS) {
    const add = st.irCount > 0;
    return (
      <div className="flex flex-col gap-1.5 text-[12px]" data-testid="common-spread">
        <p className="m-0 text-ink font-medium">{t("phase.common.spread.title")}</p>
        <p className="m-0 text-ink-muted">{t("phase.common.spread.text")}</p>
        <SpreadFigure t={t} />
        {add && <p className="m-0 text-ink-muted">{t("phase.common.spread.have", { n: st.irCount })}</p>}
        <ReasonButton
          className="aq-btn"
          onClick={() => open(add)}
          reason={!canMeasure ? t("mcal.err.not_sent") : null}
          data-testid={add ? "common-spread-add" : "common-spread-new"}
        >
          <Plus size={12} aria-hidden="true" />
          {t(add ? "phase.common.btn.add" : "phase.common.btn.new")}
        </ReasonButton>
      </div>
    );
  }
  if (n === MIN_POINTS) {
    return (
      <div className="flex flex-col gap-1.5 text-[12px]" data-testid="common-spread">
        <p className="m-0 text-ink" data-testid="common-spread-strict">
          {t("phase.common.spread.strict")}
        </p>
        <p className="m-0 text-ink-muted">{t("phase.common.spread.more")}</p>
        <ReasonButton
          className="aq-btn"
          onClick={() => open(true)}
          reason={!canMeasure ? t("mcal.err.not_sent") : null}
          data-testid="common-spread-add"
        >
          <Plus size={12} aria-hidden="true" />
          {t("phase.common.btn.add")}
        </ReasonButton>
      </div>
    );
  }
  if (n > MIN_POINTS && n <= 5) {
    return (
      <details className="text-[12px]" data-testid="common-spread-reminder">
        <summary className="cursor-pointer text-ink-muted">{t("phase.common.spread.reminderTitle", { n })}</summary>
        <p className="m-0 mt-1 text-ink-muted">{t("phase.common.spread.reminder")}</p>
      </details>
    );
  }
  return null;
}

/** „Nézet beállításai” fejléc-összegzése: „Felső határ: 500 Hz”. */
export function commonBandHiSummary(hz: number, t: T, lang: string): string {
  return t("phase.common.bandHi.summary", { hz: fmtHz(hz, lang) });
}

/** A vizsgált sáv felső határa (terv 6.): az 500 Hz fölöttiek kísérletiek; az alsó határ nem állítható. */
export function CommonBandHiSelect({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const bandHi = useMeasureStore((s) => s.commonBandHi);
  const setPref = useMeasureStore((s) => s.setPref);
  return (
    <label className="flex flex-col gap-1 text-[12px]">
      <span className="text-ink-muted">{t("phase.common.bandHi.label")}</span>
      <select
        className="aq-select"
        value={bandHi}
        onChange={(e) => setPref("commonBandHi", Number(e.target.value) as CommonBandHi)}
        data-testid="common-band-hi"
      >
        {COMMON_BAND_HI.map((hz) => (
          <option key={hz} value={hz}>
            {t(hz === 500 ? "phase.common.bandHi.default" : "phase.common.bandHi.experimental", { hz: fmtHz(hz, lang) })}
          </option>
        ))}
      </select>
      <span className="text-[11px] text-ink-muted">{t("phase.common.bandHi.hint")}</span>
    </label>
  );
}

/** Súgó a Közös fázis nézethez: a három állapot, az okok (Ó1–Ó6), és hogy most csak kijelzés. */
export function commonHelpLines(t: T, phaseSmooth = false): string[] {
  return [
    t("phase.common.help.correctable"),
    t("phase.common.help.nothing"),
    t("phase.common.help.notCorrectable"),
    t("phase.common.help.o1"),
    t("phase.common.help.o2"),
    t("phase.common.help.o3"),
    t("phase.common.help.o4"),
    t("phase.common.help.o5"),
    t("phase.common.help.o6"),
    t("phase.common.help.minphase"),
    // S10-M3: a fázissimítást ismerő motornál a nézet már nem „csak kijelzés”
    t(phaseSmooth ? "phase.smooth.help.display" : "phase.common.help.display"),
  ];
}
