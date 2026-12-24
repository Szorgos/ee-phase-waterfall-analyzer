import type { PresetsDoc } from "@/dsp/presets";

/** Profildokumentum egy olyan szűrőprofillal, amely a megadott tárbeli fájlra hivatkozik. */
export function readPresetsDocForTests(irId: string): PresetsDoc {
  return {
    version: 1,
    active: null,
    presets: { Sajat: { kind: "ir", bands: [], preamp: 0, eqMode: 0, ir: { id: irId, name: "Sajat", sr: 48000, ch: 2, frames: 10 } } },
  };
}
