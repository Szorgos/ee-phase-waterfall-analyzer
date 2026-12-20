/**
 * A felhasználó saját mérés- és célgörbe-fájljai: melyik fájl melyik csatorna, és a beolvasás hibái.
 * A fájlok csak a memóriába kerülnek (nincs mentés, nincs feltöltés).
 */
import {
  FrParseError,
  parseFrequencyResponseDetailed,
  type FrCurve,
  type FrFormatId,
  type FrParseErrorCode,
} from "@/dsp/headphoneTarget";

/** Egy frekvenciamenet-fájl néhány tíz KB; ennél nagyobbat nem olvasunk be. */
export const OWN_FILE_MAX_BYTES = 2 * 1024 * 1024;

export type OwnChannel = "L" | "R";

export interface OwnCurveFile {
  fileName: string;
  curve: FrCurve;
  format?: FrFormatId;
}

export type OwnFileErrorCode = FrParseErrorCode | "too_big" | "unreadable" | "xlsx_unsupported";

export interface OwnFileError {
  fileName: string;
  code: OwnFileErrorCode;
  line?: number;
}

export type OwnFileResult = { ok: true; file: OwnCurveFile } | { ok: false; error: OwnFileError };

export type OwnMeasurementFileResult =
  | { ok: true; file: OwnCurveFile; right?: OwnCurveFile; format: FrFormatId }
  | { ok: false; error: OwnFileError };

/** Excel `.xlsx` kiterjesztés ellenőrzése (közvetlen `.xlsx`-elemző nincs, CSV-re kell menteni). */
export function isXlsxFile(fileName: string): boolean {
  return /\.xlsx$/i.test(fileName.trim());
}

/**
 * Mérési fájl beolvasása: felismeri a formátumot és a többoszlopos (L/R) fájlokból mindkét csatornát visszaadja.
 * A megjegyzés- és fejlécsorok tartalma nem marad meg.
 */
export async function readMeasurementFile(file: File): Promise<OwnMeasurementFileResult> {
  const fileName = file.name;
  if (isXlsxFile(fileName)) return { ok: false, error: { fileName, code: "xlsx_unsupported" } };
  if (file.size > OWN_FILE_MAX_BYTES) return { ok: false, error: { fileName, code: "too_big" } };
  try {
    const parsed = parseFrequencyResponseDetailed(await file.text());
    const leftFile: OwnCurveFile = { fileName, curve: parsed.left, format: parsed.format };
    if (parsed.right) {
      return {
        ok: true,
        file: leftFile,
        right: { fileName, curve: parsed.right, format: parsed.format },
        format: parsed.format,
      };
    }
    return { ok: true, file: leftFile, format: parsed.format };
  } catch (e) {
    if (e instanceof FrParseError) return { ok: false, error: { fileName, code: e.code, line: e.line } };
    return { ok: false, error: { fileName, code: "unreadable" } };
  }
}

export async function readCurveFile(file: File): Promise<OwnFileResult> {
  const res = await readMeasurementFile(file);
  if (!res.ok) return res;
  return { ok: true, file: res.file };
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
