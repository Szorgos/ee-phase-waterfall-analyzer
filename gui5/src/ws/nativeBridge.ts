/**
 * Egységes natív JS híd Windows (WebView2), Linux (WebKitGTK) és macOS (WKWebView) alá.
 * A macOS WKWebView webkit.messageHandlers.<név>.postMessage(...) hívást használ,
 * míg Windows és Linux közvetlen window.aether*(...) függvényeket ad át.
 */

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

export function ackNativeClose(action: "ask" | "tray" | "quit"): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherCloseAck === "function") {
      window.aetherCloseAck(action);
      return;
    }
    window.webkit?.messageHandlers?.aetherCloseAck?.postMessage(action);
  } catch {
    // Figyelmen kívül hagyható
  }
}

export function closeNativeWindow(): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherCloseWindow === "function") {
      window.aetherCloseWindow();
      return;
    }
    window.webkit?.messageHandlers?.aetherCloseWindow?.postMessage(null);
  } catch {
    // Figyelmen kívül hagyható
  }
}

export function setNativeKeepAwake(enable: boolean): void {
  if (typeof window === "undefined") return;
  try {
    if (typeof window.aetherKeepAwake === "function") {
      window.aetherKeepAwake(enable);
      return;
    }
    window.webkit?.messageHandlers?.aetherKeepAwake?.postMessage(enable);
  } catch {
    // Figyelmen kívül hagyható
  }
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
  } catch {
    // Figyelmen kívül hagyható
  }
}

export interface NativeLifecycleHandlers {
  onRequestClose?: () => void;
  onOccludedChange?: (hidden: boolean) => void;
}

/** A natív héj által hívott globális callbackek regisztrálása */
export function bindNativeLifecycle(handlers: NativeLifecycleHandlers): () => void {
  if (typeof window === "undefined") return () => {};
  const prevClose = window.aqRequestClose;
  const prevOccluded = window.aqSetOccluded;

  window.aqRequestClose = () => {
    if (handlers.onRequestClose) {
      handlers.onRequestClose();
    } else {
      // A 2. fázis vázában alapértelmezett: a bezárási kérésre azonnal válaszolunk, hogy az ablak ne akadjon el
      ackNativeClose("quit");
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
