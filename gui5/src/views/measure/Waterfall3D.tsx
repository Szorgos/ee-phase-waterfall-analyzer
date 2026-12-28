import { useCallback, useEffect, useMemo, useRef, useState, type KeyboardEvent, type MouseEvent, type PointerEvent, type ReactNode } from "react";
import { bandsInRange } from "@/components/chart/bandStrip";
import { ChartImageDialog, type ChartImageSource } from "@/components/chart/ChartImageDialog";
import { formatMs, formatValue } from "@/components/chart/chartModel";
import { resolveNotation, useChartPrefs } from "@/components/chart/chartPrefs";
import { ChartRangeButton, useChartView } from "@/components/chart/ChartRangeButton";
import { ReasonButton } from "@/components/ReasonButton";
import type { Range } from "@/components/chart/chartRange";
import { CursorSettings } from "@/components/chart/CursorSettings";
import { chartInnerBox, readColors, type ChartColors, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import { formatNote } from "@/dsp/musicNote";
import { hzText, nearestIndex, noiseHzText } from "@/dsp/noiseRing";
import { triggerTextDownload } from "@/dsp/presets";
import { loadLocalThree, type ThreeRuntime } from "@/dsp/threeLoader";
import {
  buildModel,
  CAMERA_HOME,
  CAMERA_PRESETS,
  clampCamera,
  csdOk,
  fitHeight,
  framePoints,
  freqU,
  heightAt,
  layoutLabels,
  panUnit,
  pick,
  placeCamera,
  presetOf,
  ridgesOf,
  sameCamera,
  timeU,
  viewportOf,
  zoomAt,
  type Placed,
  type WaterfallCamera,
  type WaterfallPreset,
  type WaterfallRidge,
} from "@/dsp/waterfall3d";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import type { AnalysisCsdResult, AnalysisResonancesResult } from "@/ws/protocol";
import { HeatScaleButtons } from "@/views/measure/HeatScaleButtons";
import { CSD_COLORS, useMeasureStore } from "@/views/measure/measureStore";
import { isViewAvailable } from "@/views/measure/measureViews";
import { PlotStateBox } from "@/views/measure/PlotStateBox";
import { requestState, useOuterState } from "@/views/measure/requestState";
import { useAutoAnalysis } from "@/views/measure/useAutoAnalysis";
import { useMeasureModel, useT, type T } from "@/views/measure/useMeasureModel";
import { cssToHex, labelFont, lookOf, paintLabels, paintStill } from "@/views/measure/waterfallPaint";
import { WATERFALL_CHART_ID, waterfallAxes, waterfallWindow } from "@/views/measure/waterfallRange";
import { WATERFALL_STYLES, WaterfallScene, type WaterfallLook } from "@/views/measure/waterfallScene";
import { waterfallCells, waterfallExportText, WaterfallTable } from "@/views/measure/WaterfallTable";

const TEST_ID = WATERFALL_CHART_ID;
/** Ennél kisebb mozgás (képpont) kattintás: rögzíti a kurzort; nagyobb: forgatás. */
const CLICK_PX = 4;
/** Fok / képpont. */
const TURN = { az: 0.35, el: 0.3 } as const;
/** Egy görgőfok (100 egység) kb. 6%: három görgetés sem ugrik ki a képből. */
const WHEEL_RATE = 0.0006;
const KEY_TURN = 5;
const KEY_ZOOM = 1.12;
const MOVE_MS = 260;
const PRESETS: readonly WaterfallPreset[] = ["front", "side", "top"];

/** A kurzor a motor saját celláján áll: a kiírt szám mért érték, nem a kirajzolt felületé. */
interface Cell {
  /** A frekvencia és az időszelet sorszáma a válaszban. */
  fi: number;
  ti: number;
}

/**
 * Vízesés (a motor sűrű `csd` válasza): forgatható 3D kép, három rajzmóddal. Hátul a hang megérkezése, elöl a későbbi állapot; ami
 * a küszöb alatt van, nem rajzolódik ki. Húzás forgat, görgő közelít, Shift + húzás eltol; a nézőpont és a rajzmód megmarad.
 * WebGL nélkül és a vízesés „2D” minőségi fokozatán ugyanez a kép áll, szemből nézve. A számok táblázatban és szövegfájlban is
 * elérhetők, a kép menthető.
 *
 * Önálló összetevő: a kijelölt pontot a Mérés nézet tárolójából veszi, az adatát maga kéri, ezért bármelyik oldalra betehető.
 * `xRange`: a fölötte álló grafikon frekvenciatartománya (ekkor a frekvencia itt nem állítható). `wheelZoom` „ctrl”: görgethető
 * oldalon csak Ctrl + görgő közelít.
 */
export function Waterfall3D({ xRange, wheelZoom = "plain" }: { xRange?: Range; wheelZoom?: ChartWheelZoom }) {
  const t = useT();
  const lang = useAppStore((s) => s.lang);
  const m = useMeasureStore();
  const model = useMeasureModel("csd", xRange);
  useAutoAnalysis(model);
  const outer = useOuterState(model, t);
  const csd = requestState(model, "csd", outer, t);
  const list = requestState(model, "resonances", outer, t);

  const axes = waterfallAxes(xRange);
  const { x, y, t: time } = waterfallWindow(useChartView(WATERFALL_CHART_ID, axes));
  const win = useMemo(() => ({ x: [x[0], x[1]] as Range, y: [y[0], y[1]] as Range, t: [time[0], time[1]] as Range }), [x[0], x[1], y[0], y[1], time[0], time[1]]);

  // Új tartománynál az új adat megérkezéséig az előző látszik, már az új tengelyen
  const owner = `${model.requests[0]?.pointId}:${model.channel}`;
  const last = useRef<{ owner: string; result: AnalysisCsdResult } | null>(null);
  const now = csd.entry?.result?.kind === "csd" && csdOk(csd.entry.result) ? csd.entry.result : null;
  if (now) last.current = { owner, result: now };
  const result = now ?? (last.current?.owner === owner ? last.current.result : null);
  const res = list.entry?.result?.kind === "resonances" ? list.entry.result : null;
  const stateBox = csd.state.kind === "empty" || csd.state.kind === "error" || csd.state.kind === "blocked";

  const tableOn = useChartPrefs((s) => s.table[TEST_ID] ?? false);
  const setTable = useChartPrefs((s) => s.setTable);
  const cells = useMemo(() => (result ? waterfallCells(result, win.x, win.t) : null), [result, win]);
  const exportName = `aqulify_room_csd_${model.channel}`;
  const pointName = model.requests[0] ? model.pointName(model.requests[0].pointId) : "";
  const tools = result && cells && (
    <>
      <button type="button" className="aq-btn aq-btn-ghost" aria-pressed={tableOn} onClick={() => setTable(TEST_ID, !tableOn)} data-testid={`${TEST_ID}-table-toggle`}>
        {t("chart.table")}
      </button>
      <button
        type="button"
        className="aq-btn aq-btn-ghost"
        onClick={() => triggerTextDownload(`${exportName}.txt`, waterfallExportText(result, cells, pointName, win.x, lang, t))}
        data-testid={`${TEST_ID}-export`}
      >
        {t("chart.export")}
      </button>
    </>
  );

  if (!isViewAvailable("csd", model.caps)) return null;
  return (
    <section className="aq-card flex flex-col gap-2 flex-1 max-md:flex-none" data-testid="waterfall-view">
      <div className="flex flex-wrap items-center gap-x-4 gap-y-2 shrink-0">
        <div className="aq-seg" role="group" aria-label={t("wf3d.style")}>
          {WATERFALL_STYLES.map((s) => (
            <button key={s} type="button" aria-pressed={m.csdStyle === s} onClick={() => m.setPref("csdStyle", s)} data-testid={`csd-style-${s}`}>
              {t(`wf3d.style.${s}`)}
            </button>
          ))}
        </div>
        <div className="ms-auto flex flex-wrap items-center gap-1.5">
          <span className="text-[11px] text-ink-muted">{t("csd.color")}</span>
          <div className="aq-seg" role="group" aria-label={t("csd.color")}>
            {CSD_COLORS.map((c) => (
              <button key={c} type="button" aria-pressed={m.csdColor === c} onClick={() => m.setPref("csdColor", c)} data-testid={`csd-color-${c}`}>
                {t(`csd.color.${c}`)}
              </button>
            ))}
          </div>
          <HeatScaleButtons t={t} />
          <ChartRangeButton chartId={WATERFALL_CHART_ID} axes={axes} xTitle={t("chart.axis.freq")} yTitle={t("chart.axis.level")} className="aq-btn" t={t} />
        </div>
      </div>
      {result && cells && !stateBox ? (
        tableOn ? (
          <>
            <WaterfallTable result={result} cells={cells} label={t("meas.view.csd")} lang={lang} t={t} testId={TEST_ID} />
            <div className="flex flex-wrap items-center justify-end gap-1.5 shrink-0">{tools}</div>
          </>
        ) : (
          <WaterfallPlot
            result={result}
            resonances={res}
            win={win}
            loading={csd.state.kind === "loading"}
            wheelZoom={wheelZoom}
            exportName={exportName}
            tools={tools}
            lang={lang}
            t={t}
          />
        )
      ) : (
        <PlotStateBox state={csd.state.kind === "error" ? { ...csd.state, testId: "room-an-error" } : csd.state} testId={TEST_ID} className="flex-1 min-h-[320px] max-md:flex-none max-md:h-[320px]" t={t} />
      )}
    </section>
  );
}

/** A gerincek felirata: „38 Hz · 0,9 s”, bizonytalan zengésnél „38 Hz?”, állandó zajnál „50 Hz · zaj”. */
function ridgeTexts(ridges: readonly WaterfallRidge[], res: AnalysisResonancesResult | null, lang: string, t: T): Array<WaterfallRidge & { text: string }> {
  return ridges.map((r) => {
    if (r.noise) {
      const n = res?.noises.find((q) => q.hz === r.hz);
      return { ...r, text: `${n ? noiseHzText(n, lang) : hzText(r.hz, lang)} · ${t("wf3d.noise")}` };
    }
    const hz = hzText(r.hz, lang);
    return { ...r, text: r.t60 === null ? `${hz}?` : `${hz} · ${formatValue(r.t60, { unit: "s", decimals: 1 }, lang)}` };
  });
}

function WaterfallPlot({
  result,
  resonances,
  win,
  loading,
  wheelZoom,
  exportName,
  tools,
  lang,
  t,
}: {
  result: AnalysisCsdResult;
  resonances: AnalysisResonancesResult | null;
  win: { x: Range; y: Range; t: Range };
  loading: boolean;
  wheelZoom: ChartWheelZoom;
  exportName: string;
  /** A Táblázat és az Export gombja (a táblázatos nézettel közös). */
  tools: ReactNode;
  lang: string;
  t: T;
}) {
  const style = useMeasureStore((s) => s.csdStyle);
  const colorBy = useMeasureStore((s) => s.csdColor);
  const scale = useMeasureStore((s) => s.heatScale);
  const setPref = useMeasureStore((s) => s.setPref);
  const level = useDspStore((s) => s.wfLevel);
  // „Kurzor és sávok”: a hangnév a kurzor sorában, a sávok neve a hátsó fal fölött (a többi grafikonnal közös beállítás)
  const cursorPrefs = useChartPrefs((s) => s.cursor);
  const phone = useMediaQuery(PHONE_QUERY);
  const notation = resolveNotation(cursorPrefs.notation, lang);
  const bandsOn = cursorPrefs.bandsOn ?? !phone;
  const [settingsOpen, setSettingsOpen] = useState(false);
  const bands = useMemo(
    () => (bandsOn ? bandsInRange(win.x[0], win.x[1]).map((b) => ({ lo: b.lo, hi: b.hi, text: t(`chart.band.${b.id}`) })) : []),
    [bandsOn, win.x, t]
  );

  const wrapRef = useRef<HTMLDivElement | null>(null);
  const glRef = useRef<HTMLCanvasElement | null>(null);
  const flatRef = useRef<HTMLCanvasElement | null>(null);
  const sceneRef = useRef<WaterfallScene | null>(null);
  const camRef = useRef<WaterfallCamera>(clampCamera(useMeasureStore.getState().csdCamera));
  const placedRef = useRef<{ placed: Placed; boxH: number } | null>(null);
  const lookRef = useRef<WaterfallLook | null>(null);

  // --- 3D vagy álló kép
  const [three, setThree] = useState<ThreeRuntime | null | "loading">(() => window.THREE ?? "loading");
  const [glBroken, setGlBroken] = useState(false);
  const low = level === 1;
  useEffect(() => {
    if (low || three !== "loading") return;
    let alive = true;
    void loadLocalThree().then((T) => alive && setThree(T));
    return () => {
      alive = false;
    };
  }, [low, three]);
  const want3d = !low && !glBroken && three !== null && three !== "loading";

  // --- adat
  const model = useMemo(() => buildModel(result, win), [result, win]);
  const ridges = useMemo(() => ridgesOf(resonances, win.x), [resonances, win.x]);
  const labels = useMemo(() => ridgeTexts(ridges, resonances, lang, t), [ridges, resonances, lang, t]);
  const flat = model.ns < 2;

  const [cell, setCell] = useState<Cell | null>(null);
  const [locked, setLocked] = useState(false);
  useEffect(() => {
    setCell(null);
    setLocked(false);
  }, [result]);
  const seen = useMemo(() => {
    const f = result.f.map((v, i) => [v, i] as const).filter(([v]) => v >= win.x[0] * 0.999 && v <= win.x[1] * 1.001);
    return { f: [f[0]?.[1] ?? 0, f[f.length - 1]?.[1] ?? 0] as const, t: [model.source[0] ?? 0, model.source[model.source.length - 1] ?? 0] as const };
  }, [result, win.x, model]);
  const start: Cell = {
    fi: clampTo(nearestIndex(result.f, ridges[0]?.hz ?? 50, true), seen.f),
    ti: clampTo(nearestIndex(result.t_ms, (win.t[0] + win.t[1]) / 2), seen.t),
  };
  const shown = cell ?? start;
  const cellText = useMemo(() => {
    const v = result.db[shown.ti]?.[shown.fi];
    return `${hzText(result.f[shown.fi]!, lang)} · ${formatMs(result.t_ms[shown.ti]!, lang)} · ${typeof v === "number" ? formatValue(v, { unit: "dB", decimals: 1 }, lang) : "–"}`;
  }, [result, shown.fi, shown.ti, lang]);
  const cursor = useMemo(() => {
    if (!cell || flat) return null;
    const u = clampTo(freqU(model, result.f[cell.fi]!), [0, 1]);
    const v = clampTo(timeU(model, result.t_ms[cell.ti]!), [0, 1]);
    return { u, v, h: heightAt(model, u, v), text: cellText };
  }, [cell, flat, model, result, cellText]);

  // --- rajz: csak ha változott valami; egy képkockán belül egyszer
  const live = useRef({ model, labels, ridges, bands, cursor, want3d, level });
  live.current = { model, labels, ridges, bands, cursor, want3d, level };
  const family = useRef("Inter, system-ui, sans-serif");
  const [view, setView] = useState(() => ({ home: sameCamera(camRef.current, CAMERA_HOME), preset: presetOf(camRef.current) }));

  const draw = useCallback(() => {
    const wrap = wrapRef.current;
    const flatCanvas = flatRef.current;
    const look = lookRef.current;
    if (!wrap || !flatCanvas || !look) return;
    const box = chartInnerBox(wrap);
    const w = Math.floor(box.width);
    const h = Math.floor(box.height);
    if (w < 160 || h < 120) return; // rejtett vagy összecsukott
    const { model: md, labels: lb, ridges: rd, bands: bn, cursor: cu, want3d: gl, level: lv } = live.current;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const ratio = lv === 2 ? 1 : lv === 4 ? Math.min(3, dpr * 1.5) : dpr;
    if (flatCanvas.width !== Math.round(w * dpr)) flatCanvas.width = Math.round(w * dpr);
    if (flatCanvas.height !== Math.round(h * dpr)) flatCanvas.height = Math.round(h * dpr);
    const ctx = flatCanvas.getContext("2d");
    if (md.ns < 2) {
      ctx?.setTransform(1, 0, 0, 1, 0, 0);
      ctx?.clearRect(0, 0, flatCanvas.width, flatCanvas.height);
      return;
    }
    const cam = gl ? camRef.current : CAMERA_HOME;
    const boxH = fitHeight(w, h, md);
    const placed = placeCamera(cam, framePoints(md, boxH), viewportOf(w, h, cam.az));
    placedRef.current = { placed, boxH };
    if (gl) sceneRef.current?.render(placed, boxH, ratio);
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    if (!gl) paintStill(ctx, { model: md, placed, boxH, look, ridges: rd, cursor: cu });
    paintLabels(ctx, layoutLabels({ model: md, placed, boxH, ridges: lb, bands: bn, cursor: cu, measure: measureOn(ctx, family.current) }), look, family.current, cu !== null);
  }, []);
  const frame = useRef(0);
  const redraw = useCallback(() => {
    if (frame.current) return;
    frame.current = requestAnimationFrame(() => {
      frame.current = 0;
      draw();
    });
  }, [draw]);
  useEffect(() => () => cancelAnimationFrame(frame.current), []);

  // --- a 3D rajzoló élete: a nézet elhagyásakor a videomemória és a WebGL-kapcsolat felszabadul
  useEffect(() => {
    const canvas = glRef.current;
    if (!want3d || !canvas) return;
    let scene: WaterfallScene;
    try {
      scene = new WaterfallScene(three as ThreeRuntime, canvas);
    } catch {
      setGlBroken(true);
      return;
    }
    sceneRef.current = scene;
    const lost = (e: Event) => {
      e.preventDefault();
      setGlBroken(true); // a videokártya elejtette: az álló kép marad
    };
    canvas.addEventListener("webglcontextlost", lost);
    return () => {
      canvas.removeEventListener("webglcontextlost", lost);
      sceneRef.current = null;
      scene.dispose();
    };
  }, [want3d, three]);

  const readLook = useCallback(
    (colors: ChartColors, onCard: boolean): WaterfallLook => {
      const card = onCard ? wrapRef.current?.closest(".aq-card") : null;
      const css = card ? getComputedStyle(card).backgroundColor : "";
      const base = cssToHex(colors.bg, colors.bg);
      // Átlátszó (tesztben üres) kártyaszínnél a grafikonok háttere
      return lookOf(colors, css && css !== "transparent" && !/^rgba\(0, 0, 0, 0\)$/.test(css) ? cssToHex(css, base) : base, style, colorBy, scale);
    },
    [style, colorBy, scale]
  );

  useEffect(() => {
    sceneRef.current?.setModel(model, ridges);
    if (lookRef.current) sceneRef.current?.setLook(lookRef.current);
    redraw();
  }, [model, ridges, want3d, redraw]);
  useEffect(() => {
    // A gyökérelem stílusa másért is változhat: csak akkor színezünk újra, ha a rajz színei tényleg mások
    const apply = (force: boolean) => {
      if (wrapRef.current) family.current = getComputedStyle(wrapRef.current).fontFamily || family.current;
      const next = readLook(readColors(), true);
      const prev = lookRef.current;
      const same = prev && (["style", "colorBy", "bg", "ink", "grid", "accent", "edgeDark"] as const).every((k) => prev[k] === next[k]) && prev.lut[40] === next.lut[40] && prev.timeLut[0] === next.timeLut[0];
      if (same && !force) return;
      lookRef.current = next;
      sceneRef.current?.setLook(next);
      redraw();
    };
    apply(true);
    const mo = new MutationObserver(() => apply(false));
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ["data-theme", "class", "style"] });
    return () => mo.disconnect();
  }, [readLook, want3d, redraw]);
  useEffect(() => {
    sceneRef.current?.setCursor(cursor);
    redraw();
  }, [cursor, model, want3d, redraw]);
  useEffect(redraw, [labels, bands, level, redraw]);
  useEffect(() => {
    if (!wrapRef.current) return;
    const ro = new ResizeObserver(redraw);
    ro.observe(wrapRef.current);
    void document.fonts?.ready.then(redraw); // a betűkészlet megérkezése a feliratok szélességét is változtatja
    return () => ro.disconnect();
  }, [redraw]);

  // --- kamera
  const anim = useRef(0);
  const saveTimer = useRef(0);
  const setCamera = useCallback(
    (next: WaterfallCamera) => {
      camRef.current = clampCamera(next);
      const home = sameCamera(camRef.current, CAMERA_HOME);
      const preset = presetOf(camRef.current);
      setView((v) => (v.home === home && v.preset === preset ? v : { home, preset }));
      redraw();
      window.clearTimeout(saveTimer.current);
      saveTimer.current = window.setTimeout(() => setPref("csdCamera", camRef.current), 300);
    },
    [redraw, setPref]
  );
  const stop = () => cancelAnimationFrame(anim.current);
  const flyTo = (to: Partial<WaterfallCamera>, ms = MOVE_MS) => {
    stop();
    const from = camRef.current;
    const goal = clampCamera({ ...from, ...to });
    if (window.matchMedia?.("(prefers-reduced-motion: reduce)").matches) return setCamera(goal);
    const t0 = performance.now();
    const step = () => {
      const u = Math.min(1, (performance.now() - t0) / ms);
      const s = u * u * (3 - 2 * u);
      const mix = (k: keyof WaterfallCamera) => from[k] + (goal[k] - from[k]) * s;
      setCamera(u < 1 ? { az: mix("az"), el: mix("el"), zoom: mix("zoom"), px: mix("px"), py: mix("py") } : goal);
      if (u < 1) anim.current = requestAnimationFrame(step);
    };
    anim.current = requestAnimationFrame(step);
  };
  // Kilépéskor a függő mentés is érvényes marad
  useEffect(
    () => () => {
      cancelAnimationFrame(anim.current);
      window.clearTimeout(saveTimer.current);
      if (!sameCamera(clampCamera(useMeasureStore.getState().csdCamera), camRef.current)) setPref("csdCamera", camRef.current);
    },
    [setPref]
  );
  const zoomBy = (factor: number, cx?: number, cy?: number) => {
    const p = placedRef.current?.placed;
    if (!p) return;
    setCamera(zoomAt(camRef.current, p, factor, cx === undefined ? 0 : cx - p.vp.w / 2, cy === undefined ? 0 : cy - p.vp.h / 2));
  };

  // --- mutató: egy ujj vagy egér forgat, Shift vagy másik gomb eltol, két ujj közelít
  const pointers = useRef(new Map<number, { x: number; y: number }>());
  const drag = useRef<{ x: number; y: number; moved: number; pan: boolean; dist: number } | null>(null);
  const [dragging, setDragging] = useState(false);
  const local = (e: { clientX: number; clientY: number }): [number, number] => {
    const box = wrapRef.current ? chartInnerBox(wrapRef.current) : { left: 0, top: 0 };
    return [e.clientX - box.left, e.clientY - box.top];
  };
  const cellAt = (e: { clientX: number; clientY: number }): Cell | null => {
    const p = placedRef.current;
    if (!p) return null;
    const hit = pick(model, p.placed, p.boxH, ...local(e));
    if (!hit) return null;
    const hz = win.x[0] * (win.x[1] / win.x[0]) ** hit.u;
    return { fi: clampTo(nearestIndex(result.f, hz, true), seen.f), ti: clampTo(nearestIndex(result.t_ms, win.t[0] + hit.v * (win.t[1] - win.t[0])), seen.t) };
  };
  const spread = () => {
    const [a, b] = [...pointers.current.values()];
    return a && b ? Math.hypot(a.x - b.x, a.y - b.y) : 0;
  };
  const onPointerDown = (e: PointerEvent<HTMLDivElement>) => {
    stop();
    pointers.current.set(e.pointerId, { x: e.clientX, y: e.clientY });
    try {
      wrapRef.current?.setPointerCapture(e.pointerId);
    } catch {
      // A mutató közben elengedett: a húzás a képen belül akkor is működik
    }
    drag.current = { x: e.clientX, y: e.clientY, moved: pointers.current.size > 1 ? CLICK_PX * 10 : 0, pan: e.shiftKey || (e.pointerType === "mouse" && e.button !== 0), dist: spread() };
  };
  const onPointerMove = (e: PointerEvent<HTMLDivElement>) => {
    const d = drag.current;
    if (!d) {
      if (e.pointerType === "mouse" && !locked) setCell((prev) => sameCell(prev, cellAt(e)));
      return;
    }
    if (!pointers.current.has(e.pointerId)) return;
    pointers.current.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (pointers.current.size > 1) {
      const now = spread();
      const [a, b] = [...pointers.current.values()] as [{ x: number; y: number }, { x: number; y: number }];
      if (want3d && d.dist > 10 && now > 10) zoomBy(now / d.dist, ...local({ clientX: (a.x + b.x) / 2, clientY: (a.y + b.y) / 2 }));
      d.dist = now;
      return;
    }
    const dx = e.clientX - d.x;
    const dy = e.clientY - d.y;
    d.moved += Math.hypot(dx, dy);
    d.x = e.clientX;
    d.y = e.clientY;
    if (!want3d || d.moved <= CLICK_PX) return;
    if (!dragging) setDragging(true);
    if (!locked && cell) setCell(null);
    const c = camRef.current;
    const p = placedRef.current?.placed;
    if (d.pan) {
      const unit = p ? panUnit(p) : 0;
      setCamera({ ...c, px: c.px - dx * unit, py: c.py + dy * unit });
    } else setCamera({ ...c, az: c.az - dx * TURN.az, el: c.el + dy * TURN.el });
  };
  const onPointerEnd = (e: PointerEvent<HTMLDivElement>) => {
    pointers.current.delete(e.pointerId);
    const d = drag.current;
    if (pointers.current.size > 0) {
      const [rest] = pointers.current.values();
      if (d && rest) Object.assign(d, { x: rest.x, y: rest.y, dist: 0 });
      return;
    }
    drag.current = null;
    setDragging(false);
    if (!d || d.moved > CLICK_PX || e.type !== "pointerup") return;
    const hit = cellAt(e);
    setCell(hit);
    setLocked(hit !== null && !locked);
  };

  // A görgő kezelője nem passzív, hogy a lap ne görögjön a kép alatt
  const wheel = useRef<(e: WheelEvent) => void>(() => {});
  wheel.current = (e) => {
    if (!want3d || (wheelZoom === "ctrl" && !e.ctrlKey)) return;
    e.preventDefault();
    stop();
    const unit = e.deltaMode === 1 ? 33 : e.deltaMode === 2 ? 100 : 1;
    const dy = Math.max(-240, Math.min(240, e.deltaY * unit));
    // A csippentés a tapipadon Ctrl + apró görgetésként érkezik: ott a lépés nagyobb
    zoomBy(Math.exp(-dy * (e.ctrlKey && Math.abs(dy) < 40 ? WHEEL_RATE * 10 : WHEEL_RATE)), ...local(e));
  };
  useEffect(() => {
    const el = wrapRef.current;
    if (!el) return;
    const on = (e: WheelEvent) => wheel.current(e);
    el.addEventListener("wheel", on, { passive: false });
    return () => el.removeEventListener("wheel", on);
  }, []);

  const goHome = () => flyTo(CAMERA_HOME);
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (e.ctrlKey || e.metaKey || e.altKey) return;
    const done = () => {
      e.preventDefault();
      e.stopPropagation();
    };
    if (e.key === "Escape") {
      if (!cell) return;
      setCell(null);
      setLocked(false);
      return done();
    }
    const dir = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key];
    if (dir && (e.shiftKey || !want3d)) {
      setCell({ fi: clampTo(shown.fi + dir[0]!, seen.f), ti: clampTo(shown.ti + dir[1]!, seen.t) });
      setLocked(true);
      return done();
    }
    if (!want3d) return;
    stop();
    const c = camRef.current;
    if (dir) setCamera({ ...c, az: c.az - dir[0]! * KEY_TURN, el: c.el - dir[1]! * KEY_TURN });
    else if (e.key === "+" || e.key === "=") zoomBy(KEY_ZOOM);
    else if (e.key === "-" || e.key === "−") zoomBy(1 / KEY_ZOOM);
    else if (e.key === "Home") goHome();
    else return;
    done();
  };

  // --- képmentés: a beállított nézőpontból, a választott témával és méretben
  const [imageOpen, setImageOpen] = useState(false);
  const imageSource = (): ChartImageSource => ({
    painter: (ctx, w, h, colors) => {
      const look = readLook(colors, false);
      const cam = want3d ? camRef.current : CAMERA_HOME;
      const boxH = fitHeight(w, h, model);
      const placed = placeCamera(cam, framePoints(model, boxH), viewportOf(w, h, cam.az));
      const cu = locked ? cursor : null;
      const scene = sceneRef.current;
      ctx.save();
      if (want3d && scene) {
        if (!cu) scene.setCursor(null);
        scene.drawTo(ctx, placed, boxH, look, Math.max(1, ctx.getTransform().a));
        scene.setCursor(cursor);
        redraw();
      } else paintStill(ctx, { model, placed, boxH, look, ridges, cursor: cu });
      paintLabels(ctx, layoutLabels({ model, placed, boxH, ridges: labels, bands, cursor: cu, measure: measureOn(ctx, family.current) }), look, family.current, cu !== null);
      ctx.restore();
      return { plot: { l: 0, t: 0, w, h }, xOf: (v) => v, invX: (v) => v, point: () => null };
    },
    series: [],
    domain: win.x,
    axisKind: "logFreq",
    yRange: win.y,
    bandLabel: null,
    title: `${t("meas.view.csd")} · ${hzText(win.x[0], lang)} – ${hzText(win.x[1], lang)}`,
    legend: null,
    cursor: null,
    exportNote: locked ? statusText : null,
  });

  // A kurzor sora: a hangnévvel, ha be van kapcsolva (a képen álló felirat rövid marad)
  const noteName = cursorPrefs.noteOn ? formatNote(result.f[shown.fi]!, cursorPrefs.tuningHz, notation) : "";
  const statusText = noteName ? cellText.replace(" · ", ` · ${noteName} · `) : cellText;
  // Képernyőolvasó: legfeljebb 4 frissítés másodpercenként (R20)
  const [spoken, setSpoken] = useState("");
  useEffect(() => {
    if (!cell) return;
    const id = window.setTimeout(() => setSpoken(statusText), 250);
    return () => window.clearTimeout(id);
  }, [cell, statusText]);

  const waiting = !low && three === "loading";
  const note = want3d || waiting ? null : t(low ? "wf3d.stillLow" : "wf3d.still");
  return (
    <>
      <div
        ref={wrapRef}
        className={`relative w-full flex-1 min-h-[320px] max-md:flex-none max-md:h-[320px] rounded-md overflow-hidden select-none ${want3d ? `touch-none ${dragging ? "cursor-grabbing" : "cursor-grab"}` : "cursor-crosshair"}`}
        tabIndex={0}
        role="group"
        aria-label={t("room.an.plot.csd")}
        aria-busy={loading || undefined}
        onPointerDown={onPointerDown}
        onPointerMove={onPointerMove}
        onPointerUp={onPointerEnd}
        onPointerCancel={onPointerEnd}
        onPointerLeave={(e) => {
          if (e.pointerType === "mouse" && !drag.current && !locked) setCell(null);
        }}
        onDoubleClick={(e: MouseEvent) => {
          e.preventDefault();
          if (want3d) goHome();
        }}
        onContextMenu={(e: MouseEvent) => want3d && e.preventDefault()}
        onKeyDown={onKeyDown}
        data-testid={`${TEST_ID}-wrap`}
        data-mode={want3d ? "3d" : "still"}
        data-locked={locked ? "true" : "false"}
        data-cell={cell ? `${cell.ti},${cell.fi}` : undefined}
      >
        {want3d && <canvas ref={glRef} className="absolute inset-0 w-full h-full block" aria-hidden="true" data-testid={`${TEST_ID}-gl`} />}
        <canvas
          ref={flatRef}
          className={`absolute inset-0 w-full h-full block pointer-events-none ${loading ? "opacity-70" : ""}`}
          role="img"
          aria-label={t("room.an.plot.csd")}
          data-testid={TEST_ID}
        />
        {flat && <div className="absolute inset-0 flex items-center justify-center text-[12px] text-ink-muted">{t("chart.noData")}</div>}
      </div>
      <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-[11px] text-ink-muted shrink-0">
        <span className="font-mono tabular-nums text-ink" data-testid={`${TEST_ID}-cursor`}>
          {statusText}
        </span>
        <span data-testid={`${TEST_ID}-hint`}>{note ?? t(locked ? "noise.spec.hintLocked" : "wf3d.hint")}</span>
        <div className="ms-auto flex flex-wrap items-center gap-1.5">
          {want3d && (
            <>
              <div className="aq-seg" role="group" aria-label={t("wf3d.view")}>
                {PRESETS.map((p) => (
                  <button key={p} type="button" aria-pressed={view.preset === p} onClick={() => flyTo(CAMERA_PRESETS[p])} data-testid={`csd-view-${p}`}>
                    {t(`wf3d.view.${p}`)}
                  </button>
                ))}
              </div>
              <ReasonButton className="aq-btn aq-btn-ghost" reason={view.home ? t("why.range") : null} onClick={goHome} data-testid="csd-view-home">
                {t("wf3d.home")}
              </ReasonButton>
            </>
          )}
          {tools}
          <button type="button" className="aq-btn aq-btn-ghost" onClick={() => setImageOpen(true)} data-testid={`${TEST_ID}-image`}>
            {t("chart.image")}
          </button>
          <button type="button" className="aq-btn aq-btn-ghost" aria-expanded={settingsOpen} onClick={() => setSettingsOpen((v) => !v)} data-testid={`${TEST_ID}-cursor-toggle`}>
            {t("chart.cursorSettings")}
          </button>
        </div>
      </div>
      {settingsOpen && (
        <div className="text-[11px] shrink-0">
          <CursorSettings notation={notation} bandsOn={bandsOn} t={t} testId={TEST_ID} />
        </div>
      )}
      <span className="sr-only" role="status" aria-live="polite" data-testid={`${TEST_ID}-live`}>
        {spoken}
      </span>
      {imageOpen && (
        <ChartImageDialog open={imageOpen} onOpenChange={setImageOpen} source={imageSource} fileName={`${exportName}.png`} allowDbDecade={false} lang={lang} t={t} testId={TEST_ID} />
      )}
    </>
  );
}

const clampTo = (v: number, [lo, hi]: readonly [number, number]) => Math.max(lo, Math.min(hi, v));
const sameCell = (a: Cell | null, b: Cell | null) => (a && b && a.fi === b.fi && a.ti === b.ti ? a : b);

/** Szövegszélesség a vásznon, betűkészletenként megjegyezve (a feliratok képkockánként újra elhelyeződnek). */
function measureOn(ctx: CanvasRenderingContext2D, family: string): (text: string, strong: boolean) => number {
  return (text, strong) => {
    const key = `${family}|${strong}|${text}`;
    const known = widths.get(key);
    if (known !== undefined) return known;
    if (widths.size > 400) widths.clear();
    ctx.font = labelFont(family, strong);
    const w = ctx.measureText(text).width;
    widths.set(key, w);
    return w;
  };
}
const widths = new Map<string, number>();
