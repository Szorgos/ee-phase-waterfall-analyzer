/**
 * Kimenet-segédek: a "default" elem esetén a devKind mezőt, egyéb elemnél a kind mezőt használjuk.
 * A "default" elem kind-ja mindig "default" (a régi felület és a telefon ezt az „Alapértelmezett" felirathoz
 * használja), az eszköz tényleges fajtája a devKind-ban van.
 */
import type { SinkInfo } from "../ws/protocol";

/**
 * Megadja, hogy az aktív kimenet Bluetooth-e.
 * @param currentSink  A motor által küldött currentSink érték ("default" vagy eszközazonosító).
 * @param outputSinks  Az outputSinks tömb a motor state üzenetéből.
 */
export function isOutputBluetooth(currentSink: string, outputSinks: SinkInfo[]): boolean {
  const sink = outputSinks.find((s) => s.name === currentSink);
  if (!sink) return false;
  // "default" elemnél a devKind-ot nézzük (a kind mindig "default"),
  // egyébként a kind mezőt.
  const effectiveKind = currentSink === "default" ? sink.devKind : sink.kind;
  return effectiveKind === "bluetooth";
}
