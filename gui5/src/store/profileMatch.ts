/**
 * P15: az aktív profil szól-e. A Részletes szobakorrekció, a „csak betöltés” és más kliens a profil váltása nélkül cseréli
 * a szűrőt; a szűrőprofilba pedig semmi nem mentődik magától. Ilyenkor a választó és az állapotsor nem mondhatja, hogy az
 * aktív profil szól, vagy hogy a módosítás oda mentődik.
 */
import { useMemo } from "react";
import type { PresetIrRef, PresetsDoc } from "@/dsp/presets";
import { useDspStore } from "@/store/dspStore";
import type { IrMetadata } from "@/ws/protocol";

export interface ProfileMismatch {
  /** Mi szól az aktív profil helyett: egy másik szűrő, vagy (szűrőprofil mellett) az Equalizer. */
  playing: "ir" | "eq";
  /** Az a profil, amelyé a szóló szűrő; `null`: nincs profilba mentve. */
  owner: string | null;
}

interface Live {
  hasEngineState: boolean;
  editZone: number;
  modules: { eq: boolean; convolver: boolean };
  ir: IrMetadata | null;
  presetsDoc: PresetsDoc;
}

/** A motor azonosítója dönt; ha nincs (a szűrő nincs a tárban), a név és a méretek. */
function sameIr(ref: PresetIrRef | undefined, ir: IrMetadata): boolean {
  if (!ref) return false;
  if (ir.id) return ref.id === ir.id;
  return ref.name === ir.name && ref.sr === ir.sr && ref.frames === ir.frames && (ref.ch ?? ir.channels) === ir.channels;
}

/** `null`: az aktív profil szól (vagy nincs aktív profil, illetve zóna szerkesztése közben nem dönthető el). */
export function profileMismatch(s: Live): ProfileMismatch | null {
  const { active, presets } = s.presetsDoc;
  const cur = active ? presets[active] : undefined;
  if (!s.hasEngineState || s.editZone > 0 || !cur) return null;
  const ir = s.ir;
  if (s.modules.convolver && ir) {
    if (cur.kind === "ir" && sameIr(cur.ir, ir)) return null;
    const owner = Object.keys(presets).find((n) => presets[n]!.kind === "ir" && sameIr(presets[n]!.ir, ir)) ?? null;
    return { playing: "ir", owner };
  }
  return s.modules.eq && cur.kind === "ir" ? { playing: "eq", owner: null } : null;
}

export function useProfileMismatch(): ProfileMismatch | null {
  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const editZone = useDspStore((s) => s.editZone);
  const modules = useDspStore((s) => s.modules);
  const ir = useDspStore((s) => s.ir);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  return useMemo(
    () => profileMismatch({ hasEngineState, editZone, modules, ir, presetsDoc }),
    [hasEngineState, editZone, modules, ir, presetsDoc]
  );
}
