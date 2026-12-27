import { create } from "zustand";
import { FDW_CYCLES, FDW_DEFAULT_CYCLES, PHASE_WINDOWS_MS } from "@/dsp/roomAnalysis";
import { ROOM_VOLUME_M3, type DecayRef } from "@/dsp/decayAdvice";
import { CAMERA_HOME, clampCamera, type WaterfallCamera } from "@/dsp/waterfall3d";
import { HEAT_SCALES, type HeatScale } from "@/theme/heatRamp";
import { DISPLAY_SMOOTHING_VALUES, type DisplaySmoothing } from "@/dsp/roomSmoothing";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { hasArchiveCap } from "@/dsp/measurementArchive";
import { hasSubAlignCap } from "@/dsp/subAlign";
import {
  clampSubsonicHz,
  hasSubsonic1HzCap,
  SUBSONIC_DEFAULT_HZ,
  subsonicCardInfo,
  subsonicSeriesKey,
} from "@/dsp/subsonic";
import type { AnalysisBands, MeasurementIrChannel, MeasurementResultMessage } from "@/ws/protocol";
import { ALL_VIEWS, isViewAvailable, pageOfView, pageViews, type MeasureViewId } from "@/views/measure/measureViews";
import { WATERFALL_STYLES, type WaterfallStyle } from "@/views/measure/waterfallScene";

const STORAGE_KEY = "aqulify_measure_view";

/** Az FDW nézet két grafikonja közül melyik látszik (a fejlécváltó). */
export type FdwPart = "mag" | "phase";

/** B2b: a Közös fázis nézet fő grafikonja: közös többlet-késleltetés (ms) vagy közös többletfázis (°). */
export type CommonMode = "gd" | "phase";

/** A Vízesés színe: a szintet (a spektrogrammal közös skálán) vagy az időt mutatja. */
export type CsdColor = "level" | "time";
export const CSD_COLORS: readonly CsdColor[] = ["time", "level"];

/** B2c: a Közös fázis vizsgált sávjának felső határa (terv 6., 2a döntés); az 500 Hz fölöttiek kísérletiek. */
export const COMMON_BAND_HI = [500, 1000, 2000, 5000] as const;
export type CommonBandHi = (typeof COMMON_BAND_HI)[number];

/**
 * A Mérés nézet saját beállításai (F3). A nézet és a megjelenítési beállítások a böngésző tárában is megmaradnak
 * (mint a `layout`); a pontokhoz kötött adatok (láthatóság, kijelölés, átnevezés) csak a munkamenet idejére, mert a
 * pontazonosítót a motor adja, és újraindítás után más pontot jelölhet.
 */
export interface MeasurePrefs {
  view: MeasureViewId;
  phaseMin: boolean;
  phaseExcess: boolean;
  gdMin: boolean;
  gdExcess: boolean;
  unwrap: boolean;
  windowMs: number;
  cycles: number;
  bands: AnalysisBands;
  fdwPart: FdwPart;
  /** J4b: a megjelenítés simítása a grafikon fölötti választóból (a korrekció simításától független). */
  displaySmoothing: DisplaySmoothing;
  /** A „Simítás nélkül” tanácssor bezárása (egyszeri elrejtés a böngésző tárában). */
  hideUnsmoothedHint: boolean;
  /** B2b: a Közös fázis nézet váltója (alap: késleltetés). */
  commonMode: CommonMode;
  /** B2c: a vizsgált sáv felső határa (Hz; alap 500). Az alsó határ (50 Hz) nem állítható. */
  commonBandHi: CommonBandHi;
  /** Az ajánlott lecsengés viszonyítása: otthoni zenehallgatás vagy stúdió. */
  decayRef: DecayRef;
  /** A szoba kézzel beírt térfogata (m³); a beállított szobarajz ezt megelőzi. */
  roomVolume: number | null;
  /** „Hol a legerősebb” vonal a Spektrogramon. */
  specPeaks: boolean;
  /** A Vízesés rajzmódja, színezése és nézőpontja. */
  csdStyle: WaterfallStyle;
  csdColor: CsdColor;
  csdCamera: WaterfallCamera;
  /** A szintet mutató színskála: a spektrogramokon és a vízesésen közös. */
  heatScale: HeatScale;
  /** A Lecsengés oldalon a spektrogram és a vízesés egymás mellett látszik (alap), nem egyetlen nézet. */
  decaySplit: boolean;
  /**
   * Az oldalsó panel nyitva van-e az egyes oldalakon (széles ablakban). Csak a felhasználó döntése kerül ide;
   * amelyik oldalról nincs, ott az alap érvényes (`PANEL_DEFAULT_OPEN`).
   */
  panelOpen: Partial<Record<MeasurePage, boolean>>;
}

/** A Mérés nézet oldalai: az eredmény, az elemző nézetek, a lecsengés, a szobarajz és (caps „sub_align”) a mélynyomó. */
export type MeasurePage = "result" | "analysis" | "decay" | "plan" | "subalign" | "archive";
export const MEASURE_PAGES: readonly MeasurePage[] = ["result", "analysis", "decay", "plan", "subalign", "archive"];

/**
 * A terv Eredmény, Szobarajz és Mélynyomó képén nincs oldalsó panel (ott a széles tartalom a lényeg): ezeken alapból
 * csukva van, az elemző oldalakon nyitva (a pontok listája és a görbék kapcsolói ott kellenek).
 */
export const PANEL_DEFAULT_OPEN: Readonly<Record<MeasurePage, boolean>> = {
  result: false,
  analysis: true,
  decay: true,
  plan: false,
  subalign: false,
  archive: false,
};

export function isPanelOpen(page: MeasurePage, stored: Partial<Record<MeasurePage, boolean>>): boolean {
  return stored[page] ?? PANEL_DEFAULT_OPEN[page];
}

/**
 * A ténylegesen látható oldalak: a Lecsengés csak ha van lecsengés-nézet; a Mélynyomó csak `state.caps` „sub_align”
 * mellett látszik.
 */
export function visiblePages(caps: readonly string[]): MeasurePage[] {
  return MEASURE_PAGES.filter(
    (p) => (p !== "decay" || pageViews("decay", caps).length > 0) && (p !== "subalign" || hasSubAlignCap(caps)) && (p !== "archive" || hasArchiveCap(caps))
  );
}
export function effectivePage(page: MeasurePage, caps: readonly string[], single?: MeasureViewId): MeasurePage {
  if (!visiblePages(caps).includes(page)) return "analysis";
  // Egyetlen nézetre állított Lecsengés oldal, de a tárolt nézetet ez a motor nem tudja: a Frekvenciamenet nyílik
  if (page === "decay" && single !== undefined && !isViewAvailable(single, caps)) return "analysis";
  return page;
}
/** Az oldal a tárolóból, a motor képességeivel feloldva (a fejlécsor és a színpad ugyanazt látja). */
export function useEffectivePage(caps: readonly string[]): MeasurePage {
  return useMeasureStore((s) => effectivePage(s.page, caps, s.decaySplit ? undefined : s.view));
}

/** A mélyvágás-kérdés választása a Korrekció panelen (M1: mindig „none” az alaphelyzet). */
export type SubsonicChoice = "none" | "recommended" | "custom";

export interface EffectiveSubsonicSelection {
  choice: SubsonicChoice;
  customHz: number;
  customOpen: boolean;
}

/** A sorozathoz tartozó aktív választás (M13: új sorozatnál alaphelyzetbe esik). */
export function effectiveSubsonicSelection(
  state: Pick<MeasureState, "subsonicSeriesKey" | "subsonicChoice" | "subsonicCustomHz" | "subsonicCustomOpen">,
  seriesKey: string | null
): EffectiveSubsonicSelection {
  if (!seriesKey || state.subsonicSeriesKey !== seriesKey) {
    return { choice: "none", customHz: SUBSONIC_DEFAULT_HZ, customOpen: false };
  }
  return {
    choice: state.subsonicChoice,
    customHz: state.subsonicCustomHz,
    customOpen: state.subsonicCustomOpen,
  };
}

/**
 * Az „Utána” grafikonon mutatandó mélyvágás (Hz) és hogy csak előnézet-e.
 * Ha a felhasználó választott (javasolt vagy saját), azt mutatja; különben a motor által visszaigazolt aktív értéket.
 */
export function effectiveSubsonicChartState(
  state: Pick<MeasureState, "subsonicSeriesKey" | "subsonicChoice" | "subsonicCustomHz" | "subsonicCustomOpen">,
  result: MeasurementResultMessage | null,
  caps: readonly string[],
  engineHz: number | null
): { hz: number; isPreview: boolean } {
  if (!result || !hasSubsonic1HzCap(caps) || seriesUsesPhoneMic(result)) return { hz: 0, isPreview: false };
  const key = subsonicSeriesKey(result);
  const sel = effectiveSubsonicSelection(state, key);
  const info = subsonicCardInfo(result);
  if (sel.choice === "recommended" && info?.rec) {
    return { hz: info.rec.hz, isPreview: engineHz !== info.rec.hz };
  }
  if (sel.choice === "custom" || sel.customOpen) {
    const hz = clampSubsonicHz(sel.customHz);
    return { hz, isPreview: hz > 0 && engineHz !== hz };
  }
  if (engineHz !== null && engineHz > 0) {
    return { hz: engineHz, isPreview: false };
  }
  return { hz: 0, isPreview: false };
}

export interface MeasureState extends MeasurePrefs {
  /** A látható oldal (a munkamenetben; az Eszközök kártyájáról nyitva az Eredmény). */
  page: MeasurePage;
  /** Oldalváltás; az Elemzés és a Lecsengés oldal a saját, legutóbb nézett nézetével nyílik. */
  setPage: (page: MeasurePage) => void;
  /** Az az alkalmazott korrekció (`roomAppliedKey`), amelyet a felhasználó profilba mentett; másiknál újra felkínáljuk. */
  profileSavedKey: string | null;
  setProfileSavedKey: (key: string | null) => void;
  selectedPointId: number | null;
  hiddenPoints: Record<number, true>;
  names: Record<number, string>;
  /** A választott csatorna (ha a mérésnek több van); `null` = az első elérhető. */
  channel: MeasurementIrChannel | null;
  /** Az inspektor összecsukható részei; az EQ `null` = automatikus (a Frekvenciamenet nézetben nyitva). */
  settingsOpen: boolean;
  eqOpen: boolean | null;
  helpOpen: boolean;
  /** L3: a Basszus-összhang rész nyitva (a munkamenetben; alapból összecsukva) */
  bassJointOpen: boolean;
  /** A3: a mélyvágás-kérdés sorozathoz kötött választása (M1: alaphelyzet „none”; M13: új sorozatnál visszaáll). */
  subsonicSeriesKey: string | null;
  subsonicChoice: SubsonicChoice;
  subsonicCustomHz: number;
  subsonicCustomOpen: boolean;

  setView: (view: MeasureViewId) => void;
  setPref: <K extends keyof MeasurePrefs>(key: K, value: MeasurePrefs[K]) => void;
  /** Az oldalsó panel nyitása / csukása egy oldalon; megjegyződik. */
  setPanelOpen: (page: MeasurePage, open: boolean) => void;
  selectPoint: (id: number | null) => void;
  togglePointVisible: (id: number) => void;
  renamePoint: (id: number, name: string) => void;
  setChannel: (ch: MeasurementIrChannel) => void;
  setSettingsOpen: (open: boolean) => void;
  setEqOpen: (open: boolean) => void;
  setHelpOpen: (open: boolean) => void;
  setBassJointOpen: (open: boolean) => void;
  setSubsonicChoice: (seriesKey: string | null, choice: SubsonicChoice, customHz?: number) => void;
  setSubsonicCustomHz: (seriesKey: string | null, hz: number) => void;
  setSubsonicCustomOpen: (seriesKey: string | null, open: boolean, initialHz?: number) => void;
  resetSubsonicChoice: () => void;
}

const DEFAULT_PREFS: MeasurePrefs = {
  view: "response",
  phaseMin: true,
  phaseExcess: false,
  gdMin: false,
  gdExcess: false,
  unwrap: false,
  windowMs: 0,
  cycles: FDW_DEFAULT_CYCLES,
  bands: "octave",
  fdwPart: "mag",
  displaySmoothing: "var",
  hideUnsmoothedHint: false,
  commonMode: "gd",
  commonBandHi: 500,
  decayRef: "home",
  roomVolume: null,
  specPeaks: true,
  csdStyle: "curtains",
  csdColor: "time",
  csdCamera: CAMERA_HOME,
  heatScale: "tea",
  decaySplit: true,
  panelOpen: {},
};

function readPanelOpen(v: unknown): Partial<Record<MeasurePage, boolean>> {
  const out: Partial<Record<MeasurePage, boolean>> = {};
  if (!v || typeof v !== "object") return out;
  for (const page of ["result", "analysis", "decay", "plan", "subalign", "archive"] as const) {
    const x = (v as Record<string, unknown>)[page];
    if (typeof x === "boolean") out[page] = x;
  }
  return out;
}

/** A tárolt beállítások beolvasása; minden mező ellenőrizve, ismeretlen érték helyett az alapérték. */
export function readMeasurePrefs(): MeasurePrefs {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (!raw) return { ...DEFAULT_PREFS };
    const o = JSON.parse(raw) as Partial<Record<keyof MeasurePrefs, unknown>>;
    const bool = (v: unknown, d: boolean) => (typeof v === "boolean" ? v : d);
    return {
      view: ALL_VIEWS.includes(o.view as MeasureViewId) ? (o.view as MeasureViewId) : DEFAULT_PREFS.view,
      phaseMin: bool(o.phaseMin, DEFAULT_PREFS.phaseMin),
      phaseExcess: bool(o.phaseExcess, DEFAULT_PREFS.phaseExcess),
      gdMin: bool(o.gdMin, DEFAULT_PREFS.gdMin),
      gdExcess: bool(o.gdExcess, DEFAULT_PREFS.gdExcess),
      unwrap: bool(o.unwrap, DEFAULT_PREFS.unwrap),
      windowMs: PHASE_WINDOWS_MS.includes(o.windowMs as number) ? (o.windowMs as number) : DEFAULT_PREFS.windowMs,
      cycles: FDW_CYCLES.includes(o.cycles as number) ? (o.cycles as number) : DEFAULT_PREFS.cycles,
      bands: o.bands === "third" ? "third" : "octave",
      fdwPart: o.fdwPart === "phase" ? "phase" : "mag",
      displaySmoothing: DISPLAY_SMOOTHING_VALUES.includes(o.displaySmoothing as DisplaySmoothing)
        ? (o.displaySmoothing as DisplaySmoothing)
        : DEFAULT_PREFS.displaySmoothing,
      hideUnsmoothedHint: bool(o.hideUnsmoothedHint, DEFAULT_PREFS.hideUnsmoothedHint),
      commonMode: o.commonMode === "phase" ? "phase" : "gd",
      commonBandHi: COMMON_BAND_HI.includes(o.commonBandHi as CommonBandHi) ? (o.commonBandHi as CommonBandHi) : 500,
      decayRef: o.decayRef === "studio" ? "studio" : "home",
      roomVolume:
        typeof o.roomVolume === "number" && o.roomVolume >= ROOM_VOLUME_M3[0] && o.roomVolume <= ROOM_VOLUME_M3[1]
          ? o.roomVolume
          : null,
      specPeaks: bool(o.specPeaks, DEFAULT_PREFS.specPeaks),
      csdStyle: WATERFALL_STYLES.includes(o.csdStyle as WaterfallStyle) ? (o.csdStyle as WaterfallStyle) : DEFAULT_PREFS.csdStyle,
      csdColor: o.csdColor === "level" ? "level" : "time",
      csdCamera: clampCamera(o.csdCamera as Partial<WaterfallCamera> | null | undefined),
      heatScale: HEAT_SCALES.includes(o.heatScale as HeatScale) ? (o.heatScale as HeatScale) : DEFAULT_PREFS.heatScale,
      decaySplit: bool(o.decaySplit, DEFAULT_PREFS.decaySplit),
      panelOpen: readPanelOpen(o.panelOpen),
    };
  } catch {
    return { ...DEFAULT_PREFS };
  }
}

function writePrefs(s: MeasurePrefs): void {
  const prefs: MeasurePrefs = {
    view: s.view,
    phaseMin: s.phaseMin,
    phaseExcess: s.phaseExcess,
    gdMin: s.gdMin,
    gdExcess: s.gdExcess,
    unwrap: s.unwrap,
    windowMs: s.windowMs,
    cycles: s.cycles,
    bands: s.bands,
    fdwPart: s.fdwPart,
    displaySmoothing: s.displaySmoothing,
    hideUnsmoothedHint: s.hideUnsmoothedHint,
    commonMode: s.commonMode,
    commonBandHi: s.commonBandHi,
    decayRef: s.decayRef,
    roomVolume: s.roomVolume,
    specPeaks: s.specPeaks,
    csdStyle: s.csdStyle,
    csdColor: s.csdColor,
    csdCamera: s.csdCamera,
    heatScale: s.heatScale,
    decaySplit: s.decaySplit,
    panelOpen: s.panelOpen,
  };
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify(prefs));
  } catch {
    // Figyelmen kívül hagyható (privát ablak, tiltott tár)
  }
}

/** Az oldalanként legutóbb nézett nézet (a munkamenetben): oldalváltáskor ide tér vissza. */
const lastView: Record<"analysis" | "decay", MeasureViewId> = { analysis: "response", decay: "spectrogram" };

const initialPrefs = readMeasurePrefs();
lastView[pageOfView(initialPrefs.view)] = initialPrefs.view;

export const useMeasureStore = create<MeasureState>((set, get) => ({
  ...initialPrefs,
  page: pageOfView(initialPrefs.view),
  setPage: (page) => {
    // a mostani nézet az oldalán megjegyződik (akkor is, ha nem a választóval állt be)
    lastView[pageOfView(get().view)] = get().view;
    if ((page === "analysis" || page === "decay") && pageOfView(get().view) !== page) {
      set({ page, view: lastView[page] });
      writePrefs(get());
    } else set({ page });
  },
  profileSavedKey: null,
  setProfileSavedKey: (profileSavedKey) => set({ profileSavedKey }),
  selectedPointId: null,
  hiddenPoints: {},
  names: {},
  channel: null,
  settingsOpen: false,
  eqOpen: null,
  helpOpen: false,
  bassJointOpen: false,
  subsonicSeriesKey: null,
  subsonicChoice: "none",
  subsonicCustomHz: SUBSONIC_DEFAULT_HZ,
  subsonicCustomOpen: false,

  setView: (view) => {
    // A nézet az oldalát is hozza; a Lecsengés oldalon egy nézet választása az „Egymás mellett” elrendezést váltja
    const page = pageOfView(view);
    lastView[page] = view;
    set(page === "decay" ? { view, page, decaySplit: false } : { view, page });
    writePrefs(get());
  },
  setPref: (key, value) => {
    set({ [key]: value } as Partial<MeasureState>);
    writePrefs(get());
  },
  setPanelOpen: (page, open) => {
    if (isPanelOpen(page, get().panelOpen) === open) return;
    set({ panelOpen: { ...get().panelOpen, [page]: open } });
    writePrefs(get());
  },
  selectPoint: (id) => set({ selectedPointId: id }),
  togglePointVisible: (id) =>
    set((prev) => {
      const next = { ...prev.hiddenPoints };
      if (next[id]) delete next[id];
      else next[id] = true;
      return { hiddenPoints: next };
    }),
  renamePoint: (id, name) =>
    set((prev) => {
      const next = { ...prev.names };
      const clean = name.trim().slice(0, 60);
      if (clean) next[id] = clean;
      else delete next[id];
      return { names: next };
    }),
  setChannel: (channel) => set({ channel }),
  setSettingsOpen: (settingsOpen) => set({ settingsOpen }),
  setEqOpen: (eqOpen) => set({ eqOpen }),
  setHelpOpen: (helpOpen) => set({ helpOpen }),
  setBassJointOpen: (bassJointOpen) => set({ bassJointOpen }),
  setSubsonicChoice: (seriesKey, choice, customHz) =>
    set(() => ({
      subsonicSeriesKey: seriesKey,
      subsonicChoice: choice,
      subsonicCustomOpen: choice === "custom",
      ...(customHz !== undefined ? { subsonicCustomHz: clampSubsonicHz(customHz) || SUBSONIC_DEFAULT_HZ } : {}),
    })),
  setSubsonicCustomHz: (seriesKey, hz) =>
    set(() => ({
      subsonicSeriesKey: seriesKey,
      subsonicCustomHz: clampSubsonicHz(hz) || SUBSONIC_DEFAULT_HZ,
    })),
  setSubsonicCustomOpen: (seriesKey, open, initialHz) =>
    set(() => ({
      subsonicSeriesKey: seriesKey,
      subsonicCustomOpen: open,
      subsonicChoice: open ? "custom" : "none",
      ...(initialHz !== undefined ? { subsonicCustomHz: clampSubsonicHz(initialHz) || SUBSONIC_DEFAULT_HZ } : {}),
    })),
  resetSubsonicChoice: () =>
    set({ subsonicChoice: "none", subsonicCustomOpen: false }),
}));
