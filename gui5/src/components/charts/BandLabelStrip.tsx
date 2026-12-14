import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { FreqAxis } from "@/dsp/freqAxis";

export interface BandLabelStripProps {
  axis: FreqAxis;
  /** Látható normalizált tengelytartomány (alap: 0..1) */
  uMin?: number;
  uMax?: number;
  /** Bal/jobb vászonmargó (px), hogy a sávhatárok a grafikon rajzterületéhez igazodjanak */
  padL?: number;
  padR?: number;
  testId?: string;
}

/** A sávcímke-csík határai (terv 2.3, J2: Mély ≤ 250 Hz, Közép 250–4000 Hz, Magas ≥ 4000 Hz). */
export const BAND_STRIP_LOW_MAX_HZ = 250;
export const BAND_STRIP_HIGH_MIN_HZ = 4000;

/**
 * Tájékoztató sávcímke-csík a frekvenciagrafikon fölött (Mély · Közép · Magas).
 * Nem gomb (nem kattintható, nem süket vezérlő); a tengely nagyítását és eltolását követi,
 * a látható tartományon kívüli szakasz elmarad. RTL-ben is balról jobbra fut (`dir="ltr"`).
 * Közös komponens az EQ-vászonhoz (3. lépés) és az Összevetés oldalhoz (3b lépés).
 */
export function BandLabelStrip({
  axis,
  uMin = 0,
  uMax = 1,
  padL = 44,
  padR = 46,
  testId = "eq-band-label-strip",
}: BandLabelStripProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  const span = Math.max(1e-6, uMax - uMin);
  const uLowEnd = axis.toU(BAND_STRIP_LOW_MAX_HZ);
  const uHighStart = axis.toU(BAND_STRIP_HIGH_MIN_HZ);

  const rawSegments: ReadonlyArray<{ id: string; label: string; u0: number; u1: number }> = [
    { id: "low", label: t("zoom.bandLow"), u0: 0, u1: uLowEnd },
    { id: "mid", label: t("zoom.bandMid"), u0: uLowEnd, u1: uHighStart },
    { id: "high", label: t("zoom.bandHigh"), u0: uHighStart, u1: 1 },
  ];

  const visible = rawSegments
    .map((seg) => {
      const lo = Math.max(uMin, seg.u0);
      const hi = Math.min(uMax, seg.u1);
      if (hi - lo <= 1e-4) return null;
      const leftPct = ((lo - uMin) / span) * 100;
      const widthPct = ((hi - lo) / span) * 100;
      return { ...seg, leftPct, widthPct };
    })
    .filter((x): x is NonNullable<typeof x> => x !== null);

  return (
    <div
      dir="ltr"
      className="aq-band-strip"
      style={{ paddingLeft: `${padL}px`, paddingRight: `${padR}px` }}
      aria-hidden="true"
      data-testid={testId}
    >
      <div className="aq-band-strip-inner">
        {visible.map((seg) => (
          <div
            key={seg.id}
            className="aq-band-strip-seg"
            data-band-region={seg.id}
            style={{
              left: `${seg.leftPct.toFixed(3)}%`,
              width: `${seg.widthPct.toFixed(3)}%`,
            }}
          >
            <span>{seg.label}</span>
          </div>
        ))}
      </div>
    </div>
  );
}
