import type { LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { AqulifyWsClient } from "@/ws/client";
import { bindNativeLifecycle } from "@/ws/nativeBridge";
import type { ClientMessage, SpectrumMessage } from "@/ws/protocol";

type SpectrumListener = (msg: SpectrumMessage) => void;
const spectrumListeners = new Set<SpectrumListener>();

let wsClient: AqulifyWsClient | null = null;
let cleanupLifecycle: (() => void) | null = null;
let cleanupMedia: (() => void) | null = null;

/** Feliratkozás a 60 Hz-es spektrum-üzenetekre React újrarenderelés nélkül */
export function subscribeSpectrum(listener: SpectrumListener): () => void {
  spectrumListeners.add(listener);
  return () => {
    spectrumListeners.delete(listener);
  };
}

export function startEngineSession(): () => void {
  if (wsClient) {
    return () => stopEngineSession();
  }

  wsClient = new AqulifyWsClient({
    onPhaseChange: (phase, port) => {
      useAppStore.getState().setConnectionPhase(phase, port);
    },
    onMessage: (msg) => {
      useAppStore.getState().ingestServerMessage(msg);
    },
    onSpectrum: (spec) => {
      for (const listener of spectrumListeners) {
        listener(spec);
      }
    },
  });
  wsClient.start();

  cleanupLifecycle = bindNativeLifecycle({
    onOccludedChange: (hidden) => {
      useAppStore.getState().setOccluded(hidden);
    },
  });

  if (typeof window !== "undefined" && typeof window.matchMedia === "function") {
    const mq = window.matchMedia("(prefers-color-scheme: light)");
    const onSchemeChange = () => useAppStore.getState().refreshSystemTheme();
    mq.addEventListener?.("change", onSchemeChange);
    cleanupMedia = () => mq.removeEventListener?.("change", onSchemeChange);
  }

  return () => stopEngineSession();
}

export function stopEngineSession(): void {
  if (wsClient) {
    wsClient.stop();
    wsClient = null;
  }
  if (cleanupLifecycle) {
    cleanupLifecycle();
    cleanupLifecycle = null;
  }
  if (cleanupMedia) {
    cleanupMedia();
    cleanupMedia = null;
  }
}

export function sendEngineMessage(msg: ClientMessage): boolean {
  return wsClient ? wsClient.send(msg) : false;
}

export function changeLanguageAndSync(lang: LangCode): void {
  useAppStore.getState().setLang(lang, true);
  sendEngineMessage({ type: "set_language", language: lang });
}

export function changeTargetAndReconnect(targetId: string): void {
  useAppStore.getState().setActiveTargetId(targetId);
  wsClient?.setTarget(targetId);
}

/** Visszaút a 4.0-s klasszikus felületre (file:// alatt is egyértelmű ?ui=4 paraméterrel) */
export function switchToClassicUi(): void {
  try {
    localStorage.setItem("aqulify_ui_version", "4");
  } catch {
    // Figyelmen kívül hagyható
  }
  if (typeof window !== "undefined") {
    window.location.replace("../gui_integrated_system.html?ui=4");
  }
}
