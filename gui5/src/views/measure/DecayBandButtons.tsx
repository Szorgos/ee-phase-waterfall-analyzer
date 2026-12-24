import { DECAY_BANDS, type DecayBandId } from "@/dsp/noiseRing";
import type { T } from "@/views/measure/useMeasureModel";

/**
 * A két gyorsgomb a Spektrogram és a Vízesés fölött: „Mély (10–200 Hz)” és „Teljes (20 Hz – 20 kHz)”. A váltás új kérést
 * jelent (a tartomány a kérés része), ezért a mély rész nem a teljes kép kinagyított darabja, hanem saját felbontású kép.
 * `null`: más tartomány van beállítva, egyik gomb sincs benyomva.
 */
export function DecayBandButtons({ value, onChange, testId, t }: { value: DecayBandId | null; onChange: (v: DecayBandId) => void; testId: string; t: T }) {
  return (
    <div className="aq-seg" role="group" aria-label={t("spec.band")}>
      {(Object.keys(DECAY_BANDS) as DecayBandId[]).map((id) => (
        <button key={id} type="button" aria-pressed={value === id} onClick={() => onChange(id)} data-testid={`${testId}-${id}`}>
          {t(`spec.band.${id}`)}
        </button>
      ))}
    </div>
  );
}
