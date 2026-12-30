import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore, type StageMode } from "@/store/dspStore";
import { usePlayerStore, type LibrarySubTab } from "@/store/playerStore";
import { useSystemStore, type ActiveModalId } from "@/store/systemStore";
import { openMeasureView } from "@/views/measure/navigation";
import { isViewAvailable, type MeasureViewId } from "@/views/measure/measureViews";
import type { MeasurePage } from "@/views/measure/measureStore";
import type { SettingsTabId } from "@/views/SettingsView";
import { requestSettingsTab } from "@/views/settings/settingsTabRequest";
import { openCompareView } from "@/views/tools/compare/CompareView";
import type { ChainModuleId } from "@/ws/protocol";
import { leaveHelp } from "./helpStore";

type ToolDialog = Extract<ActiveModalId, "importAutoEq" | "remote" | "burnIn" | "autoProfile" | "soundQuality">;

export type HelpPlace =
  | { at: "module"; id: ChainModuleId }
  | { at: "stage"; id: StageMode }
  | { at: "library"; id: LibrarySubTab }
  | { at: "settings"; id: SettingsTabId }
  | { at: "measure"; id: MeasurePage; view?: MeasureViewId }
  // Oldal nélkül: a nézet oldalát az `openMeasureView` dönti el (a lecsengés nézetei a Lecsengés oldalon vannak)
  | { at: "measure"; id?: undefined; view: MeasureViewId }
  | { at: "tool"; id: ToolDialog }
  | { at: "compare" }
  | { at: "sound" }
  | { at: "cover" };

/**
 * A cikkhez tartozó hely a felületen. Csak ott van bejegyzés, ahol a hely egyértelmű; a többi cikknél nincs gomb. A gomb
 * csak odavisz: mérést és lejátszást nem indít, modult nem kapcsol, beállítást nem változtat.
 */
export const HELP_PLACES: Record<string, HelpPlace> = {
  "parametrikus-eq": { at: "module", id: "eq" },
  "eq-szuromodok": { at: "module", id: "eq" },
  "preamp-tulvezerles": { at: "module", id: "eq" },
  "varhato-gorbe": { at: "module", id: "eq" },
  convolver: { at: "module", id: "convolver" },
  loudness: { at: "module", id: "loudness" },
  "magic-touch": { at: "module", id: "magic" },
  crossfeed: { at: "module", id: "crossfeed" },
  "stereo-tools": { at: "module", id: "stereo" },
  "bass-enhancer": { at: "module", id: "bass" },
  felharmonikusok: { at: "module", id: "harmonics" },
  kompresszor: { at: "module", id: "compressor" },
  "mono-melyvagas": { at: "module", id: "mono" },
  melyvagas: { at: "module", id: "subsonic" },
  autogain: { at: "module", id: "autogain" },
  limiter: { at: "module", id: "limiter" },
  "csatornak-dither": { at: "module", id: "outstage" },
  "tobb-kimenet-keresztvalto": { at: "module", id: "outputs" },
  "hangutankenti-eq": { at: "module", id: "outputs" },
  "grafikon-kezelese": { at: "stage", id: "curve" },
  vizeses: { at: "stage", id: "waterfall" },
  "analog-nezet": { at: "stage", id: "analog" },
  "latvany-nezet": { at: "stage", id: "visual" },
  "elo-spektrogram": { at: "stage", id: "spectrogram" },
  "eredeti-feldolgozott": { at: "sound" },
  "profil-mentese": { at: "sound" },
  "celgorbe-profil": { at: "sound" },
  zenetar: { at: "library", id: "albums" },
  zenelejatszas: { at: "library", id: "folders" },
  "listak-okos-listak": { at: "library", id: "lists" },
  "sor-es-lejatszo": { at: "library", id: "queue" },
  internetradio: { at: "library", id: "radio" },
  "most-szol-jelut": { at: "cover" },
  dalszoveg: { at: "cover" },
  "film-nezese": { at: "cover" },
  "nem-szol-semmi": { at: "settings", id: "device" },
  "hangeszkoz-puffer": { at: "settings", id: "device" },
  "halozati-vevo-upnp": { at: "settings", id: "output" },
  "kizarolagos-mod-asio": { at: "settings", id: "player" },
  "mashogy-szol": { at: "settings", id: "player" },
  "audiofil-huncutsag": { at: "settings", id: "player" },
  billentyuk: { at: "settings", id: "keys" },
  dsd: { at: "settings", id: "player" },
  felmintavetelezes: { at: "settings", id: "rate" },
  terhelesjelzo: { at: "settings", id: "rate" },
  "megjelenes-nyelv": { at: "settings", id: "general" },
  "frissites-hibabejelentes": { at: "settings", id: "general" },
  "elso-szobameres": { at: "measure", id: "result" },
  "eredmeny-oldal": { at: "measure", id: "result" },
  "bal-jobb-igazitas": { at: "measure", id: "result" },
  "korrekcio-beallitasai": { at: "measure", id: "result" },
  "ellenorzo-meres": { at: "measure", id: "result" },
  "melyik-mikrofon": { at: "measure", id: "result" },
  "mikrofon-kalibracio": { at: "measure", id: "result" },
  "gorbek-olvasasa": { at: "measure", id: "analysis" },
  "zaj-zenges": { at: "measure", view: "spectrogram" },
  "meres-vizeses": { at: "measure", view: "csd" },
  "lecsenges-ajanlas": { at: "measure", view: "acoustics" },
  "grafikon-tartomany": { at: "measure", id: "analysis" },
  fazissimitas: { at: "measure", id: "analysis", view: "excess_common" },
  szobarajz: { at: "measure", id: "plan" },
  "fejhallgatok-osszevetese": { at: "compare" },
  "kesz-profil-fejhallgatohoz": { at: "tool", id: "importAutoEq" },
  "celgorbe-illesztes": { at: "tool", id: "importAutoEq" },
  "profil-import-export": { at: "tool", id: "importAutoEq" },
  "vezerles-telefonrol": { at: "tool", id: "remote" },
  "burn-in": { at: "tool", id: "burnIn" },
  "auto-profil": { at: "tool", id: "autoProfile" },
  "hangminoseg-fokozatok": { at: "tool", id: "soundQuality" },
  "video-kesik": { at: "tool", id: "soundQuality" },
  "torz-vagy-recseg": { at: "tool", id: "soundQuality" },
};

const MODULE_LABELS: Record<ChainModuleId, string> = {
  eq: "mod.eq",
  convolver: "mod.convolver",
  loudness: "mod.loudness",
  magic: "mod.magic",
  crossfeed: "mod.crossfeed",
  stereo: "mod.stereo",
  bass: "mod.bass",
  harmonics: "mod.harmonics",
  compressor: "mod.compressor",
  mono: "mod.mono",
  subsonic: "ctl.monoSubsonic",
  autogain: "mod.autogain",
  limiter: "mod.limiter",
  outstage: "os.tab",
  outputs: "mo.tab",
};
const STAGE_LABELS: Record<StageMode, string> = {
  curve: "ui5.stageCurve",
  waterfall: "ui5.stageWaterfall",
  analog: "analog.tab",
  visual: "vis.tab",
  spectrogram: "meas.view.spectrogram",
};
const LIBRARY_LABELS: Record<LibrarySubTab, string> = {
  albums: "lib.albums",
  folders: "lib.folders",
  films: "lib.filmsTitle",
  lists: "lib.lists",
  queue: "lib.queue",
  radio: "lib.radio",
};
const SETTINGS_LABELS: Record<SettingsTabId, string> = {
  device: "dev.tabDevice",
  output: "dev.tabOutput",
  player: "dev.tabPlayer",
  rate: "dev.tabRate",
  general: "dev.tabGeneral",
  keys: "keys.title",
};
const MEASURE_LABELS: Record<MeasurePage, string> = {
  result: "meas.page.result",
  analysis: "meas.page.analysis",
  decay: "meas.page.decay",
  plan: "meas.page.plan",
  subalign: "meas.page.subalign",
  archive: "meas.page.archive",
};
const TOOL_LABELS: Record<ToolDialog, string> = {
  importAutoEq: "imp.title",
  remote: "remote.title",
  burnIn: "burnin.title",
  autoProfile: "profile.autoSwitch",
  soundQuality: "sq.title",
};

export interface PlaceState {
  connected: boolean;
  caps: readonly string[];
  hasMultiout: boolean;
  hasQuality: boolean;
}

/** A cikk helye, ha most elérhető; null: nincs mit megnyitni (nem egyértelmű, vagy ez a motor nem tudja). */
export function helpPlace(articleId: string, s: PlaceState): HelpPlace | null {
  const place = Object.hasOwn(HELP_PLACES, articleId) ? HELP_PLACES[articleId]! : null;
  if (!place) return null;
  if (place.at === "module" && place.id === "outputs" && !s.hasMultiout) return null;
  if (place.at === "measure" && place.view && !isViewAvailable(place.view, s.caps)) return null;
  // Az Eszközök kártyáinak gombja kapcsolat nélkül tiltott, ezért innen sem nyílik
  if (place.at === "tool" && (!s.connected || (place.id === "soundQuality" && !s.hasQuality))) return null;
  return place;
}

/** A hely neve a képernyőn látható feliratokból, például „Beállítások › Eszköz”. */
export function placeLabel(place: HelpPlace, lang: LangCode): string {
  const keys: string[] = (() => {
    switch (place.at) {
      case "module":
        return ["view.sound", MODULE_LABELS[place.id]];
      case "stage":
        return ["view.sound", STAGE_LABELS[place.id]];
      case "library":
        return ["view.library", LIBRARY_LABELS[place.id]];
      case "settings":
        return ["nav.settings", SETTINGS_LABELS[place.id]];
      case "measure":
        return ["meas.title", place.view ? `meas.view.${place.view}` : MEASURE_LABELS[place.id]];
      case "tool":
        return ["nav.tools", TOOL_LABELS[place.id]];
      case "compare":
        return ["nav.tools", "hpc.cardTitle"];
      case "sound":
        return ["view.sound"];
      case "cover":
        return ["nav.cover"];
    }
  })();
  return keys.map((k) => translate(lang, k)).join(" › ");
}

/** Bezárja a Súgót, és megnyitja a helyet. */
export function goToPlace(place: HelpPlace): void {
  leaveHelp();
  const app = useAppStore.getState();
  const dsp = useDspStore.getState();
  switch (place.at) {
    case "module":
      app.setActiveView("sound");
      // A lánc helyén a lejátszási sor is állhat; akkor a modul nem látszana
      usePlayerStore.getState().setQueuePanelInSound(false);
      dsp.setStageMode("curve");
      dsp.setSelectedModule(place.id);
      // Keskeny ablakban a lánc fiókban van
      app.setInspectorOpen(true);
      return;
    case "stage":
      app.setActiveView("sound");
      if (place.id === "curve") dsp.setSelectedModule("eq");
      dsp.setStageMode(place.id);
      return;
    case "library":
      app.setActiveView("library");
      usePlayerStore.getState().setLibTab(place.id);
      return;
    case "settings":
      requestSettingsTab(place.id);
      app.setActiveView("settings");
      return;
    case "measure":
      openMeasureView(place.view, undefined, place.id);
      return;
    case "tool":
      app.setActiveView("tools");
      app.setToolsPage("cards");
      useSystemStore.getState().openModal(place.id);
      return;
    case "compare":
      openCompareView();
      return;
    case "sound":
    case "cover":
      app.setActiveView(place.at);
      return;
  }
}
