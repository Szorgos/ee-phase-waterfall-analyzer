/**
 * A bal–jobb igazítás állapota: mit állított be a gomb, mi volt előtte (a visszavonáshoz), és visszaigazolta-e a motor. A hangot
 * a „Csatornák és dither” modul adja (`set_outstage`); „kiegyenlítve” csak a motor állapotából látszik.
 */
import { create } from "zustand";
import { delaysOnto, pointLr, sameOutputs, type LrNumbers, type LrOutputs, type LrParts } from "@/dsp/lrAlign";
import { readProfileChain } from "@/dsp/profileChain";
import type { PresetsDoc } from "@/dsp/presets";
import { useDspStore, withoutChainAutosave } from "@/store/dspStore";
import type { VerifyPointSummary } from "@/ws/protocol";
import { askEngineState } from "@/ws/stateAsks";

export const LR_ALIGN_KEY = "aq5.lrAlign";
/** Ennyi idő alatt kell a motornak visszaigazolnia a beállítást (a kérés után küldött `get_state` válaszában). */
export const LR_ALIGN_CONFIRM_MS = 5000;

export interface LrAlignMemory {
  set: LrOutputs;
  before: LrOutputs & { on: boolean };
  /** Mit állított a gomb; a másik rész a felhasználóé. */
  part: LrParts;
  /** Az igazításkor aktív profil: másik profilnál a „gomb előtti” állás már nem a mostani hangképé. */
  profile: string;
}
export type LrAlignPhase = "idle" | "applying" | "undoing" | "failed";
/** Az ellenőrző mérés: a gomb előtti és a visszamért különbség, és hogy melyik beállításra vonatkozik. */
export interface LrAlignCheck {
  before: LrNumbers;
  now: LrNumbers;
  set: LrOutputs;
}

interface LrAlignState {
  memory: LrAlignMemory | null;
  phase: LrAlignPhase;
  check: LrAlignCheck | null;
  /** „Most nem”: ennél a mérésnél nem kérdez újra (a program következő indulásáig). */
  skipped: string | null;
  apply: (set: LrOutputs, part: LrParts) => void;
  undo: () => void;
  skip: (key: string) => void;
  /** A korrekció alkalmazása és visszavonása átírta a késleltetést: az igazítás újra beáll. `clearInvert`: a megfordítást az alkalmazás törölte. */
  reassert: (clearInvert?: { left: boolean; right: boolean }) => void;
  /** A korrekció visszavonásakor visszaírandó késleltetés; élő igazításnál az igazításé, és a kapott érték lesz a „gomb előtti”. */
  delaysAfterUndo: (snap: { delayL: number; delayR: number }) => { delayL: number; delayR: number };
  noteVerify: (raw: LrNumbers | null, points: readonly VerifyPointSummary[]) => void;
}

const NUM = ["delayL", "delayR", "gainL", "gainR"] as const;
function readMemory(): LrAlignMemory | null {
  try {
    const m = JSON.parse(localStorage.getItem(LR_ALIGN_KEY) ?? "null") as LrAlignMemory | null;
    const ok = (o: LrOutputs | undefined) => !!o && NUM.every((k) => typeof o[k] === "number" && Number.isFinite(o[k]));
    return m && ok(m.set) && ok(m.before) && typeof m.before.on === "boolean" && typeof m.part?.delay === "boolean" && typeof m.profile === "string"
      ? m
      : null;
  } catch {
    return null;
  }
}
function writeMemory(m: LrAlignMemory | null): void {
  try {
    if (m) localStorage.setItem(LR_ALIGN_KEY, JSON.stringify(m));
    else localStorage.removeItem(LR_ALIGN_KEY);
  } catch {
    // tároló nélkül a visszavonás csak a munkamenetig él
  }
}

const pick = (o: LrOutputs): LrOutputs => ({ delayL: o.delayL, delayR: o.delayR, gainL: o.gainL, gainR: o.gainR });

/** A felület szerint most az igazítás van beállítva (a kézi átállítás itt azonnal látszik, a motor azt nem küldi vissza). */
export function lrAlignLive(memory: LrAlignMemory | null): memory is LrAlignMemory {
  const { modules, outstage } = useDspStore.getState();
  return memory !== null && modules.outstage && sameOutputs(outstage, memory.set);
}

/**
 * Visszavonható-e: csak abban a profilban, amelyikben az igazítás készült, és amíg a profil hanglánca nem tartalmazza (mentés után az
 * igazítás a profil része). Különben a gomb egy régi, akár hangosabb állást hozna vissza. A beállítás ilyenkor is él, és a korrekció
 * alkalmazása után is visszaíródik; ezért nem törlődik a jegyzet.
 */
export function lrAlignUndoable(memory: LrAlignMemory | null, doc: PresetsDoc): memory is LrAlignMemory {
  if (!memory || (doc.active ?? "") !== memory.profile) return false;
  const saved = readProfileChain(doc.presets[memory.profile])?.outstage;
  return !saved || !NUM.every((k) => Math.abs((saved[k] ?? 0) - memory.set[k]) <= 0.011);
}
const undoable = (m: LrAlignMemory | null): m is LrAlignMemory => lrAlignUndoable(m, useDspStore.getState().presetsDoc);

/** A függő kérés lezárása (időzítő és figyelés). Csak várakozás közben figyeli a motort: a két tároló betöltése így nem függ egymástól. */
let endWait: (() => void) | null = null;

export const useLrAlignStore = create<LrAlignState>((set, get) => {
  const remember = (memory: LrAlignMemory | null) => {
    writeMemory(memory);
    set({ memory });
  };
  /** `previous`: a kérés előtti jegyzet; ha a motor nem igazolja vissza a kérést, ez marad érvényben, a visszavonással együtt. */
  const wait = (phase: "applying" | "undoing", previous: LrAlignMemory | null) => {
    endWait?.();
    set({ phase });
    const asked = get().memory;
    if (!asked) return;
    // Időtúllépés után is figyel: a késve megérkező visszaigazolás érvényes
    const timer = setTimeout(() => {
      // A felület értéke a motor legutóbb ismert állására áll vissza, hogy a gomb újra nyomható legyen, és ne mutasson nem szóló értéket
      const eo = useDspStore.getState().engineOutstage;
      if (eo) {
        useDspStore.setState((s) => ({
          outstage: { ...s.outstage, ...pick(eo) },
          modules: { ...s.modules, outstage: eo.on },
        }));
      }
      remember(previous);
      set({ phase: "failed" });
    }, LR_ALIGN_CONFIRM_MS);
    const stopWatching = useDspStore.subscribe((s, prev) => {
      const eo = s.engineOutstage;
      if (eo === prev.engineOutstage || !eo) return;
      if (phase === "applying" ? !eo.on || !sameOutputs(eo, asked.set) : !sameOutputs(eo, asked.before)) return;
      endWait?.();
      remember(phase === "undoing" ? null : asked);
      if (phase === "undoing") set({ check: null });
      set({ phase: "idle" });
    });
    endWait = () => {
      clearTimeout(timer);
      stopWatching();
      endWait = null;
    };
    askEngineState();
  };
  return {
    memory: readMemory(),
    phase: "idle",
    check: null,
    skipped: null,

    apply: (wanted, part) => {
      // Csak a négy érték: a polaritás és a dither a felhasználóé, azt az újraállítás nem hozhatja vissza
      const next = pick(wanted);
      const dsp = useDspStore.getState();
      const { memory } = get();
      // Újraigazításnál a „gomb előtti” állás az első igazítás előtti marad
      const before =
        lrAlignLive(memory) && undoable(memory) ? memory.before : { ...pick(dsp.outstage), on: dsp.modules.outstage };
      remember({ set: next, before, part, profile: dsp.presetsDoc.active ?? "" });
      set({ check: null });
      // Az éppen aktív profilba (lehet fejhallgatóé is) csak a felhasználó mentése teheti be
      withoutChainAutosave(() => {
        dsp.setOutstage(next);
        if (!dsp.modules.outstage) dsp.setModuleEnabled("outstage", true);
      });
      wait("applying", memory);
    },

    undo: () => {
      const { memory } = get();
      if (!lrAlignLive(memory) || !undoable(memory)) return;
      const dsp = useDspStore.getState();
      const { on, ...before } = memory.before;
      const o = dsp.outstage;
      // A modult csak akkor kapcsolja ki, ha a gomb kapcsolta be, és azóta más nem került bele
      withoutChainAutosave(() => {
        if (!on && !o.invertL && !o.invertR && o.dither === 0) dsp.setModuleEnabled("outstage", false);
        dsp.setOutstage(before);
      });
      wait("undoing", memory);
    },

    skip: (key) => set({ skipped: key }),

    reassert: (clearInvert) => {
      const { memory } = get();
      if (!lrAlignLive(memory)) return;
      withoutChainAutosave(() =>
        useDspStore.getState().setOutstage({
          ...memory.set,
          ...(clearInvert?.left ? { invertL: false } : {}),
          ...(clearInvert?.right ? { invertR: false } : {}),
        })
      );
      wait("applying", memory);
    },

    delaysAfterUndo: (snap) => {
      const { memory } = get();
      if (!lrAlignLive(memory)) return snap;
      const back = { delayL: snap.delayL, delayR: snap.delayR };
      // A korrekció a közös késleltetést is nullázta: az visszatér, az igazítás különbsége rákerül
      const delays = memory.part.delay ? delaysOnto(back, memory.set) : back;
      remember({ ...memory, set: { ...memory.set, ...delays }, before: { ...memory.before, ...back } });
      return delays;
    },

    noteVerify: (raw, points) => {
      const { memory } = get();
      // Csak a kör első pontja a hallgatóhely, és csak akkor friss, ha most készült
      const now = points.length === 1 ? pointLr(points[0]) : null;
      if (!raw || !now || !lrAlignLive(memory)) return;
      set({ check: { before: raw, now, set: memory.set } });
    },
  };
});

/** Az élő igazítás nélküli késleltetés (a korrekció előtti pillanatképbe ez kerül, hogy az igazítás ne térjen vissza vele). */
export function delaysWithoutAlign(): { delayL: number; delayR: number } {
  const { memory } = useLrAlignStore.getState();
  const o = lrAlignLive(memory) && undoable(memory) ? memory.before : useDspStore.getState().outstage;
  return { delayL: o.delayL, delayR: o.delayR };
}
