import { useEffect, useId, useRef, useState } from "react";
import { Popover } from "@base-ui/react/popover";
import type { ChartSeries } from "@/components/chart/chartModel";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import {
  axisLimits,
  checkRange,
  fitRanges,
  isWideBand,
  RANGE_BASS_HZ,
  RANGE_FULL_HZ,
  rangeStep,
  resolveChartView,
  withAxisRange,
  type ChartAxes,
  type Range,
  type RangeAxis,
} from "@/components/chart/chartRange";
import { ReasonButton } from "@/components/ReasonButton";
import { useAppStore } from "@/store/appStore";

type T = (key: string, vars?: Record<string, string | number>) => string;
type Field = "lo" | "hi";

/** A mező szövege: legfeljebb két tizedes, ponttal (a számmező ezt várja). */
const fieldText = (v: number) => String(Math.round(v * 100) / 100);

/** Egy tengely két számmezője. A hibás érték a mezőben marad, szöveges jelzéssel; a grafikon ilyenkor nem változik. */
function AxisFields({
  axes,
  axis,
  range,
  title,
  onChange,
  t,
  testId,
}: {
  axes: ChartAxes;
  axis: RangeAxis;
  range: Range;
  title: string;
  onChange: (range: Range) => void;
  t: T;
  testId: string;
}) {
  const lang = useAppStore((s) => s.lang);
  const [draft, setDraft] = useState<Record<Field, string | null>>({ lo: null, hi: null });
  const [edited, setEdited] = useState<Field>("hi");
  const own = useRef<Range | null>(null);
  const errId = useId();
  const [r0, r1] = range;
  // Más út (görgő, gyorsgomb) állította: a beírt szöveg helyett az érvényes érték látszik
  useEffect(() => {
    if (own.current && own.current[0] === r0 && own.current[1] === r1) return;
    own.current = null;
    setDraft({ lo: null, hi: null });
  }, [r0, r1]);

  const parse = (d: Record<Field, string | null>): Range => {
    const num = (s: string | null, cur: number) => (s === null ? cur : s.trim() === "" ? NaN : Number(s));
    return [num(d.lo, r0), num(d.hi, r1)];
  };
  const [lo, hi] = parse(draft);
  const err = draft.lo === null && draft.hi === null ? null : checkRange(axes, axis, lo, hi, edited);
  const limits = axisLimits(axes, axis)!;
  const nf = (v: number) => v.toLocaleString(lang, { maximumFractionDigits: 1 });

  const edit = (field: Field, text: string) => {
    const next = { ...draft, [field]: text };
    setDraft(next);
    setEdited(field);
    const [a, b] = parse(next);
    if (checkRange(axes, axis, a, b, field)) return;
    own.current = [a, b];
    onChange([a, b]);
  };

  return (
    <fieldset className="m-0 min-w-0 border-0 p-0" data-testid={`${testId}-range-${axis}`}>
      <legend className="p-0 pb-1 font-semibold text-ink">{title}</legend>
      <div className="grid grid-cols-2 gap-2">
        {(["lo", "hi"] as const).map((field) => (
          <label key={field} className="flex min-w-0 flex-col gap-0.5 text-ink-muted">
            {t(field === "lo" ? "chart.range.min" : "chart.range.max")}
            <input
              type="number"
              className="aq-num-input w-full"
              step={rangeStep(axis, axes.kind, field === "lo" ? r0 : r1, range)}
              value={draft[field] ?? fieldText(field === "lo" ? r0 : r1)}
              aria-invalid={err?.field === field || undefined}
              aria-describedby={err?.field === field ? errId : undefined}
              onChange={(e) => edit(field, e.target.value)}
              onBlur={() => !err && setDraft({ lo: null, hi: null })}
              data-testid={`${testId}-range-${axis}-${field}`}
            />
          </label>
        ))}
      </div>
      <p id={errId} role="status" className="m-0 text-danger-text" data-testid={`${testId}-range-${axis}-error`}>
        {err && `${t(`chart.range.err.${err.code}`, { min: nf(limits[0]), max: nf(limits[1]) })} ${t("chart.range.unchanged")}`}
      </p>
    </fieldset>
  );
}

/**
 * „Tartomány” gomb és kis ablaka: a grafikon frekvencia-, szint- és időtartománya számmezőkkel és gyorsgombokkal.
 * Minden mérési grafikon ezt használja. Az állapot a `chartPrefs.zoom[chartId]`, ugyanaz, amit az egérgörgő állít; a
 * saját rajzolójú grafikon (spektrogram, vízesés) a `useChartView` értékéből rajzol, és abból kér adatot a motortól.
 */
export function ChartRangeButton({
  chartId,
  axes,
  xTitle,
  yTitle,
  series,
  className = "aq-btn aq-btn-ghost",
  t,
  testId = chartId,
}: {
  /** A tartomány azonosítója; két grafikon ugyanazzal az azonosítóval közös tartományt mutat. */
  chartId: string;
  axes: ChartAxes;
  xTitle: string;
  yTitle: string;
  /** A látható görbék az „Igazítás a méréshez” gombhoz; ha nincs, a gomb sem látszik. */
  series?: ReadonlyArray<ChartSeries>;
  className?: string;
  t: T;
  testId?: string;
}) {
  const setZoom = useChartPrefs((s) => s.setZoom);
  const view = useChartView(chartId, axes);
  if (!view.x) return null;

  const set = (ranges: Partial<Record<RangeAxis, Range>>) => {
    let next = useChartPrefs.getState().zoom[chartId];
    for (const axis of ["x", "y", "t"] as const) if (ranges[axis]) next = withAxisRange(axes, next, axis, ranges[axis]);
    if (next) setZoom(chartId, next);
  };
  const presets = !axes.xFixed && axes.kind === "logFreq" && isWideBand(axes.domain!);
  const btn = "aq-btn aq-chart-range-btn";
  return (
    <Popover.Root>
      <Popover.Trigger className={className} data-testid={`${testId}-range`}>
        {t("chart.range")}
      </Popover.Trigger>
      <Popover.Portal>
        <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="end" collisionPadding={8}>
          <Popover.Popup
            className="aq-popover-panel aq-chart-range"
            aria-label={t("chart.range.title")}
            data-testid={`${testId}-range-panel`}
          >
            {!axes.xFixed && (
              <AxisFields axes={axes} axis="x" range={view.x} title={xTitle} onChange={(x) => set({ x })} t={t} testId={testId} />
            )}
            {!axes.yFixed && (
              <AxisFields axes={axes} axis="y" range={view.y} title={yTitle} onChange={(y) => set({ y })} t={t} testId={testId} />
            )}
            {view.t && (
              <AxisFields
                axes={axes}
                axis="t"
                range={view.t}
                title={t("chart.axis.time")}
                onChange={(time) => set({ t: time })}
                t={t}
                testId={testId}
              />
            )}
            <div className="aq-chart-range-actions">
              {presets && (
                <>
                  <button type="button" className={btn} onClick={() => set({ x: RANGE_BASS_HZ })} data-testid={`${testId}-range-bass`}>
                    {t("chart.range.bass")}
                  </button>
                  <button type="button" className={btn} onClick={() => set({ x: RANGE_FULL_HZ })} data-testid={`${testId}-range-full`}>
                    {t("chart.range.full")}
                  </button>
                </>
              )}
              {series && (
                <button type="button" className={btn} onClick={() => set(fitRanges(axes, series))} data-testid={`${testId}-range-fit`}>
                  {t("chart.range.fit")}
                </button>
              )}
              <ReasonButton
                className={btn}
                reason={view.zoomed ? null : t("why.range")}
                onClick={() => setZoom(chartId, null)}
                data-testid={`${testId}-range-reset`}
              >
                {t("chart.range.reset")}
              </ReasonButton>
            </div>
          </Popover.Popup>
        </Popover.Positioner>
      </Popover.Portal>
    </Popover.Root>
  );
}

/** A grafikon látható tartományai a közös állapotból. */
export function useChartView(chartId: string, axes: ChartAxes) {
  const saved = useChartPrefs((s) => s.zoom[chartId]);
  return resolveChartView(axes, saved);
}
