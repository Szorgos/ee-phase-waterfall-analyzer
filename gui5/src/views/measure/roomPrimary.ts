import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useDspStore } from "@/store/dspStore";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { hasRoomVerifyCap, useToolsStore, type RoomCorrectionState } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";

/** A Mérés nézet egyetlen kiemelt (elsődleges) gombja, vagy `null`, ha nincs soron következő teendő. */
export type RoomPrimary = "new" | "apply" | "save" | "verify" | null;

/**
 * Melyik a soron következő teendő (a tulajdonos szabálya: nézetenként egy kiemelt gomb):
 * nincs mérés vagy telefonos mérés (ott nincs alkalmazás) → „Új mérés…”; van mérés, nincs alkalmazva → „Korrekció
 * alkalmazása”; alkalmazva, de ez az állapot nincs profilba mentve → „Mentés profilként”; alkalmazva és mentve →
 * „Ellenőrző mérés…”, ha a motor tudja, különben nincs kiemelt gomb. Két kártyánál az „alkalmazva” a kiválasztott
 * kártyáé: ha az Egyszerű szól, és a Részletes van kiválasztva, a teendő az alkalmazása.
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
export function roomAppliedKey(
  room: Pick<RoomCorrectionState, "resultAt" | "appliedPreampDb" | "appliedBandOff" | "eqMode" | "appliedDetailed">
): string {
  if (room.appliedDetailed) return `IR|${room.resultAt ?? ""}|${room.appliedDetailed.id}`;
  return [room.resultAt ?? "", room.appliedPreampDb ?? "", room.eqMode, JSON.stringify(room.appliedBandOff ?? null)].join("|");
}

export function useRoomPrimary(): RoomPrimary {
  const room = useToolsStore((s) => s.room);
  const savedKey = useMeasureStore((s) => s.profileSavedKey);
  const canVerify = useDspStore((s) => hasRoomVerifyCap(s.caps));
  const choice = useDetailedStore((s) => effectiveChoice(s, room));
  const applied = room.applied && (room.appliedDetailed !== null) === (choice === "detailed");
  return roomPrimaryAction({
    hasResult: room.result !== null,
    phone: room.result !== null && seriesUsesPhoneMic(room.result),
    applied,
    saved: applied && savedKey === roomAppliedKey(room),
    canVerify,
  });
}