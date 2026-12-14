import { useEffect, useState } from "react";
import { TUNING_MAX_HZ, TUNING_MIN_HZ, type NoteNotation } from "@/dsp/musicNote";
import { useChartPrefs } from "@/components/chart/chartPrefs";

/** A „Kurzor és sávok” sor a jelmagyarázat fejlécében (frekvenciagrafikonoknál). */
export function CursorSettings({
  notation,
  bandsOn,
  t,
  testId,
}: {
  /** A ténylegesen érvényes jelölés (a nyelv szerinti alap feloldva). */
  notation: NoteNotation;
  bandsOn: boolean;
  t: (key: string) => string;
  testId: string;
}) {
  const noteOn = useChartPrefs((s) => s.cursor.noteOn);
  const tuningHz = useChartPrefs((s) => s.cursor.tuningHz);
  const setPref = useChartPrefs((s) => s.setCursorPref);
  const [text, setText] = useState(String(tuningHz));
  useEffect(() => setText(String(tuningHz)), [tuningHz]);

  return (
    <div className="flex flex-wrap items-center gap-x-4 gap-y-1.5 text-ink" data-testid={`${testId}-cursor-settings`}>
      <label className="flex items-center gap-1.5 cursor-pointer">
        <input
          type="checkbox"
          className="h-3.5 w-3.5 accent-accent"
          checked={noteOn}
          onChange={(e) => setPref("noteOn", e.target.checked)}
          data-testid={`${testId}-note-on`}
        />
        <span>{t("chart.note.show")}</span>
      </label>
      <label className="flex items-center gap-1.5">
        <span>{t("chart.note.tuning")}</span>
        <input
          type="number"
          min={TUNING_MIN_HZ}
          max={TUNING_MAX_HZ}
          step={1}
          className="w-[68px] h-[24px] px-1.5 rounded-sm border border-border bg-surface-0 text-ink text-right font-mono tabular-nums"
          value={text}
          disabled={!noteOn}
          onChange={(e) => {
            setText(e.target.value);
            const v = Number(e.target.value);
            if (v >= TUNING_MIN_HZ && v <= TUNING_MAX_HZ) setPref("tuningHz", v);
          }}
          onBlur={() => setText(String(tuningHz))}
          data-testid={`${testId}-tuning`}
        />
        <span className="text-ink-muted">Hz</span>
      </label>
      <label className="flex items-center gap-1.5 cursor-pointer">
        <input
          type="checkbox"
          className="h-3.5 w-3.5 accent-accent"
          checked={notation === "h"}
          disabled={!noteOn}
          onChange={(e) => setPref("notation", e.target.checked ? "h" : "b")}
          data-testid={`${testId}-notation-h`}
        />
        <span>{t("chart.note.notationH")}</span>
      </label>
      <label className="flex items-center gap-1.5 cursor-pointer">
        <input
          type="checkbox"
          className="h-3.5 w-3.5 accent-accent"
          checked={bandsOn}
          onChange={(e) => setPref("bandsOn", e.target.checked)}
          data-testid={`${testId}-bands-on`}
        />
        <span>{t("chart.bands.show")}</span>
      </label>
    </div>
  );
}
