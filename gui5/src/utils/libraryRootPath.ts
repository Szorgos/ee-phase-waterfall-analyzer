/**
 * Zene- és filmmappák útvonalának tisztítása és ellenőrzése a hozzáadás előtt.
 * - Levágja a vezető és záró szóközöket, valamint az idézőjeleket (pl. Fájlkezelő „Útvonal másolása”).
 * - Windowson a `//GÉP/Mappa` (és a kevert `\\GÉP/Mappa`) alakot `\\GÉP\Mappa` alakra alakítja.
 * - A csak gépnévből álló `\\GÉPNÉV` (megosztás nélküli UNC) útvonalat elutasítja.
 */

export type NormalizeRootResult =
  | { ok: true; path: string }
  | { ok: false; error: "empty" | "uncShareMissing" };

export function normalizeLibraryRootPath(raw: string, platform: string): NormalizeRootResult {
  // Szóközök és az útvonal szélén maradt idézőjelek eltávolítása
  let p = raw.replace(/^["'\s]+|["'\s]+$/g, "");
  if (!p) {
    return { ok: false, error: "empty" };
  }

  // Windowson a //GÉP/Mappa és a kevert \\GÉP/Mappa alak egységesítése \\GÉP\Mappa formára
  if (platform === "windows" && (p.startsWith("//") || p.startsWith("\\\\"))) {
    p = p.replaceAll("/", "\\");
  }

  // Csak gépnévből álló UNC út (pl. \\GÉPNÉV vagy \\GÉPNÉV\ vagy \\) elutasítása: mappa/megosztás is kell
  if (/^\\\\[^\\]*\\*$/.test(p)) {
    return { ok: false, error: "uncShareMissing" };
  }

  return { ok: true, path: p };
}
