import { bandLabel, decayText, fixedOrNull } from "@/dsp/roomAnalysis";
import type { AnalysisAcousticsResult, AnalysisBand } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

const DASH = "–";

function Cell({ v, title }: { v: string | null; title?: string }) {
  return (
    <td className="px-2 py-1 font-mono tabular-nums text-right" title={title}>
      {v ?? DASH}
    </td>
  );
}

function AcousticsRow({ band, label, t }: { band: AnalysisBand; label: string; t: T }) {
  const decay = (d: AnalysisBand["edt"]) => {
    const text = decayText(d);
    return <Cell v={text} title={text === null && d ? t(`room.an.st.${d.status}`) : undefined} />;
  };
  return (
    <tr className="border-t border-border" data-testid={`room-an-row-${band.fc ?? "bb"}`}>
      <th scope="row" className="px-2 py-1 font-mono font-normal tabular-nums text-left whitespace-nowrap">
        {label}
        {band.filter_limited && (
          <span className="text-warn-text" title={t("room.an.filterNote")}>
            {" †"}
          </span>
        )}
      </th>
      {decay(band.edt)}
      {decay(band.t20)}
      {decay(band.t30)}
      <Cell v={fixedOrNull(band.c50, 1)} />
      <Cell v={fixedOrNull(band.c80, 1)} />
      <Cell v={fixedOrNull(band.d50, 2)} />
      <Cell v={fixedOrNull(band.ts_ms, 0)} />
    </tr>
  );
}

/**
 * Utózengés-táblázat (R1, F3-ban a Mérés nézet „Utózengés” csoportja): sávonként EDT, T20, T30, C50, C80, D50, Ts.
 * Minden szám a motor `analysis_result` üzenetéből jön; ahol nincs megbízható érték, „–” és a cella fölött az ok.
 */
export function AcousticsTable({ result, caption, t }: { result: AnalysisAcousticsResult; caption: string; t: T }) {
  const limited = [result.broadband, ...result.items].some((b) => b.filter_limited);
  const inr = fixedOrNull(result.broadband.inr_db, 1);
  const onset = fixedOrNull(result.onset_ms, 1);
  return (
    <div className="flex flex-col gap-1.5 text-[12px] min-h-0" data-testid="room-an-acoustics">
      <div className="overflow-auto rounded-(--r-ctl) border border-border min-h-0">
        <table className="w-full border-collapse min-w-[520px]">
          <caption className="sr-only">{caption}</caption>
          <thead className="bg-surface-1 text-ink-muted sticky top-0">
            <tr>
              <th scope="col" className="px-2 py-1 text-left font-normal">
                {t("room.an.col.band")}
              </th>
              <th scope="col" className="px-2 py-1 text-right font-normal">EDT (s)</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">T20 (s)</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">T30 (s)</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">C50 (dB)</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">C80 (dB)</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">D50</th>
              <th scope="col" className="px-2 py-1 text-right font-normal">Ts (ms)</th>
            </tr>
          </thead>
          <tbody>
            <AcousticsRow band={result.broadband} label={t("room.an.broadband")} t={t} />
            {result.items.map((b) => (
              <AcousticsRow key={b.fc ?? "x"} band={b} label={bandLabel(b.fc)} t={t} />
            ))}
          </tbody>
        </table>
      </div>
      <div className="text-[11px] text-ink-muted flex flex-col gap-0.5">
        {onset !== null && <span>{t("room.an.onset", { ms: onset })}</span>}
        {inr !== null && <span>{t("room.an.inr", { db: inr })}</span>}
        <span>{t("room.an.dashNote", { dash: DASH })}</span>
        {limited && <span>{t("room.an.filterNote")}</span>}
      </div>
    </div>
  );
}
