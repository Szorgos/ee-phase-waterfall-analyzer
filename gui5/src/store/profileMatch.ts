/**
 * P15: az aktív profil szól-e. A Részletes szobakorrekció, a „csak betöltés” és más kliens a profil váltása nélkül cseréli
 * a szűrőt; a szűrőprofilba pedig semmi nem mentődik magától. Ilyenkor a választó és az állapotsor nem mondhatja, hogy az
 * aktív profil szól, vagy hogy a módosítás oda mentődik.
 */
import { useMemo } from "react";
import { bandsSignature, type PresetEntry, type PresetIrRef, type PresetsDoc } from "@/dsp/presets";
import { useDspStore } from "@/store/dspStore";
import type { EqBandPayload, IrMetadata } from "@/ws/protocol";

export interface ProfileMismatch {
  /** Mi szól az aktív profil helyett: egy másik szűrő, vagy (szűrőprofil mellett) az Equalizer. */
  playing: "ir" | "eq";
  /** Az a profil, amelyé a szóló szűrő vagy EQ-sávok; `null`: nincs ilyen. */
  owner: string | null;
  /** Ami szól, profilváltáskor elveszne: egyik profilban sincs meg (üres EQ-nál nincs mit elveszíteni). */
  unsaved: boolean;
}

interface Live {
  hasEngineState: boolean;
  editZone: number;
  modules: { eq: boolean; convolver: boolean };
  ir: IrMetadata | null;
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  presetsDoc: PresetsDoc;
}

/** A motor azonosítója dönt; ha nincs (a szűrő nincs a tárban), a név és a méretek. */
function sameIr(ref: PresetIrRef | undefined, ir: IrMetadata): boolean {
  if (!ref) return false;
  if (ir.id) return ref.id === ir.id;
  return ref.name === ir.name && ref.sr === ir.sr && ref.frames === ir.frames && (ref.ch ?? ir.channels) === ir.channels;
}

/** A szóló EQ-sávok ezé a profilé-e. Az előerősítés nem számít: betöltéskor a túlvezérlés elleni védelem átállíthatja. */
function sameEq(p: PresetEntry, s: Live): boolean {
  if (p.kind === "ir" || !Array.isArray(p.bands)) return false;
  const l = bandsSignature(s.bands), pl = bandsSignature(p.bands);
  const r = s.eqSplit ? bandsSignature(s.bandsR) : l;
  return l === pl && r === (p.eqSplit && p.bandsR ? bandsSignature(p.bandsR) : pl);
}

/**
 * `null`: az aktív profil szól (vagy nincs aktív profil, illetve zóna szerkesztése közben nem dönthető el). Ha a Convolver
 * és az EQ is ki van kapcsolva, semmi nem szól a profil helyett. EQ-profilnál a bekapcsolt EQ dönt: a sávjai abba a
 * profilba mentődnek.
 */
export function profileMismatch(s: Live): ProfileMismatch | null {
  const { active, presets } = s.presetsDoc;
  const cur = active ? presets[active] : undefined;
  if (!s.hasEngineState || s.editZone > 0 || !cur) return null;
  if (cur.kind !== "ir" && s.modules.eq) return null;
  const ir = s.ir;
  if (s.modules.convolver && ir) {
    if (cur.kind === "ir" && sameIr(cur.ir, ir)) return null;
    const owner = Object.keys(presets).find((n) => presets[n]!.kind === "ir" && sameIr(presets[n]!.ir, ir)) ?? null;
    return { playing: "ir", owner, unsaved: owner === null };
  }
  if (!s.modules.eq || cur.kind !== "ir") return null;
  const owner = Object.keys(presets).find((n) => sameEq(presets[n]!, s)) ?? null;
  const empty = s.bands.length === 0 && (!s.eqSplit || s.bandsR.length === 0);
  return { playing: "eq", owner: empty ? null : owner, unsaved: owner === null && !empty };
}

export function useProfileMismatch(): ProfileMismatch | null {
  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const editZone = useDspStore((s) => s.editZone);
  const modules = useDspStore((s) => s.modules);
  const ir = useDspStore((s) => s.ir);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  return useMemo(
    () => profileMismatch({ hasEngineState, editZone, modules, ir, bands, bandsR, eqSplit, presetsDoc }),
    [hasEngineState, editZone, modules, ir, bands, bandsR, eqSplit, presetsDoc]
  );
}
