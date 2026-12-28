import { sendEngineMessage } from "@/ws/session";

/**
 * A felület állapotkérdései (`get_state`) egy helyen. A motor sorrendben dolgozik: az n. kérdésre az n. `full` válasz jön, és
 * csak a kérdés ELŐTT elküldött kattintásokat ismeri. A sorszám ezért közös a kattintásokkal (`nextOrder`), így egy válasznál
 * eldönthető, melyik kapcsolóról tud már a motor. `get_state`-et máshol ne küldj: a be nem jegyzett kérdés válasza
 * visszaállítaná a közben megnyomott kapcsolót.
 */
let order = 0;
let asks: Array<{ order: number; at: number }> = [];
/** Ennyi idő után a kérdés elveszettnek számít (kapcsolatbontás, elutasítás). */
const ASK_LOST_MS = 5000;

export function nextOrder(): number {
  return ++order;
}

export function askEngineState(): boolean {
  const n = ++order;
  if (sendEngineMessage({ type: "get_state" }) === false) return false;
  asks.push({ order: n, at: Date.now() });
  return true;
}

/** Az utolsó, még meg nem válaszolt kérdés sorszáma; 0: nincs. */
export function lastAskOrder(): number {
  const last = asks.at(-1);
  return last && Date.now() - last.at < ASK_LOST_MS ? last.order : 0;
}

/** Megjött egy `full` válasz: a legrégebbi függő kérdés sorszáma; null: nem kérdésre jött (csatlakozás). */
export function takeAnsweredAsk(): number | null {
  const now = Date.now();
  asks = asks.filter((a) => now - a.at < ASK_LOST_MS);
  return asks.shift()?.order ?? null;
}

export function forgetAsks(): void {
  asks = [];
}
