/**
 * A felhasználó saját mérés- és célgörbe-fájljai: melyik fájl melyik csatorna, és a beolvasás hibái.
 * A fájlok csak a memóriába kerülnek (nincs mentés, nincs feltöltés).
 */
import { FrParseError, parseFrequencyResponse, type FrCurve, type FrParseErrorCode } from "@/dsp/headphoneTarget";

/** Egy frekvenciamenet-fájl néhány tíz KB; ennél nagyobbat nem olvasunk be. */
export const OWN_FILE_MAX_BYTES = 2 * 1024 * 1024;

export type OwnChannel = "L" | "R";

export interface OwnCurveFile {
  fileName: string;
  curve: FrCurve;
}

export type OwnFileErrorCode = FrParseErrorCode | "too_big" | "unreadable";

export interface OwnFileError {
  fileName: string;
  code: OwnFileErrorCode;
  line?: number;
}

export type OwnFileResult = { ok: true; file: OwnCurveFile } | { ok: false; error: OwnFileError };

export async function readCurveFile(file: File): Promise<OwnFileResult> {
  const fileName = file.name;
  if (file.size > OWN_FILE_MAX_BYTES) return { ok: false, error: { fileName, code: "too_big" } };
  try {
    return { ok: true, file: { fileName, curve: parseFrequencyResponse(await file.text()) } };
  } catch (e) {
    if (e instanceof FrParseError) return { ok: false, error: { fileName, code: e.code, line: e.line } };
    return { ok: false, error: { fileName, code: "unreadable" } };
  }
}

/** Fájlnév kiterjesztés nélkül, a végi ` L` / ` R` csatornajelöléssel külön (`_` és `-` elválasztó is jó). */
export function splitChannelSuffix(fileName: string): { stem: string; channel: OwnChannel | null } {
  const base = fileName.replace(/\.[^.]*$/, "").trim();
  const m = /^(.*?)[ _-]+([LR])$/i.exec(base);
  if (!m || !m[1]) return { stem: base, channel: null };
  return { stem: m[1].trim(), channel: m[2]!.toUpperCase() as OwnChannel };
}

export type AssignResult =
  | { ok: true; files: Partial<Record<OwnChannel, File>> }
  | { ok: false; reason: "too_many" | "no_pair" };

/**
 * A kiválasztott vagy behúzott fájlok csatornához rendelése.
 * - Egy fájl: a megadott mezőé (`slot`); mező nélkül a név végződése dönt, ennek híján a bal.
 * - Két fájl: csak az azonos törzsnevű `… L` + `… R` pár fogadható el (nem találgatunk).
 */
export function assignChannelFiles(files: readonly File[], slot?: OwnChannel): AssignResult {
  if (files.length === 1) {
    const ch = slot ?? splitChannelSuffix(files[0]!.name).channel ?? "L";
    return { ok: true, files: { [ch]: files[0]! } };
  }
  if (files.length !== 2) return { ok: false, reason: "too_many" };
  const [a, b] = [splitChannelSuffix(files[0]!.name), splitChannelSuffix(files[1]!.name)];
  if (!a.channel || !b.channel || a.channel === b.channel || a.stem.toLowerCase() !== b.stem.toLowerCase()) {
    return { ok: false, reason: "no_pair" };
  }
  return { ok: true, files: { [a.channel]: files[0]!, [b.channel]: files[1]! } };
}
