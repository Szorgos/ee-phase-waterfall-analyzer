/**
 * Utómérés, újratöltés: az alkalmazott szobakorrekció felületi állapota (melyik kör, a visszavonási pontok) a lap
 * újratöltése után is megmarad.
 *
 * A motor csak a láncot tudja (a `state` sávjai és előerősítése), azt nem, hogy azt a felület melyik mérésből vagy
 * körből alkalmazta. Ezért a felület a saját tárolójába (`localStorage`) írja az alkalmazott állapotot, a lánc
 * ujjlenyomatával együtt. Újratöltés után, a motor első (fő zónás) `state` üzenetekor csak akkor állítja vissza, ha a
 * motor lánca ugyanaz. Ha közben más (pl. a telefon vagy a kézi EQ egy másik ablakból) változtatott rajta, a tárolt
 * állapot elvész, és a felület csak azt mondja, amit biztosan tud (a motorban EQ él, a kör nem ismert).
 * Új WS-üzenet vagy -mező nincs.
 */
import { bandsSignature } from "@/dsp/presets";
import { useDspStore } from "@/store/dspStore";
import {
  useToolsStore,
  type AppliedDetailed,
  type RoomCorrectionState,
  type RoomEqMode,
  type RoomPreApplySnapshot,
  type RoomRefineUndoEntry,
} from "@/store/toolsStore";
import type { EqBandPayload } from "@/ws/protocol";

export const ROOM_APPLIED_STORAGE_KEY = "aqulify_room_applied_v1";

interface ChainLike {
  bands: readonly EqBandPayload[];
  bandsR: readonly EqBandPayload[];
  eqSplit: boolean;
  preamp: number;
}

interface SavedRoomApplied {
  v: 1;
  /** A motor lánca az utolsó ismert állapotban (sávok, jobb sávok, split, előerősítés). */
  chain: string;
  appliedPreampDb: number | null;
  preApplySnapshot: RoomPreApplySnapshot | null;
  refineUndo: RoomRefineUndoEntry[];
  refineAppliedRound: number | null;
  eqMode: RoomEqMode;
  /** Részletes korrekció: a Convolverbe töltött szűrőfájl; ekkor ez az ujjlenyomat, nem az EQ. */
  detailed?: AppliedDetailed | null;
  /** Az alkalmazott korrekció sávjai; régebbi mentésben nincs. */
  appliedBands?: EqBandPayload[] | null;
}

/** A lánc ujjlenyomata (a sávok a `bandsSignature` kerekítésével, az előerősítés 0,01 dB-re). */
export function chainFingerprint(d: ChainLike): string {
  return [
    d.eqSplit ? "S" : "C",
    bandsSignature(d.bands),
    d.eqSplit ? bandsSignature(d.bandsR) : "",
    d.preamp.toFixed(2),
  ].join("|");
}

/** A Részletes korrekció él-e a motorban: a Convolver be van kapcsolva, és ez a szűrő van benne. */
export function detailedIsLive(
  d: { modules: { convolver: boolean }; ir: { id?: string; name: string } | null },
  applied: AppliedDetailed
): boolean {
  if (!d.modules.convolver || !d.ir) return false;
  return d.ir.id ? d.ir.id === applied.id : d.ir.name === applied.name;
}

function isSnapshot(x: unknown): x is RoomPreApplySnapshot {
  const s = x as RoomPreApplySnapshot | null;
  return (
    !!s &&
    typeof s === "object" &&
    Array.isArray(s.bands) &&
    Array.isArray(s.bandsR) &&
    typeof s.eqSplit === "boolean" &&
    typeof s.preamp === "number" &&
    typeof s.eqOn === "boolean"
  );
}

function readSaved(): SavedRoomApplied | null {
  try {
    const raw = localStorage.getItem(ROOM_APPLIED_STORAGE_KEY);
    if (!raw) return null;
    const s = JSON.parse(raw) as SavedRoomApplied;
    if (!s || s.v !== 1 || typeof s.chain !== "string") return null;
    if (s.preApplySnapshot !== null && !isSnapshot(s.preApplySnapshot)) return null;
    if (!Array.isArray(s.refineUndo) || !s.refineUndo.every((e) => isSnapshot(e?.snapshot) && typeof e.round === "number"))
      return null;
    // Visszavonási pont nélkül nincs mit visszaállítani (az alkalmazás mindig készít egyet)
    if (s.preApplySnapshot === null && s.refineUndo.length === 0) return null;
    return s;
  } catch {
    return null;
  }
}

function writeSaved(s: SavedRoomApplied | null): void {
  try {
    if (s) localStorage.setItem(ROOM_APPLIED_STORAGE_KEY, JSON.stringify(s));
    else localStorage.removeItem(ROOM_APPLIED_STORAGE_KEY);
  } catch {
    // tároló nélkül (privát mód, tele tároló) az állapot csak a munkamenetig él, mint korábban
  }
}

let settled = false;
let lastWritten: string | null | undefined;

function savedFrom(room: RoomCorrectionState, chain: ChainLike): SavedRoomApplied | null {
  if (!room.applied || (room.preApplySnapshot === null && room.refineUndo.length === 0)) return null;
  return {
    v: 1,
    chain: room.appliedDetailed ? `IR|${room.appliedDetailed.id}` : chainFingerprint(chain),
    detailed: room.appliedDetailed,
    appliedPreampDb: room.appliedPreampDb,
    preApplySnapshot: room.preApplySnapshot,
    refineUndo: room.refineUndo,
    refineAppliedRound: room.refineAppliedRound,
    eqMode: room.eqMode,
    appliedBands: room.appliedBands,
  };
}

/** A mostani állapot kiírása (csak a visszaállítási kísérlet után, hogy az induló üres állapot ne törölje). */
function persistNow(): void {
  if (!settled) return;
  const s = savedFrom(useToolsStore.getState().room, useDspStore.getState());
  const text = s ? JSON.stringify(s) : null;
  if (text === lastWritten) return;
  lastWritten = text;
  writeSaved(s);
}

/**
 * A motor első fő zónás `state` üzenete után (a `dspStore` már a motor láncát tartja): a tárolt alkalmazott állapot
 * visszaállítása, ha a lánc egyezik. Egy lapbetöltés alatt egyszer fut; utána indul a kiírás.
 * Visszaadja, hogy visszaállított-e.
 */
export function restoreRoomAppliedIfChainMatches(): boolean {
  if (settled) return false;
  settled = true;
  const saved = readSaved();
  const room = useToolsStore.getState().room;
  let restored = false;
  // Ha a munkamenetben már alkalmaztak (pl. a `state` előtt), az az érvényes, nem a tárolt
  const dsp = useDspStore.getState();
  const matches = saved && (saved.detailed ? detailedIsLive(dsp, saved.detailed) : saved.chain === chainFingerprint(dsp));
  if (saved && !room.applied && matches) {
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        applied: true,
        appliedDetailed: saved.detailed ?? null,
        appliedPreampDb: saved.appliedPreampDb,
        abOriginal: false,
        preApplySnapshot: saved.preApplySnapshot,
        refineUndo: saved.refineUndo,
        refineAppliedRound: saved.refineAppliedRound,
        appliedBands: Array.isArray(saved.appliedBands) ? saved.appliedBands : null,
        eqMode: saved.eqMode === "split" || saved.eqMode === "common" ? saved.eqMode : prev.room.eqMode,
      },
    }));
    restored = true;
  }
  lastWritten = undefined;
  persistNow();
  return restored;
}

/** A kiírás feliratkozása (az alkalmazott állapot és a motor lánca változásakor). */
export function startRoomAppliedPersistence(): () => void {
  let prevRoom: RoomCorrectionState | null = null;
  let prevDsp: ChainLike | null = null;
  const onRoom = () => {
    const r = useToolsStore.getState().room;
    if (
      prevRoom &&
      prevRoom.applied === r.applied &&
      prevRoom.appliedDetailed === r.appliedDetailed &&
      prevRoom.appliedPreampDb === r.appliedPreampDb &&
      prevRoom.preApplySnapshot === r.preApplySnapshot &&
      prevRoom.refineUndo === r.refineUndo &&
      prevRoom.refineAppliedRound === r.refineAppliedRound &&
      prevRoom.eqMode === r.eqMode &&
      prevRoom.appliedBands === r.appliedBands
    )
      return;
    prevRoom = r;
    persistNow();
  };
  const onDsp = () => {
    const d = useDspStore.getState();
    if (prevDsp && prevDsp.bands === d.bands && prevDsp.bandsR === d.bandsR && prevDsp.eqSplit === d.eqSplit && prevDsp.preamp === d.preamp)
      return;
    prevDsp = { bands: d.bands, bandsR: d.bandsR, eqSplit: d.eqSplit, preamp: d.preamp };
    persistNow();
  };
  const u1 = useToolsStore.subscribe(onRoom);
  const u2 = useDspStore.subscribe(onDsp);
  return () => {
    u1();
    u2();
  };
}

/**
 * A motor láncában él-e EQ (bekapcsolt EQ-modul sávokkal vagy előerősítéssel), a motor állapota szerint. Ha a
 * felület nem maga alkalmazta (újratöltés, másik eszköz), a feliratok ezt mondják, nem azt, hogy „nincs alkalmazva”.
 */
export function engineEqActive(d: {
  hasEngineState: boolean;
  modules: { eq: boolean };
  bands: readonly unknown[];
  bandsR: readonly unknown[];
  eqSplit: boolean;
  preamp: number;
}): boolean {
  if (!d.hasEngineState || !d.modules.eq) return false;
  return d.bands.length > 0 || (d.eqSplit && d.bandsR.length > 0) || Math.abs(d.preamp) >= 0.05;
}

/** Csak teszthez: új lapbetöltés. */
export function resetRoomAppliedPersistForTests(): void {
  settled = false;
  lastWritten = undefined;
}
