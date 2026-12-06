/// <reference types="vite/client" />

interface WebKitMessageHandler {
  postMessage(message: unknown): void;
}

declare global {
  const __AQULIFY_APP_VERSION__: string;

  interface Window {
    // Béta-biztonsági őr jelzője (index.html boot szkript <-> main.tsx)
    __aqUi5Mounted?: boolean;
    __aqMarkUi5Mounted?: () => void;
    // Közös fordítási tábla (gui_i18n.js, tools/i18n_build.py állítja elő)
    AQ_I18N?: Record<string, Record<string, string>>;
    AQ_WHATSNEW?: Array<{ version: string; date: string; notes: Record<string, string[]> }>;
    // Windows / Linux natív híd
    aetherSetTheme?: (mode: "dark" | "light") => void;
    aetherCloseAck?: (action?: "ask" | "tray" | "quit") => void;
    aetherCloseWindow?: (action?: "tray" | "quit" | "cancel") => void;
    aetherKeepAwake?: (enable: boolean) => void;
    aetherOpenUrl?: (url: string) => void;
    aetherOpenApoConfigurator?: () => boolean | Promise<boolean>;
    aetherPickFolder?: () => string | null | Promise<string | null>;
    aetherPickAudioFile?: () => string | null | Promise<string | null>;
    chrome?: { webview?: unknown };
    Capacitor?: unknown;
    // Natív héj által hívott visszahívások
    aqRequestClose?: () => void;
    aqSetOccluded?: (hidden: boolean) => void;
    // macOS WKWebView híd
    webkit?: {
      messageHandlers?: {
        aetherTheme?: WebKitMessageHandler;
        aetherCloseAck?: WebKitMessageHandler;
        aetherCloseWindow?: WebKitMessageHandler;
        aetherKeepAwake?: WebKitMessageHandler;
        aetherOpenUrl?: WebKitMessageHandler;
        aetherPickFolder?: WebKitMessageHandler;
        aetherPickAudioFile?: WebKitMessageHandler;
      };
    };
  }
}

export {};
