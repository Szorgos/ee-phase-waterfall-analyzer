/**
 * Egységes natív JS híd Windows (WebView2), Linux (WebKitGTK) és macOS (WKWebView) alá (F-021).
 */

import type { VideoScreen } from "@/ws/protocol";

export function isOwnWindow(): boolean {
  if (typeof window === "undefined") return false;
  return Boolean(
    (window.chrome && window.chrome.webview) ||
      (window.webkit && window.webkit.messageHandlers) ||
      typeof window.aetherOpenUrl === "function"
  );
}

export function hasNativeClose(): boolean {
  if (typeof window === "undefined") return false;
  return (
    typeof window.aetherCloseWindow === "function" ||
    Boolean(window.webkit?.messageHandlers?.aetherCloseWindow)
  );
}

export function syncNativeTheme(mode: "dark" | "light"): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherSetTheme === "function") {
      window.aetherSetTheme(mode);
      return;
    }
    window.webkit?.messageHandlers?.aetherTheme?.postMessage(mode);
  } catch {
    // Böngészős előnézetben vagy nem támogatott környezetben nincs natív híd
  }
}

/** Jelzés az ablaknak, hogy a bezárás-kérdés látszik; enélkül 1,5 s múlva magától zárul (include/aq_window_close.hpp). */
export function ackNativeClose(action?: "ask" | "tray" | "quit"): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherCloseAck === "function") {
      window.aetherCloseAck(action);
      return;
    }
    window.webkit?.messageHandlers?.aetherCloseAck?.postMessage(action ?? null);
  } catch {}
}

export function closeNativeWindow(action: "tray" | "quit" | "cancel" = "quit"): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherCloseWindow === "function") {
      window.aetherCloseWindow(action);
      return;
    }
    window.webkit?.messageHandlers?.aetherCloseWindow?.postMessage(action);
  } catch {}
}

export function setNativeKeepAwake(enable: boolean): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherKeepAwake === "function") {
      window.aetherKeepAwake(enable);
      return;
    }
    window.webkit?.messageHandlers?.aetherKeepAwake?.postMessage(enable);
  } catch {}
}

/**
 * A linuxos ablak teljes képernyője (`aetherSetFullscreen`, src/aether_gui_linux.cpp). Csak ott van ilyen híd;
 * Windowson, macOS-en és böngészőben nem tesz semmit.
 */
export function setNativeFullscreen(on: boolean): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherSetFullscreen === "function") window.aetherSetFullscreen(on);
  } catch {}
}

/**
 * Ablak teljes képernyője az analóg teljes képernyős módhoz: ha van natív `aetherWindowFullscreen(on)`, azt hívja;
 * különben a szabványos Fullscreen API-t (`requestFullscreen` / `exitFullscreen`, hibája csendben elnyelve).
 * Ha egyik sem elérhető, `false`-t ad vissza; a teljes képernyős réteg ekkor is kitölti az ablakot.
 */
export function setWindowFullscreen(on: boolean): boolean {
  if (typeof window === "undefined") return false;
  try {
    if (typeof window.aetherWindowFullscreen === "function") {
      window.aetherWindowFullscreen(on);
      return true;
    }
    if (typeof document === "undefined") return false;
    if (on) {
      const el = document.documentElement;
      if (el && typeof el.requestFullscreen === "function") {
        void Promise.resolve(el.requestFullscreen()).catch(() => {});
        return true;
      }
      return false;
    }
    if (document.fullscreenElement && typeof document.exitFullscreen === "function") {
      void Promise.resolve(document.exitFullscreen()).catch(() => {});
      return true;
    }
    return false;
  } catch {
    return false;
  }
}

/**
 * A kijelző ébren tartása teljes képernyőn, lejátszás közben (`aetherKeepDisplayAwake`, a natív ablakokban). Kilépéskor a
 * natív oldal magától is visszavonja. Böngészőben nincs hatása.
 */
export function setKeepDisplayAwake(on: boolean): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherKeepDisplayAwake === "function") window.aetherKeepDisplayAwake(on);
  } catch {}
}

export function openExternalUrl(url: string): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherOpenUrl === "function") {
      window.aetherOpenUrl(url);
      return;
    }
    if (window.webkit?.messageHandlers?.aetherOpenUrl) {
      window.webkit.messageHandlers.aetherOpenUrl.postMessage(url);
      return;
    }
    window.open(url, "_blank", "noopener,noreferrer");
  } catch {}
}

export function hasApoConfigurator(): boolean {
  return typeof window !== "undefined" && typeof window.aetherOpenApoConfigurator === "function";
}

export async function openApoConfigurator(): Promise<boolean> {
  if (typeof window === "undefined" || typeof window.aetherOpenApoConfigurator !== "function") {
    return false;
  }
  try {
    const res = await window.aetherOpenApoConfigurator();
    return Boolean(res);
  } catch {
    return false;
  }
}

export function hasNativeFolderPicker(): boolean {
  return typeof window !== "undefined" && typeof window.aetherPickFolder === "function";
}

export async function pickNativeFolder(): Promise<string | null> {
  if (typeof window === "undefined" || typeof window.aetherPickFolder !== "function") return null;
  try {
    const res = await window.aetherPickFolder();
    return typeof res === "string" && res.trim() ? res.trim() : null;
  } catch {
    return null;
  }
}

/**
 * A linuxos ablak (WebKitGTK) fájlválasztója nem tud mappát választani: a `webkitdirectory` ott hatástalan.
 * Ezt a jelölőt a mappás fájl-input `accept` attribútumába téve a natív ablak saját mappaválasztót nyit, és a
 * mappa importálható fájljait adja vissza (src/aether_gui_linux.cpp, onRunFileChooser). Csak Linuxon kerül rá;
 * Windowson (WebView2) és macOS-en marad a böngésző saját mappás inputja.
 */
export const FOLDER_PICK_ACCEPT_MARK = "application/x-aqulify-folder";

export function folderInputAccept(userAgent?: string): string | undefined {
  const ua = userAgent ?? (typeof navigator !== "undefined" ? navigator.userAgent : "");
  return /Linux|X11/.test(ua) && !/Android/.test(ua) ? FOLDER_PICK_ACCEPT_MARK : undefined;
}

export function hasNativeAudioFilePicker(): boolean {
  return typeof window !== "undefined" && typeof window.aetherPickAudioFile === "function";
}

export async function pickNativeAudioFile(): Promise<string | null> {
  if (typeof window === "undefined" || typeof window.aetherPickAudioFile !== "function") return null;
  try {
    const res = await window.aetherPickAudioFile();
    return typeof res === "string" && res.trim() ? res.trim() : null;
  } catch {
    return null;
  }
}

/** Mit tud az ablak videóból (`aqVideoNative({op:"init"})`); null: böngésző vagy videó nélkül fordított ablak. */
export interface NativeVideoInfo {
  ready: boolean;
  mpv: string;
  decoders: string[];
  screens: VideoScreen[];
  /** A 2. kör funkciói, amelyeket ez az ablak tud (video-2-kor-mezok); a motor visszajelzi a `video_state`-ben */
  features?: string[];
  /** Van-e útmutató a hiányzó dekóderek pótlásához ezen a rendszeren (csak a lapé, a motor nem kapja meg) */
  codecGuide?: "fedora";
  /** Az ablak a behúzott zenefájlt is átadja (csak a lapé) */
  audioDrop?: boolean;
}

/** Kérés a natív videórésznek (src/video_window_linux.cpp). Ahol nincs ilyen, null, hatás nélkül. */
export async function nativeVideoCall(req: { op: string; [key: string]: unknown }): Promise<NativeVideoInfo | null> {
  if (typeof window === "undefined" || typeof window.aqVideoNative !== "function") return null;
  try {
    return ((await window.aqVideoNative(req)) as NativeVideoInfo | null) ?? null;
  } catch {
    return null;
  }
}

/** Szöveg a rendszer vágólapjára; hamis, ha egyik út sem működött. A natív út azért kell, mert file:// címen a WebKit nem ad vágólapot. */
export async function copyText(text: string): Promise<boolean> {
  try {
    if (typeof window.aqVideoNative === "function" && ((await window.aqVideoNative({ op: "copytext", text })) as { ok?: boolean } | null)?.ok) return true;
    if (!navigator.clipboard) return false;
    await navigator.clipboard.writeText(text);
    return true;
  } catch {
    return false;
  }
}

/** A natív videórész eseményei (`window.aqVideoEvent`). */
export function onNativeVideoEvent(handler: (ev: Record<string, unknown>) => void): () => void {
  if (typeof window === "undefined") return () => {};
  const own = (ev: Record<string, unknown>) => handler(ev);
  window.aqVideoEvent = own;
  return () => {
    if (window.aqVideoEvent === own) delete window.aqVideoEvent;
  };
}

export function hasNativeVideoPicker(): boolean {
  return typeof window !== "undefined" && typeof window.aetherPickVideoFile === "function";
}

export async function pickNativeVideoFile(): Promise<string | null> {
  if (typeof window === "undefined" || typeof window.aetherPickVideoFile !== "function") return null;
  try {
    const res = await window.aetherPickVideoFile();
    return typeof res === "string" && res.trim() ? res : null;
  } catch {
    return null;
  }
}

export interface NativeLifecycleHandlers {
  /**
   * `engine`: az ablak szerint fut-e a motor (macOS-en mindig), vagy épp kilép, mert a felhasználó a tálcán kilépett. A
   * kezelő dolga a jelzés (ackNativeClose).
   */
  onRequestClose?: (engine?: boolean | "exiting") => void;
  onOccludedChange?: (hidden: boolean) => void;
}

/** A natív héj által hívott globális callbackek regisztrálása */
export function bindNativeLifecycle(handlers: NativeLifecycleHandlers): () => void {
  if (typeof window === "undefined") return () => {};
  const prevClose = window.aqRequestClose;
  const prevOccluded = window.aqSetOccluded;

  window.aqRequestClose = (engine) => {
    if (handlers.onRequestClose) {
      handlers.onRequestClose(engine);
    } else {
      closeNativeWindow("quit");
    }
  };

  window.aqSetOccluded = (hidden: boolean) => {
    handlers.onOccludedChange?.(Boolean(hidden));
  };

  return () => {
    window.aqRequestClose = prevClose;
    window.aqSetOccluded = prevOccluded;
  };
}
