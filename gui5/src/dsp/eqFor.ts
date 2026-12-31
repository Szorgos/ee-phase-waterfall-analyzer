/**
 * Melyik célgörbéhez készült egy kész fejhallgató-EQ (a tulajdonos kérése, 2026-12-31). A profil `eqFor` mezője őrzi; a
 * régebbi felület és a motor nem értelmezi, hiányzó mezőnél a viselkedés a korábbi.
 *
 * - `claim`: amit a forrás állít. `exact`: az AutoEq-listából betöltött EQ, a cél a mérésfájlé; `file`: OPRA-beállítás,
 *   amelyet az AutoEq készített (a cél ugyanez, de számmal ellenőrizzük); `harman` és `named`: az OPRA `details` mezője
 *   nevezi meg; `none`: nem derül ki.
 * - `state`: a betöltéskori eredmény. `ok`: a cél görbéje megvan, és az EQ tényleg arra visz (`id`); `nocurve`: a cél
 *   neve ismert, a görbéje nem érhető el; `unsure`: nem állapítható meg. Hiányzik: a mérés még nem jött meg.
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import { interpolateLogF, levelAlignOffset, makeLogGrid, type FrCurve } from "@/dsp/headphoneTarget";
import type { PresetEntry } from "@/dsp/presets";
import {
  classifyIndexItem,
  isFileTargetName,
  targetsForRig,
  type AutoEqTargetName,
  type IndexItemLike,
} from "@/dsp/rigMap";
import type { EqBandPayload } from "@/ws/protocol";

type T = (key: string, vars?: Record<string, string | number>) => string;

/**
 * A célok névtáblája, egyetlen helyen: az OPRA `details` mezőjének jelölése és a kiírt név. A tulajdonnév minden
 * nyelven ugyanaz; a leíró nevek fordítási kulcsok.
 */
export const EQ_TARGET_NAMES = {
  harman: { token: "harman target", name: "Harman" },
  usound: { token: "usound target", name: "USound" },
  oratory: { token: "oratory1990 target", name: "oratory1990" },
  crinacle: { token: "crinacle target", name: "crinacle" },
  sgConsumer: { token: "target_soundguys_consumer", key: "eqFor.sgConsumer" },
  sgStudio: { token: "target_soundguys_studio", key: "eqFor.sgStudio" },
  rtings: { token: "target_rtings_com", name: "Rtings" },
  senselab: { token: "target_senselab_aizu", name: "SenseLab (Aizu)" },
  df5128: { token: "hrtf_5128_diffuse_field", key: "eqFor.df5128" },
  harmanIem: { token: "target_harman_iem", key: "eqFor.harmanIem" },
} as const;

export type EqTargetNameKey = keyof typeof EQ_TARGET_NAMES;

export function eqTargetName(t: T, key: EqTargetNameKey): string {
  const def = EQ_TARGET_NAMES[key];
  return "key" in def ? t(def.key) : def.name;
}

export type EqForClaim = "exact" | "file" | "harman" | "named" | "none";
export type EqForState = "ok" | "nocurve" | "unsure";

export interface EqFor {
  claim: EqForClaim;
  /** A forrásban megnevezett cél (`harman` és `named`). */
  name?: EqTargetNameKey;
  /** Más fülpárnára vagy kivitelre szóló beállítás: a forrás szövege. */
  variant?: string;
  state?: EqForState;
  /** `ok`: a cél azonosítója a „Cél” menüben. */
  id?: string;
}

const CLAIMS: readonly EqForClaim[] = ["exact", "file", "harman", "named", "none"];
const STATES: readonly EqForState[] = ["ok", "nocurve", "unsure"];

/** A profil `eqFor` mezője; hiányzó vagy hibás mezőnél null. */
export function readEqFor(entry: PresetEntry | undefined | null): EqFor | null {
  const raw = entry?.eqFor;
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) return null;
  const o = raw as Record<string, unknown>;
  if (!CLAIMS.includes(o.claim as EqForClaim)) return null;
  const out: EqFor = { claim: o.claim as EqForClaim };
  if (typeof o.name === "string" && Object.prototype.hasOwnProperty.call(EQ_TARGET_NAMES, o.name)) {
    out.name = o.name as EqTargetNameKey;
  }
  if (typeof o.variant === "string" && o.variant) out.variant = o.variant.slice(0, 120);
  const id = typeof o.id === "string" && /^(builtin|autoeq|lib):./.test(o.id) && o.id.length <= 300 ? o.id : "";
  if (STATES.includes(o.state as EqForState) && (o.state !== "ok" || id)) {
    out.state = o.state as EqForState;
    if (out.state === "ok") out.id = id;
  }
  return out;
}

export interface OpraDetails {
  claim: EqForClaim;
  name?: EqTargetNameKey;
  /** AutoEQ szerzőnél a mérő neve („Measured by …”). */
  measurer?: string;
  /** AutoEQ szerzőnél a mérő utáni zárójeles rész (a változat neve, ahogy az AutoEq-listában is állhat). */
  model?: string;
  /** A sorban a cél vagy a mérő mellett megmaradó részek. */
  rest: string[];
  /** Ezek közül a más fülpárnára vagy kivitelre utalók. */
  variant: string[];
}

/** Nem más kivitel: előzetes jelzés, az EQ alakja (hány sávos, grafikus), és az adatbázis saját jelölése. */
const NOT_A_VARIANT = /^(very )?preliminary|^consolidated$|(band|graphic|parametric|octave|moode).*\beq\b/i;

export function parseOpraDetails(author: string, details: string): OpraDetails {
  const text = details.trim();
  if (/^autoeq$/i.test(author.trim())) {
    const m = /^Measured by ([^(]+?)\s*(?:\((.*)\))?$/.exec(text);
    if (m) {
      const extra = m[2]?.trim();
      return {
        claim: "file",
        measurer: m[1]!,
        ...(extra ? { model: extra } : {}),
        rest: extra ? [extra] : [],
        variant: extra ? [extra] : [],
      };
    }
  }
  const [first = "", ...rest] = text.split(/\s*•\s*/);
  const token = first.toLowerCase();
  const name = (Object.keys(EQ_TARGET_NAMES) as EqTargetNameKey[]).find((k) => EQ_TARGET_NAMES[k].token === token);
  if (!name) return { claim: "none", rest: [], variant: [] };
  return {
    claim: name === "harman" ? "harman" : "named",
    name,
    rest,
    variant: rest.filter((r) => !NOT_A_VARIANT.test(r)),
  };
}

/** Az OPRA-böngésző sorának szövege: a cél (vagy a mérő) olvashatóan, a többi rész változatlanul. */
export function opraDetailsLabel(t: T, author: string, details: string): string {
  const p = parseOpraDetails(author, details);
  if (p.measurer) return [t("opra.measuredBy", { owner: p.measurer }), ...p.rest].join(" · ");
  if (p.name) return [t("opra.target", { name: eqTargetName(t, p.name) }), ...p.rest].join(" · ");
  return details;
}

/** A mérés fülhallgató- vagy fejhallgató-formájának és mérőfejének megfelelő Harman-cél; ha nincs ilyen görbe, null. */
export function harmanTargetName(item: IndexItemLike): AutoEqTargetName | null {
  const { rig, form } = classifyIndexItem(item);
  const hit = targetsForRig(rig, form).find((n) => n.includes("Harman") && !n.includes("without bass"));
  return (hit as AutoEqTargetName | undefined) ?? null;
}

/** A `{target}` helyére kerülő rövid név. */
export function eqForTargetName(t: T, eqFor: EqFor, libName: (id: string) => string | null = () => null): string {
  if (eqFor.name) return eqTargetName(t, eqFor.name);
  if (eqFor.id?.startsWith("autoeq:")) {
    const name = eqFor.id.slice("autoeq:".length);
    return isFileTargetName(name) ? "AutoEq" : name;
  }
  return (eqFor.id && libName(eqFor.id)) || "AutoEq";
}

/** Ennél nagyobb eltérésnél (dB, RMS) a feltételezett cél nem tekinthető biztosnak. */
export const EQ_FOR_MAX_RMS_DB = 1.5;
/** Ennyi dB-nél nagyobb elmaradás 100 Hz alatt kap magyarázatot. */
export const EQ_FOR_LOW_SHORT_DB = 3;

/**
 * Az EQ utáni görbe a célhoz képest, szint szerint 100 Hz–3,5 kHz között igazítva: ott az RMS-eltérés, és 100 Hz alatt
 * a legnagyobb elmaradás (mennyivel van a cél a görbe fölött).
 */
export function eqVsTarget(
  measurement: FrCurve,
  target: FrCurve,
  bands: readonly EqBandPayload[],
  sampleRate: number
): { rmsDb: number; lowShortDb: number } {
  const grid = makeLogGrid(20, 3500, 48);
  const compiled = compileBands(bands as EqBandPayload[], sampleRate);
  const m = interpolateLogF(measurement, grid);
  const after = grid.map((f, i) => m[i]! + (compiled.length ? evalCompiledAt(compiled, f, sampleRate).magDb : 0));
  const tgt = interpolateLogF(target, grid);
  const offset = levelAlignOffset(grid, after, tgt, 100, 3500);
  let sum = 0;
  let n = 0;
  let lowShortDb = 0;
  grid.forEach((f, i) => {
    const d = tgt[i]! - (after[i]! + offset);
    if (f >= 100) {
      sum += d * d;
      n++;
    } else if (d > lowShortDb) {
      lowShortDb = d;
    }
  });
  return { rmsDb: Math.sqrt(sum / n), lowShortDb };
}
