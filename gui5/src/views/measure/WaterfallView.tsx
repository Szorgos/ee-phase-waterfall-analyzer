import type { ChartState } from "@/components/chart/MeasureChart";
import { CsdPlot } from "@/components/dialogs/RoomAnalysisPlots";
import { useAppStore } from "@/store/appStore";
import { DecayBandButtons } from "@/views/measure/DecayBandButtons";
import { HeatScaleButtons } from "@/views/measure/HeatScaleButtons";
import { CSD_COLORS, useMeasureStore } from "@/views/measure/measureStore";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

/**
 * Vízesés nézet: eszközsor (tartomány, „Szín: szint / idő”, szintnél a skála) és a kép egy kártyán. A motor annyi szeletet és frekvenciát ad,
 * amennyit tud (a régebbi 30 × 200-at): a kép azt rajzolja, ami megjött.
 */
export function WaterfallView({
  model,
  state,
  heightClass,
  className,
  t,
}: {
  model: MeasureModel;
  state: ChartState;
  heightClass?: string;
  className?: string;
  t: T;
}) {
  const lang = useAppStore((s) => s.lang);
  const m = useMeasureStore();
  const request = model.requests[0];
  const res = model.entries[0]?.result ?? null;
  return (
    <section className="aq-card flex flex-col gap-2 flex-1 max-md:flex-none" data-testid="waterfall-view">
      <div className="flex flex-wrap items-center gap-x-4 gap-y-2 shrink-0">
        <DecayBandButtons value={m.csdBand} onChange={(v) => m.setPref("csdBand", v)} testId="csd-band" t={t} />
        <div className="ms-auto flex items-center gap-1.5">
          <span className="text-[11px] text-ink-muted">{t("csd.color")}</span>
          <div className="aq-seg" role="group" aria-label={t("csd.color")}>
            {CSD_COLORS.map((c) => (
              <button key={c} type="button" aria-pressed={m.csdColor === c} onClick={() => m.setPref("csdColor", c)} data-testid={`csd-color-${c}`}>
                {t(`csd.color.${c}`)}
              </button>
            ))}
          </div>
          {m.csdColor === "level" && <HeatScaleButtons t={t} />}
        </div>
      </div>
      <CsdPlot
        result={res?.kind === "csd" ? res : null}
        label={t(m.csdColor === "level" ? "csd.label" : "room.an.plot.csd")}
        seriesLabel={request ? model.pointName(request.pointId) : ""}
        colorIndex={request?.index ?? 0}
        colorBy={m.csdColor}
        scale={m.heatScale}
        lang={lang}
        state={state}
        exportName={`aqulify_room_csd_${model.channel}`}
        imageTitle={`${t("meas.view.csd")} · ${t(`spec.band.${m.csdBand}`)}`}
        heightClass={heightClass}
        className={className}
        t={t}
      />
    </section>
  );
}
