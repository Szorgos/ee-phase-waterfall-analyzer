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

/**
 * A ténylegesen szóló eszköz listaeleme (BT-EQ A2, „Ehhez az eszközhöz”). Az „Alapértelmezett” ("default") elemnél
 * a valódi eszköz az, amelyiknek a neve (desc) egyezik az alapértelmezett elem leírásával; ha ez nem egyértelmű vagy
 * nem található, null (a hozzárendelés ilyenkor nem kínálható fel).
 */
export function effectiveOutputSink(currentSink: string, outputSinks: SinkInfo[]): SinkInfo | null {
  const sink = outputSinks.find((s) => s.name === currentSink);
  if (!sink) return null;
  if (currentSink !== "default") return sink;
  const desc = sink.desc ?? "";
  if (!desc) return null;
  const matches = outputSinks.filter((s) => s.name !== "default" && (s.desc ?? "") === desc);
  return matches.length === 1 ? matches[0]! : null;
}

/**
 * Az eszközre szóló bejegyzés kulcsai: a nyelő azonosítója, Windowson a neve is (a BT-végpont azonosítója
 * újrapárosításkor megváltozhat, a motor ilyenkor a név szerint talál rá).
 */
export function deviceProfileKeys(sink: SinkInfo, platform: string): string[] {
  const keys = [sink.name];
  const desc = sink.desc ?? "";
  if (platform === "windows" && desc && desc !== sink.name && desc !== "default") keys.push(desc);
  return keys;
}

/** Az eszközhöz rendelt profil (előbb az azonosító, utána a név szerint, mint a motorban); üres: nincs. */
export function assignedDeviceProfile(devices: Record<string, string>, sink: SinkInfo): string {
  return devices[sink.name] || (sink.desc ? devices[sink.desc] ?? "" : "");
}
