import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useDspStore } from "@/store/dspStore";
import { hasRoomVerifyCap, useToolsStore, type RoomCorrectionState } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";

/** A Mérés nézet egyetlen kiemelt (elsődleges) gombja, vagy `null`, ha nincs soron következő teendő. */
export type RoomPrimary = "new" | "apply" | "save" | "verify" | null;

/**
 * Melyik a soron következő teendő (a tulajdonos szabálya: nézetenként egy kiemelt gomb):
 * nincs mérés vagy telefonos mérés (ott nincs alkalmazás) → „Új mérés…”; van mérés, nincs alkalmazva → „Korrekció
 * alkalmazása”; alkalmazva, de ez az állapot nincs profilba mentve → „Mentés profilként”; alkalmazva és mentve →
 * „Ellenőrző mérés…”, ha a motor tudja, különben nincs kiemelt gomb.
 */
export function roomPrimaryAction(s: {
  hasResult: boolean;
  phone: boolean;
  applied: boolean;
  saved: boolean;
  canVerify: boolean;
}): RoomPrimary {
  if (!s.hasResult || s.phone) return "new";
  if (!s.applied) return "apply";
  if (!s.saved) return "save";
  return s.canVerify ? "verify" : null;
}

/** Az alkalmazott korrekció azonosítója: ha a mérés, a szűrők vagy a hangerő-tartalék változik, a mentés már nem erre szól. */
export function roomAppliedKey(room: Pick<RoomCorrectionState, "resultAt" | "appliedPreampDb" | "appliedBandOff" | "eqMode">): string {
  return [room.resultAt ?? "", room.appliedPreampDb ?? "", room.eqMode, JSON.stringify(room.appliedBandOff ?? null)].join("|");
}

export function useRoomPrimary(): RoomPrimary {
  const room = useToolsStore((s) => s.room);
  const savedKey = useMeasureStore((s) => s.profileSavedKey);
  const canVerify = useDspStore((s) => hasRoomVerifyCap(s.caps));
  return roomPrimaryAction({
    hasResult: room.result !== null,
    phone: room.result !== null && seriesUsesPhoneMic(room.result),
    applied: room.applied,
    saved: room.applied && savedKey === roomAppliedKey(room),
    canVerify,
  });
}