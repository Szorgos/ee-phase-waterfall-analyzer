/**
 * Melyik nézethez melyik cikk tartozik. A nézetek csak a téma nevét adják meg (`<HelpLink topic="…" />`), így egy cikk
 * átnevezése vagy cseréje csak ezt a fájlt érinti.
 */
import type { SettingsTabId } from "@/views/SettingsView";
import type { StageMode } from "@/store/dspStore";
import type { LibrarySubTab } from "@/store/playerStore";
import type { ChainModuleId } from "@/ws/protocol";

type ToolTopic =
  | "autoeq"
  | "room"
  | "measure"
  | "result"
  | "roomplan"
  | "subalign"
  | "archive"
  | "target"
  | "microphone"
  | "compare"
  | "remote"
  | "burnin"
  | "autoprofile"
  | "quality";

export type HelpTopic =
  | `module.${ChainModuleId}`
  | `stage.${StageMode}`
  | `library.${LibrarySubTab}`
  | `settings.${SettingsTabId}`
  | `tool.${ToolTopic}`
  | "cover"
  | "film";

export const HELP_TOPICS: Record<HelpTopic, string> = {
  "module.eq": "parametrikus-eq",
  "module.convolver": "convolver",
  "module.loudness": "loudness",
  "module.magic": "magic-touch",
  "module.crossfeed": "crossfeed",
  "module.stereo": "stereo-tools",
  "module.bass": "bass-enhancer",
  "module.harmonics": "felharmonikusok",
  "module.compressor": "kompresszor",
  "module.mono": "mono-melyvagas",
  "module.subsonic": "melyvagas",
  "module.autogain": "autogain",
  "module.limiter": "limiter",
  "module.outstage": "csatornak-dither",
  "module.outputs": "tobb-kimenet-keresztvalto",
  "stage.curve": "grafikon-kezelese",
  "stage.waterfall": "vizeses",
  "stage.analog": "analog-nezet",
  "stage.visual": "latvany-nezet",
  "stage.spectrogram": "elo-spektrogram",
  "library.albums": "zenetar",
  "library.folders": "zenelejatszas",
  "library.films": "zenetar",
  "library.lists": "listak-okos-listak",
  "library.queue": "sor-es-lejatszo",
  "library.radio": "internetradio",
  "settings.device": "hangeszkoz-puffer",
  "settings.output": "halozati-vevo-upnp",
  "settings.player": "kizarolagos-mod-asio",
  "settings.rate": "felmintavetelezes",
  "settings.general": "megjelenes-nyelv",
  "settings.keys": "billentyuk",
  "tool.autoeq": "kesz-profil-fejhallgatohoz",
  "tool.room": "elso-szobameres",
  "tool.measure": "gorbek-olvasasa",
  "tool.result": "eredmeny-oldal",
  "tool.roomplan": "szobarajz",
  "tool.subalign": "melynyomo-illesztese",
  "tool.archive": "meresek-tara",
  "tool.target": "celgorbe-profil",
  "tool.microphone": "melyik-mikrofon",
  "tool.compare": "fejhallgatok-osszevetese",
  "tool.remote": "vezerles-telefonrol",
  "tool.burnin": "burn-in",
  "tool.autoprofile": "auto-profil",
  "tool.quality": "hangminoseg-fokozatok",
  cover: "most-szol-jelut",
  film: "film-nezese",
};
