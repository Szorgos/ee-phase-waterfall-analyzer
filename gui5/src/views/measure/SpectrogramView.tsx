import type { ChartState } from "@/components/chart/MeasureChart";
import { useAppStore } from "@/store/appStore";
import { HEAT_SCALES } from "@/theme/heatRamp";
import { DecayBandButtons } from "@/views/measure/DecayBandButtons";
import { useMeasureStore } from "@/views/measure/measureStore";
import { requestState } from "@/views/measure/requestState";
import { SpectrogramPlot } from "@/views/measure/SpectrogramPlot";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

/**
 * Spektrogram nézet (a motor `room_spectrogram` képességével): vízszintesen a frekvencia, felfelé az idő, a szín a szint.
 * Fent eszközsor (tartomány, színek, „hol a legerősebb”), alatta a kép, egy közös kártyán. A zajok és a zengések feliratát a
 * `resonances` válasz adja, ha a motor tudja; nélküle a kép ugyanúgy elkészül.
 */
export function SpectrogramView({ model, state, t }: { model: MeasureModel; state: ChartState; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const m = useMeasureStore();
  const spec = requestState(model, "spectrogram", state, t);
  const list = requestState(model, "resonances", state, t);
  return (
    <section className="aq-card flex flex-col gap-2 flex-1 max-md:flex-none" data-testid="spectrogram-view">
      <div className="flex flex-wrap items-center gap-x-4 gap-y-2 shrink-0">
        <DecayBandButtons value={m.specBand} onChange={(v) => m.setPref("specBand", v)} testId="spec-band" t={t} />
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
        <div className="ms-auto flex items-center gap-1.5">
          <span className="text-[11px] text-ink-muted">{t("spec.scale")}</span>
          <div className="aq-seg" role="group" aria-label={t("spec.scale")}>
            {HEAT_SCALES.map((s) => (
              <button key={s} type="button" aria-pressed={m.heatScale === s} onClick={() => m.setPref("heatScale", s)} data-testid={`heat-scale-${s}`}>
                {t(`spec.scale.${s}`)}
              </button>
            ))}
          </div>
        </div>
      </div>
      <SpectrogramPlot
        testId="room-spectrum-time"
        axis="freq"
        result={spec.entry?.result?.kind === "spectrogram" ? spec.entry.result : null}
        resonances={list.entry?.result?.kind === "resonances" ? list.entry.result : null}
        state={spec.state}
        scale={m.heatScale}
        showPeaks={m.specPeaks}
        imageTitle={`${t("meas.view.spectrogram")} · ${t(`spec.band.${m.specBand}`)}`}
        exportName={`aqulify_room_spectrogram_${model.channel}`}
        lang={lang}
        t={t}
      />
    </section>
  );
}
