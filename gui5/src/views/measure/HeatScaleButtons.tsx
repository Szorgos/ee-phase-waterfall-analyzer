import { HEAT_SCALES } from "@/theme/heatRamp";
import { useMeasureStore } from "@/views/measure/measureStore";
import type { T } from "@/views/measure/useMeasureModel";

/** „Tea” vagy „Színes”: a szintet mutató skála. Egy beállítás a Spektrogramra, a „Zaj vagy zengés” képére és a Vízesésre. */
export function HeatScaleButtons({ t }: { t: T }) {
  const value = useMeasureStore((m) => m.heatScale);
  const setPref = useMeasureStore((m) => m.setPref);
  return (
    <div className="aq-seg" role="group" aria-label={t("spec.scale")}>
      {HEAT_SCALES.map((s) => (
        <button key={s} type="button" aria-pressed={value === s} onClick={() => setPref("heatScale", s)} data-testid={`heat-scale-${s}`}>
          {t(`spec.scale.${s}`)}
        </button>
      ))}
    </div>
  );
}
