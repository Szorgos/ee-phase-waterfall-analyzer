// Frekvencia → hangjegy a mérési grafikon kurzorához (egyenletes temperálás, tudományos oktávszám: A4).

/** A hangolás (A4) megengedett tartománya és alapértéke (az alap az ISO 16 szerinti 440 Hz). */
export const TUNING_MIN_HZ = 400;
export const TUNING_MAX_HZ = 480;
export const TUNING_DEFAULT_HZ = 440;

/** `h`: magyar jelölés (a B hang neve H); `b`: nemzetközi. */
export type NoteNotation = "h" | "b";

const NAMES = ["C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"] as const;

export interface Note {
  name: string;
  octave: number;
  /** Eltérés a legközelebbi hangtól centben (egészre kerekítve, −50…+50). */
  cents: number;
}

export function noteAt(hz: number, tuningHz: number, notation: NoteNotation): Note | null {
  if (!(hz > 0) || !(tuningHz > 0) || !Number.isFinite(hz)) return null;
  const midi = 69 + 12 * Math.log2(hz / tuningHz);
  const n = Math.round(midi);
  const index = ((n % 12) + 12) % 12;
  const name = index === 11 && notation === "h" ? "H" : NAMES[index]!;
  const cents = Math.round((midi - n) * 100) || 0; // a „-0” helyett 0
  return { name, octave: Math.floor(n / 12) - 1, cents };
}

/** „A2 (0 cent)”, „C♯4 (+3 cent)”, „H5 (−12 cent)”. */
export function formatNote(hz: number, tuningHz: number, notation: NoteNotation): string {
  const note = noteAt(hz, tuningHz, notation);
  if (!note) return "";
  const cents = note.cents > 0 ? `+${note.cents}` : String(note.cents).replace("-", "−");
  return `${note.name}${note.octave} (${cents} cent)`;
}
