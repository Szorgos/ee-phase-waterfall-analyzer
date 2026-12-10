// Fájlmentés a felületből. A macOS-alkalmazás ablakában (`window.aetherSaveFile`, `macos/app/main.mm`) natív mentési
// ablak nyílik, mert a WKWebView a `blob:` letöltést nem menti; máshol a böngésző letöltése fut.

/** `saved`: a natív ablak elmentette; `started`: a letöltés elindult (az eredményét a felület nem látja). */
export type SaveResult = "saved" | "cancelled" | "started" | "error";

declare global {
  interface Window {
    aetherSaveFile?: (name: string, base64: string) => Promise<string>;
  }
}

function toBase64(blob: Blob): Promise<string> {
  return new Promise((resolve, reject) => {
    const r = new FileReader();
    r.onload = () => resolve(String(r.result).replace(/^[^,]*,/, ""));
    r.onerror = () => reject(r.error);
    r.readAsDataURL(blob);
  });
}

export async function saveBlob(filename: string, blob: Blob): Promise<SaveResult> {
  if (typeof window.aetherSaveFile === "function") {
    try {
      const res = await window.aetherSaveFile(filename, await toBase64(blob));
      return res === "saved" ? "saved" : res === "cancelled" ? "cancelled" : "error";
    } catch {
      return "error";
    }
  }
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 1000);
  return "started";
}
