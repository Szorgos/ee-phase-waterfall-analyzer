/**
 * A szobamérés mért IR-jének és komplex frekvenciamenetének exportja (R0).
 * - Frekvenciamenet: soronként `Hz dB fázis(fok)` szöveg, a `*` kezdetű sor megjegyzés (a célgörbe-könyvtár és a
 *   fejhallgató-illesztő ugyanezt a kétoszlopos-háromoszlopos szöveget olvassa be).
 * - IR: 32 bites lebegőpontos WAV (`encodeFloatWav`).
 */
import type { MeasurementIrChannel, MeasurementIrVariant, MeasurementResponseMessage } from "@/ws/protocol";

/**
 * A motor bináris IR-keretének névmezője: `aqmeas:<point_id>:<channel>`, R3a minimálfázisú változatnál
 * `aqmeas:<point_id>:<channel>:min_phase` (a kérés és a válasz összerendelése).
 */
export function parseMeasIrTag(
  name: string
): { pointId: number; channel: MeasurementIrChannel; variant?: MeasurementIrVariant } | null {
  const m = /^aqmeas:(\d+):(left|right|mono)(:min_phase)?$/.exec(name);
  if (!m) return null;
  const tag: { pointId: number; channel: MeasurementIrChannel; variant?: MeasurementIrVariant } = {
    pointId: Number(m[1]),
    channel: m[2] as MeasurementIrChannel,
  };
  if (m[3]) tag.variant = "min_phase";
  return tag;
}

/** Az IR-művelet kulcsa: `<pont>:<csatorna>`, a minimálfázisú változatnál `<pont>:<csatorna>:min_phase`. */
export function measIrKey(pointId: number, channel: MeasurementIrChannel, variant?: MeasurementIrVariant): string {
  return variant ? `${pointId}:${channel}:${variant}` : `${pointId}:${channel}`;
}

/**
 * `Hz dB fázis` szöveg a komplex válaszból. A fázis a burkolt (−180..180°) érték, a késés levonása után.
 * @param headerLines megjegyzéssorok (a felület fordított szövegei), mindegyik elé `* ` kerül
 */
export function buildResponseText(msg: MeasurementResponseMessage, headerLines: readonly string[]): string {
  const rows = headerLines.map((l) => `* ${l.replace(/[\r\n]+/g, " ")}`);
  const n = Math.min(msg.f.length, msg.db.length, msg.ph.length);
  for (let i = 0; i < n; i++) {
    rows.push(`${msg.f[i]!.toFixed(3)} ${msg.db[i]!.toFixed(3)} ${msg.ph[i]!.toFixed(2)}`);
  }
  return rows.join("\n") + "\n";
}

/** Bináris letöltés (pl. WAV) Blob-bal; a böngésző/WebView a meglévő fájlt nem írja felül. */
export function triggerBinaryDownload(filename: string, data: Uint8Array, mime = "audio/wav"): void {
  const copy = new Uint8Array(data.byteLength);
  copy.set(data);
  const blob = new Blob([copy.buffer], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 1000);
}

/** Biztonságos fájlnév-törzs (a böngésző a letöltésnél nem ír felül, sorszámot ad). */
export function measExportStem(pointId: number, channel: MeasurementIrChannel, variant?: MeasurementIrVariant): string {
  return `aqulify_room_p${pointId}_${channel}${variant === "min_phase" ? "_minphase" : ""}`;
}
