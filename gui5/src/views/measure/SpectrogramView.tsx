import { useMemo, useRef } from "react";
import { ChartRangeButton, useChartView } from "@/components/chart/ChartRangeButton";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { withAxisRange, type Range } from "@/components/chart/chartRange";
import { DECAY_BANDS, hzText, type DecayBandId } from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import type { AnalysisSpectrogramResult } from "@/ws/protocol";
import { DecayBandButtons } from "@/views/measure/DecayBandButtons";
import { HeatScaleButtons } from "@/views/measure/HeatScaleButtons";
import { useMeasureStore } from "@/views/measure/measureStore";
import { isViewAvailable } from "@/views/measure/measureViews";
import { requestState, useOuterState } from "@/views/measure/requestState";
import { SpectrogramPlot } from "@/views/measure/SpectrogramPlot";
import { SPECTROGRAM_CHART_ID, spectrogramAxes, windowOfView } from "@/views/measure/spectrogramRange";
import { useAutoAnalysis } from "@/views/measure/useAutoAnalysis";
import { useMeasureModel, useT } from "@/views/measure/useMeasureModel";

/**
 * Spektrogram (a motor `room_spectrogram` képességével): vízszintesen a frekvencia, lefelé az idő, a szín a szint. Fent eszközsor
 * (két gyorsgomb, „hol a legerősebb”, színek, „Tartomány”), alatta a kép, egy közös kártyán. A zajok és a zengések feliratát a
 * `resonances` válasz adja, ha a motor tudja; nélküle a kép ugyanúgy elkészül.
 *
 * Önálló összetevő: a kijelölt pontot a Mérés nézet tárolójából veszi, az adatát maga kéri, ezért bármelyik oldalra betehető. Ha a
 * motor nem tudja, nem rajzol semmit. `xRange`: a fölötte álló grafikon frekvenciatartománya (`useChartView(…).x`); a két tengely
 * ekkor egybeesik, és a frekvencia itt nem állítható.
 */
export function SpectrogramView({ xRange }: { xRange?: Range }) {
  const t = useT();
  const lang = useAppStore((s) => s.lang);
  const m = useMeasureStore();
  const model = useMeasureModel("spectrogram", xRange);
  useAutoAnalysis(model);
  const outer = useOuterState(model, t);
  const spec = requestState(model, "spectrogram", outer, t);
  const list = requestState(model, "resonances", outer, t);

  const axes = spectrogramAxes(xRange);
  const view = useChartView(SPECTROGRAM_CHART_ID, axes);
  const { x, y, t: time } = windowOfView(view);
  // Azonos értéknél azonos objektum: különben a kép minden frissülésre újrarajzolna
  const win = useMemo(() => ({ x: [x[0], x[1]] as Range, y: [y[0], y[1]] as Range, t: [time[0], time[1]] as Range }), [x[0], x[1], y[0], y[1], time[0], time[1]]);
  const band = (Object.keys(DECAY_BANDS) as DecayBandId[]).find((id) => DECAY_BANDS[id].fMin === x[0] && DECAY_BANDS[id].fMax === x[1]) ?? null;
  const setBand = (id: DecayBandId) => {
    const { zoom, setZoom } = useChartPrefs.getState();
    setZoom(SPECTROGRAM_CHART_ID, withAxisRange(axes, zoom[SPECTROGRAM_CHART_ID], "x", [DECAY_BANDS[id].fMin, DECAY_BANDS[id].fMax]));
  };

  // Új tartománynál az új kép megérkezéséig az előző látszik, már az új tengelyen: állítás közben nem villan üresre
  const owner = `${model.requests[0]?.pointId}:${model.channel}`;
  const last = useRef<{ owner: string; result: AnalysisSpectrogramResult } | null>(null);
  const now = spec.entry?.result?.kind === "spectrogram" ? spec.entry.result : null;
  if (now) last.current = { owner, result: now };
  const result = now ?? (last.current?.owner === owner ? last.current.result : null);

  if (!isViewAvailable("spectrogram", model.caps)) return null;
  return (
    <section className="aq-card flex flex-col gap-2 flex-1 max-md:flex-none" data-testid="spectrogram-view">
      <div className="flex flex-wrap items-center gap-x-4 gap-y-2 shrink-0">
        {!xRange && <DecayBandButtons value={band} onChange={setBand} testId="spec-band" t={t} />}
        <label className="flex items-center gap-1.5 text-[12px] text-ink cursor-pointer">
          <input
            type="checkbox"
            className="h-3.5 w-3.5 accent-accent"
            checked={m.specPeaks}
            onChange={(e) => m.setPref("specPeaks", e.target.checked)}
            data-testid="spec-peaks"
          />
          <svg width="26" height="8" aria-hidden="true" className="shrink-0 text-ink">
            <line x1="1" y1="4" x2="25" y2="4" stroke="currentColor" strokeWidth="2" strokeDasharray="6 4" />
          </svg>
          <span title={t("spec.peaksHint")}>{t("spec.peaks")}</span>
        </label>
        <div className="ms-auto flex flex-wrap items-center gap-1.5">
          <span className="text-[11px] text-ink-muted">{t("spec.scale")}</span>
          <HeatScaleButtons t={t} />
          <ChartRangeButton
            chartId={SPECTROGRAM_CHART_ID}
            axes={axes}
            xTitle={t("chart.axis.freq")}
            yTitle={t("chart.axis.level")}
            className="aq-btn"
            t={t}
          />
        </div>
      </div>
      <SpectrogramPlot
        testId="room-spectrum-time"
        result={result}
        resonances={list.entry?.result?.kind === "resonances" ? list.entry.result : null}
        state={spec.state}
        scale={m.heatScale}
        win={win}
        showPeaks={m.specPeaks}
        imageTitle={`${t("meas.view.spectrogram")} · ${hzText(x[0], lang)} – ${hzText(x[1], lang)}`}
        exportName={`aqulify_room_spectrogram_${model.channel}`}
        lang={lang}
        t={t}
      />
    </section>
  );
}
