import { buildExportText, formatMs, formatValue, formatX, type ChartSeries } from "@/components/chart/chartModel";
import { rangeNote } from "@/components/chart/MeasureChart";
import type { AnalysisCsdResult } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

/** A vízesés látható része a motor válaszában: a frekvenciák és az időszeletek sorszáma. */
export interface WaterfallCells {
  f: readonly number[];
  t: readonly number[];
}

/** A beállított tartományba eső cellák (a motor saját rácsán, kerekítés nélkül). */
export function waterfallCells(r: AnalysisCsdResult, x: readonly [number, number], t: readonly [number, number]): WaterfallCells {
  const pick = (xs: readonly number[], lo: number, hi: number) => xs.map((_, i) => i).filter((i) => xs[i]! >= lo && xs[i]! <= hi);
  const eps = 1e-6 * Math.max(1, t[1]);
  return { f: pick(r.f, x[0] * 0.999, x[1] * 1.001), t: pick(r.t_ms, t[0] - eps, t[1] + eps) };
}

const value = (r: AnalysisCsdResult, ti: number, fi: number): number | null => {
  const v = r.db[ti]?.[fi];
  return typeof v === "number" && Number.isFinite(v) ? v : null;
};

/** Szövegexport: soronként egy frekvencia, oszloponként egy időszelet; az első sor a tartomány. */
export function waterfallExportText(r: AnalysisCsdResult, cells: WaterfallCells, pointName: string, x: readonly [number, number], lang: string, t: T): string {
  const series: ChartSeries[] = cells.t.map((ti) => ({
    id: `s${ti}`,
    label: `${pointName} · ${formatMs(r.t_ms[ti]!, lang)}`,
    colorIndex: 0,
    kind: "measured",
    x: cells.f.map((fi) => r.f[fi]!),
    y: cells.f.map((fi) => value(r, ti, fi)),
  }));
  return buildExportText(series, "logFreq", t("chart.axis.freq"), t("chart.axis.level"), rangeNote([x[0], x[1]], "logFreq", lang, t));
}

/** A vízesés számai táblázatban (képernyőolvasóval és másoláshoz): soronként egy frekvencia, oszloponként egy időszelet. */
export function WaterfallTable({ result, cells, label, lang, t, testId }: { result: AnalysisCsdResult; cells: WaterfallCells; label: string; lang: string; t: T; testId: string }) {
  const th = "px-2 py-1 text-right font-normal whitespace-nowrap";
  const td = "px-2 py-0.5 text-right font-mono tabular-nums whitespace-nowrap";
  return (
    <div
      className="relative w-full flex-1 min-h-[320px] max-md:flex-none max-md:h-[320px] rounded-md border border-border bg-surface-0 overflow-auto"
      tabIndex={0}
      role="group"
      aria-label={label}
      data-testid={`${testId}-table-wrap`}
    >
      <table className="w-full text-[11px] border-collapse" data-testid={`${testId}-table`}>
        <caption className="sr-only">{label}</caption>
        <thead className="bg-surface-1 text-ink-muted sticky top-0">
          <tr>
            <th scope="col" className={th}>
              {t("chart.axis.freq")}
            </th>
            {cells.t.map((ti) => (
              <th key={ti} scope="col" className={th}>
                {formatMs(result.t_ms[ti]!, lang)}
              </th>
            ))}
          </tr>
        </thead>
        <tbody>
          {cells.f.map((fi) => (
            <tr key={fi} className="border-t border-border">
              <th scope="row" className={td}>
                {formatX(result.f[fi]!, "logFreq", lang)}
              </th>
              {cells.t.map((ti) => {
                const v = value(result, ti, fi);
                return (
                  <td key={ti} className={td}>
                    {v === null ? "–" : formatValue(v, { unit: "dB", decimals: 1 }, lang)}
                  </td>
                );
              })}
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
