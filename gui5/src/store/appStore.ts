import { create } from "zustand";
import {
  applyLangToDocument,
  detectInitialLang,
  isValidLang,
  type LangCode,
} from "@/i18n";
import {
  applyButtonStyleToDocument,
  applyLayoutToDocument,
  applyThemeToDocument,
  readStoredButtonStyle,
  readStoredTheme,
  resolveConcreteTheme,
  themeFamilyOf,
  type ButtonStyle,
  type ConcreteThemeId,
  type ThemeFamily,
  type ThemePreference,
} from "@/theme/themes";
import {
  readDisplayModePref,
  resolveInitialDisplayMode,
  saveDisplayModePref,
  type DisplayMode,
  type DisplayModePref,
} from "@/utils/displayMode";
import { applyGfxToDocument, resolveGfx, saveGfx, type GfxMode, type GfxSource } from "@/utils/hostEnv";
import type {
  AudioOptsMessage,
  ConnectionPhase,
  EngineStateMessage,
  EngineStatusMessage,
  MultiOutMessage,
  PlayerStatusMessage,
  ServerMessage,
  TargetInfo,
} from "@/ws/protocol";

export type WorkspaceId = "sound" | "library" | "cover" | "tools" | "settings";

const VALID_VIEWS = new Set<string>(["sound", "library", "cover", "tools", "settings"]);
const STORAGE_VIEW = "aqulify_main_view";

function readInitialView(): WorkspaceId {
  try {
    const raw = localStorage.getItem(STORAGE_VIEW);
    if (raw && VALID_VIEWS.has(raw)) return raw as WorkspaceId;
  } catch {
    // Figyelmen kívül hagyható
  }
  return "sound";
}

/** F3 / J5: az Eszközök munkaterület oldala: kártyák, Mérés vagy Összevetés. */
export type ToolsPage = "cards" | "measure" | "compare";
const STORAGE_TOOLS_PAGE = "aqulify_tools_page";
export const STORAGE_PLAYER_LEVEL_METER = "aqulify_player_level_meter";

function readInitialPlayerLevelMeter(): boolean {
  try {
    return localStorage.getItem(STORAGE_PLAYER_LEVEL_METER) === "1";
  } catch {
    return false;
  }
}

function readInitialToolsPage(): ToolsPage {
  try {
    const raw = localStorage.getItem(STORAGE_TOOLS_PAGE);
    if (raw === "measure" || raw === "compare") return raw;
  } catch {
    // Figyelmen kívül hagyható
  }
  return "cards";
}

export interface PlayerSummary {
  available: boolean;
  app: string;
  playing: boolean;
  title: string;
  artist: string;
  album: string;
  position: number;
  duration: number;
  volume: number;
  muted: boolean;
  canPlay: boolean;
  canPause: boolean;
  canNext: boolean;
  canPrev: boolean;
  canSeek: boolean;
}

export interface AppState {
  // Kapcsolat és motor-telemetria
  connectionPhase: ConnectionPhase;
  activePort: number | null;
  engineVersion: string | null;
  enginePlatform: string | null;
  sampleRate: number | null;
  outputRate: number | null;
  bufferSize: number | null;
  cpuLoad: number | null;
  masterBypass: boolean;
  targets: TargetInfo[];
  activeTargetId: string;
  engineState: EngineStateMessage | null;
  multiout: MultiOutMessage | null;
  audioOpts: AudioOptsMessage | null;
  player: PlayerSummary;
  occluded: boolean;

  // UI beállítások és navigáció
  activeView: WorkspaceId;
  /** F3: az Eszközök munkaterületen belüli oldal */
  toolsPage: ToolsPage;
  layoutId: "inspektor";
  themePref: ThemePreference;
  resolvedTheme: ConcreteThemeId;
  /** A témaváltó gomb ehhez a családhoz tér vissza a „Rendszer” után (a legutóbb választott család). */
  lastThemeFamily: ThemeFamily;
  buttonStyle: ButtonStyle;
  /** R22: az érvényes grafikai mód és a forrása (felhasználó / telepítő / alapérték) */
  gfxMode: GfxMode;
  gfxSource: GfxSource;
  /** V3 3c: kompakt sztereó szintcsík a lejátszósávban (alapból ki, R5) */
  playerLevelMeter: boolean;
  lang: LangCode;
  inspectorOpen: boolean;
  /** Kis kijelző (Pi) nézet: a kézi választás és az érvényes nézet (utils/displayMode.ts) */
  displayModePref: DisplayModePref;
  displayMode: DisplayMode;

  // Műveletek
  setConnectionPhase: (phase: ConnectionPhase, port: number | null) => void;
  ingestServerMessage: (msg: ServerMessage) => void;
  setActiveView: (view: WorkspaceId) => void;
  setToolsPage: (page: ToolsPage) => void;
  setThemePref: (pref: ThemePreference) => void;
  refreshSystemTheme: () => void;
  setButtonStyle: (style: ButtonStyle) => void;
  setGfxMode: (mode: GfxMode) => void;
  setPlayerLevelMeter: (enabled: boolean) => void;
  setLang: (lang: LangCode, persist?: boolean) => void;
  setActiveTargetId: (targetId: string) => void;
  setInspectorOpen: (open: boolean) => void;
  toggleInspector: () => void;
  setOccluded: (hidden: boolean) => void;
  /** a választás mentve; az érvényes nézet azonnal, újratöltés nélkül vált */
  setDisplayModePref: (pref: DisplayModePref) => void;
}

const initialThemePref = readStoredTheme();
const initialResolvedTheme = resolveConcreteTheme(initialThemePref);
const initialButtonStyle = readStoredButtonStyle();
const initialGfx = resolveGfx();
const initialLang = detectInitialLang();
const initialDisplayModePref = readDisplayModePref();

export const useAppStore = create<AppState>((set, get) => ({
  connectionPhase: "connecting",
  activePort: null,
  engineVersion: null,
  enginePlatform: null,
  sampleRate: null,
  outputRate: null,
  bufferSize: null,
  cpuLoad: null,
  masterBypass: false,
  targets: [],
  activeTargetId: "local",
  engineState: null,
  multiout: null,
  audioOpts: null,
  player: {
    available: false,
    app: "",
    playing: false,
    title: "",
    artist: "",
    album: "",
    position: 0,
    duration: 0,
    volume: 100,
    muted: false,
    canPlay: false,
    canPause: false,
    canNext: false,
    canPrev: false,
    canSeek: false,
  },
  occluded: false,

  activeView: readInitialView(),
  toolsPage: readInitialToolsPage(),
  layoutId: "inspektor",
  themePref: initialThemePref,
  resolvedTheme: initialResolvedTheme,
  lastThemeFamily: themeFamilyOf(initialResolvedTheme),
  buttonStyle: initialButtonStyle,
  gfxMode: initialGfx.mode,
  gfxSource: initialGfx.source,
  playerLevelMeter: readInitialPlayerLevelMeter(),
  lang: initialLang,
  inspectorOpen: false,
  displayModePref: initialDisplayModePref,
  displayMode: resolveInitialDisplayMode(initialDisplayModePref),

  setConnectionPhase: (phase, port) => {
    set((prev) => ({
      connectionPhase: phase,
      activePort: port,
      // Ha lekapcsolódtunk, a régi telemetria-mutatók maradhatnak vagy nullázhatók, de verziót csak újrakapcsolódásig tartunk meg tisztán
      engineVersion: phase === "disconnected" ? null : prev.engineVersion,
    }));
  },

  ingestServerMessage: (msg) => {
    if (msg.type === "state") {
      const m = msg as EngineStateMessage;
      const version =
        (typeof m.version === "string" && m.version) ||
        (typeof m.engine_version === "string" && m.engine_version) ||
        (typeof m.app_version === "string" && m.app_version) ||
        get().engineVersion;
      const bypass =
        typeof m.master_bypass === "boolean"
          ? m.master_bypass
          : typeof m.bypass === "boolean"
            ? m.bypass
            : get().masterBypass;

      set((prev) => ({
        engineState: m,
        engineVersion: version,
        enginePlatform: typeof m.platform === "string" ? m.platform : prev.enginePlatform,
        sampleRate: typeof m.sample_rate === "number" ? m.sample_rate : prev.sampleRate,
        outputRate: typeof m.output_rate === "number" ? m.output_rate : prev.outputRate,
        masterBypass: bypass,
      }));

      // Kétirányú nyelv-szinkron: ha a motor nyelvet küld és nincs még eltérő helyi preferencia, átvehetjük
      if (typeof m.language === "string" && isValidLang(m.language)) {
        const hasLocalLang = (() => {
          try {
            return Boolean(localStorage.getItem("aqulify_lang"));
          } catch {
            return false;
          }
        })();
        if (!hasLocalLang && m.language !== get().lang) {
          applyLangToDocument(m.language, false);
          set({ lang: m.language });
        }
      }
      return;
    }

    if (msg.type === "status") {
      const m = msg as EngineStatusMessage;
      const version =
        (typeof m.version === "string" && m.version) ||
        (typeof m.engine_version === "string" && m.engine_version) ||
        get().engineVersion;
      set((prev) => {
        let nextPlayer = prev.player;
        if (m.media || m.volume) {
          const md = m.media;
          const vol = m.volume;
          const can = md?.can;
          nextPlayer = {
            ...prev.player,
            available: md ? Boolean(md.available) : prev.player.available,
            app: typeof md?.app === "string" ? md.app : prev.player.app,
            playing: typeof md?.playing === "boolean" ? md.playing : prev.player.playing,
            title: typeof md?.title === "string" ? md.title : md?.available === false ? "" : prev.player.title,
            artist: typeof md?.artist === "string" ? md.artist : md?.available === false ? "" : prev.player.artist,
            album: typeof md?.album === "string" ? md.album : md?.available === false ? "" : prev.player.album,
            position: typeof md?.position === "number" ? md.position : prev.player.position,
            duration: typeof md?.duration === "number" ? md.duration : prev.player.duration,
            canPlay: can ? Boolean(can.play) : md ? prev.player.canPlay : prev.player.canPlay,
            canPause: can ? Boolean(can.pause) : md ? prev.player.canPause : prev.player.canPause,
            canNext: can ? Boolean(can.next) : md ? prev.player.canNext : prev.player.canNext,
            canPrev: can ? Boolean(can.previous ?? can.prev) : md ? prev.player.canPrev : prev.player.canPrev,
            canSeek: can ? Boolean(can.seek) : md ? prev.player.canSeek : prev.player.canSeek,
            volume:
              typeof vol?.level === "number" && Number.isFinite(vol.level)
                ? Math.round(vol.level * 100)
                : prev.player.volume,
            muted: typeof vol?.muted === "boolean" ? vol.muted : prev.player.muted,
          };
        }
        return {
          engineVersion: version,
          enginePlatform: typeof m.platform === "string" ? m.platform : prev.enginePlatform,
          sampleRate: typeof m.sample_rate === "number" ? m.sample_rate : prev.sampleRate,
          outputRate: typeof m.output_rate === "number" ? m.output_rate : prev.outputRate,
          bufferSize: typeof m.buffer_size === "number" ? m.buffer_size : prev.bufferSize,
          cpuLoad: typeof m.cpu_load === "number" ? m.cpu_load : prev.cpuLoad,
          masterBypass: typeof m.bypass === "boolean" ? m.bypass : prev.masterBypass,
          player: nextPlayer,
        };
      });
      return;
    }

    if (msg.type === "targets" && Array.isArray(msg.targets)) {
      set({ targets: msg.targets as TargetInfo[] });
      return;
    }

    if (msg.type === "multiout") {
      set({ multiout: msg as MultiOutMessage });
      return;
    }

    if (msg.type === "audio_opts") {
      set({ audioOpts: msg as AudioOptsMessage });
      return;
    }

    if (msg.type === "player" || msg.type === "player_status" || msg.type === "now_playing") {
      const m = msg as PlayerStatusMessage;
      set((prev) => ({
        player: {
          ...prev.player,
          available: true,
          playing:
            typeof m.playing === "boolean"
              ? m.playing
              : typeof m.state === "string"
                ? m.state === "playing"
                : prev.player.playing,
          title: typeof m.title === "string" ? m.title : prev.player.title,
          artist: typeof m.artist === "string" ? m.artist : prev.player.artist,
          album: typeof m.album === "string" ? m.album : prev.player.album,
          position: typeof m.position === "number" ? m.position : prev.player.position,
          duration: typeof m.duration === "number" ? m.duration : prev.player.duration,
          volume: typeof m.volume === "number" ? m.volume : prev.player.volume,
          muted: typeof m.muted === "boolean" ? m.muted : prev.player.muted,
        },
      }));
    }
  },

  setActiveView: (view) => {
    try {
      localStorage.setItem(STORAGE_VIEW, view);
    } catch {
      // Figyelmen kívül hagyható
    }
    set({ activeView: view, inspectorOpen: false });
  },

  setToolsPage: (page) => {
    try {
      localStorage.setItem(STORAGE_TOOLS_PAGE, page);
    } catch {
      // Figyelmen kívül hagyható
    }
    set({ toolsPage: page, inspectorOpen: false });
  },

  setThemePref: (pref) => {
    const resolved = applyThemeToDocument(pref, true);
    set((prev) => ({
      themePref: pref,
      resolvedTheme: resolved,
      lastThemeFamily: pref === "system" ? prev.lastThemeFamily : themeFamilyOf(pref),
    }));
  },

  refreshSystemTheme: () => {
    const pref = get().themePref;
    if (pref === "system") {
      const resolved = applyThemeToDocument("system", false);
      set({ resolvedTheme: resolved });
    }
  },

  setButtonStyle: (style) => {
    applyButtonStyleToDocument(style, true);
    set({ buttonStyle: style });
  },

  setGfxMode: (mode) => {
    saveGfx(mode);
    applyGfxToDocument(mode);
    set({ gfxMode: mode, gfxSource: "user" });
  },

  setPlayerLevelMeter: (enabled) => {
    try {
      localStorage.setItem(STORAGE_PLAYER_LEVEL_METER, enabled ? "1" : "0");
    } catch {
      // Privát/korlátozott tárhely esetén csak a munkamenet idejére érvényes
    }
    set({ playerLevelMeter: enabled });
  },

  setLang: (lang, persist = true) => {
    applyLangToDocument(lang, persist);
    set({ lang });
  },

  setActiveTargetId: (targetId) => {
    set({ activeTargetId: targetId || "local" });
  },

  setInspectorOpen: (open) => set({ inspectorOpen: open }),
  toggleInspector: () => set((s) => ({ inspectorOpen: !s.inspectorOpen })),
  setOccluded: (hidden) => set({ occluded: hidden }),
  setDisplayModePref: (pref) => {
    saveDisplayModePref(pref);
    set({ displayModePref: pref, displayMode: resolveInitialDisplayMode(pref), inspectorOpen: false });
  },
}));

// Induláskor az elrendezés és a grafikai mód attribútumának biztosítása (az index.html már beállította)
applyLayoutToDocument("inspektor", false);
applyGfxToDocument(initialGfx.mode);
