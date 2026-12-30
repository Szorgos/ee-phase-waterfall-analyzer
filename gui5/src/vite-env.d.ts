/// <reference types="vite/client" />

import type { AqulifyImportApi, AutoEqIndexItem } from "@/utils/sharedScripts";

interface WebKitMessageHandler {
  postMessage(message: unknown): void;
}

declare global {
  const __AQULIFY_APP_VERSION__: string;
  // A ../whatsnew.json legutóbbi verziói fordításkor beágyazva (whatsnewBundle.ts)
  const __AQULIFY_WHATSNEW__: Array<{ version: string; notes?: Record<string, unknown> }>;

  interface Window {
    // Az index.html boot szkriptje írja ki, mielőtt bármi a tárolóba írna: volt-e már korábbi Aqulify-beállítás
    __aqHadState?: boolean;
    // Béta-biztonsági őr jelzője (index.html boot szkript <-> main.tsx)
    __aqUi5Mounted?: boolean;
    __aqMarkUi5Mounted?: () => void;
    // A Pi-telepítő alapértéke (natív init-szkript, csak ha az /etc/aqulify/ui-defaults.conf érvényes; R22)
    __aqDefaults?: Readonly<{ graphics?: string }>;
    // Közös fájlok globális exportjai (../gui_i18n.js, ../import_parser.js, ../autoeq_index.js)
    AQ_I18N?: Record<string, Record<string, string>>;
    AQ_WHATSNEW?: Array<{ version: string; date: string; notes: Record<string, string[]> }>;
    AqulifyImport?: AqulifyImportApi;
    AUTOEQ_GLOBAL_INDEX?: AutoEqIndexItem[];
    // Windows / Linux natív híd
    aetherSetTheme?: (mode: "dark" | "light") => void;
    aetherCloseAck?: (action?: "ask" | "tray" | "quit") => void;
    aetherCloseWindow?: (action?: "tray" | "quit" | "cancel") => void;
    aetherKeepAwake?: (enable: boolean) => void;
    aetherSetFullscreen?: (on: boolean) => void; // csak a linuxos ablak (kis kijelző / --kiosk)
    aetherWindowFullscreen?: (on: boolean) => boolean | void; // natív ablak teljes képernyő (analóg teljes képernyős mód)
    /** Videó a linuxos ablakban (src/video_window_linux.cpp) */
    aqVideoNative?: (req: Record<string, unknown>) => Promise<unknown>;
    aqVideoEvent?: (ev: Record<string, unknown>) => void;
    aetherPickVideoFile?: () => Promise<string | null>;
    /** „Megnyitás ezzel”: a várakozó fájlok átvétele; az ablak az aqOpenPending hívással szól, ha új érkezett */
    aqTakeOpenFiles?: () => Promise<unknown>;
    aqOpenPending?: () => void;
    aetherKeepDisplayAwake?: (on: boolean) => void; // teljes képernyőn, lejátszás közben a kijelző ébren marad
    aetherOpenUrl?: (url: string) => void;
    aetherOpenApoConfigurator?: () => boolean | Promise<boolean>;
    aetherPickFolder?: () => string | null | Promise<string | null>;
    aetherPickAudioFile?: () => string | null | Promise<string | null>;
    // „Csomag a videóhoz” (windowsos ablak, ws/videoPackage.ts)
    aqVideoPackageInfo?: () => unknown;
    aqVideoPackagePick?: () => unknown;
    aqVideoPackageInstall?: () => unknown;
    aqVideoPackageDownload?: () => unknown;
    aqVideoPackageCancel?: () => unknown;
    // csak a maces ablakban
    aqVideoPackageSearch?: () => unknown;
    chrome?: { webview?: unknown };
    Capacitor?: unknown;
    // Natív héj által hívott visszahívások
    aqRequestClose?: (engine?: boolean | "exiting") => void; // include/aq_window_close.hpp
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
