/** Mentett mérés betöltése fájlból (az „Új mérés” ablak és a Mérések tára közös útja). */
import { useToolsStore, type RoomEqMode } from "@/store/toolsStore";
import { openMeasureView } from "@/views/measure/navigation";
import type { MeasurementResultMessage } from "@/ws/protocol";

/** Igaz, ha a fájl érvényes mérés volt: ilyenkor az Eredmény oldal már ezt mutatja. */
export async function loadMeasurementFile(file: File, beforeShow?: () => void): Promise<boolean> {
  try {
    const raw = JSON.parse(await file.text()) as MeasurementResultMessage & {
      eq_mode?: RoomEqMode;
      /** U3d: a mentéskori korrekciós simítás (felület-szintű mező; régebbi fájlban nincs) */
      correction_smoothing?: unknown;
      /** A mentéskor kikapcsolt szűrők (felület-szintű mező; régebbi fájlban nincs) */
      filters_off?: unknown;
    };
    if (!Array.isArray(raw.freqs) || !Array.isArray(raw.measured_dbs)) return false;
    useToolsStore.getState().loadSavedMeasurement(raw, raw.eq_mode, raw.correction_smoothing, raw.filters_off);
    // F3: a betöltött mérés a Mérés nézet Frekvenciamenet nézetében látszik (a korrekció ott állítható)
    beforeShow?.();
    openMeasureView("response", undefined, "result");
    return true;
  } catch {
    return false;
  }
}
