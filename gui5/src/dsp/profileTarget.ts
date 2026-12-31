/**
 * A profil célgörbéje (G3d): a profil bejegyzésének `target` mezője. A cél a profillal együtt vált; a mezőt a motor
 * nem értelmezi (a profil-dokumentumot szövegként tárolja), a telefonos app változatlanul megőrzi.
 *
 * Alak: `{ id, kind, compare? }`.
 * - `id`: ugyanaz az azonosító, mint a „Cél” menüben (`builtin:` / `autoeq:` / `lib:`).
 * - `kind`: a cél fajtája. Külön tároljuk, mert a saját célgörbe (`lib:`) a felület saját tárolójában van: ha egy
 *   másik gépen hiányzik, a fajta akkor is tudható.
 * - `compare`: az összehasonlításra felvett további célok (legfeljebb 2), nem kötelező.
 *
 * Hiányzó mező: a profilnak nincs célja.
 *
 * A `measurement` mező ugyanígy működik: a profil EQ-jához tartozó AutoEq-mérés azonosítója (`{ name, path, source }`).
 * A görbe maga nem kerül a profilba.
 */
import { BUILTIN_ROOM_TARGETS, getBuiltinTarget } from "@/dsp/builtinTargets";
import { MAX_TARGET_BANDS } from "@/dsp/eqTargetOverlay";
import type { PresetEntry } from "@/dsp/presets";
import { autoEqTargetKind, type IndexItemLike } from "@/dsp/rigMap";
import { targetKindFromMeta, type TargetCurveDoc, type TargetKind } from "@/dsp/targetLibrary";

export interface ProfileTarget {
  id: string;
  kind: TargetKind;
  compare?: string[];
}

export interface ProfileMeasurement extends IndexItemLike {
  /** A cél azonosítója, amelyikre az AutoEq az EQ-t készítette (a mérésfájlból, biztosan). */
  target?: string;
  /** A betöltéskor beállított cél csak a mérőfejhez ajánlott volt. */
  recommended?: boolean;
  /** A beállítás nem az AutoEq-é (OPRA): a mérés az azonos nevű fejhallgatóé. */
  byName?: boolean;
}

/** AutoEq-útvonal: relatív, visszalépés nélkül (letöltési cím készül belőle). */
function validPath(v: unknown): v is string {
  return (
    typeof v === "string" && v.length > 0 && v.length <= 280 && !/^\/|[\\?#]|:\/\/|(^|\/)(\.|%2e){1,2}(\/|$)/i.test(v)
  );
}

/** A profil EQ-jához tartozó mérés azonosítója; hibás vagy hiányzó mezőnél null. */
export function readProfileMeasurement(entry: PresetEntry | undefined | null): ProfileMeasurement | null {
  const raw = entry?.measurement;
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) return null;
  const o = raw as Record<string, unknown>;
  if (typeof o.name !== "string" || !o.name || typeof o.source !== "string" || !validPath(o.path)) return null;
  return {
    name: o.name,
    path: o.path,
    source: o.source,
    ...(validId(o.target) ? { target: o.target } : {}),
    ...(o.recommended === true ? { recommended: true } : {}),
    ...(o.byName === true ? { byName: true } : {}),
  };
}

const KINDS: readonly TargetKind[] = ["room", "headphone", "iem"];

function validId(v: unknown): v is string {
  return typeof v === "string" && v.length > 0 && v.length <= 300 && /^(builtin|autoeq|lib):./.test(v);
}

/** A profil bejegyzésének célja; hibás vagy hiányzó mezőnél null (nincs cél). */
export function readProfileTarget(entry: PresetEntry | undefined | null): ProfileTarget | null {
  const raw = entry?.target;
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) return null;
  const o = raw as Record<string, unknown>;
  if (!validId(o.id) || !KINDS.includes(o.kind as TargetKind)) return null;
  const out: ProfileTarget = { id: o.id, kind: o.kind as TargetKind };
  if (Array.isArray(o.compare)) {
    const compare = [...new Set(o.compare.filter(validId))].filter((id) => id !== out.id).slice(0, MAX_TARGET_BANDS - 1);
    if (compare.length > 0) out.compare = compare;
  }
  return out;
}

/**
 * Egy célazonosító fajtája. A beépített célnál a meghatározásából, a saját célgörbénél a céltárból jön; a letölthető
 * kutatási célnál a nevéből (ugyanaz a szabály, mint a „Cél” menüben). Ismeretlen azonosítónál null.
 */
export function targetKindOfId(id: string, libItems: readonly TargetCurveDoc[]): TargetKind | null {
  if (id.startsWith("builtin:")) return getBuiltinTarget(id.slice("builtin:".length))?.kind ?? null;
  if (id.startsWith("autoeq:")) return autoEqTargetKind(id.slice("autoeq:".length));
  if (id.startsWith("lib:")) {
    const doc = libItems.find((d) => d.id === id.slice("lib:".length));
    return doc ? targetKindFromMeta(doc.meta) : null;
  }
  return null;
}

/**
 * A grafikon célhelyeiből a profilba írandó cél. Az aktív hely a profil célja, a többi az összehasonlítás.
 * `known`: a profil eddigi célja; ha az azonosító ugyanaz, és a fajta most nem állapítható meg (a saját célgörbe ezen
 * a gépen nincs meg), a tárolt fajta marad. Ha a fajta sehonnan nem tudható, nincs mit tárolni (null).
 */
export function profileTargetFromSlots(
  slots: readonly (string | null)[],
  activeSlot: number,
  libItems: readonly TargetCurveDoc[],
  known: ProfileTarget | null
): ProfileTarget | null {
  const id = slots[activeSlot] ?? slots.find(Boolean) ?? null;
  if (!id || !validId(id)) return null;
  const kind = targetKindOfId(id, libItems) ?? (known?.id === id ? known.kind : null);
  if (!kind) return null;
  const out: ProfileTarget = { id, kind };
  const compare = slots.filter((s): s is string => Boolean(s) && s !== id && validId(s));
  if (compare.length > 0) out.compare = compare.slice(0, MAX_TARGET_BANDS - 1);
  return out;
}

/** A profil céljából a grafikon célhelyei: az első hely a profil célja. */
export function slotsFromProfileTarget(target: ProfileTarget | null): [string | null, string | null, string | null] {
  if (!target) return [null, null, null];
  const c = target.compare ?? [];
  return [target.id, c[0] ?? null, c[1] ?? null];
}

/**
 * A szobamérés korrekciójának célja a „Cél” menü azonosítójával: az a beépített szobai cél, amelynek a modellje és a
 * három paramétere megegyezik a méréssel. Ha a mérés célja így nem fejezhető ki (kézzel állított mély- vagy
 * magasemelés, vagy a mérésből készülő, hangzást megőrző cél), null: a profil cél nélkül marad.
 */
export function roomMeasurementTarget(room: {
  target: string;
  bassDb: number;
  trebleDb: number;
  kneeHz: number;
}): ProfileTarget | null {
  const same = (a: number, b: number) => Math.abs(a - b) < 0.05;
  const def = BUILTIN_ROOM_TARGETS.find(
    (d) =>
      d.roomParams.model === room.target &&
      same(d.roomParams.bassDb, room.bassDb) &&
      same(d.roomParams.trebleDb, room.trebleDb) &&
      same(d.roomParams.kneeHz, room.kneeHz)
  );
  return def ? { id: `builtin:${def.id}`, kind: "room" } : null;
}

export function sameProfileTarget(a: ProfileTarget | null, b: ProfileTarget | null): boolean {
  if (!a || !b) return a === b;
  return a.id === b.id && a.kind === b.kind && (a.compare ?? []).join("\n") === (b.compare ?? []).join("\n");
}
