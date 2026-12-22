/**
 * A szobakorrekció kikapcsolt javasolt szűrőinek megőrzése a felület tárában (`localStorage`), a motor lemezre mentett
 * méréséhez kötve. Új WS-üzenet vagy -mező nincs: a motor a javaslatot minden induláskor újraszámolja, a kiválasztásról
 * nem tud.
 *
 * Egy bejegyzés van, a motor mostani méréséhez. A mérést a pontok azonosítója, mérési ideje és jel/zaja azonosítja (a motor
 * azonosítót nem használ fel újra); mérési idő nélkül (régebbi motor) nincs mentés. A bejegyzésben a teljes javaslat is
 * benne van, nem csak a sorszámok: ha közben más javaslat készült (célgörbe, újabb program), a `carryRoomBandOff`
 * párosítása dönt. Más mérésnél minden szűrő be van kapcsolva, és a régi bejegyzés törlődik.
 */
import { carryRoomBandOff, parseRoomBandOff, roomAnyOff, type RoomBandLists, type RoomBandOff } from "@/dsp/roomMath";
import type { MeasurementPointSummary, MeasurementResultMessage } from "@/ws/protocol";

export const ROOM_FILTERS_STORAGE_KEY = "aqulify_room_filters_v1";

export interface RoomFilterSelection {
  bandOff: RoomBandOff;
  /** A kiválasztás az utolsó alkalmazáskor (az A/B-felirathoz). */
  appliedBandOff: RoomBandOff;
}

interface SavedRoomFilters extends RoomFilterSelection {
  v: 1;
  meas: string;
  lists: RoomBandLists;
}

/** Egy mérési pont azonossága; mérési idő nélkül (régebbi motor) az azonosító és a jel/zaj dönt. */
const pointKey = (p: MeasurementPointSummary): string => `${p.id}@${p.measured_at ?? ""}/${p.snr_db}`;

/** Az új eredmény minden pontja a korábbi mérésé-e (ugyanazok, vagy közülük töröltek). */
export function pointsFromMeasurement(
  points: readonly MeasurementPointSummary[],
  measured: readonly MeasurementPointSummary[]
): boolean {
  const known = new Set(measured.map(pointKey));
  return points.every((p) => known.has(pointKey(p)));
}

/** A mérés ujjlenyomata; `null`, ha akár egy pont mérési ideje is ismeretlen. */
export function measurementKey(points: readonly MeasurementPointSummary[] | undefined): string | null {
  if (!points || points.length === 0 || points.some((p) => !(typeof p.measured_at === "number" && p.measured_at > 0)))
    return null;
  return points.map(pointKey).sort().join(",");
}

export function clearRoomFilters(): void {
  try {
    localStorage.removeItem(ROOM_FILTERS_STORAGE_KEY);
  } catch {
    // tároló nélkül nincs mit törölni
  }
}

/** A mostani kiválasztás kiírása; ha minden be van kapcsolva, nincs mit őrizni, a bejegyzés törlődik. */
export function saveRoomFilters(res: MeasurementResultMessage, sel: RoomFilterSelection): void {
  const meas = measurementKey(res.points);
  if (meas === null) return;
  if (!roomAnyOff(sel.bandOff) && !roomAnyOff(sel.appliedBandOff)) return clearRoomFilters();
  const saved: SavedRoomFilters = {
    v: 1,
    meas,
    lists: { bands: res.bands, bands_left: res.bands_left, bands_right: res.bands_right },
    bandOff: sel.bandOff,
    appliedBandOff: sel.appliedBandOff,
  };
  try {
    localStorage.setItem(ROOM_FILTERS_STORAGE_KEY, JSON.stringify(saved));
  } catch {
    // tároló nélkül (privát mód, tele tároló) a kiválasztás csak a munkamenetig él
  }
}

/** A motor méréséhez tartozó megőrzött kiválasztás a mostani javaslatra átvezetve; `null`: nincs ilyen. */
export function loadRoomFilters(res: MeasurementResultMessage): RoomFilterSelection | null {
  const meas = measurementKey(res.points);
  if (meas === null) return null;
  let saved: SavedRoomFilters | null = null;
  try {
    const raw = localStorage.getItem(ROOM_FILTERS_STORAGE_KEY);
    if (raw === null) return null;
    saved = JSON.parse(raw) as SavedRoomFilters;
  } catch {
    // sérült bejegyzés: lentebb törlődik
  }
  const lists = saved?.lists;
  if (!saved || saved.v !== 1 || saved.meas !== meas || !lists || typeof lists !== "object") {
    clearRoomFilters();
    return null;
  }
  const carry = (off: unknown) => carryRoomBandOff(lists, res, parseRoomBandOff(off, lists));
  try {
    return { bandOff: carry(saved.bandOff), appliedBandOff: carry(saved.appliedBandOff) };
  } catch {
    clearRoomFilters(); // sérült szűrőlista
    return null;
  }
}
