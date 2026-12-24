/**
 * Részletes korrekció és meghallgatás: a Convolver állapotának elmentése és a szűrő cseréje hallásvédelemmel. Csak
 * meglévő üzenetek mennek (`set_convolver`, `set_module_*`, `set_conv_compare`, `ir_select`, `clear_ir`, `ir_delete`).
 *
 * Miért nem elég egyszerűen átállítani: a felhasználó szűrője és a beállítása összetartozik. Egy nagyon halk szűrőhöz
 * tartozó +20 dB-es erősítés a mi szűrőnkön, vagy egy nagyon hangos szűrő a rá állított halkítás nélkül teljes erővel
 * szólna. Ezért a csere lépései (`switchConvolver`) közben semmi sem hangosabb a két végállapotnál:
 *  - ha a Convolver eddig nem szólt: előbb a szűrő töltődik be (ez nem hallható, az EQ vagy a nyers jel szól tovább), és
 *    csak a motor visszajelzése után kapcsol be. Fordítva a betöltésig a nyers jel szólna, az EQ halkítása nélkül;
 *  - ha szólt, és utána is szól: az erősítések a régi és az új érték közül a kisebbre állnak, aztán jön a szűrő, a
 *    visszajelzés után pedig a végleges beállítás;
 *  - ha utána már nem szól: előbb kikapcsol (az EQ-ra váltás egyetlen üzenet), utána a szűrő.
 * Ha a visszajelzés elmarad, a halkabb köztes állapot marad; a végleges beállítás akkor megy ki, amikor a motor válaszol.
 * A motor a betöltés és a megszólalás közti időben a régi szűrőt a régi szintjeivel játssza (aether_chain.hpp).
 */
import { heldIrIfLive, useDspStore } from "@/store/dspStore";
import type { ConvolverParams, IrMetadata, ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

export interface ConvolverSnapshot {
  on: boolean;
  /** Az A/B „eredeti” állása (a Convolveré). */
  compare: boolean;
  params: ConvolverParams;
  /** A betöltött szűrő a tárban lévő azonosítójával; `null`: nem volt betöltve. */
  ir: { id: string; name: string } | null;
}

/** A korrekciós szűrő csak ezzel szól úgy, ahogy a görbe mutatja. A szűrőfájljaink sehol nem emelnek 0 dB fölé. */
export const NEUTRAL_CONVOLVER: ConvolverParams = {
  irWidth: 100,
  autogain: false,
  dry: -100,
  wet: 0,
  inputGain: 0,
  outputGain: 0,
};

export const CONV_PENDING_KEY = "aq5.convPending";
/**
 * `timeoutMs`: ennyi ideig várunk arra, hogy a motor állapota az új szűrőt mutassa. `settleMs`: a végleges beállítás a
 * visszajelzés után ennyivel megy ki (a Windowsos plugin a szűrőt és a beállítást külön olvassa). `buildMs`: a motor a
 * szűrőt a háttérben építi meg, a bekapcsolás vagy a végleges beállítás után is, és csak a hibát jelzi (`ir.failed`,
 * legfeljebb fél másodperccel az építés után): ennyi ideig figyeljük, mielőtt a csere sikeresnek számít. A teszt rövidíti.
 */
export const switchTiming = { timeoutMs: 5000, settleMs: 150, buildMs: 1500 };

const GAINS = ["dry", "wet", "inputGain", "outputGain"] as const;
const irIdOf = (ir: IrMetadata | null): string | null => (ir?.id ? ir.id : null);
/** A motor két tizedesre kerekítve küldi vissza az értékeket. */
export const sameParams = (a: ConvolverParams, b: ConvolverParams): boolean =>
  (Object.keys(a) as Array<keyof ConvolverParams>).every((k) => Math.abs(Number(a[k]) - Number(b[k])) < 0.02);
const profileUsesIr = (id: string): boolean =>
  Object.values(useDspStore.getState().presetsDoc.presets).some((p) => p.ir?.id === id);

/** A `base` beállítás, de egyik erősítése sem nagyobb a másikénál. */
export function quieterParams(base: ConvolverParams, other: ConvolverParams): ConvolverParams {
  const out = { ...base };
  for (const k of GAINS) out[k] = Math.min(base[k], other[k]);
  return out;
}

/** Az automatikus szint legfeljebb 0 dB-ig emel; a szűrőfájljaink csúcsa ettől ennél kevesebbre van. */
const AUTOGAIN_CUT_DB = 12;

/**
 * Csere közben a mi szűrőnk rövid ideig a felhasználó szélességével és automatikus szintjével is szólhat. Ezeket előbb
 * semlegesre állítani nem lehet: a felhasználó szűrője szólna nélkülük, ismeretlen szinten. Helyette ennyivel halkabb a
 * köztes állapot. Szélesség: a motor a másik csatorna x = (1 − w) / (1 + w) részét adja hozzá, tehát legfeljebb 1 + |x|.
 */
export function bridgeCutDb(user: ConvolverParams): number {
  const w = Math.max(0, user.irWidth) / 100;
  const widthDb = 20 * Math.log10(1 + Math.abs((1 - w) / (1 + w)));
  return Math.ceil(widthDb - 0.01) + (user.autogain ? AUTOGAIN_CUT_DB : 0);
}

interface Pending {
  irId: string | null;
  /** A csere előtti és a köztes beállítás. */
  from: ConvolverParams;
  stage: ConvolverParams;
  target: ConvolverParams;
  wasOn: boolean;
  /** A visszajelzés után kapcsol be (eddig nem szólt). */
  turnOn: boolean;
  compare: boolean;
  /** Letelt a várakozás; a végleges beállítás akkor megy ki, ha a motor mégis válaszol. */
  late: boolean;
  seen: boolean;
  /** A végleges beállítás kiment; már csak az derülhet ki, hogy a motorban elkészült-e a szűrő. */
  building: boolean;
  /** A hívó megvárja-e, hogy a szűrő elkészül-e. */
  awaitBuild: boolean;
  timer: ReturnType<typeof setTimeout>;
  done: (ok: boolean) => void;
}
/** Folyamatban lévő csere: a végleges beállítás még nem ment ki, vagy (`building`) az eredménye még nem ismert. */
let pending: Pending | null = null;

function writePending(p: { irId: string | null; stage: ConvolverParams; target: ConvolverParams } | null): void {
  try {
    if (p) localStorage.setItem(CONV_PENDING_KEY, JSON.stringify(p));
    else localStorage.removeItem(CONV_PENDING_KEY);
  } catch {
    // tároló nélkül egy félbemaradt csere után a halkabb beállítás marad
  }
}

/** A függő csere lezárása a végleges beállítás nélkül (új csere, elveszett kapcsolat, időtúllépés). */
function dropPending(ok: boolean): void {
  const p = pending;
  pending = null;
  if (!p) return;
  clearTimeout(p.timer);
  p.done(ok);
}

export function takeConvolver(): ConvolverSnapshot {
  const d = useDspStore.getState();
  const id = pending ? pending.irId : irIdOf(d.ir);
  return {
    on: d.modules.convolver,
    compare: d.ab.conv,
    // Csere közben a felület a köztes, halkabb beállítást látja; a felhasználóé a végleges
    params: { ...(pending ? pending.target : d.convolver) },
    ir: id ? { id, name: d.ir?.name ?? "" } : null,
  };
}

/**
 * Miért nem tölthető vissza a mostani szűrő, ha a helyére másik kerül; `null`: visszatölthető. A motor csak akkor ad
 * azonosítót, ha a szűrő a tárában van (`state.ir.id`), akár hivatkozik rá profil, akár nem. A csak betöltött szűrő
 * elveszne, ezért addig nincs próba és alkalmazás: `unsavedIr`: innen menthető; `unsavedIrNoData`: másik felület töltötte
 * be, a mintái itt nincsenek meg.
 */
export type ConvolverBlock = "unsavedIr" | "unsavedIrNoData";
export function convolverBlock(ir: IrMetadata | null): ConvolverBlock | null {
  if (!ir || irIdOf(ir) !== null) return null;
  return heldIrIfLive(ir) ? "unsavedIr" : "unsavedIrNoData";
}

export interface ConvolverTarget {
  params: ConvolverParams;
  /** A tárbeli szűrő; `null`: nincs betöltött szűrő. */
  irId: string | null;
  on: boolean;
  /** Az EQ be- vagy kikapcsolva (a kettő kizárja egymást); ha hiányzik, az EQ-hoz nem nyúl. */
  eqOn?: boolean;
  compare?: boolean;
  /** A mi szűrőfájlunk (0 dB fölé nem emel); különben a felhasználóé, a saját beállításával. */
  ours: boolean;
  /** `false`: a hívónak elég, hogy a végleges beállítás kiment, az építés eredményét nem várja meg. */
  awaitBuild?: boolean;
}

/**
 * A Convolver szűrőjének, beállításának és kapcsolójának cseréje. `true`: a végleges beállítás is életbe lépett, és a motor
 * `switchTiming.buildMs` ideig nem jelzett építési hibát. `false`: a motor nem igazolta vissza az új szűrőt, közben másik
 * csere indult (ekkor a halkabb, köztes állapot marad), vagy a végleges beállítással nem készült el a szűrő.
 */
export function switchConvolver(t: ConvolverTarget): Promise<boolean> {
  const cur = useDspStore.getState();
  const now = () => useDspStore.getState();
  const from = cur.convolver;
  const wasOn = cur.modules.convolver;
  const id = irIdOf(cur.ir);
  // Folyamatban lévő csere mellett nem tudni, melyik szűrő van a motorban: a kért szűrő mindenképp újra megy
  const irChanges = (pending !== null && !pending.building) || id !== t.irId || (t.irId === null && cur.ir !== null);
  dropPending(false);
  writePending(null);

  if (!t.on) {
    // Az EQ bekapcsolása ugyanabban a lépésben kapcsolja ki a Convolvert: közben a nyers jel nem szólal meg
    if (t.eqOn && !now().modules.eq) cur.setModuleEnabled("eq", true);
    if (now().modules.convolver) cur.setModuleEnabled("convolver", false);
    // Az EQ-ra váltáskor a motorban a Convolver A/B állása megmarad: a következő bekapcsoláskor az „eredeti” szólna
    if (cur.ab.conv) cur.setModuleCompare("conv", false);
    if (t.eqOn === false && now().modules.eq) cur.setModuleEnabled("eq", false);
  }
  const compare = t.on && t.compare === true;
  const turnOn = t.on && !wasOn;

  let stage = t.params;
  if (irChanges) {
    stage = quieterParams(t.ours && !turnOn ? from : t.params, t.ours && !turnOn ? t.params : from);
    if (t.on && wasOn) stage.outputGain = Math.max(-36, stage.outputGain - bridgeCutDb(t.ours ? from : t.params));
  }
  if (!sameParams(from, stage)) cur.setConvolver({ ...stage });
  if (wasOn && now().ab.conv !== compare) cur.setModuleCompare("conv", compare);
  const awaitBuild = t.on && t.irId !== null && t.awaitBuild !== false; // szűrő nélkül nincs mit építeni
  if (!irChanges) {
    if (turnOn) turnConvolverOn(compare);
    // Ugyanaz a szűrő: a motor csak bekapcsoláskor, illetve más szélességnél vagy automatikus szintnél építi újra
    const rebuilds = turnOn || from.irWidth !== t.params.irWidth || from.autogain !== t.params.autogain;
    if (!awaitBuild || !rebuilds) return Promise.resolve(!t.on || !now().ir?.failed);
  }

  return new Promise<boolean>((resolve) => {
    const mine: Pending = {
      irId: t.irId,
      from: { ...from },
      stage: { ...stage },
      target: { ...t.params },
      wasOn,
      turnOn,
      compare,
      late: false,
      seen: false,
      building: false,
      awaitBuild,
      done: resolve,
      timer: setTimeout(() => {
        // Nem jött meg az új szűrő: a halkabb állapot marad, hangosabbra csak a motor válasza után engedjük
        if (pending !== mine) return;
        mine.late = true;
        mine.done(false);
      }, switchTiming.timeoutMs),
    };
    pending = mine;
    if (!irChanges) {
      watchBuild(mine);
      return;
    }
    if (!sameParams(stage, t.params)) writePending({ irId: t.irId, stage, target: t.params });
    if (!sendEngineMessage(t.irId ? { type: "ir_select", id: t.irId } : { type: "clear_ir" })) dropPending(false);
  });
}

/** Bekapcsolás: az EQ-t a motor ugyanabban a lépésben kapcsolja ki. */
function turnConvolverOn(compare: boolean): void {
  const d = useDspStore.getState();
  d.setModuleEnabled("convolver", true);
  if (compare) d.setModuleCompare("conv", true);
}

/** A végleges beállítás kiment: a csere akkor sikeres, ha a motor az építés idejében nem jelez hibát (`convolverIngest`). */
function watchBuild(p: Pending): void {
  p.building = true;
  p.seen = true;
  clearTimeout(p.timer);
  p.timer = setTimeout(() => {
    if (pending === p) dropPending(!useDspStore.getState().ir?.failed);
  }, switchTiming.buildMs);
}

function finishPending(p: Pending): void {
  if (pending !== p) return;
  const d = useDspStore.getState();
  // Késői válasznál, ha a felhasználó közben maga állított a beállításon, az övé marad
  if ((!p.late || sameParams(d.convolver, p.stage)) && !sameParams(d.convolver, p.target)) d.setConvolver({ ...p.target });
  if (p.turnOn && !p.late) turnConvolverOn(p.compare);
  writePending(null);
  if (p.awaitBuild && !p.late) watchBuild(p);
  else dropPending(true);
}

/** A motor nem tudta betölteni a kért szűrőt: az előző van bent, az a saját beállításával szól tovább. */
function rejectPending(p: Pending, previousLoaded: boolean): void {
  if (previousLoaded) {
    const d = useDspStore.getState();
    // Az `ir_missing`-re a felület KI-t mutatna, de a motorban a Convolver bekapcsolva maradt
    if (p.wasOn && !d.modules.eq)
      useDspStore.setState((s) => ({ modules: { ...s.modules, convolver: true } }));
    if (!sameParams(d.convolver, p.from)) d.setConvolver({ ...p.from });
    writePending(null);
  }
  dropPending(false);
}
let checkedStored = false;

/** A motor (fő zónás) állapota után: a várt szűrő van-e betöltve; ekkor mehet ki a végleges beállítás. */
export function convolverIngest(msg: ServerMessage): void {
  if (msg.type === "ir_missing") {
    if (pending && !pending.seen && String((msg as { id?: unknown }).id ?? "") === pending.irId) rejectPending(pending, true);
    return;
  }
  if (msg.type !== "state") return;
  const zone = (msg as { zone?: unknown }).zone;
  if (typeof zone === "number" && zone !== 0) return;
  const d = useDspStore.getState();
  if (!checkedStored) {
    checkedStored = true;
    if (!pending) resumeStored();
  }
  const p = pending;
  if (!p || irIdOf(d.ir) !== p.irId) return;
  if (d.ir?.failed) {
    // A szűrőből nem készült konvolver: a hívó állít vissza (ha a végleges beállítás még nem ment ki, a halkabb marad)
    rejectPending(p, false);
    return;
  }
  if (p.seen) return;
  if ((msg as { ir?: unknown }).ir === undefined) return; // ez az üzenet nem a szűrőről szól
  p.seen = true;
  clearTimeout(p.timer);
  p.timer = setTimeout(() => finishPending(p), switchTiming.settleMs);
}

/** Egy bezárt ablak félbemaradt cseréje: ha a motor még a köztes beállításon áll a várt szűrővel, a végleges megy ki. */
function resumeStored(): void {
  let s: { irId: string | null; stage: ConvolverParams; target: ConvolverParams } | null = null;
  try {
    s = JSON.parse(localStorage.getItem(CONV_PENDING_KEY) ?? "null");
  } catch {
    s = null;
  }
  if (!s || !s.stage || !s.target) return;
  writePending(null);
  const d = useDspStore.getState();
  if (irIdOf(d.ir) === s.irId && sameParams(d.convolver, s.stage)) d.setConvolver({ ...s.target });
}

export function convolverDisconnected(): void {
  checkedStored = false;
  // Építés közben a szűrő már a motorban van, a végleges beállítással: hiba nélkül a csere érvényes marad (visszavonható)
  dropPending(pending?.building === true);
}

/** A tárból törli a szűrőfájlt, ha egyetlen profil sem hivatkozik rá, és a `keep` között sincs. */
export function deleteIrIfUnused(id: string, keep: ReadonlyArray<string | null | undefined> = []): void {
  if (!id || keep.includes(id) || profileUsesIr(id)) return;
  sendEngineMessage({ type: "ir_delete", id });
}

/** Csak teszthez: új lapbetöltés. */
export function resetConvolverForTests(): void {
  if (pending) clearTimeout(pending.timer);
  pending = null;
  checkedStored = false;
}
