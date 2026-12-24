/**
 * A motor helyi kulcsa (include/bridge_key.hpp): a fájlból betöltött felület ezzel igazolja magát a hídnál.
 *
 * Forrása a saját ablak (`window.__aqBridgeKey`, a lap betöltése előtt), böngészőben az indítólap (a cím `#aqkey=` része).
 * A címből azonnal kikerül. Újratöltéshez csak a lap `sessionStorage`-ében marad: a `localStorage`-et a böngésző más,
 * szintén fájlból megnyitott lapokkal is megoszthatja, ezért oda nem kerülhet. Naplóba sem írható.
 */
declare global {
  interface Window {
    __aqBridgeKey?: string;
  }
}

const STORAGE_KEY = "aq_bridge_key";
const KEY_RE = /^[0-9a-f]{64}$/;
const HASH_RE = /(?:^#|&)aqkey=([0-9a-f]{64})(?=&|$)/;

const checked = (v: unknown): string | null => (typeof v === "string" && KEY_RE.test(v) ? v : null);

/** Fájlból megnyitott lap kulcs nélkül: a motor nem fogadja, a felhasználónak az Aqulify-ból kell megnyitnia. */
export function openedWithoutKey(protocol = typeof window !== "undefined" ? window.location.protocol : ""): boolean {
  return protocol === "file:" && resolveLocalKey() === null;
}

export function resolveLocalKey(): string | null {
  if (typeof window === "undefined") return null;
  const fromHash = HASH_RE.exec(window.location.hash)?.[1] ?? null;
  if (fromHash) {
    try {
      window.sessionStorage.setItem(STORAGE_KEY, fromHash);
      window.history.replaceState(window.history.state, "", window.location.pathname + window.location.search);
    } catch {
      // Tároló nélkül, vagy ha a böngésző fájlból nyitott lapnál nem engedi a cserét, a kulcs a címben marad
    }
  }
  const fromHost = checked(window.__aqBridgeKey);
  if (fromHost) return fromHost;
  if (fromHash) return fromHash;
  try {
    return checked(window.sessionStorage.getItem(STORAGE_KEY));
  } catch {
    return null;
  }
}
