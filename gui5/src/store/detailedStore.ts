/**
 * Részletes korrekció: a számítás kérése, a kártyák közti választás, az alkalmazás és a hármas meghallgatás
 * (Eredeti / Egyszerű / Részletes).
 *
 * Meghallgatáskor mindkét korrekció szűrőfájlként, a Convolveren szól: így a váltás egyforma úton történik, és a motor a
 * két fájlt azonos becsült hangerőre igazítja. Az „Eredeti” a Convolver meglévő A/B kapcsolója. A próba a lánc előtte
 * lévő állapotát teszi vissza, és a tárból törli a saját fájljait. Ha megszakad (újratöltés, bezárt ablak, elveszett
 * kapcsolat), a böngésző tárolójába írt feljegyzésből a következő csatlakozáskor áll helyre. Kényszerített leállításkor
 * (kilőtt folyamat, áramszünet) a böngésző a feljegyzést elveszítheti: ilyenkor a próba szűrője szól tovább.
 */
import { create } from "zustand";
import {
  detailedBlock,
  detailedSelectable,
  parseDetailedCorrection,
  ROOM_DETAILED_CAP,
  type CorrectionChoice,
  type DetailedBlock,
  type DetailedCorrection,
} from "@/dsp/detailedCorrection";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { translate } from "@/i18n";
import { withoutBidiMarks } from "@/i18n/bidi";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import {
  convolverBlock,
  deleteIrIfUnused,
  NEUTRAL_CONVOLVER,
  switchConvolver,
  quieterParams,
  resetConvolverForTests,
  sameParams,
  takeConvolver,
  type ConvolverSnapshot,
} from "@/store/roomConvolver";
import { registerRoomTrialEnder, useToolsStore, type AppliedDetailed, type RoomCorrectionState } from "@/store/toolsStore";
import type { DetailedIrSavedMessage, DetailedIrVariant, MeasurementErrorMessage, ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export type ListenState = "original" | "simple" | "detailed";
/** A próba hibája vagy akadálya (`res.listen.err.*`). */
export type DetailedActionError = "saveFailed" | "switchFailed";

interface TrialRecord {
  v: 1;
  /** Az ablak azonosítója: a saját, megszakadt próbát azonnal, a másik ablakét csak a jelei elmaradása után zárja le. */
  owner: string;
  beat: number;
  eqOn: boolean;
  eqCompare: boolean;
  conv: ConvolverSnapshot;
  /** A próba szűrőfájljai: a tárbeli azonosító és a név (a motor újraindulása után csak a név ismert). */
  ids: string[];
  names: string[];
}

export const TRIAL_STORAGE_KEY = "aq5.roomTrial";
const OWNER_KEY = "aq5.roomTrialOwner";
const BEAT_MS = 5000;
/** Ennyi ideje nincs jele: az ablak, amelyik a próbát indította, már nem él. */
export const TRIAL_ORPHAN_MS = 15000;
const REQUEST_TIMEOUT_MS = 90000;
const SAVE_TIMEOUT_MS = 20000;

export interface DetailedState {
  status: "idle" | "running" | "ok" | "error";
  error: string | null;
  result: DetailedCorrection | null;
  /** Volt már eredmény, de a mérés vagy a cél azóta megváltozott. */
  outdated: boolean;
  choice: CorrectionChoice;
  /** Folyamatban lévő mentés és betöltés (alkalmazás vagy a próba első indítása). */
  busy: boolean;
  actionError: DetailedActionError | null;
  /** Mi szól a próbában; `null`: nincs próba. */
  listening: ListenState | null;

  request: () => boolean;
  choose: (c: CorrectionChoice) => void;
  apply: () => Promise<boolean>;
  listen: (s: ListenState) => Promise<void>;
  /** A próba vége; a visszaadott ígéret a lánc teljes visszaállásakor teljesül. `null`: nem futott próba. */
  endListening: () => Promise<void> | null;
  /** A próba lezárása visszaállítás nélkül: közben a felhasználó maga állította át a láncot. */
  abandonListening: () => void;
  ingestServerMessage: (msg: ServerMessage) => void;
  /** Megszakadt a kapcsolat: a motor kliensenként őrzi a szűrőket, az újracsatlakozás után újra kell kérni. */
  onDisconnected: () => void;
}

let seq = 0;
let pending: { req: string; timer: ReturnType<typeof setTimeout>; done: Array<(ok: boolean) => void> } | null = null;
/** A mostani kapcsolaton megkaptuk-e a választ (csak ekkor van mit menteni). */
let served = false;
let trial: TrialRecord | null = null;
/** A motor állapota már a próba szűrőjét mutatta: innentől az eltérés azt jelenti, hogy más vette át a láncot. */
let trialSeen = false;

let files: Partial<Record<DetailedIrVariant, AppliedDetailed>> = {};
let beatTimer: ReturnType<typeof setInterval> | null = null;
let orphanChecked = false;
const saves = new Map<DetailedIrVariant, (m: DetailedIrSavedMessage | null) => void>();

function ownerId(): string {
  try {
    let id = sessionStorage.getItem(OWNER_KEY);
    if (!id) {
      id = `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 10)}`;
      sessionStorage.setItem(OWNER_KEY, id);
    }
    return id;
  } catch {
    return "ablak";
  }
}

function writeTrial(t: TrialRecord | null): void {
  try {
    if (t) localStorage.setItem(TRIAL_STORAGE_KEY, JSON.stringify(t));
    else localStorage.removeItem(TRIAL_STORAGE_KEY);
  } catch {
    // tároló nélkül a megszakadt próba nem állítható helyre magától; az ablakon belüli befejezés működik
  }
}

function readTrial(): TrialRecord | null {
  try {
    const t = JSON.parse(localStorage.getItem(TRIAL_STORAGE_KEY) ?? "null") as TrialRecord | null;
    return t && t.v === 1 && t.conv && t.conv.params && Array.isArray(t.ids) && Array.isArray(t.names) ? t : null;
  } catch {
    return null;
  }
}

/** A mérés és a cél, amelyre a válasz szól; ha változik, az eredmény elavult. */
function basisOf(r: RoomCorrectionState): string {
  return JSON.stringify([
    r.points.map((p) => [p.id, Boolean(p.has_ir)]),
    r.result?.channel,
    r.result?.cal_id ?? null,
    r.result?.cal_file ?? null,
    r.target,
    r.bassDb,
    r.trebleDb,
    r.kneeHz,
    r.smoothing,
    r.loadedFromFile,
  ]);
}
let basis = "";

/** A próba szűrője szól-e a motorban (a motor legutóbbi állapota szerint). */
function trialIsLive(t: TrialRecord): boolean {
  const { modules, ir } = useDspStore.getState();
  if (!modules.convolver || !ir) return false;
  return ir.id ? t.ids.includes(ir.id) : t.names.includes(ir.name);
}

/**
 * A lánc visszaállítása a próba előtti állapotra, utána a próba fájljainak törlése. `false`: a motor nem igazolta vissza a
 * felhasználó szűrőjét; ekkor a halkabb beállítás marad, és a feljegyzés is, a következő csatlakozáshoz.
 */
async function restoreTrial(t: TrialRecord): Promise<boolean> {
  const ok = await switchConvolver({
    params: t.conv.params,
    irId: t.conv.ir?.id ?? null,
    on: t.conv.on,
    eqOn: t.eqOn,
    compare: t.conv.compare,
    ours: false,
  });
  if (t.eqOn && t.eqCompare) useDspStore.getState().setModuleCompare("eq", true);
  const applied = useToolsStore.getState().room.appliedDetailed?.id;
  for (const id of t.ids) deleteIrIfUnused(id, [applied, t.conv.ir?.id]);
  if (ok) writeTrial(null);
  return ok;
}

function dropTrial(): void {
  trial = null;
  trialSeen = false;
  files = {};
  if (beatTimer) clearInterval(beatTimer);
  beatTimer = null;
}

export const useDetailedStore = create<DetailedState>((set, get) => {
  /** Szűrőfájl mentése a motor tárába. Új kapcsolat után a motor előbb újra kiszámolja ugyanazt. */
  const saveFile = async (variant: DetailedIrVariant): Promise<AppliedDetailed | null> => {
    const have = files[variant];
    if (have) return have;
    const d = get().result;
    if (!d) return null;
    if (!served) {
      const ok = await new Promise<boolean>((resolve) => {
        if (!pending) get().request();
        if (pending) pending.done.push(resolve);
        else resolve(false);
      });
      if (!ok || !get().result) return null;
    }
    const name = withoutBidiMarks(
      translate(useAppStore.getState().lang, variant === "detailed" ? "res.det.fileName" : "res.det.fileNameSimple")
    );
    const saved = await new Promise<DetailedIrSavedMessage | null>((resolve) => {
      const timer = setTimeout(() => {
        saves.delete(variant);
        resolve(null);
      }, SAVE_TIMEOUT_MS);
      saves.set(variant, (m) => {
        clearTimeout(timer);
        saves.delete(variant);
        resolve(m);
      });
      if (!sendEngineMessage({ type: "measurement_ir_save", variant, name })) saves.get(variant)!(null);
    });
    if (!saved) return null;
    const f: AppliedDetailed = { id: saved.id, name, sr: saved.sr, frames: saved.frames, gainCostDb: get().result?.gainCostDb ?? 0 };
    files[variant] = f;
    if (trial && !trial.ids.includes(f.id)) {
      trial.ids.push(f.id);
      trial.names.push(name);
      writeTrial(trial);
    }
    return f;
  };

  const ownIds = () => [useToolsStore.getState().room.appliedDetailed?.id];

  /** A próba lezárása. `restore: false`: közben más vette át a láncot, csak a próba nyomait takarítjuk el. */
  const finish = async (restore: boolean): Promise<void> => {
    const t = trial;
    if (!t) return;
    dropTrial();
    set({ listening: null, busy: restore });
    if (restore) {
      const ok = await restoreTrial(t);
      set({ busy: false, ...(ok ? {} : { actionError: "switchFailed" as const }) });
      return;
    }
    const live = useDspStore.getState();
    if (live.modules.convolver) {
      // Más szűrőt töltöttek be: az marad. Ha a beállítás még a próbáé, a felhasználóé jön vissza, de a saját szűrőjéhez
      // állított erősítése az idegen szűrőt nem emelheti
      if (sameParams(live.convolver, NEUTRAL_CONVOLVER)) {
        const own = t.conv.ir !== null && live.ir?.id === t.conv.ir.id;
        live.setConvolver(own ? { ...t.conv.params } : quieterParams(t.conv.params, live.convolver));
      }
      if (live.ab.conv) live.setModuleCompare("conv", false);
    } else await switchConvolver({ params: t.conv.params, irId: t.conv.ir?.id ?? null, on: false, ours: false });
    for (const id of t.ids) deleteIrIfUnused(id, [useToolsStore.getState().room.appliedDetailed?.id, t.conv.ir?.id]);
    writeTrial(null);
  };

  return {
    status: "idle",
    error: null,
    result: null,
    outdated: false,
    choice: "simple",
    busy: false,
    actionError: null,
    listening: null,

    request: () => {
      if (pending) return false;
      const { room } = useToolsStore.getState();
      const block = blockNow();
      if (block || !room.result || seriesUsesPhoneMic(room.result) || !hasDetailedCap()) return false;
      const req = `rk${++seq}_${Date.now().toString(36)}`;
      if (!sendEngineMessage({ type: "analysis_request", kind: "detailed_correction", req })) {
        set({ status: "error", error: "NOT_SENT" });
        return false;
      }
      basis = basisOf(room);
      const settle = (ok: boolean) => {
        const p = pending;
        pending = null;
        if (p) clearTimeout(p.timer);
        p?.done.forEach((f) => f(ok));
      };
      pending = {
        req,
        done: [],
        timer: setTimeout(() => {
          if (pending?.req !== req) return;
          set({ status: "error", error: "TIMEOUT" });
          settle(false);
        }, REQUEST_TIMEOUT_MS),
      };
      // Az újrakérésnél (új kapcsolat) a már látható eredmény marad
      set((s) => ({ status: "running", error: null, outdated: s.result ? false : s.outdated }));
      return true;
    },

    choose: (choice) => {
      if (choice === "detailed" && !detailedSelectable(get().result)) return;
      set({ choice, actionError: null });
    },

    apply: async () => {
      if (get().busy || !detailedSelectable(get().result)) return false;
      await finish(true);
      if (convolverBlock(useDspStore.getState().ir)) return false; // a gomb le van tiltva, okkal
      set({ busy: true, actionError: null });
      const at = basis;
      const f = await saveFile("detailed");
      files = {};
      if (!f || at !== basis || !get().result) {
        if (f) deleteIrIfUnused(f.id, ownIds());
        set({ busy: false, actionError: "saveFailed" });
        return false;
      }
      const ok = await useToolsStore.getState().applyRoomDetailed(f);
      if (!ok) deleteIrIfUnused(f.id, ownIds());
      set({ busy: false, ...(ok ? {} : { actionError: "switchFailed" as const }) });
      return ok;
    },

    listen: async (s) => {
      if (get().busy || get().listening === s || !get().result) return;
      if (s === "detailed" && !detailedSelectable(get().result)) return;
      const dsp = useDspStore.getState();
      if (!trial) {
        if (convolverBlock(dsp.ir)) return; // a három állás le van tiltva, okkal
        trial = {
          v: 1,
          owner: ownerId(),
          beat: Date.now(),
          eqOn: dsp.modules.eq,
          eqCompare: dsp.ab.eq,
          conv: takeConvolver(),
          ids: [],
          names: [],
        };
        // Előbb a feljegyzés, utána az első változtatás: a megszakadt próba így mindig visszaállítható
        writeTrial(trial);
        beatTimer = setInterval(() => {
          if (!trial) return;
          trial.beat = Date.now();
          writeTrial(trial);
        }, BEAT_MS);
      }
      const mine = trial;
      set({ busy: true, actionError: null });
      // Az „Eredeti” is a Convolveren át szól (a motor A/B kapcsolójával), ezért kell hozzá egy betöltött szűrő
      const variant: DetailedIrVariant = s === "original" ? (get().listening === "detailed" ? "detailed" : "simple") : s;
      const f = await saveFile(variant);
      if (trial !== mine) return; // közben lezárult (mérés indult, elment a kapcsolat, más oldalra lépett)
      const ok =
        f !== null && (await switchConvolver({ params: NEUTRAL_CONVOLVER, irId: f.id, on: true, compare: s === "original", ours: true }));
      if (trial !== mine) return;
      if (!ok) {
        await finish(true);
        set({ actionError: f ? "switchFailed" : "saveFailed" });
        return;
      }
      trialSeen = true; // a cserét a motor állapota igazolta vissza
      set({ busy: false, listening: s });
      if (!trialIsLive(mine)) void finish(false); // amíg a szűrő elkészülését vártuk, más vette át a láncot: az övé marad
    },

    endListening: () => (trial ? finish(true) : null),
    abandonListening: () => void finish(false),

    ingestServerMessage: (msg) => {
      if (msg.type === "analysis_result" && (msg as { kind?: string }).kind === "detailed_correction") {
        const m = msg as { req?: string; detailed?: unknown };
        if (!pending || m.req !== pending.req) return;
        const p = pending;
        pending = null;
        clearTimeout(p.timer);
        const parsed = parseDetailedCorrection(m.detailed);
        served = parsed !== null;
        if (parsed) {
          // Az első eredménynél az ajánlott kártya van kiválasztva; az újrakérés a felhasználó választását nem írja át
          const fresh = get().result === null;
          const selectable = detailedSelectable(parsed);
          set((s) => ({
            status: "ok",
            error: null,
            result: parsed,
            outdated: false,
            choice: !selectable ? "simple" : fresh ? (parsed.advice === "detailed" ? "detailed" : "simple") : s.choice,
          }));
        } else set({ status: "error", error: "BAD_DATA", result: null });
        p.done.forEach((f) => f(parsed !== null));
        return;
      }
      if (msg.type === "measurement_error") {
        const m = msg as MeasurementErrorMessage & { variant?: string };
        if (pending && m.step_id === "analysis_detailed_correction" && (!m.req || m.req === pending.req)) {
          const p = pending;
          pending = null;
          clearTimeout(p.timer);
          set({ status: "error", error: m.error || "ERROR" });
          p.done.forEach((f) => f(false));
        } else if (m.variant === "detailed" || m.variant === "simple") saves.get(m.variant)?.(null);
        return;
      }
      if (msg.type === "measurement_ir_saved") {
        const v = (msg as { variant?: string }).variant;
        if (v === "detailed" || v === "simple") saves.get(v)?.(msg as unknown as DetailedIrSavedMessage);
        return;
      }
      if (msg.type === "state") {
        const zone = (msg as { zone?: unknown }).zone;
        if (typeof zone === "number" && zone !== 0) return;
        recoverTrial();
        if (trial && get().listening !== null && !get().busy) {
          if (trialIsLive(trial)) trialSeen = true;
          else if (trialSeen) void finish(false); // másik ablak, telefon vagy profilváltás vette át a láncot: az övé marad
        }
      }
    },

    onDisconnected: () => {
      served = false;
      orphanChecked = false;
      if (pending) {
        const p = pending;
        pending = null;
        clearTimeout(p.timer);
        set({ status: get().result ? "ok" : "idle" });
        p.done.forEach((f) => f(false));
      }
      for (const f of [...saves.values()]) f(null);
      // A próba feljegyzése megmarad: a következő csatlakozás első állapota után áll helyre a lánc
      if (trial) {
        dropTrial();
        set({ listening: null, busy: false });
      }
    },
  };
});

export function hasDetailedCap(): boolean {
  return useDspStore.getState().caps.includes(ROOM_DETAILED_CAP);
}

function blockNow(): DetailedBlock | null {
  const { room } = useToolsStore.getState();
  return detailedBlock({
    connected: useAppStore.getState().connectionPhase === "connected",
    measuring: room.sweepRunning || room.levelCheckRunning,
    fromFile: room.loadedFromFile,
    result: room.result,
    points: room.points,
  });
}

/** Egy megszakadt próba nyomában a lánc visszaállítása: a sajáté azonnal, másik ablaké csak ha az már nem él. */
function recoverTrial(): void {
  if (orphanChecked) return;
  orphanChecked = true; // futó próba mellett is: a saját feljegyzésünk a befejezésig nem árva
  if (trial) return;
  const t = readTrial();
  if (!t) return;
  const run = () => {
    if (trial) return;
    if (trialIsLive(t)) {
      void restoreTrial(t);
      return;
    }
    writeTrial(null);
    const ir = useDspStore.getState().ir;
    if (ir?.id && t.ids.includes(ir.id)) {
      // A szűrőnk be van töltve, de nem szól (a bekapcsolás előtt szakadt meg, vagy a felhasználó kapcsolta ki): a
      // Convolver a felhasználó szűrőjét és beállítását kapja vissza, a kapcsolókhoz nem nyúl
      void switchConvolver({ params: t.conv.params, irId: t.conv.ir?.id ?? null, on: false, ours: false }).then(() => {
        for (const id of t.ids) deleteIrIfUnused(id, [useToolsStore.getState().room.appliedDetailed?.id, t.conv.ir?.id]);
      });
      return;
    }
    // A próba már nem szól (a befejezés még kiment, vagy azóta más állította a láncot): csak a fájljait törli
    for (const id of t.ids) deleteIrIfUnused(id, [useToolsStore.getState().room.appliedDetailed?.id, t.conv.ir?.id]);
  };
  if (t.owner === ownerId()) run();
  else
    setTimeout(() => {
      const now = readTrial();
      if (now && now.owner === t.owner && now.beat === t.beat) run();
    }, TRIAL_ORPHAN_MS);
}

/** Melyik kártya van érvényben a felületen: eredmény nélkül az, amelyik alkalmazva van. */
export function effectiveChoice(
  d: Pick<DetailedState, "result" | "choice">,
  room: Pick<RoomCorrectionState, "applied" | "appliedDetailed">
): CorrectionChoice {
  if (d.result) return d.choice;
  return room.applied && room.appliedDetailed ? "detailed" : "simple";
}

/** A feliratkozások indítása (a munkamenettel együtt); a visszaadott függvény leállítja. */
export function startDetailedCorrection(): () => void {
  registerRoomTrialEnder(() => useDetailedStore.getState().endListening());

  // Ha a mérés vagy a cél megváltozik, a számítás már nem erre szól: a kártya ezt mondja, és a próba véget ér
  const offRoom = useToolsStore.subscribe((s, prev) => {
    if (s.room === prev.room) return;
    const d = useDetailedStore.getState();
    if (!d.result && !pending) return;
    if (basisOf(s.room) === basis) return;
    void d.endListening();
    basis = basisOf(s.room);
    served = false;
    if (pending) {
      const p = pending;
      pending = null;
      clearTimeout(p.timer);
      p.done.forEach((f) => f(false));
    }
    useDetailedStore.setState({ status: "idle", error: null, result: null, outdated: s.room.result !== null, choice: "simple" });
  });

  // A felhasználó a próba alatt maga kapcsolta be az EQ-t vagy kapcsolta ki a Convolvert: az ő beállítása marad
  const offDsp = useDspStore.subscribe((s, prev) => {
    if (s.modules === prev.modules || !trial || s.modules.convolver) return;
    const d = useDetailedStore.getState();
    if (d.listening !== null && !d.busy) d.abandonListening();
  });

  // Az oldal bezárásakor a próba is véget ér. A feljegyzés marad: ha az üzenet már nem ment ki, a következő betöltés
  // állítja vissza a láncot
  const onHide = () => {
    if (!trial) return;
    void restoreTrial(trial); // csak a biztonságos első lépés megy ki; a végleges erősítést a következő betöltés állítja be
    dropTrial();
  };
  window.addEventListener("pagehide", onHide);
  return () => {
    offRoom();
    offDsp();
    window.removeEventListener("pagehide", onHide);
    registerRoomTrialEnder(() => null);
  };
}
/** Csak teszthez: új lapbetöltés. */
export function resetDetailedForTests(): void {
  if (pending) clearTimeout(pending.timer);
  pending = null;
  served = false;
  dropTrial();
  resetConvolverForTests();
  orphanChecked = false;
  saves.clear();
  basis = "";
  useDetailedStore.setState({
    status: "idle",
    error: null,
    result: null,
    outdated: false,
    choice: "simple",
    busy: false,
    actionError: null,
    listening: null,
  });
}
