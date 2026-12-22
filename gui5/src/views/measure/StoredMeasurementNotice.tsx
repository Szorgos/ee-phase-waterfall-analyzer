import { AlertTriangle } from "lucide-react";
import {
  ageDays,
  currentOutputName,
  isEarlierMeasurement,
  measuredSpan,
  micNamesOf,
  OLD_MEASUREMENT_DAYS,
  otherOutput,
  spanText,
} from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { MeasurementSaveState } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

const SAVE_TEXT: Partial<Record<MeasurementSaveState, string>> = {
  failed: "meas.save.failed",
  full: "meas.save.full",
  newer_version: "meas.save.newer",
  corrupt: "meas.save.corrupt",
};

/**
 * N8: a „Korábbi mérés” sor (mikor, melyik mikrofonnal és kimeneten készült) és a rá vonatkozó figyelmeztetések, meg a
 * lemezre mentés hibája. Csak a motor adataiból; régebbi motornál, ahol ezek hiányoznak, semmi nem jelenik meg.
 */
export function StoredMeasurementNotice({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const result = useToolsStore((s) => s.room.result);
  const points = useToolsStore((s) => s.room.points);
  const saveState = useToolsStore((s) => s.room.saveState);
  const output = useDspStore((s) => currentOutputName(s.currentSink, s.outputSinks));

  const now = Date.now();
  const warnings: Array<{ id: string; text: string }> = [];
  let line: string | null = null;

  if (result && points.length > 0) {
    const span = measuredSpan(points);
    if (isEarlierMeasurement(result, now)) {
      const mics = micNamesOf(points);
      line = [
        t("meas.stored.title", { n: points.length }),
        span ? spanText(span, lang) : t("meas.stored.timeUnknown"),
        ...(mics.length > 0 ? [t("meas.stored.mic", { name: mics.join(", ") })] : []),
        ...(result.output_name ? [t("meas.stored.output", { name: result.output_name })] : []),
        ...(points.every((p) => p.cal_id) ? [t("meas.stored.cal")] : []),
      ].join(" · ");
    }
    const days = span ? ageDays(span.first, now) : 0;
    if (days >= OLD_MEASUREMENT_DAYS) warnings.push({ id: "old", text: t("meas.stored.warnOld", { n: days }) });
    const other = otherOutput(result.output_name, output);
    if (other) warnings.push({ id: "output", text: t("meas.stored.warnOutput", { name: other }) });
    if (result.algo_old) warnings.push({ id: "algo", text: t("meas.stored.warnAlgo") });
  }
  const saveKey = saveState ? SAVE_TEXT[saveState] : undefined;
  if (saveKey) warnings.push({ id: "save", text: t(saveKey) });

  if (!line && warnings.length === 0) return null;
  return (
    <div className="flex flex-col gap-1 shrink-0 text-[11px]" data-testid="meas-stored">
      {line && (
        <p className="m-0 text-ink-muted" data-testid="meas-stored-line">
          {line}
        </p>
      )}
      {warnings.length > 0 && (
        <div
          className="flex flex-col gap-1 px-2.5 py-1.5 rounded-sm border border-warn/60 bg-warn/15 text-ink"
          role="status"
        >
          {warnings.map((w) => (
            <span key={w.id} className="flex items-start gap-2" data-testid={`meas-stored-warn-${w.id}`}>
              <AlertTriangle size={12} className="text-warn shrink-0 mt-0.5" aria-hidden="true" />
              <span>{w.text}</span>
            </span>
          ))}
        </div>
      )}
    </div>
  );
}
