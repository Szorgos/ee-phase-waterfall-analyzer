import { useMemo } from "react";
import { computeAutoPreamp } from "@/dsp/eqMath";
import { useAppStore } from "@/store/appStore";
import { linearKernelOf, useDspStore } from "@/store/dspStore";

/** Az Auto Preamp értéke a mostani EQ-hoz: a ténylegesen szóló görbe csúcsából (a mély sávok kezelésével együtt). */
export function useAutoPreamp(): { peakDb: number; recommendedPreamp: number } {
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqMode = useDspStore((s) => s.eqMode);
  const eqLowBands = useDspStore((s) => s.eqLowBands);
  const decramp = useDspStore((s) => s.decramp);
  const maxQuality = useDspStore((s) => s.maxQuality);
  const quality = useDspStore((s) => s.quality);
  return useMemo(
    () =>
      computeAutoPreamp(
        bands,
        bandsR,
        eqSplit,
        sampleRate,
        linearKernelOf({ eqMode, eqLowBands, decramp, maxQuality, quality }, sampleRate)
      ),
    [bands, bandsR, eqSplit, sampleRate, eqMode, eqLowBands, decramp, maxQuality, quality]
  );
}