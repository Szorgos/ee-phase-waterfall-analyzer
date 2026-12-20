import { useAppStore } from "@/store/appStore";
import type { ClientMessage, ServerMessage } from "@/ws/protocol";

/**
 * Nyelvszinkron a motor felé (2026-12-20): ha a motor `state` üzenetében nincs `language` (a motor még nem kapott
 * választást, nincs `language.txt`), a felület elküldi a sajátját a meglévő `set_language` üzenettel. Így a motor
 * alaplistái (Legutóbb hozzáadott stb.) és a `language.txt` a felület nyelvén készülnek, nem a rendszer nyelvén.
 * Csak üres motornyelvnél küld, ezért ha a motor már tud nyelvet, nincs oda-vissza váltás. Kapcsolatonként egyszer
 * küld; a kapcsolat megszakadása után újra lehet (új motor, új üres konfiguráció).
 */
let pushed = false;

export function resetLanguagePush(): void {
  pushed = false;
}

export function pushLanguageIfEngineHasNone(msg: ServerMessage, send: (m: ClientMessage) => unknown): boolean {
  if (pushed || msg.type !== "state") return false;
  const engineLang = (msg as { language?: unknown }).language;
  if (typeof engineLang === "string" && engineLang !== "") return false;
  pushed = true;
  send({ type: "set_language", val: useAppStore.getState().lang });
  return true;
}
