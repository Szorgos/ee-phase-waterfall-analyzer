/**
 * R6 kicsinyített borítóháttér (V3 2. lépés):
 * - Borítóváltáskor egyszer készül el (gyorsítótárazva), nem minden képkockában.
 * - Nincs CSS `filter: blur` és nincs `backdrop-filter`: 24×24 px-es offscreen vászonra
 *   lekicsinyített adat-URL-t ad vissza, amelyet a böngésző lágyan nagyít fel.
 * - Ha a vászon vagy a CORS nem engedi (pl. külső kép), `null`-t ad vissza, ilyenkor
 *   kizárólag a téma tiszta háttérszíne (--hero-bg / --card-bg) látszik.
 */

const BACKDROP_SIZE = 24;
const backdropCache = new Map<string, string | null>();
const inflight = new Map<string, Promise<string | null>>();

export function clearCoverBackdropCache(): void {
  backdropCache.clear();
  inflight.clear();
}

export function buildCoverBackdrop(src: string): Promise<string | null> {
  if (!src || typeof document === "undefined" || typeof Image === "undefined") {
    return Promise.resolve(null);
  }
  if (backdropCache.has(src)) {
    return Promise.resolve(backdropCache.get(src) ?? null);
  }
  const pending = inflight.get(src);
  if (pending) return pending;

  const task = new Promise<string | null>((resolve) => {
    const img = new Image();
    if (!src.startsWith("data:") && !src.startsWith("blob:")) {
      img.crossOrigin = "anonymous";
    }
    img.onload = () => {
      try {
        const w = img.naturalWidth;
        const h = img.naturalHeight;
        if (!w || !h) {
          backdropCache.set(src, null);
          resolve(null);
          return;
        }
        const canvas = document.createElement("canvas");
        canvas.width = BACKDROP_SIZE;
        canvas.height = BACKDROP_SIZE;
        const ctx = canvas.getContext("2d");
        if (!ctx) {
          backdropCache.set(src, null);
          resolve(null);
          return;
        }
        ctx.imageSmoothingEnabled = true;
        ctx.drawImage(img, 0, 0, BACKDROP_SIZE, BACKDROP_SIZE);
        const url = canvas.toDataURL("image/jpeg", 0.72);
        backdropCache.set(src, url);
        resolve(url);
      } catch {
        // CORS / tainted canvas esetén nincs képháttér (csak a téma színe marad)
        backdropCache.set(src, null);
        resolve(null);
      }
    };
    img.onerror = () => {
      backdropCache.set(src, null);
      resolve(null);
    };
    img.src = src;
  }).finally(() => {
    inflight.delete(src);
  });

  inflight.set(src, task);
  return task;
}
