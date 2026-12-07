import type { FormFactor, MeasurementRig } from "@/dsp/rigMap";

/** A mérőfejek kijelzett neve (szabványos eszköz- és adatforrásnevek, nem fordítandók). */
export const RIG_LABEL: Record<Exclude<MeasurementRig, "unknown">, string> = {
  "5128": "B&K 5128",
  gras: "GRAS / KEMAR",
  "711": "IEC 60318-4 (711)",
  hms: "HMS II.3",
  innerfidelity: "Innerfidelity",
  headphonecom: "Headphone.com Legacy",
};

/** A formák fordítási kulcsa. */
export const FORM_KEY: Record<FormFactor, string> = {
  "over-ear": "hpc.formOver",
  "in-ear": "hpc.formIn",
  earbud: "hpc.formBud",
  unknown: "hpc.unknown",
};
