import type { ReactNode } from "react";
import { SoundQualityDialog } from "@/components/dialogs/SoundQualityDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildSoundViewSlots } from "@/views/SoundView";
import { mount as mountTerulet, type Terulet } from "./bejaro";

/**
 * A Hang nézet területei és kiinduló állapota a funkció-tesztkörhöz. Az S1 bejárása
 * (`tesztkor-hang-bejaras.test.tsx`) és az S3 angol futása (`tesztkor-nezetek-bejaras.test.tsx`) is ezt használja.
 */
// ------------------------------------------------------------------ kiinduló állapot

const INITIAL = {
  dsp: useDspStore.getState(),
  sys: useSystemStore.getState(),
  player: usePlayerStore.getState(),
  tools: useToolsStore.getState(),
};

const MODULOK = [
  "eq", "convolver", "loudness", "magic", "crossfeed", "stereo", "bass", "mono", "autogain", "limiter", "outstage",
] as const;

// Hat sáv: a sávcsökkentő gomb csak öt fölött él
const SAVOK = [
  { type: 1, mode: 0, slope: 0, freq: 60, gain: 2, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 100, gain: 3, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 400, gain: -1, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 1000, gain: -2, q: 1.4, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 3000, gain: 1, q: 2, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 8000, gain: 1.5, q: 0.7, width: 1 },
];

export function multiout(mode: "zones" | "crossover") {
  const way = () => ({ on: true, bands: [{ type: "bell", freq: 1000, gain: -3, q: 1 }] });
  return {
    enabled: true,
    mode,
    slope: 24,
    crossovers: [2000],
    outputs: [
      { sink: "a", band: 0, gain: 0, delay: 0, invert: false, enabled: true, way: way() },
      { sink: "b", band: 1, gain: 0, delay: 0, invert: false, enabled: true, way: way() },
    ],
    sinks: [
      { name: "a", desc: "A kimenet" },
      { name: "b", desc: "B kimenet" },
    ],
  };
}

let NYELV: "hu" | "en" = "hu";

export function baseline(extra: Record<string, unknown> = {}): void {
  localStorage.clear();
  useSystemStore.setState(INITIAL.sys, true);
  usePlayerStore.setState(INITIAL.player, true);
  useToolsStore.setState(INITIAL.tools, true);
  useTargetOverlayStore.getState().resetForTests();
  useAppStore.setState({ connectionPhase: "connected", lang: NYELV });
  const modes = { eq: 0, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 };
  const d = INITIAL.dsp;
  useDspStore.setState(
    {
      ...d,
      hasEngineState: true,
      caps: ["multiout", "quality", "profile_chain"],
      modules: Object.fromEntries(MODULOK.map((m) => [m, true])),
      multiout: multiout("crossover"),
      outputSinks: [
        { name: "a", desc: "A kimenet", active: true },
        { name: "b", desc: "B kimenet" },
      ],
      currentSink: "a",
      bands: SAVOK.map((b) => ({ ...b })),
      bandsR: SAVOK.map((b) => ({ ...b })),
      selectedBandIndex: 1,
      presetsDoc: {
        version: 1,
        active: "Első",
        presets: {
          Első: { bands: SAVOK.map((b) => ({ ...b })), preamp: 0, eqMode: 0 },
          Második: { bands: SAVOK.slice(0, 2).map((b) => ({ ...b })), preamp: -2, eqMode: 0 },
        },
      },
      ir: { name: "proba.wav", id: "ir1", sr: 48000, channels: 2, frames: 1000 },
      // Minden feltételes vezérlő látsszon: a segédkapcsolók bekapcsolva, a motor jelenti a Mono módjait
      loudness: { ...d.loudness, mode: 0, hclip: true },
      bass: { ...d.bass, floorActive: true },
      limiter: { ...d.limiter, alr: true },
      stereo: { ...d.stereo, softclip: true },
      monoBass: { ...d.monoBass, mode: 0, subMode: 0, subsonicHz: 20 },
      quality: {
        tier: "balanced",
        undo: true,
        liveCapMs: 30,
        live: { ms: 5, overrides: [], modes },
        player: { ms: 5, ownChain: true, modes },
        notImplemented: [],
      },
      ...extra,
    } as never,
    true
  );
}

// ------------------------------------------------------------------ területek (mit renderelünk, mit nyitunk meg)

export interface HangTerulet extends Omit<Terulet, "felallit"> {
  mit: "eszkoztar" | "szinpad" | "inspektor" | "hangminoseg";
  allapot?: Record<string, unknown>;
  /** Opcionális kiegészítő előkészítés a `baseline` után (pl. célsáv-popover aktív sávjai). */
  elokeszit?: () => void;
}

const POPUP = ".aq-dialog-popup";
/** Megerősítő ablak (a mögötte nyitva maradó ablaktól megkülönböztetve). */
export const MEGEROSITO = "[role=alertdialog]";

export const TERULETEK: HangTerulet[] = [
  { nev: "Eszköztár", mit: "eszkoztar" },
  {
    // P15: EQ-profil az aktív, de egy profilba nem mentett szűrő szól (a motorban az EQ ilyenkor ki van kapcsolva)
    nev: "Eszköztár – nem az aktív profil szól",
    mit: "eszkoztar",
    allapot: { modules: Object.fromEntries(MODULOK.map((m) => [m, m !== "eq"])) },
    csak: /^(select-preset|btn-preset-save-playing)$/,
  },
  { nev: "Eszköztár – zónagombok", mit: "eszkoztar", allapot: { multiout: multiout("zones") }, csak: /^btn-zone-/ },
  { nev: "Eszköztár – profilmenü", mit: "eszkoztar", nyit: ["btn-preset-more"], belul: ".aq-popover-panel" },
  {
    nev: "Profil – mentés új profilként",
    mit: "eszkoztar",
    // A motorban az EQ és a Convolver kizárja egymást: itt az EQ szól. A Convolveres mentést a `presetSaveConvolver.test.ts`
    // fedi, ahhoz a szűrő adata is kell (ebben a kiinduló állapotban csak a neve van meg).
    allapot: { modules: Object.fromEntries(MODULOK.map((m) => [m, m !== "convolver"])) },
    nyit: ["btn-preset-more", "button[button]:Mentés új profilként"],
    belul: POPUP,
    elotolt: "Tesztkör profil",
  },
  { nev: "Profil – átnevezés", mit: "eszkoztar", nyit: ["btn-preset-more", "button[button]:Aktív profil átnevezése"], belul: POPUP, elotolt: "Tesztkör profil" },
  { nev: "Profil – törlés", mit: "eszkoztar", nyit: ["btn-preset-more", "button[button]:Aktív profil törlése"], belul: MEGEROSITO },
  { nev: "EQ fejléc", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqZoomX: 2, eqDbRange: 24, eqAutoFit: false },
    // A grafikon fölötti „Cél” kapcsoló csak választott céllal él
    elokeszit: () => useTargetOverlayStore.getState().setSlotTarget(0, "builtin:hp_neutral") },
  {
    nev: "EQ – célsáv",
    mit: "szinpad",
    allapot: { selectedModule: "eq", stageMode: "curve" },
    elokeszit: () => {
      const ov = useTargetOverlayStore.getState();
      ov.setSlotTarget(0, "builtin:hp_neutral");
      ov.setSlotTarget(1, "builtin:hp_neutral_bass");
      ov.setSlotTarget(2, "builtin:hp_neutral_warm");
      ov.setTiltDbPerOct(0.5);
    },
    nyit: ["btn-eq-target"],
    belul: '[data-testid="eq-target-popover"]',
  },
  { nev: "EQ fejléc – külön bal/jobb", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqSplit: true }, csak: /^btn-eq-ch-/ },
  { nev: "EQ – csatornák összevonása", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqSplit: true }, nyit: ["btn-eq-split"], belul: MEGEROSITO },
  { nev: "Színpad – analóg", mit: "szinpad", allapot: { stageMode: "analog" } },
  { nev: "Színpad – analóg (VU)", mit: "szinpad", allapot: { stageMode: "analog", analogMachine: "vu" }, csak: /^btn-analog-style-/ },
  { nev: "Színpad – analóg (LED-sáv)", mit: "szinpad", allapot: { stageMode: "analog", analogMachine: "led" }, csak: /^btn-analog-led-/ },
  { nev: "Színpad – vízesés", mit: "szinpad", allapot: { stageMode: "waterfall" } },
  { nev: "Vízesés – beállítások", mit: "szinpad", allapot: { stageMode: "waterfall" }, nyit: ["btn-wf-settings"], belul: ".aq-popover-panel" },
  { nev: "DSP-lánc", mit: "inspektor", allapot: { moduleParamsOpen: false } },
  ...[...MODULOK, "subsonic" as const, "outputs" as const].map(
    (m): HangTerulet => ({
      nev: `Modul – ${m}`,
      mit: "inspektor",
      allapot: { selectedModule: m, moduleParamsOpen: true },
      belul: "[data-dsp-params]",
    })
  ),
  { nev: "EQ – sávcsökkentés", mit: "inspektor", allapot: { selectedModule: "eq", moduleParamsOpen: true }, nyit: ["btn-reduce-bands"], belul: POPUP, elotolt: "3" },
  { nev: "Konvolver – IR törlése", mit: "inspektor", allapot: { selectedModule: "convolver", moduleParamsOpen: true }, nyit: ["btn-conv-clear"], belul: MEGEROSITO },
  { nev: "Kimenetek – zóna mód", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true, multiout: multiout("zones") }, belul: "[data-dsp-params]", csak: /^btn-mo-edit-zone-/ },
  { nev: "Way EQ", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true }, nyit: ["btn-mo-wayeq-0"], belul: '[data-testid="wayeq-dialog"]' },
  { nev: "Way EQ – visszaállítás", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true }, nyit: ["btn-mo-wayeq-0", "btn-wayeq-reset"], belul: MEGEROSITO },
  { nev: "Hangminőség ablak", mit: "hangminoseg", belul: '[data-testid="dialog-sound-quality"]' },
];

/** A Hang nézet területe a közös bejáró formájában: kiinduló állapot és a renderelt rész. */
export function gen(t: HangTerulet): Terulet {
  return {
    ...t,
    felallit: () => {
      baseline(t.allapot);
      t.elokeszit?.();
      if (t.mit === "hangminoseg") useSystemStore.getState().openModal("soundQuality");
      const slots = buildSoundViewSlots();
      const node: ReactNode =
        t.mit === "eszkoztar" ? slots.toolbar : t.mit === "szinpad" ? slots.stage : t.mit === "inspektor" ? slots.inspector : <SoundQualityDialog />;
      return node;
    },
  };
}
export const mount = (t: HangTerulet) => mountTerulet(gen(t));

/** A Hang nézet területei a közös angol futásnak (tesztkor-nezetek-bejaras.test.tsx). */
export function hangTeruletek(lang: "hu" | "en"): Terulet[] {
  return TERULETEK.map((t) => {
    const g = gen(t);
    return {
      ...g,
      felallit: () => {
        NYELV = lang;
        try {
          return g.felallit();
        } finally {
          NYELV = "hu";
        }
      },
    };
  });
}
/** A Hang nézet tesztadatának ékezetes szövegei (az angol futás ezeket nem tekinti fordítatlan szövegnek). */
export const HANG_TESZTADAT = ["Első", "Második", "A kimenet", "B kimenet", "proba.wav"];
