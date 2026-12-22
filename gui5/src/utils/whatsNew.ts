/**
 * Verzióváltás utáni egyszeri újdonságlista. Csak a felülettel együtt csomagolt adatból dolgozik (nincs hálózat,
 * nincs protokollmező). A tárolt érték az utoljára látott verzió.
 */
import { buildReleaseNoteGroups, compareVersions, type UpdateNoteGroup, type WhatsNewVersion } from "@/utils/updateCheck";

export const WHATSNEW_KEY = "aqulify_whatsnew_seen";
/** Jelző: korábbi felhasználó, akinél most más tájékoztató látszik, ezért a lista a következő indításra marad. */
export const WHATSNEW_DEFERRED = "upgrade";
/** Több kihagyott verziónál is legfeljebb ennyi látszik. */
export const WHATSNEW_MAX_VERSIONS = 3;

export type WhatsNewDecision = {
  /** A megjelenítendő tartomány kezdete (kizárva); "" = csak a futó verzió. null = nem jelenik meg semmi. */
  from: string | null;
  /** A tárolandó érték; null = nem változik. */
  store: string | null;
};

export function decideWhatsNew(opts: {
  current: string;
  stored: string | null;
  hadState: boolean;
  /** Ebben a munkamenetben a régi felület megszűnéséről szóló sáv látszik. */
  otherNotice: boolean;
  versions: WhatsNewVersion[];
}): WhatsNewDecision {
  const { current, stored, hadState, otherNotice, versions } = opts;
  const none = { from: null, store: null };
  // Friss telepítés: csak megjegyezzük a verziót
  if (stored === null && !hadState && !otherNotice) return { from: null, store: current };
  const from = stored === null || stored === WHATSNEW_DEFERRED ? "" : stored;
  // Ugyanaz vagy visszalépés (vagy érvénytelen érték): a tárolt verzió nem csökken
  if (from !== "" && compareVersions(from, current) !== -1) return none;
  // A kettő ne egyszerre ugorjon fel
  if (otherNotice) return { from: null, store: stored === null ? WHATSNEW_DEFERRED : null };
  // A futó verzióról nincs bejegyzés: nem mutatunk semmit, és nem is jegyezzük látottnak
  if (buildReleaseNoteGroups(versions, "", current, "en").length === 0) return none;
  return { from, store: current };
}

/** A legújabb néhány verzió pontjai, és az, hogy hány pont maradt ki. */
export function whatsNewGroups(versions: WhatsNewVersion[], from: string, to: string, lang: string): { groups: UpdateNoteGroup[]; more: number } {
  const all = buildReleaseNoteGroups(versions, from, to, lang);
  const groups = all.slice(0, WHATSNEW_MAX_VERSIONS);
  const dropped = all.slice(WHATSNEW_MAX_VERSIONS).reduce((n, g) => n + g.notes.length + g.hidden, 0);
  return { groups, more: dropped + groups.reduce((n, g) => n + g.hidden, 0) };
}

export function readWhatsNewSeen(): string | null {
  try {
    return localStorage.getItem(WHATSNEW_KEY);
  } catch {
    return null;
  }
}

export function writeWhatsNewSeen(value: string): void {
  try {
    localStorage.setItem(WHATSNEW_KEY, value);
  } catch {
    // Tároló nélkül nincs mit megjegyezni
  }
}
