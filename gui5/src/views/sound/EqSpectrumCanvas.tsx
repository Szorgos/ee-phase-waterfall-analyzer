import { useEffect, useMemo, useRef, useState } from "react";
import { Download } from "lucide-react";
import { niceTicks, tickLabel } from "@/components/chart/chartModel";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { type Range } from "@/components/chart/chartRange";
import { freqTicksForView } from "@/components/chart/chartZoom";
import { drawExpectedExcursion, drawTargetBands } from "@/components/charts/TargetBandLayer";
import { CONV_CHART_ID, convPan, convStageView, convZoom, type ConvStageView } from "@/dsp/convolverView";
import { flattenAt, flattenRunning, nextFlatten, type FlattenState } from "@/dsp/curveFlatten";
import {
  bandHasGain,
  compileBands,
  evalCompiledAt,
  evalDisplayPoint,
  sampleSpectrumAtFreq,
} from "@/dsp/eqMath";
import {
  computeEqTargetOverlay,
  computeOverlayExtent,
  type EqTargetOverlayResult,
} from "@/dsp/eqTargetOverlay";
import { EQ_ZOOM_MAX, fitDbView, isCurveOutOfView, visibleUBounds } from "@/dsp/eqView";
import { formatFreqTick, makeFreqAxis } from "@/dsp/freqAxis";
import { interpolateLogF } from "@/dsp/headphoneTarget";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import {
  EQ_BAND_PALETTE,
  EQ_BAND_UNDO_TOAST_TAG,
  liveEqMode,
  liveFilterResponse,
  shownEqRange,
  useDspStore,
} from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { headphoneMeasurementShown, useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { SERIES_CAP, SERIES_DASH, SERIES_WIDTH, seriesColor } from "@/theme/chartSeries";
import { currentGfx, prefersReducedMotion } from "@/utils/hostEnv";
import type { EqResponseMessage, SpectrumMessage } from "@/ws/protocol";
import { getLastEqResponse, getLastSpectrum, subscribeEqResponse, subscribeSpectrum } from "@/ws/session";
import type { EqCompareCursorReadout } from "./CompareCurves";
import { useEqChartRange } from "./useEqChartRange";

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

function fmtEdgeHz(f: number): string {
  return f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)}k` : `${Math.round(f)}`;
}

const COMPARE_KINDS = ["minimum", "target"] as const;

export const EQ_CANVAS_PAD_L = 44;
export const EQ_CANVAS_PAD_R = 46;
const EQ_CANVAS_PAD_T = 14;
const EQ_CANVAS_PAD_B = 22;

/**
 * Interaktív 2D EQ-grafikon az élő spektrum fölött, a közös `freqAxis` frekvenciatengelyen (F-031, J1–J3).
 * - RTL-ben is balról jobbra fut a frekvenciatengely (DESIGN.md 8. pont).
 * - R5: nincs végtelen 60 Hz-es üresjárati rAF; kizárólag adat/állapot/átméretezés/egér hatására rajzol.
 */
/** Amit a Convolver színpada a rajzolótól megtud (a jelmagyarázathoz és a teendő mondatához). */
export interface FilterStageInfo {
  /** Van kirajzolható szűrőgörbe (a motor görbéje vagy a felületen lévő minták). */
  hasFilter: boolean;
  /** A célréteg állapota: nincs cél / cél mérés nélkül / cél méréssel (várható görbe). */
  mode: EqTargetOverlayResult["mode"];
  /** A cél fajtája (a teendő mondatához: szobacélnál a Mérés vezet a méréshez). */
  targetKind: "room" | "headphone" | "iem" | null;
  /** A várható görbében benne van-e a szűrő. */
  expectedWithFilter: boolean;
  /** A szűrő most nem szól (kikapcsolt Convolver vagy „Eredeti” állás): a görbéje és a várható görbe halvány. */
  dimmed: boolean;
  /** A grafikon tengelyei és látható tartománya (a „Tartomány” ablakhoz és a nagyító gombokhoz). */
  stage: ConvStageView;
}

export function EqSpectrumCanvas({
  onCursorReadout,
  variant = "eq",
  onFilterInfo,
  notesBelow = false,
}: {
  onCursorReadout?: (r: EqCompareCursorReadout | null) => void;
  /**
   * „filter” (P11): a Convolver színpada. Ugyanaz a rajzoló, tengely, célsáv és várható görbe, de a fő görbe a betöltött
   * szűrő nagyságmenete; sávpöttyök, Preamp-vonal és összevető görbék nincsenek, a görbe nem szerkeszthető, és a mért
   * görbe is látszik.
   */
  variant?: "eq" | "filter";
  onFilterInfo?: (info: FilterStageInfo) => void;
  /** A görbék neve és magyarázata a vásznon kívül áll (kapcsolósor, megjegyzéssor): a vászon nem ismétli meg. */
  notesBelow?: boolean;
} = {}) {
  const isFilter = variant === "filter";
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const focusedRef = useRef(false);
  const dragRef = useRef<
    | { kind: "node"; idx: number }
    | { kind: "pan"; startX: number; startY: number; origCenterU: number; origDbCenter: number }
    | { kind: "filterPan"; startX: number; startY: number; x: Range; y: Range; movedX: boolean; movedY: boolean }
    | null
  >(null);
  const specRef = useRef<SpectrumMessage | null>(getLastSpectrum());
  const eqRespRef = useRef<EqResponseMessage | null>(getLastEqResponse());
  const rafRef = useRef<number | null>(null);
  /** J1 önjavítás újrabelépés-védelme: képkockánként legfeljebb egy igazítás ütemezhető. */
  const autoFitRafRef = useRef<number | null>(null);
  /** „Eredeti” állásban a görbe a 0 dB-es vonalra simul; `null`: a következő rajz átmenet nélkül a végállapotot mutatja. */
  const flattenRef = useRef<FlattenState | null>(null);
  /** Kurzor X pozíciója a vásznon belül (J3 leolvasó vonalhoz). */
  const cursorXRef = useRef<number | null>(null);
  const lastReadoutTsRef = useRef<number>(0);
  const onCursorReadoutRef = useRef(onCursorReadout);
  onCursorReadoutRef.current = onCursorReadout;

  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const theme = useAppStore((s) => s.resolvedTheme);
  const occluded = useAppStore((s) => s.occluded);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);

  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const eqOn = useDspStore((s) => s.modules.eq);
  const eqCompare = useDspStore((s) => s.ab.eq);
  const eqMode = useDspStore((s) => s.eqMode);
  const quality = useDspStore((s) => s.quality);
  const maxQuality = useDspStore((s) => s.maxQuality);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const preamp = useDspStore((s) => s.preamp);
  const selectedBandIndex = useDspStore((s) => s.selectedBandIndex);
  const plainEqCurve = useDspStore((s) => s.showEqCurve);
  const showDelay = useDspStore((s) => s.showDelay);
  const showPhase = useDspStore((s) => s.showPhase);
  const eqDbRange = useDspStore((s) => s.eqDbRange);
  const eqDbCenter = useDspStore((s) => s.eqDbCenter);
  const eqAutoFit = useDspStore((s) => s.eqAutoFit);
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  const eqPanCenterU = useDspStore((s) => s.eqPanCenterU);
  const eqFreqRange = useDspStore((s) => s.eqFreqRange);
  const chartRange = useEqChartRange();
  const eqExpanded = useDspStore((s) => s.eqExpanded);
  const compareCurves = useDspStore((s) => s.compareCurves);
  const compareDiffMode = useDspStore((s) => s.compareDiffMode);
  const compareDiffTargetId = useDspStore((s) => s.compareDiffTargetId);
  const setSelectedBandIndex = useDspStore((s) => s.setSelectedBandIndex);

  // J4 / J4b célsáv állapotok
  const targetSlots = useTargetOverlayStore((s) => s.slots);
  const targetActiveSlot = useTargetOverlayStore((s) => s.activeSlot);
  const targetTolerance = useTargetOverlayStore((s) => s.tolerance);
  const targetNorm = useTargetOverlayStore((s) => s.norm);
  const targetTilt = useTargetOverlayStore((s) => s.tiltDbPerOct);
  const ownHeadphone = useTargetOverlayStore((s) => s.ownHeadphone);
  const ownHpCurve = useTargetOverlayStore((s) => s.ownHpCurve);
  // G3e: Convolver mellett a várható görbe a betöltött szűrő számított nagyságmenetével készül
  const convOn = useDspStore((s) => s.modules.convolver);
  const irMeta = useDspStore((s) => s.ir);
  const irCurve = useDspStore((s) => s.irCurve);
  const irCurveStale = useDspStore((s) => s.irCurveStale);
  const irCurveOutdated = useDspStore((s) => s.irCurveOutdated);
  const filterSide = eqSplit ? eqActiveChannel : "both";
  const filterIr = useMemo(
    () => liveFilterResponse(convOn, irMeta, irCurve, filterSide),
    [convOn, irMeta, irCurve, filterSide]
  );
  // P11: a színpadon a betöltött szűrő görbéje kikapcsolt Convolvernél is látszik (halványan); a várható görbébe
  // csak a szóló szűrő számít bele (`filterIr`)
  const convCompare = useDspStore((s) => s.ab.conv);
  const stageFilter = useMemo(
    () => (isFilter ? liveFilterResponse(true, irMeta, irCurve, filterSide) : null),
    [isFilter, irMeta, irCurve, filterSide]
  );
  const filterDimmed = isFilter && (!convOn || convCompare);
  const filterDrawRef = useRef({ isFilter, stageFilter, filterDimmed });
  filterDrawRef.current = { isFilter, stageFilter, filterDimmed };
  const ownHpLoading = useTargetOverlayStore((s) => s.ownHpLoading);
  const remoteCurves = useTargetOverlayStore((s) => s.remoteCurves);
  const loadOwnHeadphoneMeasurement = useTargetOverlayStore((s) => s.loadOwnHeadphoneMeasurement);
  const libItems = useTargetLibrary((s) => s.items);
  // Kapcsolók a grafikon fölött. Fejhallgató-mérés mellett az EQ görbéje és a sávpöttyök csak kérésre látszanak
  const curveVis = useTargetOverlayStore((s) => s.visibility);
  const hpShown = useTargetOverlayStore((s) => headphoneMeasurementShown(s, libItems)) && !isFilter;
  const eqWithMeasurement = useTargetOverlayStore((s) => s.showEqWithMeasurement);
  const nodesHidden = hpShown && !eqWithMeasurement;
  const showEqCurve = hpShown ? eqWithMeasurement : plainEqCurve;
  const diffStyle = useTargetOverlayStore((s) => s.diffStyle);
  const smoothed = useTargetOverlayStore((s) => s.smoothed);
  const curveDrawRef = useRef({ curveVis, nodesHidden, showEqCurve, diffStyle });
  curveDrawRef.current = { curveVis, nodesHidden, showEqCurve, diffStyle };
  /** Az egér alatti leolvasó helye (csak fejhallgató-mérés mellett). */
  const [hover, setHover] = useState<{ x: number; freq: number; flip: boolean } | null>(null);
  const roomResult = useToolsStore((s) => s.room.result);
  const roomTarget = useToolsStore((s) => s.room.target);
  const roomBassDb = useToolsStore((s) => s.room.bassDb);
  const roomTrebleDb = useToolsStore((s) => s.room.trebleDb);
  const roomKneeHz = useToolsStore((s) => s.room.kneeHz);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // J4 / J4b célsáv kiszámítása csak az adatok változásakor (kurzormozgásra nem számol újra, R20)
  const targetOverlay = useMemo<EqTargetOverlayResult>(() => {
    const activeEqBands = eqSplit && eqActiveChannel === "R" ? bandsR : bands;
    return computeEqTargetOverlay({
      slots: targetSlots,
      activeSlot: targetActiveSlot,
      tolerance: targetTolerance,
      norm: targetNorm,
      tiltDbPerOct: targetTilt,
      libraryItems: libItems,
      remoteCurves,
      room: {
        result: roomResult,
        target: roomTarget,
        bassDb: roomBassDb,
        trebleDb: roomTrebleDb,
        kneeHz: roomKneeHz,
      },
      ownHpCurve,
      activeEqBands,
      eqSplit,
      eqActiveChannel,
      eqEnabled: eqOn,
      sampleRate,
      filterResponse: filterIr,
      soloMeasurement: !isFilter,
      smoothed: isFilter || smoothed,
    });
  }, [
    isFilter,
    filterIr,
    targetSlots,
    targetActiveSlot,
    targetTolerance,
    targetNorm,
    targetTilt,
    libItems,
    remoteCurves,
    roomResult,
    roomTarget,
    roomBassDb,
    roomTrebleDb,
    roomKneeHz,
    ownHpCurve,
    smoothed,
    bands,
    bandsR,
    eqSplit,
    eqActiveChannel,
    eqOn,
    sampleRate,
  ]);
  // A7: a szűrő változat nézete a látható görbékhez igazodik, amíg a felhasználó nem állít sajátot (`chartPrefs.zoom`)
  const convSaved = useChartPrefs((s) => s.zoom[CONV_CHART_ID]);
  const convStage = useMemo(
    () =>
      isFilter
        ? convStageView(
            { filter: stageFilter, overlay: targetOverlay, freqRange: eqFreqRange, nyquist: sampleRate / 2 },
            convSaved
          )
        : null,
    [isFilter, stageFilter, targetOverlay, eqFreqRange, sampleRate, convSaved]
  );
  const convStageRef = useRef(convStage);
  convStageRef.current = convStage;
  const targetOverlayRef = useRef<EqTargetOverlayResult>(targetOverlay);
  targetOverlayRef.current = targetOverlay;
  const onFilterInfoRef = useRef(onFilterInfo);
  onFilterInfoRef.current = onFilterInfo;
  const hasStageFilter = stageFilter !== null;
  const overlayKind = targetOverlay.activeBand?.kind ?? null;
  useEffect(() => {
    if (!isFilter || !convStage) return;
    onFilterInfoRef.current?.({
      hasFilter: hasStageFilter,
      mode: targetOverlay.mode,
      targetKind: overlayKind,
      expectedWithFilter: targetOverlay.mode === "expected" && targetOverlay.expectedSource === "filter",
      dimmed: filterDimmed,
      stage: convStage,
    });
  }, [isFilter, convStage, hasStageFilter, targetOverlay.mode, targetOverlay.expectedSource, overlayKind, filterDimmed]);

  // Tartományon kívüli sávok szélső jelölői (J2: 20 Hz–20 kHz nézetben vagy nagyítva se tűnjön el sáv)
  const edgeBands = useMemo(() => {
    const axis = makeFreqAxis(chartRange);
    const { uMin, uMax } = visibleUBounds(eqZoomX, eqPanCenterU);
    const visMinF = axis.toF(uMin);
    const visMaxF = axis.toF(uMax);
    const list = eqSplit && eqActiveChannel === "R" ? bandsR : bands;
    const left: Array<{ idx: number; freq: number }> = [];
    const right: Array<{ idx: number; freq: number }> = [];
    list.forEach((b, idx) => {
      if (b.type === 0) return;
      if (b.freq < visMinF - 1e-3) left.push({ idx, freq: b.freq });
      else if (b.freq > visMaxF + 1e-3) right.push({ idx, freq: b.freq });
    });
    return { left, right };
  }, [bands, bandsR, eqSplit, eqActiveChannel, chartRange, eqZoomX, eqPanCenterU]);

  // Koordináta-átváltók a mindenkori állapotból
  const getAxisBounds = () => {
    const s = useDspStore.getState();
    const cv = convStageRef.current?.view;
    if (cv?.x) {
      // A7: a Convolver nézete saját (nem írja át az EQ-ét), tiszta logaritmikus tengelyen
      const axis = makeFreqAxis("1-24k");
      const uMin = axis.toU(cv.x[0]);
      const uMax = axis.toU(cv.x[1]);
      return {
        axis,
        uMin,
        uMax,
        visSpan: uMax - uMin,
        centerU: (uMin + uMax) / 2,
        dbRange: ((cv.y[1] - cv.y[0]) / 2) * 0.9,
        dbCenter: (cv.y[0] + cv.y[1]) / 2,
      };
    }
    const axis = makeFreqAxis(shownEqRange(s));
    const { uMin, uMax, visSpan, centerU } = visibleUBounds(s.eqZoomX, s.eqPanCenterU);
    return {
      axis,
      uMin,
      uMax,
      visSpan,
      centerU,
      dbRange: s.eqDbRange,
      dbCenter: s.eqDbCenter,
    };
  };

  const paint = (nowMs: number) => {
    rafRef.current = null;
    if (document.hidden || useAppStore.getState().occluded) {
      flattenRef.current = null;
      return;
    }
    const canvas = canvasRef.current;
    if (!canvas) return;
    const rect = canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) {
      flattenRef.current = null;
      return;
    }

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const cw = Math.round(rect.width * dpr);
    const ch = Math.round(rect.height * dpr);
    if (canvas.width !== cw || canvas.height !== ch) {
      canvas.width = cw;
      canvas.height = ch;
    }

    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    const w = rect.width;
    const h = rect.height;
    const padL = EQ_CANVAS_PAD_L;
    const padR = EQ_CANVAS_PAD_R;
    const padT = EQ_CANVAS_PAD_T;
    const padB = EQ_CANVAS_PAD_B;
    const plotW = Math.max(10, w - padL - padR);
    const plotH = Math.max(10, h - padT - padB);
    const midY = padT + plotH / 2;

    const fd = filterDrawRef.current;
    const st0 = useDspStore.getState();
    // P11: a szűrő változatban nincs sáv, Preamp-vonal, késleltetés / fázis és összevető görbe; a fő görbe „kikapcsolt”
    // (halvány, szaggatott) rajza a kikapcsolt Convolvert jelzi, az „Eredeti” állást a kisimuló görbe
    const st = fd.isFilter
      ? {
          ...st0,
          bands: [],
          bandsR: [],
          eqSplit: false,
          preamp: 0,
          showEqCurve: true,
          showDelay: false,
          showPhase: false,
          compareCurves: [],
          compareDiffMode: false,
          selectedBandIndex: -1,
          modules: { ...st0.modules, eq: st0.modules.convolver },
        }
      : { ...st0, showEqCurve: curveDrawRef.current.showEqCurve };
    const eqBypassed = !st.modules.eq;
    // „Eredeti” állás: a görbe a 0 dB-es vonalra simul. Képkockát csak az átmenet idejére kér (R5)
    const fl = nextFlatten(
      flattenRef.current,
      {
        original: !eqBypassed && (fd.isFilter ? st0.ab.conv : st0.ab.eq),
        scope: `${st0.hasEngineState}/${eqBypassed}`,
        animate: !prefersReducedMotion() && currentGfx() !== "low",
      },
      nowMs
    );
    flattenRef.current = fl;
    const flat = flattenAt(fl, nowMs);
    if (flattenRunning(fl, nowMs)) requestPaint();
    const sr = useAppStore.getState().sampleRate ?? 48000;
    const nyquist = sr / 2;
    const cs = getComputedStyle(document.documentElement);
    const bgColor = cs.getPropertyValue("--surface-0").trim() || "#0c0f13";
    const gridColor = cs.getPropertyValue("--border").trim() || "#2a3340";
    const gridStrong = cs.getPropertyValue("--border-strong").trim() || "#3e4a5c";
    const inkMuted = cs.getPropertyValue("--ink-muted").trim() || "#a9b5c6";
    const inkSubtle = cs.getPropertyValue("--ink-subtle").trim() || "#8b98ab";
    const inkColor = cs.getPropertyValue("--ink").trim() || "#e6ebf2";
    const accentColor = cs.getPropertyValue("--accent-text").trim() || "#7cb0ff";
    const okColor = cs.getPropertyValue("--ok-text").trim() || "#4ade80";
    const warnColor = cs.getPropertyValue("--warn-text").trim() || "#fbbf24";
    const monoFont = cs.getPropertyValue("--font-mono").trim() || "monospace";
    const isDarkTheme = !useAppStore.getState().resolvedTheme.endsWith("-light");

    const { axis, uMin, uMax, visSpan, dbRange, dbCenter } = getAxisBounds();
    const freqToX = (f: number) => padL + ((axis.toU(f) - uMin) / visSpan) * plotW;
    const xToFreq = (x: number) => axis.toF(uMin + ((x - padL) / plotW) * visSpan);
    const dbToY = (db: number) => midY - ((db - dbCenter) / dbRange) * (plotH * 0.45);

    // Háttér
    ctx.fillStyle = bgColor;
    ctx.fillRect(0, 0, w, h);

    // 1. Élő spektrum a görbe alatt, közös frekvenciatengelyen
    const spec = specRef.current;
    if (spec && Array.isArray(spec.levels) && spec.levels.length > 0) {
      ctx.save();
      ctx.beginPath();
      ctx.rect(padL, padT, plotW, plotH);
      ctx.clip();

      const steps = Math.min(260, Math.max(80, Math.floor(plotW / 2)));
      ctx.beginPath();
      ctx.moveTo(padL, padT + plotH);
      let lastSpecX = padL;
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const f = xToFreq(x);
        if (f > nyquist) break;
        const lv = clamp(sampleSpectrumAtFreq(f, spec.levels, spec.f0), 0, 1);
        const y = padT + plotH - lv * plotH * 0.88;
        ctx.lineTo(x, y);
        lastSpecX = x;
      }
      ctx.lineTo(lastSpecX, padT + plotH);
      ctx.closePath();

      const grad = ctx.createLinearGradient(0, padT, 0, padT + plotH);
      grad.addColorStop(0, "rgba(96, 165, 250, 0.34)");
      grad.addColorStop(0.65, "rgba(56, 189, 248, 0.14)");
      grad.addColorStop(1, "rgba(56, 189, 248, 0.02)");
      ctx.fillStyle = grad;
      ctx.fill();

      ctx.strokeStyle = "rgba(96, 165, 250, 0.55)";
      ctx.lineWidth = 1;
      ctx.stroke();
      ctx.restore();
    }

    // 2. Rácsvonalak (dB, mellékrács és főrács Hz)
    ctx.font = `10px ${monoFont}`;
    const dbStep = dbRange <= 3 ? 1 : dbRange <= 6 ? 2 : dbRange <= 18 ? 6 : 12;
    const minDbTick = Math.ceil((dbCenter - dbRange / 0.9) / dbStep) * dbStep;
    const maxDbTick = Math.floor((dbCenter + dbRange / 0.9) / dbStep) * dbStep;
    const dbTicks: Array<{ d: number; label: string }> = [];
    if (fd.isFilter) {
      const { ticks, step } = niceTicks(dbCenter - dbRange / 0.9, dbCenter + dbRange / 0.9, plotH < 220 ? 5 : 8);
      for (const d of ticks) dbTicks.push({ d, label: `${d > 0 ? "+" : ""}${tickLabel(d, step)}` });
    } else {
      for (let d = minDbTick; d <= maxDbTick; d += dbStep) dbTicks.push({ d, label: `${d > 0 ? "+" : ""}${d}` });
    }
    for (const { d, label } of dbTicks) {
      const y = Math.round(dbToY(d)) + 0.5;
      if (y < padT - 2 || y > padT + plotH + 2) continue;
      ctx.strokeStyle = d === 0 ? gridStrong : gridColor;
      ctx.globalAlpha = d === 0 ? 0.9 : 0.3;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(padL, y);
      ctx.lineTo(padL + plotW, y);
      ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = inkSubtle;
      ctx.textAlign = "right";
      ctx.fillText(label, padL - 6, y + 3.5);
    }

    // Mellékrács (évtizedenként 1–9, felirat nélkül; 5 px alatti sűrűsödés kiszűrve)
    let lastMinorX = -999;
    ctx.strokeStyle = gridColor;
    ctx.lineWidth = 1;
    // G3b: a mellékrács alig látszik (kevesebb vonal a görbe mögött), a főrács halkabb
    ctx.globalAlpha = plotW < 420 ? 0.05 : 0.08;
    for (const f of axis.minorTicks) {
      const x = Math.round(freqToX(f)) + 0.5;
      if (x < padL + 1 || x > padL + plotW - 1) continue;
      if (x - lastMinorX < 5) continue;
      lastMinorX = x;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;

    // Főrács + ütközésmentes feliratok (pl. 20k és 24k kis vásznon nem csúszik össze)
    const placedLabels: Array<{ l: number; r: number }> = [];
    // Erősen nagyított Convolver-nézetben az 1-2-5 sor kevés vonalat adna: a mérési grafikonok osztása lép be
    const fLo = axis.toF(uMin);
    const fHi = axis.toF(uMax);
    const majorSeen = axis.majorTicks.filter((f) => f >= fLo && f <= fHi).length;
    const majorTicks =
      fd.isFilter && majorSeen < 4
        ? freqTicksForView(fLo, fHi, true)
        : axis.majorTicks.map((f) => ({ value: f, label: formatFreqTick(f) }));
    for (const { value: f, label } of majorTicks) {
      const xr = freqToX(f);
      const x = Math.round(xr) + 0.5;
      if (x < padL - 1 || x > padL + plotW + 1) continue;
      ctx.strokeStyle = gridColor;
      ctx.globalAlpha = 0.32;
      ctx.beginPath();
      ctx.moveTo(x, padT);
      ctx.lineTo(x, padT + plotH);
      ctx.stroke();
      ctx.globalAlpha = 1;

      const tw = ctx.measureText(label).width;
      const tx = clamp(xr, padL + tw / 2, padL + plotW - tw / 2);
      const l = tx - tw / 2 - 4;
      const r = tx + tw / 2 + 4;
      if (!placedLabels.some((p) => l < p.r && r > p.l)) {
        ctx.fillStyle = inkSubtle;
        ctx.textAlign = "center";
        ctx.fillText(label, tx, h - 6);
        placedLabels.push({ l, r });
      }
    }

    // Nyquist-határ jelölése (ha a tengely vége túlnyúlik sr / 2-n, pl. 44,1 kHz-en 22,05 kHz-nél)
    const xNyq = freqToX(nyquist);
    if (nyquist < axis.fMax - 1 && xNyq > padL && xNyq < padL + plotW) {
      ctx.save();
      ctx.fillStyle = gridColor;
      ctx.globalAlpha = 0.14;
      ctx.fillRect(xNyq, padT, padL + plotW - xNyq, plotH);
      ctx.strokeStyle = inkSubtle;
      ctx.globalAlpha = 0.55;
      ctx.lineWidth = 1;
      ctx.setLineDash([3, 3]);
      ctx.beginPath();
      ctx.moveTo(Math.round(xNyq) + 0.5, padT);
      ctx.lineTo(Math.round(xNyq) + 0.5, padT + plotH);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.globalAlpha = 0.78;
      ctx.fillStyle = inkSubtle;
      ctx.font = `9.5px ${monoFont}`;
      ctx.textAlign = "right";
      const nyqLabel = `${(nyquist / 1000).toFixed(nyquist % 1000 === 0 ? 0 : 2)}k`;
      ctx.fillText(nyqLabel, Math.min(padL + plotW - 2, xNyq - 4), padT + 10);
      ctx.restore();
    }

    // 2b. J4 / J4b célsáv-réteg és (a) mód várható görbe + sávból kilépés (R20: nincs zöld és piros)
    const overlay = targetOverlayRef.current;
    const plotRect = { x: padL, y: padT, w: plotW, h: plotH };
    const vis = fd.isFilter ? { measured: true, target: true, expected: true } : curveDrawRef.current.curveVis;
    const hp = !fd.isFilter && overlay.measurementSource === "headphone";
    const diffColor = cs.getPropertyValue("--series-5").trim() || "#ff7fb5";
    const targetColor = cs.getPropertyValue("--series-4").trim() || undefined;
    const diffDb = hp && vis.diff ? (overlay.expected?.diffDb ?? null) : null;
    /** Egy görbe pontjai a rácson, a Nyquist-határig. */
    const tracePts = (freq: readonly number[], db: readonly number[]): Array<[number, number]> => {
      const out: Array<[number, number]> = [];
      for (let i = 0; i < freq.length && freq[i]! <= nyquist; i++) out.push([freqToX(freq[i]!), dbToY(db[i]!)]);
      return out;
    };
    if (overlay.mode !== "none") {
      // Sáv: a mért és a célgörbe közti terület, minden görbe alatt
      if (diffDb && curveDrawRef.current.diffStyle === "band") {
        const e = overlay.expected!;
        const pts = [
          ...tracePts(e.freq, e.measuredNormDb),
          ...tracePts(e.freq, overlay.activeBand!.center).reverse(),
        ];
        ctx.save();
        ctx.beginPath();
        ctx.rect(padL, padT, plotW, plotH);
        ctx.clip();
        ctx.beginPath();
        for (const [x, y] of pts) ctx.lineTo(x, y);
        ctx.closePath();
        ctx.fillStyle = diffColor;
        ctx.globalAlpha = 0.24;
        ctx.fill();
        ctx.restore();
      }
      if (vis.target) drawTargetBands({
        ctx,
        plot: plotRect,
        freqToX,
        dbToY,
        bands: overlay.bands,
        tokens: {
          inkMuted,
          isDark: isDarkTheme,
          active: fd.isFilter ? undefined : targetColor,
          thick: hp,
        },
        maxFreqHz: nyquist,
      });

      if (overlay.mode === "expected" && overlay.expected) {
        const expectedColor = fd.isFilter ? seriesColor(0, accentColor) : accentColor;
        // P11: a mért görbe (a várható görbével azonos normalizálásban), vékony vonallal; az EQ grafikonján szaggatva
        if (vis.measured) {
          ctx.save();
          ctx.beginPath();
          ctx.rect(padL, padT, plotW, plotH);
          ctx.clip();
          ctx.beginPath();
          let startedMeas = false;
          for (let i = 0; i < overlay.expected.freq.length; i++) {
            const f = overlay.expected.freq[i]!;
            if (f > nyquist) break;
            const x = freqToX(f);
            const y = dbToY(overlay.expected.measuredNormDb[i]!);
            if (!startedMeas) {
              ctx.moveTo(x, y);
              startedMeas = true;
            } else {
              ctx.lineTo(x, y);
            }
          }
          ctx.strokeStyle = hp ? inkColor : inkMuted;
          ctx.lineWidth = fd.isFilter ? 1.4 : 1.8;
          if (!fd.isFilter && !hp) ctx.setLineDash([6, 4]);
          ctx.stroke();
          ctx.restore();
        }
        if (diffDb && curveDrawRef.current.diffStyle === "line") {
          ctx.save();
          ctx.beginPath();
          ctx.rect(padL, padT, plotW, plotH);
          ctx.clip();
          ctx.beginPath();
          for (const [x, y] of tracePts(overlay.expected.freq, diffDb)) ctx.lineTo(x, y);
          ctx.strokeStyle = diffColor;
          ctx.lineWidth = 2;
          ctx.stroke();
          ctx.restore();
        }
        // „Eredeti” állásnál (vagy kikapcsolt szűrőnél) a várható görbe halvány, a sávból kilépés jelölése elmarad
        const expDim = fd.isFilter && fd.filterDimmed;
        if (!expDim && vis.expected && vis.target && overlay.activeBand) drawExpectedExcursion({
          ctx,
          plot: plotRect,
          freqToX,
          dbToY,
          freq: overlay.expected.freq,
          expectedDb: overlay.expected.expectedDb,
          lo: overlay.activeBand.lo,
          hi: overlay.activeBand.hi,
          curveColor: expectedColor,
          maxFreqHz: nyquist,
        });

        if (vis.expected) {
        ctx.save();
        ctx.beginPath();
        ctx.rect(padL, padT, plotW, plotH);
        ctx.clip();
        ctx.beginPath();
        let startedExp = false;
        for (let i = 0; i < overlay.expected.freq.length; i++) {
          const f = overlay.expected.freq[i]!;
          if (f > nyquist) break;
          const x = freqToX(f);
          const y = dbToY(overlay.expected.expectedDb[i]!);
          if (!startedExp) {
            ctx.moveTo(x, y);
            startedExp = true;
          } else {
            ctx.lineTo(x, y);
          }
        }
        ctx.strokeStyle = expectedColor;
        ctx.lineWidth = fd.isFilter ? SERIES_WIDTH.measured : 2.6;
        ctx.lineCap = SERIES_CAP.measured;
        ctx.setLineDash([...SERIES_DASH.measured]);
        if (expDim) ctx.globalAlpha = 0.35;
        ctx.stroke();
        ctx.restore();
        }
      }
    }

    // 3. EQ görbe / csoportkésleltetés / fázis
    const activeBands = st.eqSplit && st.eqActiveChannel === "R" ? st.bandsR : st.bands;
    const compiledActive = compileBands(activeBands, sr);
    const compiledOther = st.eqSplit
      ? compileBands(st.eqActiveChannel === "R" ? st.bands : st.bandsR, sr)
      : null;
    const resp = eqRespRef.current;

    const runMode = liveEqMode(st);
    const samplePoint = (f: number, ch: "L" | "R", comp: ReturnType<typeof compileBands>) => {
      const fEval = f <= 0 ? 0.5 : f;
      return evalDisplayPoint(resp, comp, fEval, sr, ch, runMode);
    };

    const steps = Math.max(120, Math.floor(plotW / 2));
    const ptsMag: Array<[number, number]> = [];
    const ptsMagDb: number[] = [];
    const ptsFreq: number[] = [];
    const ptsPhase: Array<[number, number]> = [];
    const rawDelays: number[] = [];

    let drawnLo = Infinity;
    let drawnHi = -Infinity;
    /** A szerkesztett csatorna görbéjének csúcsa (dB, Preamp nélkül): a Preamp-vonal tartalékához. */
    let mainPeakDb = -Infinity;

    // P11: a szűrő nagyságmenete ugyanazokon a képpontokon, ahol az EQ-görbe mintái állnának
    let filterDb: number[] | null = null;
    if (fd.isFilter && fd.stageFilter) {
      const fs: number[] = [];
      for (let i = 0; i <= steps; i++) {
        const f = xToFreq(padL + (plotW * i) / steps);
        if (f > nyquist) break;
        fs.push(f <= 0 ? 0.5 : f);
      }
      const curve = fs.length > 1 ? fd.stageFilter(fs) : null;
      filterDb = curve && curve.db.length === fs.length ? [...curve.db] : null;
    }

    for (let i = 0; i <= steps; i++) {
      if (fd.isFilter && !filterDb) break;
      const x = padL + (plotW * i) / steps;
      const f = xToFreq(x);
      if (f > nyquist) break;
      const res = samplePoint(f, st.eqActiveChannel, compiledActive);
      // G3c (B megoldás): a görbe a Preamp nélkül áll, így a sávpöttyök rajta ülnek; a Preamp külön vonal
      const dbVal = filterDb ? (filterDb[i] ?? Number.NaN) : res.magDb;
      if (Number.isFinite(dbVal) && dbVal > mainPeakDb) mainPeakDb = dbVal;
      if (st.showEqCurve && Number.isFinite(dbVal)) {
        if (dbVal < drawnLo) drawnLo = dbVal;
        if (dbVal > drawnHi) drawnHi = dbVal;
      }
      ptsFreq.push(f);
      ptsMagDb.push(dbVal);
      ptsMag.push([x, dbToY(dbVal)]);
      ptsPhase.push([x, midY - (res.phaseDeg / 180) * (plotH * 0.45)]);
      rawDelays.push(res.delayMs);
    }

    ctx.save();
    ctx.beginPath();
    ctx.rect(padL, padT, plotW, plotH);
    ctx.clip();

    // Split másik csatorna halványan
    if (st.showEqCurve && st.eqSplit && compiledOther) {
      const otherCh = st.eqActiveChannel === "R" ? "L" : "R";
      ctx.beginPath();
      let started = false;
      for (let i = 0; i <= steps; i++) {
        const x = padL + (plotW * i) / steps;
        const f = xToFreq(x);
        if (f > nyquist) break;
        const res = samplePoint(f, otherCh, compiledOther);
        // G3c (B megoldás): a görbe a Preamp nélkül áll, így a sávpöttyök rajta ülnek; a Preamp külön vonal
      const dbVal = res.magDb;
        if (Number.isFinite(dbVal)) {
          if (dbVal < drawnLo) drawnLo = dbVal;
          if (dbVal > drawnHi) drawnHi = dbVal;
        }
        const y = dbToY(dbVal * (1 - flat));
        if (!started) {
          ctx.moveTo(x, y);
          started = true;
        } else {
          ctx.lineTo(x, y);
        }
      }
      ctx.strokeStyle = inkSubtle;
      ctx.globalAlpha = 0.45;
      ctx.lineWidth = 1.5;
      ctx.setLineDash([4, 4]);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.globalAlpha = 1;
    }

    // J3 összevetés görbék (csak megjelenítés, R20 --series-* színek és vonalminták)
    const compiledCompare = st.compareCurves.map((c, idx) => {
      const useR = Boolean(c.eqSplit && st.eqActiveChannel === "R" && c.bandsR && c.bandsR.length > 0);
      const bList = useR ? c.bandsR! : c.bands;
      return {
        entry: c,
        idx,
        compiled: compileBands(bList, sr),
      };
    });

    if (st.showEqCurve && compiledCompare.length > 0 && ptsFreq.length > 1) {
      for (const item of compiledCompare) {
        if (!item.entry.visible) continue;
        const kind = COMPARE_KINDS[item.idx] ?? "minimum";
        const col = seriesColor(item.idx, accentColor);
        ctx.save();
        ctx.beginPath();
        for (let i = 0; i < ptsFreq.length; i++) {
          const f = ptsFreq[i]!;
          const x = ptsMag[i]![0];
          const fEval = f <= 0 ? 0.5 : f;
          const m =
            item.compiled.length > 0 ? evalCompiledAt(item.compiled, fEval, sr).magDb : 0;
          const y = dbToY(m + item.entry.preamp);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.strokeStyle = col;
        ctx.lineWidth = SERIES_WIDTH[kind];
        ctx.lineCap = SERIES_CAP[kind];
        ctx.setLineDash([...SERIES_DASH[kind]]);
        ctx.stroke();
        ctx.restore();
      }

      // Különbség görbe (aktív − kiválasztott összevetett görbe)
      if (st.compareDiffMode) {
        const target =
          compiledCompare.find((c) => c.entry.id === st.compareDiffTargetId && c.entry.visible) ??
          compiledCompare.find((c) => c.entry.visible);
        if (target) {
          const diffCol = seriesColor(2, warnColor);
          ctx.save();
          ctx.beginPath();
          for (let i = 0; i < ptsFreq.length; i++) {
            const f = ptsFreq[i]!;
            const x = ptsMag[i]![0];
            const fEval = f <= 0 ? 0.5 : f;
            const targetDb =
              (target.compiled.length > 0 ? evalCompiledAt(target.compiled, fEval, sr).magDb : 0) +
              target.entry.preamp;
            const diffDb = ptsMagDb[i]! - targetDb;
            const y = dbToY(diffDb);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.strokeStyle = diffCol;
          ctx.lineWidth = SERIES_WIDTH.excess;
          ctx.lineCap = SERIES_CAP.excess;
          ctx.setLineDash([...SERIES_DASH.excess]);
          ctx.stroke();
          ctx.restore();
        }
      }
    }

    // Fázis görbe
    if (st.showPhase && ptsPhase.length > 1) {
      ctx.beginPath();
      for (let i = 0; i < ptsPhase.length; i++) {
        const [x, y] = ptsPhase[i]!;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = okColor;
      ctx.lineWidth = 1.4;
      ctx.setLineDash([5, 4]);
      ctx.stroke();
      ctx.setLineDash([]);
    }

    // Csoportkésleltetés görbe
    if (st.showDelay && rawDelays.length > 1) {
      const sortedAbs = rawDelays.map((v) => Math.abs(v)).sort((a, b) => a - b);
      const ref98 = sortedAbs[Math.floor(sortedAbs.length * 0.98)] ?? 1;
      const delayScale = [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000].find((v) => v >= ref98 * 0.98) ?? 1000;
      ctx.beginPath();
      for (let i = 0; i < rawDelays.length; i++) {
        const x = ptsMag[i]![0];
        const y = midY - (rawDelays[i]! / delayScale) * (plotH * 0.45);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = warnColor;
      ctx.lineWidth = 1.5;
      ctx.stroke();

      ctx.restore();
      ctx.fillStyle = warnColor;
      ctx.textAlign = "left";
      ctx.fillText(`+${delayScale}ms`, padL + plotW + 4, padT + 10);
      ctx.fillText(`-${delayScale}ms`, padL + plotW + 4, padT + plotH - 2);
      ctx.save();
      ctx.beginPath();
      ctx.rect(padL, padT, plotW, plotH);
      ctx.clip();
    }

    // A várható eredmény mellett az EQ saját görbéje a semleges színt kapja, hogy a kettő ne keveredjen
    const eqLineColor = !fd.isFilter && overlay.mode === "expected" ? inkSubtle : accentColor;
    // Fő EQ görbe + kitöltés (4b #5: kikapcsolt EQ-nál halványított, szaggatott görbe)
    if (st.showEqCurve && ptsMag.length > 1) {
      const zeroY = dbToY(0);
      // „Eredeti” állásban a beállított görbe halványan, szaggatva a helyén marad
      if (flat > 0) {
        ctx.save();
        ctx.beginPath();
        for (let i = 0; i < ptsMag.length; i++) {
          const [x, y] = ptsMag[i]!;
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.strokeStyle = eqLineColor;
        ctx.globalAlpha = 0.42 * flat;
        ctx.lineWidth = 1.8;
        ctx.setLineDash([6, 4]);
        ctx.stroke();
        ctx.restore();
      }
      const ptsLive = flat > 0 ? ptsMag.map(([x], i): [number, number] => [x, dbToY(ptsMagDb[i]! * (1 - flat))]) : ptsMag;
      ctx.beginPath();
      ctx.moveTo(ptsMag[0]![0], zeroY);
      for (const [x, y] of ptsLive) ctx.lineTo(x, y);
      ctx.lineTo(ptsMag[ptsMag.length - 1]![0], zeroY);
      ctx.closePath();
      ctx.fillStyle = eqLineColor;
      // Fejhallgató-mérés mellett az EQ görbéje szaggatott vonal, kitöltés nélkül
      ctx.globalAlpha = hp ? 0 : eqBypassed ? 0.05 : 0.18;
      ctx.fill();
      ctx.globalAlpha = 1;

      ctx.save();
      ctx.beginPath();
      for (let i = 0; i < ptsLive.length; i++) {
        const [x, y] = ptsLive[i]!;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = eqLineColor;
      ctx.lineWidth = eqBypassed ? 1.8 : 2.2;
      if (eqBypassed) {
        ctx.globalAlpha = 0.42;
        ctx.setLineDash([6, 4]);
      } else if (hp) ctx.setLineDash([6, 4]);
      ctx.stroke();
      ctx.restore();
    }

    // G3c (B megoldás): a Preamp külön szaggatott vonal, mellette a tartalék (a görbe csúcsa + Preamp a 0 dB-hez mérve)
    if (st.showEqCurve && !eqBypassed && Math.abs(st.preamp) >= 0.05) {
      const py = Math.round(dbToY(st.preamp)) + 0.5;
      if (py >= padT && py <= padT + plotH) {
        const headroom = Number.isFinite(mainPeakDb) ? -(mainPeakDb + st.preamp) : 0;
        const over = headroom < -0.05;
        const curLang = useAppStore.getState().lang;
        const label = translate(curLang, over ? "eq.preampLineOver" : "eq.preampLine", {
          v: st.preamp.toFixed(1),
          h: Math.abs(headroom).toFixed(1),
        });
        ctx.save();
        ctx.strokeStyle = warnColor;
        ctx.globalAlpha = 0.85;
        ctx.lineWidth = 1.3;
        ctx.setLineDash([7, 4]);
        ctx.beginPath();
        ctx.moveTo(padL, py);
        ctx.lineTo(padL + plotW, py);
        ctx.stroke();
        ctx.setLineDash([]);
        ctx.globalAlpha = 1;
        ctx.font = `11px ${monoFont}`;
        ctx.textAlign = "right";
        ctx.textBaseline = "top";
        ctx.fillStyle = warnColor;
        ctx.fillText(label, padL + plotW - 8, py + 4 + 11 > padT + plotH ? py - 16 : py + 4);
        ctx.restore();
      }
    }

    // Kurzor függőleges vonala (J3 összevetésnél és a fejhallgató-leolvasónál)
    const cx = cursorXRef.current;
    if (cx !== null && cx >= padL && cx <= padL + plotW && (st.compareCurves.length > 0 || hp)) {
      ctx.save();
      ctx.strokeStyle = inkSubtle;
      ctx.globalAlpha = 0.5;
      ctx.lineWidth = 1;
      ctx.setLineDash([2, 3]);
      ctx.beginPath();
      ctx.moveTo(Math.round(cx) + 0.5, padT);
      ctx.lineTo(Math.round(cx) + 0.5, padT + plotH);
      ctx.stroke();
      ctx.restore();
      const e = overlay.expected;
      if (hp && e && xToFreq(cx) <= nyquist) {
        const dots: Array<[boolean, readonly number[] | undefined, string]> = [
          [vis.measured, e.measuredNormDb, inkColor],
          [vis.target, overlay.activeBand?.center, targetColor ?? inkMuted],
          [vis.expected, e.expectedDb, accentColor],
        ];
        for (const [on, db, color] of dots) {
          if (!on || !db) continue;
          const y = dbToY(interpolateLogF({ freq: e.freq, db: [...db] }, [xToFreq(cx)])[0]!);
          if (y < padT || y > padT + plotH) continue;
          ctx.beginPath();
          ctx.arc(cx, y, 4, 0, Math.PI * 2);
          ctx.fillStyle = color;
          ctx.fill();
        }
      }
    }

    // 4. Interaktív sáv-csomópontok + látható sávpontok min/max bevonása a J1 ellenőrzésbe
    const visMinF = axis.toF(uMin);
    const visMaxF = axis.toF(uMax);
    ctx.save();
    ctx.globalAlpha = eqBypassed ? 0.45 : 1 - 0.55 * flat;
    if (!curveDrawRef.current.nodesHidden) activeBands.forEach((b, idx) => {
      if (b.type === 0) return;
      if (b.freq >= visMinF && b.freq <= visMaxF) {
        const bv = bandHasGain(b.type) ? b.gain : 0;
        if (bv < drawnLo) drawnLo = bv;
        if (bv > drawnHi) drawnHi = bv;
      }
      const px = freqToX(b.freq);
      if (px < padL - 12 || px > padL + plotW + 12) return;
      const pyRaw = dbToY(bandHasGain(b.type) ? b.gain : 0);
      const py = clamp(pyRaw, padT + 10, padT + plotH - 10);
      const isSel = idx === st.selectedBandIndex;
      const col = EQ_BAND_PALETTE[idx % EQ_BAND_PALETTE.length]!;

      ctx.beginPath();
      // G3b: kitöltött, számozott pötty (a kijelölt nagyobb, világos gyűrűvel)
      ctx.arc(px, py, isSel ? 11 : 9, 0, Math.PI * 2);
      ctx.fillStyle = col;
      ctx.fill();
      ctx.lineWidth = isSel ? 2.5 : 1.5;
      ctx.strokeStyle = isSel ? inkColor : bgColor;
      ctx.stroke();

      ctx.fillStyle = "#0c0f13";
      ctx.font = `700 10px ${monoFont}`;
      ctx.textAlign = "center";
      ctx.fillText(String(idx + 1), px, py + 3.5);
    });
    ctx.restore();

    ctx.restore();

    // 5. J1 önjavítás és `data-attn` jelzés (4.x `drawEq` szabálya, kiterjesztve a látható J4 célsávval)
    if (overlay.mode !== "none") {
      const ovExt = computeOverlayExtent(overlay, visMinF, visMaxF, nyquist, vis, curveDrawRef.current.diffStyle);
      if (ovExt) {
        if (ovExt.lo < drawnLo) drawnLo = ovExt.lo;
        if (ovExt.hi > drawnHi) drawnHi = ovExt.hi;
      }
    }
    // A Convolver nézetét a `convStageView` már a rajzolás előtt a görbékhez igazította
    if (fd.isFilter) return;
    if (!st.eqDraggingBand && Number.isFinite(drawnLo) && Number.isFinite(drawnHi)) {
      const outOfView = isCurveOutOfView(drawnLo, drawnHi, dbRange, dbCenter);
      if (outOfView && st.eqAutoFit) {
        // Határon klampolt görbénél (48 dB / ±36 dB) ne indítson végtelen újrarajzolást
        const target = fitDbView(drawnLo, drawnHi);
        const wouldChange =
          Math.abs(target.range - dbRange) > 0.05 || Math.abs(target.center - dbCenter) > 0.05;
        if (wouldChange && autoFitRafRef.current === null) {
          autoFitRafRef.current = window.requestAnimationFrame(() => {
            autoFitRafRef.current = null;
            const cur = useDspStore.getState();
            if (cur.eqAutoFit && !cur.eqDraggingBand) {
              cur.fitEqView();
            }
          });
        }
      } else if (!st.eqAutoFit) {
        st.setEqFitAttn(outOfView);
      } else if (!outOfView && st.eqFitAttn) {
        st.setEqFitAttn(false);
      }
    }
  };

  const requestPaint = () => {
    if (document.hidden || useAppStore.getState().occluded) {
      // Takarásban váltott állás: láthatóvá váláskor a végállapot látszik, nem egy elkésett átmenet
      flattenRef.current = null;
      return;
    }
    if (rafRef.current !== null) return;
    rafRef.current = window.requestAnimationFrame(paint);
  };

  // Spektrum, eq_response, ResizeObserver és láthatóság feliratkozások (R5 + B-09)
  useEffect(() => {
    const unsubSpec = subscribeSpectrum((m) => {
      specRef.current = m;
      requestPaint();
    });
    const unsubEq = subscribeEqResponse((m) => {
      eqRespRef.current = m;
      requestPaint();
    });

    const onVis = () => {
      if (!document.hidden) requestPaint();
    };
    document.addEventListener("visibilitychange", onVis);

    const canvas = canvasRef.current;
    const ro =
      canvas && typeof ResizeObserver !== "undefined"
        ? new ResizeObserver(() => requestPaint())
        : null;
    if (canvas && ro) ro.observe(canvas);

    requestPaint();

    return () => {
      unsubSpec();
      unsubEq();
      document.removeEventListener("visibilitychange", onVis);
      ro?.disconnect();
      if (rafRef.current !== null) {
        window.cancelAnimationFrame(rafRef.current);
        rafRef.current = null;
      }
      if (autoFitRafRef.current !== null) {
        window.cancelAnimationFrame(autoFitRafRef.current);
        autoFitRafRef.current = null;
      }
    };
  }, []);

  // Reaktív állapotváltozásra újrarajzolás
  useEffect(() => {
    requestPaint();
  }, [
    theme,
    occluded,
    sampleRate,
    bands,
    bandsR,
    eqOn,
    eqCompare,
    hasEngineState,
    eqMode,
    quality,
    maxQuality,
    eqSplit,
    eqActiveChannel,
    preamp,
    selectedBandIndex,
    showEqCurve,
    curveVis,
    diffStyle,
    nodesHidden,
    showDelay,
    showPhase,
    eqDbRange,
    eqDbCenter,
    eqAutoFit,
    eqZoomX,
    eqPanCenterU,
    chartRange,
    eqExpanded,
    compareCurves,
    compareDiffMode,
    compareDiffTargetId,
    targetOverlay,
    stageFilter,
    filterDimmed,
    convOn,
    convStage,
  ]);

  const toCanvasCoords = (clientX: number, clientY: number) => {
    const canvas = canvasRef.current!;
    const rect = canvas.getBoundingClientRect();
    const x = clientX - rect.left;
    const y = clientY - rect.top;
    const padL = EQ_CANVAS_PAD_L;
    const padR = EQ_CANVAS_PAD_R;
    const padT = EQ_CANVAS_PAD_T;
    const padB = EQ_CANVAS_PAD_B;
    const plotW = Math.max(10, rect.width - padL - padR);
    const plotH = Math.max(10, rect.height - padT - padB);
    const midY = padT + plotH / 2;
    const { axis, uMin, visSpan, dbRange, dbCenter } = getAxisBounds();
    const xFrac = (x - padL) / plotW;
    const freq = axis.toF(clamp(uMin + xFrac * visSpan, 0, 1));
    const db = dbCenter - ((y - midY) / (plotH * 0.45)) * dbRange;
    const freqToX = (f: number) => padL + ((axis.toU(f) - uMin) / visSpan) * plotW;
    const dbToY = (d: number) => midY - ((d - dbCenter) / dbRange) * (plotH * 0.45);
    return { x, y, padL, padT, plotW, plotH, xFrac, freq, db, freqToX, dbToY };
  };

  const emitCursorReadout = (x: number, freq: number) => {
    const cb = onCursorReadoutRef.current;
    const st = useDspStore.getState();
    if (!cb || st.compareCurves.length === 0) return;
    const now = performance.now();
    if (now - lastReadoutTsRef.current < 80) return;
    lastReadoutTsRef.current = now;
    const sr = useAppStore.getState().sampleRate ?? 48000;
    if (freq > sr / 2) return;
    const fEval = freq <= 0 ? 0.5 : freq;
    const activeBands = st.eqSplit && st.eqActiveChannel === "R" ? st.bandsR : st.bands;
    const activeComp = compileBands(activeBands, sr);
    const activeDb =
      evalDisplayPoint(eqRespRef.current, activeComp, fEval, sr, st.eqActiveChannel, liveEqMode(st)).magDb +
      st.preamp;
    const compareDb: Record<string, number> = {};
    for (const c of st.compareCurves) {
      if (!c.visible) continue;
      const useR = Boolean(c.eqSplit && st.eqActiveChannel === "R" && c.bandsR && c.bandsR.length > 0);
      const comp = compileBands(useR ? c.bandsR! : c.bands, sr);
      compareDb[c.id] = (comp.length > 0 ? evalCompiledAt(comp, fEval, sr).magDb : 0) + c.preamp;
    }
    const targetId =
      (st.compareDiffTargetId && compareDb[st.compareDiffTargetId] !== undefined
        ? st.compareDiffTargetId
        : Object.keys(compareDb)[0]) ?? null;
    const diffDb =
      st.compareDiffMode && targetId !== null && compareDb[targetId] !== undefined
        ? activeDb - compareDb[targetId]!
        : null;
    cursorXRef.current = x;
    cb({ freqHz: freq, activeDb, compareDb, diffDb });
  };

  const findHitNode = (x: number, y: number, freqToX: (f: number) => number, dbToY: (d: number) => number) => {
    if (isFilter || nodesHidden) return -1;
    const st = useDspStore.getState();
    const list = st.eqSplit && st.eqActiveChannel === "R" ? st.bandsR : st.bands;
    let best = -1;
    let bestDist = 16;
    list.forEach((b, idx) => {
      if (b.type === 0) return;
      const px = freqToX(b.freq);
      const py = dbToY(bandHasGain(b.type) ? b.gain : 0);
      const dist = Math.hypot(x - px, y - py);
      if (dist < bestDist) {
        bestDist = dist;
        best = idx;
      }
    });
    return best;
  };

  const handlePointerDown = (e: React.PointerEvent<HTMLCanvasElement>) => {
    focusedRef.current = true;
    const canvas = canvasRef.current;
    if (!canvas) return;
    canvas.focus({ preventScroll: true });
    const c = toCanvasCoords(e.clientX, e.clientY);

    const cv = convStageRef.current?.view;
    if (isFilter) {
      if (!cv?.x) return;
      dragRef.current = { kind: "filterPan", startX: e.clientX, startY: e.clientY, x: cv.x, y: cv.y, movedX: false, movedY: false };
      canvas.setPointerCapture?.(e.pointerId);
      return;
    }

    if (e.button === 2) {
      const st = useDspStore.getState();
      dragRef.current = {
        kind: "pan",
        startX: e.clientX,
        startY: e.clientY,
        origCenterU: st.eqPanCenterU,
        origDbCenter: st.eqDbCenter,
      };
      canvas.setPointerCapture?.(e.pointerId);
      return;
    }

    const hit = findHitNode(c.x, c.y, c.freqToX, c.dbToY);
    if (hit >= 0) {
      const st = useDspStore.getState();
      st.setSelectedBandIndex(hit);
      if (useAppStore.getState().connectionPhase === "connected") {
        dragRef.current = { kind: "node", idx: hit };
        st.setEqDraggingBand(true);
        canvas.setPointerCapture?.(e.pointerId);
      }
      return;
    }

    const st = useDspStore.getState();
    if (st.eqZoomX > 1.01 || Math.abs(st.eqDbCenter) > 0.05) {
      dragRef.current = {
        kind: "pan",
        startX: e.clientX,
        startY: e.clientY,
        origCenterU: st.eqPanCenterU,
        origDbCenter: st.eqDbCenter,
      };
      canvas.setPointerCapture?.(e.pointerId);
    }
  };

  const handlePointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    const c = toCanvasCoords(e.clientX, e.clientY);
    const drag = dragRef.current;
    if (!drag) {
      const inPlot = c.x >= c.padL && c.x <= c.padL + c.plotW;
      if ((useDspStore.getState().compareCurves.length > 0 || hpShown) && inPlot) {
        cursorXRef.current = c.x;
        emitCursorReadout(c.x, c.freq);
        requestPaint();
      }
      setHover(hpShown && inPlot ? { x: c.x, freq: c.freq, flip: c.x > c.padL + c.plotW / 2 } : null);
      return;
    }
    setHover(null);

    if (drag.kind === "node") {
      const nextFreq = Math.round(clamp(c.freq, 10, 24000));
      const nextGain = Number(clamp(c.db, -36, 36).toFixed(1));
      useDspStore.getState().updateActiveBands((prev) =>
        prev.map((b, i) =>
          i === drag.idx
            ? { ...b, freq: nextFreq, gain: bandHasGain(b.type) ? nextGain : b.gain }
            : b
        )
      );
      return;
    }

    const dx = e.clientX - drag.startX;
    const dy = e.clientY - drag.startY;
    if (drag.kind === "filterPan") {
      const cv = convStageRef.current?.view;
      if (!cv) return;
      // Egy tengely csak akkor válik kézivé, ha a húzás abban az irányban tényleg elindult
      drag.movedX ||= Math.abs(dx) > 4;
      drag.movedY ||= Math.abs(dy) > 4;
      let next = useChartPrefs.getState().zoom[CONV_CHART_ID];
      if (drag.movedX) next = convPan(next, cv, "x", -dx / c.plotW, drag.x);
      if (drag.movedY) next = convPan(next, cv, "y", dy / c.plotH, drag.y);
      if (next && (drag.movedX || drag.movedY)) useChartPrefs.getState().setZoom(CONV_CHART_ID, next);
      return;
    }
    const { visSpan, dbRange } = getAxisBounds();
    const dU = -(dx / c.plotW) * visSpan;
    const dDb = (dy / (c.plotH * 0.45)) * dbRange;
    useDspStore.getState().setEqGraphOption({
      eqPanCenterU: clamp(drag.origCenterU + dU, visSpan / 2, 1 - visSpan / 2),
      eqDbCenter: clamp(drag.origDbCenter + dDb, -36, 36),
      eqAutoFit: false,
    });
  };

  const endDrag = (pointerId: number) => {
    const drag = dragRef.current;
    if (!drag) return;
    dragRef.current = null;
    canvasRef.current?.releasePointerCapture?.(pointerId);
    if (drag.kind === "node") {
      useDspStore.getState().setEqDraggingBand(false);
    }
  };

  const handlePointerUp = (e: React.PointerEvent<HTMLCanvasElement>) => {
    endDrag(e.pointerId);
  };

  const handlePointerCancel = (e: React.PointerEvent<HTMLCanvasElement>) => {
    endDrag(e.pointerId);
  };

  const handleDoubleClick = (e: React.MouseEvent<HTMLCanvasElement>) => {
    if (isFilter) return;
    if (useAppStore.getState().connectionPhase !== "connected") return;
    const c = toCanvasCoords(e.clientX, e.clientY);
    if (c.x < c.padL || c.x > c.padL + c.plotW || c.y < c.padT || c.y > c.padT + c.plotH) return;
    const hit = findHitNode(c.x, c.y, c.freqToX, c.dbToY);
    if (hit < 0) {
      // Az új sáv ne kerüljön láthatatlanul a grafikonra
      if (nodesHidden) useTargetOverlayStore.getState().setShowEqWithMeasurement(true);
      // J2: az új sáv 10 Hz–24 kHz közé kerül (a látható tartományon belül)
      useDspStore.getState().addEqBand(
        Math.round(clamp(c.freq, 10, 24000)),
        Number(clamp(c.db, -24, 24).toFixed(1))
      );
    }
  };

  const handleWheel = (e: React.WheelEvent<HTMLCanvasElement>) => {
    const dir = (Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX) > 0 ? 1 : -1;
    const st = useDspStore.getState();

    const cv = convStageRef.current?.view;
    if (isFilter) {
      // Ugyanazok a görgős mozdulatok, mint az Equalizernél, a Convolver saját nézetén
      if (!cv || !(e.ctrlKey || e.shiftKey || e.altKey)) return;
      e.preventDefault();
      const prefs = useChartPrefs.getState();
      const saved = prefs.zoom[CONV_CHART_ID];
      const c = toCanvasCoords(e.clientX, e.clientY);
      const factor = dir > 0 ? 1 / 1.2 : 1.2;
      const next =
        e.ctrlKey && e.shiftKey
          ? convZoom(saved, cv, "y", 1 - (c.y - c.padT) / c.plotH, factor)
          : e.ctrlKey
            ? convZoom(saved, cv, "x", c.xFrac, factor)
            : e.shiftKey
              ? convPan(saved, cv, "x", dir * 0.08)
              : convPan(saved, cv, "y", -dir * 0.08);
      prefs.setZoom(CONV_CHART_ID, next);
      return;
    }

    if (e.ctrlKey && e.shiftKey) {
      e.preventDefault();
      const nextRange = clamp(Number((st.eqDbRange * (dir > 0 ? 1.25 : 0.8)).toFixed(1)), 1, 48);
      st.setEqGraphOption({ eqDbRange: nextRange, eqAutoFit: false });
      return;
    }
    if (e.ctrlKey) {
      e.preventDefault();
      // J2: nagyítás 1–8× között, a kurzor alatti frekvencia helyben tartásával
      const c = toCanvasCoords(e.clientX, e.clientY);
      const { uMin, visSpan } = getAxisBounds();
      const xFrac = clamp(c.xFrac, 0, 1);
      const uCursor = uMin + xFrac * visSpan;
      const nextZoom = clamp(Number((st.eqZoomX * (dir > 0 ? 1 / 1.2 : 1.2)).toFixed(2)), 1, EQ_ZOOM_MAX);
      const nextSpan = 1 / nextZoom;
      const nextCenterU = clamp(uCursor - (xFrac - 0.5) * nextSpan, nextSpan / 2, 1 - nextSpan / 2);
      st.setEqGraphOption({
        eqZoomX: nextZoom,
        eqPanCenterU: nextCenterU,
        eqAutoFit: false,
      });
      return;
    }
    if (e.shiftKey) {
      e.preventDefault();
      const { visSpan } = getAxisBounds();
      st.setEqGraphOption({
        eqPanCenterU: clamp(
          st.eqPanCenterU + dir * visSpan * 0.08,
          visSpan / 2,
          1 - visSpan / 2
        ),
        eqAutoFit: false,
      });
      return;
    }
    if (e.altKey) {
      e.preventDefault();
      st.setEqGraphOption({
        eqDbCenter: clamp(st.eqDbCenter - dir * ((2 * st.eqDbRange) / 0.9) * 0.08, -36, 36),
        eqAutoFit: false,
      });
      return;
    }
    if (!focusedRef.current) return;
    if (useAppStore.getState().connectionPhase !== "connected") return;
    if (st.selectedBandIndex < 0) return;

    e.preventDefault();
    st.updateActiveBands((prev) =>
      prev.map((b, i) =>
        i === st.selectedBandIndex
          ? { ...b, q: Number(clamp(b.q + (dir > 0 ? -0.15 : 0.15), 0.1, 100).toFixed(2)) }
          : b
      )
    );
  };

  const handleKeyDown = (e: React.KeyboardEvent<HTMLCanvasElement>) => {
    const st = useDspStore.getState();
    const idx = st.selectedBandIndex;
    if (e.key === "Home") {
      e.preventDefault();
      if (isFilter) {
        useChartPrefs.getState().setZoom(CONV_CHART_ID, null);
        return;
      }
      // J2: Home a választott tartomány teljes nézetére áll vissza, és az „Auto” újra igazít
      st.setEqGraphOption({
        eqZoomX: 1,
        eqPanCenterU: 0.5,
        eqDbRange: 12,
        eqDbCenter: 0,
        eqAutoFit: true,
      });
      st.fitEqView();
      return;
    }
    if (idx < 0 || isFilter) return;
    if (useAppStore.getState().connectionPhase !== "connected") return;
    if (e.key === "Delete" || e.key === "Backspace") {
      e.preventDefault();
      const undo = st.deleteSelectedBand();
      if (undo) {
        const f = undo.deletedBand.freq;
        const freqTxt =
          f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(f)} Hz`;
        const curLang = useAppStore.getState().lang;
        useSystemStore.getState().showToast(
          translate(curLang, "band.deletedUndo", {
            n: undo.deletedIndex + 1,
            freq: freqTxt,
          }),
          "info",
          6500,
          {
            label: translate(curLang, "ui5.undo"),
            onClick: () => {
              const res = useDspStore.getState().restoreDeletedBand(undo);
              if (res === "full") {
                useSystemStore.getState().showToast(
                  translate(useAppStore.getState().lang, "band.max", { n: 32 }),
                  "warn",
                  4000
                );
              }
            },
          },
          EQ_BAND_UNDO_TOAST_TAG
        );
      }
      return;
    }
    if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
      e.preventDefault();
      const factor = e.shiftKey ? 1.05 : 1.015;
      st.updateActiveBands((prev) =>
        prev.map((b, i) =>
          i === idx
            ? {
                ...b,
                freq: Math.round(
                  clamp(e.key === "ArrowRight" ? b.freq * factor : b.freq / factor, 10, 24000)
                ),
              }
            : b
        )
      );
      return;
    }
    if (e.key === "ArrowUp" || e.key === "ArrowDown") {
      e.preventDefault();
      const sign = e.key === "ArrowUp" ? 1 : -1;
      st.updateActiveBands((prev) =>
        prev.map((b, i) => {
          if (i !== idx) return b;
          if (e.shiftKey) {
            return { ...b, q: Number(clamp(b.q + sign * 0.1, 0.1, 100).toFixed(2)) };
          }
          if (!bandHasGain(b.type)) return b;
          return { ...b, gain: Number(clamp(b.gain + sign * 0.5, -36, 36).toFixed(1)) };
        })
      );
    }
  };

  /** A leolvasó sorai az egér alatti frekvencián (a kapcsolók állásától függetlenül minden meglévő érték). */
  const readout = (() => {
    const e = targetOverlay.expected;
    if (!hover || !hpShown || !e || hover.freq > sampleRate / 2) return null;
    const num = new Intl.NumberFormat(lang, {
      minimumFractionDigits: 1,
      maximumFractionDigits: 1,
      signDisplay: "exceptZero",
    });
    const hz = new Intl.NumberFormat(lang, { maximumFractionDigits: hover.freq >= 1000 ? 1 : 0 });
    const rows: Array<[string, string, readonly number[] | null | undefined, string]> = [
      ["measured", t("eqTarget.measured"), e.measuredNormDb, "--ink"],
      ["target", t("eqTarget.btn"), targetOverlay.activeBand?.center, "--series-4"],
      ["diff", t("eqTarget.diff"), e.diffDb, "--series-5"],
      ["after", t(convOn ? "eqTarget.expected" : "eqTarget.after"), e.expectedDb, "--accent-text"],
    ];
    return {
      title: hover.freq >= 1000 ? `${hz.format(hover.freq / 1000)} kHz` : `${hz.format(hover.freq)} Hz`,
      rows: rows.flatMap(([id, label, db, color]) =>
        db ? [{ id, label, color, value: `${num.format(interpolateLogF({ freq: e.freq, db: [...db] }, [hover.freq])[0]!)} dB` }] : []
      ),
    };
  })();

  return (
    <div
      dir="ltr"
      className={`relative w-full bg-surface-0 overflow-hidden ${
        eqExpanded ? "min-h-[460px] flex-1" : "min-h-[160px] flex-1"
      }`}
    >
      <canvas
        ref={canvasRef}
        tabIndex={0}
        role="img"
        aria-label={isFilter ? t("cv.stage.curveAria") : t("mod.eq")}
        className="block w-full h-full cursor-crosshair"
        data-testid={isFilter ? "conv-curve-canvas" : "eq-spectrum-canvas"}
        data-curves={
          isFilter
            ? undefined
            : [
                targetOverlay.expected && curveVis.measured && "measured",
                targetOverlay.bands.length > 0 && curveVis.target && "target",
                hpShown && curveVis.diff && targetOverlay.expected?.diffDb && `diff-${diffStyle}`,
                targetOverlay.expected && curveVis.expected && "expected",
                showEqCurve && "eq",
              ]
                .filter(Boolean)
                .join(" ")
        }
        data-dimmed={isFilter ? String(filterDimmed) : undefined}
        data-view-x={convStage?.view.x?.map((v) => Math.round(v)).join(" ")}
        data-view-y={convStage?.view.y.map((v) => Math.round(v * 10) / 10).join(" ")}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerCancel={handlePointerCancel}
        onPointerLeave={() => {
          focusedRef.current = false;
          setHover(null);
          if (cursorXRef.current !== null) {
            cursorXRef.current = null;
            onCursorReadoutRef.current?.(null);
            requestPaint();
          }
        }}
        onDoubleClick={handleDoubleClick}
        onWheel={handleWheel}
        onKeyDown={handleKeyDown}
        onContextMenu={(e) => e.preventDefault()}
      />

      {readout && hover && (
        <div
          className="aq-eq-readout"
          data-testid="eq-hp-readout"
          style={hover.flip ? { right: `calc(100% - ${hover.x - 14}px)` } : { left: hover.x + 14 }}
        >
          <b>{readout.title}</b>
          {readout.rows.map((r) => (
            <span key={r.id} data-testid={`eq-hp-readout-${r.id}`}>
              <i style={{ background: `var(${r.color})` }} aria-hidden="true" />
              <span>{r.label}</span>
              <span>{r.value}</span>
            </span>
          ))}
        </div>
      )}

      {/* Tartományon kívüli sávok szélső jelölői (J2: bal és jobb szél, kattintásra kijelölhetők) */}
      {!isFilter && !nodesHidden && edgeBands.left.length > 0 && (
        <div className="aq-eq-edge-markers aq-eq-edge-left" data-testid="eq-edge-markers-left">
          {edgeBands.left.map((item) => (
            <button
              key={item.idx}
              type="button"
              className={`aq-eq-edge-pill ${selectedBandIndex === item.idx ? "aq-eq-edge-pill-sel" : ""}`}
              onClick={() => setSelectedBandIndex(item.idx)}
              title={`${t("band.title", { n: item.idx + 1 })} · ${fmtEdgeHz(item.freq)} Hz`}
              aria-label={`${t("band.title", { n: item.idx + 1 })} (${fmtEdgeHz(item.freq)} Hz)`}
              data-testid={`eq-edge-band-${item.idx}`}
              data-edge-side="left"
            >
              ‹ #{item.idx + 1} · {fmtEdgeHz(item.freq)}
            </button>
          ))}
        </div>
      )}
      {!isFilter && !nodesHidden && edgeBands.right.length > 0 && (
        <div className="aq-eq-edge-markers aq-eq-edge-right" data-testid="eq-edge-markers-right">
          {edgeBands.right.map((item) => (
            <button
              key={item.idx}
              type="button"
              className={`aq-eq-edge-pill ${selectedBandIndex === item.idx ? "aq-eq-edge-pill-sel" : ""}`}
              onClick={() => setSelectedBandIndex(item.idx)}
              title={`${t("band.title", { n: item.idx + 1 })} · ${fmtEdgeHz(item.freq)} Hz`}
              aria-label={`${t("band.title", { n: item.idx + 1 })} (${fmtEdgeHz(item.freq)} Hz)`}
              data-testid={`eq-edge-band-${item.idx}`}
              data-edge-side="right"
            >
              #{item.idx + 1} · {fmtEdgeHz(item.freq)} ›
            </button>
          ))}
        </div>
      )}

      {/* Függőleges tengely felirata (J4: mérés mellett a normalizálás vonatkoztatási pontja, egyébként „dB”) */}
      <div
        className="aq-eq-yaxis-label"
        data-testid="eq-yaxis-label"
        data-norm-mode={targetOverlay.mode === "expected" ? targetOverlay.resolvedNorm : "plain"}
      >
        {t(targetOverlay.yAxisLabelKey)}
      </div>

      {/* J4 státuszjelvény: (a) mérés mellett „Várható: mért + EQ”, (b) mérés nélkül tájékoztató felirat */}
      {targetOverlay.mode === "expected" && !(notesBelow && hpShown && !convOn) && (
        <div
          className="aq-eq-target-banner aq-eq-target-banner-expected"
          role="status"
          data-testid="eq-target-expected-badge"
        >
          <span
            className="aq-eq-target-swatch"
            style={{ backgroundColor: isFilter ? "var(--series-1)" : "var(--accent-text)" }}
            aria-hidden="true"
          />
          <span data-testid="eq-target-expected-text">
            {targetOverlay.expectedSource === "filter"
              ? t("eqTarget.expectedConv")
              : convOn
                ? t("eqTarget.expectedConvNoData")
                : t("eqTarget.expectedBadge")}
          </span>
          {targetOverlay.expectedSource === "filter" && irCurveStale && (
            <span className="text-ink-subtle" data-testid="eq-target-expected-refresh">
              · {t(irCurveOutdated ? "eqTarget.expectedConvOld" : "eqTarget.expectedConvRefresh")}
            </span>
          )}
          {targetOverlay.measurementSource === "headphone" && ownHeadphone && (
            <span className="text-ink-subtle truncate max-w-[180px]" title={ownHeadphone.name}>
              · {ownHeadphone.name}
            </span>
          )}
          {targetOverlay.measurementSource === "room" && (
            <span className="text-ink-subtle">· {t("eqTarget.roomMeasTag")}</span>
          )}
        </div>
      )}

      {targetOverlay.mode === "guide" && !isFilter && !(notesBelow && targetOverlay.activeBand?.kind !== "room") && (
        <div
          className="aq-eq-target-banner aq-eq-target-banner-guide"
          role="status"
          data-testid="eq-target-no-meas-banner"
        >
          <span>{t("eqTarget.noMeasNotice")}</span>
          {targetOverlay.activeBand?.kind !== "room" && ownHeadphone && !ownHpCurve && (
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm ms-1.5"
              disabled={ownHpLoading}
              onClick={() => void loadOwnHeadphoneMeasurement()}
              data-testid="btn-eq-target-load-hp-banner"
            >
              <Download size={11} aria-hidden="true" />
              <span>{ownHpLoading ? t("eqTarget.loading") : t("eqTarget.loadHpMeas")}</span>
            </button>
          )}
        </div>
      )}

      {!hasEngineState && (
        <div
          className="pointer-events-none absolute inset-0 flex items-center justify-center bg-surface-0/45"
          role="status"
          data-testid="eq-canvas-state-overlay"
        >
          <span className="px-3 py-1.5 rounded-sm border border-border-strong bg-surface-1/95 text-[12px] font-medium text-ink-muted shadow-[var(--shadow-sm)]">
            {phase === "disconnected" ? t("ui5.stateUnavailable") : t("ui5.stateLoading")}
          </span>
        </div>
      )}
      {isFilter && hasEngineState && filterDimmed && (
        <div
          className="pointer-events-none absolute top-2.5 right-14 px-2.5 py-1 rounded-sm border border-border-strong bg-surface-1/90 font-mono text-[11px] font-medium text-ink-muted"
          role="status"
          data-testid="conv-curve-dim-badge"
        >
          {t(convOn ? "cv.stage.dimOriginal" : "cv.stage.dimOff")}
        </div>
      )}
      {!isFilter && hasEngineState && !eqOn && (
        <div
          className="pointer-events-none absolute top-2.5 right-14 px-2.5 py-1 rounded-sm border border-border-strong bg-surface-1/90 font-mono text-[11px] font-medium text-ink-muted"
          role="status"
          data-testid="eq-bypass-badge"
        >
          {t("ui5.eqBypassed")}
        </div>
      )}
    </div>
  );
}
