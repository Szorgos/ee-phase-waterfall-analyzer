/**
 * Szobarajz, „Bármilyen alak · 3D” mód (kísérleti): tetszőleges alaprajz, falanként ferde mennyezettel, anyagokkal és
 * bútorokkal. Balra a szoba térben vagy felülnézetben, jobbra a beállítások, alatta a számított mélyhang-görbe és a
 * becsült lecsengés. Csak a letett helyekkel számol; helyet nem keres és nem javasol.
 */
import { useEffect, useMemo, useRef, useState, type ReactNode } from "react";
import { Pause, Play, DoorOpen, FolderOpen, RotateCw, Save, Trash2 } from "lucide-react";
import { MeasureChart, type ChartState } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { NumberField } from "@/components/NumberField";
import { sliderReset } from "@/components/sliderReset";
import { Card } from "@/components/ui/Card";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import {
  CEILING_MATERIALS,
  estimateDecay,
  FLOOR_MATERIALS,
  FURNITURE,
  FURNITURE_KINDS,
  furnitureBase,
  furnitureSize,
  ROOM_COLOR_KEYS,
  ROOM_COLORS,
  WALL_MATERIALS,
  type FurnitureKind,
  type RoomColor,
  type RoomMaterial,
} from "@/dsp/roomFurnish";
import { BASS_F_MAX, BASS_F_MIN, DEFAULT_T60, ROOM_LIMITS } from "@/dsp/roomModes";
import {
  absorberEffects,
  ABSORBER_LOOK,
  ABSORBERS,
  absorbSpots,
  covers,
  effectOf,
  GAP_CM,
  glowLevels,
  HEAT_RANGES,
  heatOf,
  onBase,
  ownPanelAlpha,
  PANEL_CM,
  POROUS,
  shareOf,
  softHeat,
  treat,
  type HeatRange,
  type OwnPanel,
  type PorousKey,
} from "@/dsp/roomAbsorb";
import { soundPaths } from "@/dsp/roomPaths";
import { RAY_BANDS, type PanelLook, type RayResult, type RayScene, type Treatment } from "@/dsp/roomRays";
import { CELSIUS_RANGE, DEFAULT_CELSIUS, fromCelsius, TEMPERATURE_UNITS, toCelsius, type TemperatureUnit } from "@/dsp/roomTemperature";
import { wallDistances } from "@/dsp/roomDistance";
import type { RoomPlace } from "@/dsp/roomModes";
import { ceilingOf, SHAPE_LIMITS, wallAngle } from "@/dsp/roomShape";
import { useAppStore } from "@/store/appStore";
import { PLACE_LABEL_KEY } from "@/views/measure/RoomPlanDrawing";
import { alignMeasured, type RoomPlanViewProps } from "@/views/measure/RoomPlanView";
import { DEFAULT_ROOM_PLAN } from "@/views/measure/roomPlanStore";
import { MAX_FURNITURE, NEW_DOOR, NEW_WINDOW, newSlope, roomText, shapeKind, traceShapeRoom, useRoomShapeStore } from "@/views/measure/roomShapeStore";
import { ShapePlanEditor } from "@/views/measure/ShapePlanEditor";
import { ShapeRoom3d, type HeatLayer } from "@/views/measure/ShapeRoom3d";
import { useT, type T } from "@/views/measure/useMeasureModel";
import { useRayMap } from "@/views/measure/useRayMap";
import { useShapeCurves } from "@/views/measure/useShapeCurves";

const meters = (v: number) => v.toFixed(2);
/** Az Előtte–Utána csúszka kezdőállása: a felrakott panelekkel. */
const COMPARE_AFTER = 1;
const DEFAULT_OWN: OwnPanel = { material: "rockwool", kg: POROUS.rockwool.start, cm: 10, gapCm: 5 };

/** `def`: az alapérték a dupla kattintáshoz; `null`: nincs ilyen (a falak hossza és szöge a rajz maga). */
function Row({ label, value, def, min, max, onChange, testId, unit = "m" }: { label: string; value: number; def: number | null; min: number; max: number; onChange: (v: number) => void; testId: string; unit?: "m" | "°" | "cm" | "kg/m³" }) {
  const step = unit === "m" ? 0.05 : 1;
  const format = unit === "m" ? meters : (v: number) => String(Math.round(v));
  const t = useT();
  const start = def === null ? null : Math.min(max, Math.max(min, def));
  return (
    <div className="aq-shape-row">
      <span>{label}</span>
      <input type="range" className="aq-range" min={min} max={max} step={step} value={value} onChange={(e) => onChange(Number(e.target.value))} aria-label={label} {...(start !== null && sliderReset(t, `${format(start)}${unit === "°" ? "" : " "}${unit}`, () => onChange(start), undefined, traceShapeRoom))} data-testid={`${testId}-range`} />
      <NumberField value={value} min={min} max={max} step={step} format={format} onChange={onChange} className="aq-num-input w-[76px]" aria-label={`${label} (${unit})`} data-testid={testId} />
      <span className="text-ink-muted">{unit}</span>
    </div>
  );
}

const PLACES: readonly RoomPlace[] = ["left", "right", "listener"];

/** A hangfalak és a hallgató pontos helye: a két legközelebbi faltól és a padlótól mért távolság, beírható mezőkben. */
function Places({ t }: { t: T }) {
  const shape = useRoomShapeStore((s) => s.shape);
  const places = useRoomShapeStore((s) => s.places);
  const placeWalls = useRoomShapeStore((s) => s.placeWalls);
  const selected = useRoomShapeStore((s) => s.selectedPlace);
  const st = useRoomShapeStore.getState();
  return (
    <Card aria-label={t("roomplan.places")}>
      <h2 className="mb-1">{t("roomplan.places")}</h2>
      {PLACES.map((place) => {
        const p = places[place];
        const name = t(PLACE_LABEL_KEY[place]);
        const top = Math.max(p.z, Math.floor((ceilingOf(shape)(p.x, p.y) - 0.02) * 100) / 100);
        const cells = [
          ...wallDistances(shape, p, placeWalls[place]).map((q) => ({
            id: `w${q.wall}`,
            label: t("shape.fromWall", { n: q.wall + 1 }),
            value: q.distance,
            min: q.min,
            max: q.max,
            set: (v: number) => st.setPlaceDistance(place, q.wall, v),
          })),
          { id: "z", label: t("roomplan.fromFloor"), value: p.z, min: 0, max: top, set: (v: number) => st.setPlaceHeight(place, v) },
        ];
        return (
          <div key={place} className="aq-shape-placerow" role="group" aria-label={name} data-on={place === selected || undefined} onFocus={() => st.selectPlace(place)} data-testid={`shape-places-${place}`}>
            <b>{name}</b>
            {cells.map((c) => (
              <label key={c.id}>
                <span>{c.label}</span>
                <NumberField value={Math.round(c.value * 100) / 100} min={Math.round(c.min * 100) / 100} max={Math.round(c.max * 100) / 100} step={0.05} format={meters} onChange={c.set} className="aq-num-input w-full" aria-label={`${name}, ${c.label} (m)`} data-testid={`shape-places-${place}-${c.id}`} />
              </label>
            ))}
          </div>
        );
      })}
      <p className="aq-shape-note">{t("shape.placesNote")}</p>
    </Card>
  );
}

/** A szoba hőmérséklete, a választott mértékegységben. */
function Temperature({ celsius, unit, onChange, t }: { celsius: number; unit: TemperatureUnit; onChange: (celsius: number, unit: TemperatureUnit) => void; t: T }) {
  return (
    <div className="aq-shape-field" data-testid="shape-temperature">
      <span>{t("shape.temperature")}</span>
      <span className="inline-flex items-center gap-2">
        <NumberField value={Math.round(fromCelsius(celsius, unit) * 10) / 10} min={fromCelsius(CELSIUS_RANGE[0], unit)} max={fromCelsius(CELSIUS_RANGE[1], unit)} step={0.5} format={(v) => v.toFixed(1)} onChange={(v) => onChange(toCelsius(v, unit), unit)} className="aq-num-input w-[76px]" aria-label={t("shape.temperature")} data-testid="shape-temperature-value" />
        <SegmentedControl ariaLabel={t("shape.temperatureUnit")} value={unit} onChange={(u) => onChange(celsius, u)} options={TEMPERATURE_UNITS.map((u) => ({ value: u, label: u === "K" ? "K" : `°${u}`, testId: `shape-temperature-${u}` }))} />
      </span>
    </div>
  );
}

function MaterialSelect<M extends RoomMaterial>({ label, value, options, none, onChange, testId, t }: { label: string; value: M | null; options: readonly M[]; none?: string; onChange: (m: M | null) => void; testId: string; t: T }) {
  return (
    <label className="aq-shape-field">
      <span>{label}</span>
      <select className="aq-select" value={value ?? ""} onChange={(e) => onChange(options.find((o) => o === e.target.value) ?? null)} data-testid={testId}>
        {none !== undefined && <option value="">{none}</option>}
        {options.map((m) => (
          <option key={m} value={m}>
            {t(`shape.m.${m}`)}
          </option>
        ))}
      </select>
    </label>
  );
}

function Swatches({ label, value, fallback, onChange, testId, t }: { label: string; value: RoomColor | null; fallback?: string; onChange: (c: RoomColor | null) => void; testId: string; t: T }) {
  return (
    <div className="aq-shape-field" role="group" aria-label={label} data-testid={testId}>
      <span>{label}</span>
      <span className="aq-shape-swatches">
        {fallback !== undefined && <button type="button" aria-pressed={value === null} aria-label={fallback} title={fallback} data-plain onClick={() => onChange(null)} />}
        {ROOM_COLOR_KEYS.map((c) => (
          <button key={c} type="button" aria-pressed={value === c} aria-label={t(`shape.c.${c}`)} title={t(`shape.c.${c}`)} style={{ background: `#${ROOM_COLORS[c].toString(16).padStart(6, "0")}` }} onClick={() => onChange(c)} data-testid={`${testId}-${c}`} />
        ))}
      </span>
    </div>
  );
}

const NO_PANELS: Treatment[] = [];
interface Run {
  base: unknown;
  scene: RayScene;
  result: RayResult;
}

export function ShapeRoomView({ measured, t60, className = "", curveNote, modeSwitch }: RoomPlanViewProps & { modeSwitch: ReactNode }) {
  const t = useT();
  const lang = useAppStore((s) => s.lang);
  const shape = useRoomShapeStore((s) => s.shape);
  const places = useRoomShapeStore((s) => s.places);
  const stage = useRoomShapeStore((s) => s.stage);
  const dragging = useRoomShapeStore((s) => s.dragging);
  const channel = useRoomShapeStore((s) => s.channel);
  const walls = useRoomShapeStore((s) => s.walls);
  const wall = useRoomShapeStore((s) => s.wall);
  const floor = useRoomShapeStore((s) => s.floor);
  const ceiling = useRoomShapeStore((s) => s.ceiling);
  const furniture = useRoomShapeStore((s) => s.furniture);
  const picked = useRoomShapeStore((s) => s.selectedFurniture);
  const colors = useRoomShapeStore((s) => s.colors);
  const known = useRoomShapeStore((s) => s.celsius);
  const unit = useRoomShapeStore((s) => s.unit);
  const [asked, setAsked] = useState({ celsius: 21, unit });
  const file = useRef<HTMLInputElement | null>(null);
  const [fileBad, setFileBad] = useState(false);
  const save = () => {
    const url = URL.createObjectURL(new Blob([roomText(useRoomShapeStore.getState())], { type: "application/json" }));
    const a = document.createElement("a");
    a.href = url;
    a.download = "aqulify-room.json";
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  };
  const st = useRoomShapeStore.getState();
  useEffect(() => () => useRoomShapeStore.getState().setDragging(false), []);

  const n = shape.corners.length;
  const w = Math.min(useRoomShapeStore((s) => s.selectedWall), n - 1);
  const a = shape.corners[w]!;
  const b = shape.corners[(w + 1) % n]!;
  const length = Math.hypot(b.x - a.x, b.y - a.y);
  const slope = shape.slopes.find((s) => s.wall === w);
  const arc = shape.arcs?.find((s) => s.wall === w);
  const angle = Math.round(wallAngle(shape.corners, w));
  const kind = shapeKind(shape.corners, shape.arcs);

  const { curves, issues, busy, by, failed } = useShapeCurves(shape, places, t60 ?? DEFAULT_T60, dragging, known ?? DEFAULT_CELSIUS);
  const m = measured?.[channel];
  const series = useMemo<ChartSeries[]>(() => {
    if (!curves) return [];
    const x = Array.from(curves.freqs);
    const y = Array.from(curves[channel]);
    const out: ChartSeries[] = [{ id: "calc", label: t("roomplan.calculated"), colorIndex: 0, kind: "modelled", x, y }];
    const over = m ? alignMeasured(m, x, y) : null;
    if (over) out.push({ ...over, label: t("roomplan.measuredAligned", { name: over.label }) });
    return out;
  }, [curves, channel, m, t]);
  const xAxis = useMemo(() => ({ kind: "logFreq" as const, title: t("chart.axis.freq"), domain: [BASS_F_MIN, BASS_F_MAX] as [number, number] }), [t]);
  const top = series.some((s) => s.y.some((v) => v !== null && v > 30)) ? 40 : 30;
  const yAxis = useMemo<YAxisSpec>(() => ({ title: t("roomplan.axisLevel"), unit: "dB", range: [-30, top], decimals: 1, signed: true }), [t, top]);

  let state: ChartState = { kind: busy ? "loading" : "ready" };
  const near = issues.find((i) => i.code === "tooClose");
  if (near?.code === "tooClose") {
    state = { kind: "blocked", text: t("roomplan.tooClose", { speaker: t(PLACE_LABEL_KEY[near.place]), m: near.min.toLocaleString(lang) }) };
  } else if (issues.length > 0 || failed) state = { kind: "blocked", text: t("roomplan.notComputable") };

  const decay = useMemo(() => estimateDecay(shape, { walls: walls.map((x) => x ?? undefined), wall, floor, ceiling }, furniture), [shape, walls, wall, floor, ceiling, furniture]);
  // A hangsugarak előtt a hőmérsékletet meg kell adni
  const heatOn = stage === "heat" && issues.length === 0 && known !== null;
  const base = useMemo(() => ({ shape, ...places, surfaces: { walls: walls.map((x) => x ?? undefined), wall, floor, ceiling }, furniture, celsius: known ?? DEFAULT_CELSIUS }), [shape, places, walls, wall, floor, ceiling, furniture, known]);
  // A próbaképpen feltett panelek; ha a szoba változik, lekerülnek
  const [tried, setTried] = useState<{ base: unknown; list: Treatment[] }>({ base: null, list: [] });
  const treatments = tried.base === base ? tried.list : NO_PANELS;
  const layout = useMemo(() => ({ ...base, treatments }), [base, treatments]);
  const [own, setOwn] = useState<OwnPanel>(DEFAULT_OWN);
  const ownAlpha = useMemo(() => ownPanelAlpha(own), [own]);
  const rays = useRayMap(layout, heatOn, dragging);
  // A panelek nélküli és a panelekkel számolt eredmény, az összevetéshez
  const before = useRef<Run | null>(null);
  const after = useRef<Run | null>(null);
  if (rays.result && rays.scene && rays.layout === layout) (treatments.length === 0 ? before : after).current = { base, scene: rays.scene, result: rays.result };
  const [plainRun, triedRun] = [before.current, treatments.length > 0 && after.current?.base === base ? after.current : null];
  const without = plainRun?.base === base ? plainRun.result : null;
  // A lecsengés a hangsugarakból, ha már van eredmény; különben a tábla szerinti becslés
  const fromRays = heatOn && without !== null;
  const digits = fromRays ? 2 : 1;
  const sec = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: digits, maximumFractionDigits: digits });
  const bandsHz: readonly number[] = fromRays ? RAY_BANDS : decay.bands;
  const bars: { kind: "empty" | "full"; label: string; values: readonly (number | null)[] }[] = fromRays
    ? [
        { kind: "empty", label: "shape.decayNow", values: without.decay },
        ...(treatments.length > 0 && rays.result && rays.layout === layout ? [{ kind: "full" as const, label: "shape.decayTried", values: rays.result.decay }] : []),
      ]
    : [
        { kind: "empty", label: "shape.empty", values: decay.empty },
        { kind: "full", label: "shape.furnished", values: decay.furnished },
      ];
  const most = Math.max(0.5, ...bars.flatMap((b) => b.values.map((v) => v ?? 0)));
  const [heatRange, setHeatRange] = useState<HeatRange>("mid");
  const [spotIndex, setSpotIndex] = useState(0);
  // A helyek és a színskála a panelek nélküli szobáé: így látszik, mennyit gyengült ugyanaz a folt
  const layer = useMemo(() => {
    if (!heatOn || !plainRun) return null;
    const { scene } = plainRun;
    const plain = heatOf(scene, plainRun.result.run, heatRange);
    const soft = softHeat(scene, plain);
    const top = Math.max(1e-12, ...soft);
    const total = plain.reduce((s, v) => s + v, 0);
    const heat = triedRun ? onBase(scene, triedRun.scene, heatOf(triedRun.scene, triedRun.result.run, heatRange)) : plain;
    const spots = absorbSpots(scene, plain);
    return { scene, spots, shares: spots.map((s) => shareOf(scene, s, heat, total)), now: glowLevels(triedRun ? softHeat(scene, heat) : soft, top), before: triedRun ? glowLevels(soft, top) : null };
  }, [heatOn, plainRun, triedRun, heatRange]);
  const paths = useMemo(() => (layer ? soundPaths(layer.scene, layer.spots, treatments, HEAT_RANGES[heatRange]) : []), [layer, treatments, heatRange]);
  const chosenSpot = Math.min(spotIndex, Math.max(0, (layer?.spots.length ?? 1) - 1));
  const spotNow = layer?.spots[chosenSpot];
  const onSpot = spotNow && treatments.find((q) => covers(q, spotNow));
  const [playing, setPlaying] = useState(true);
  const [compare, setCompare] = useState(COMPARE_AFTER);
  const calm = useReducedMotion();
  /** Egy helyen egy panel lehet: az új a régi helyére kerül. */
  const tryPanel = (alpha: readonly number[] | null, look?: PanelLook) => {
    if (!layer || !spotNow) return;
    const rest = treatments.filter((q) => !covers(q, spotNow));
    setCompare(1);
    setTried({ base, list: alpha ? [...rest, treat(layer.scene, spotNow, alpha, look)] : rest });
  };
  const heatLayer = useMemo<HeatLayer | null>(
    () => (layer ? { scene: layer.scene, spots: layer.spots, now: layer.now, before: layer.before, paths, panels: treatments, chosen: chosenSpot, onChoose: setSpotIndex, playing, compare } : null),
    [layer, paths, treatments, chosenSpot, playing, compare]
  );
  const num = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  const num1 = (v: number) => v.toLocaleString(lang, { maximumFractionDigits: 0 });
  const chosen = picked !== null ? furniture[picked] : undefined;
  const spec = chosen && FURNITURE[chosen.kind];
  const openings = (shape.openings ?? []).map((o, i) => ({ o, i })).filter(({ o }) => o.wall === w);

  return (
    <div className={`aq-shape-room text-[13px] ${className}`} data-testid="shape-room">
      <div className="aq-shape-main">
      <Card aria-label={t("shape.title")} className="aq-shape-stage">
        <div className="aq-shape-head">
          {modeSwitch}
          <span className="ms-auto">
            <SegmentedControl
              ariaLabel={t("shape.viewLabel")}
              value={stage}
              onChange={st.setStage}
              options={[
                { value: "plan", label: t("shape.viewPlan"), testId: "shape-stage-plan" },
                { value: "3d", label: "3D", testId: "shape-stage-3d" },
                { value: "heat", label: t("shape.viewHeat"), testId: "shape-stage-heat" },
              ]}
            />
          </span>
        </div>
        <div className="aq-shape-canvas">{stage === "plan" ? <ShapePlanEditor t={t} /> : <ShapeRoom3d t={t} heat={heatLayer} />}</div>
        {stage === "heat" && layer && (
          <div className="aq-shape-fx" data-testid="shape-fx">
            {!calm && (
              <button type="button" className="aq-btn" onClick={() => setPlaying((v) => !v)} data-testid="shape-fx-play">
                {playing ? <Pause size={13} aria-hidden="true" /> : <Play size={13} aria-hidden="true" />} {t(playing ? "shape.pause" : "shape.play")}
              </button>
            )}
            <span data-kind="direct">{t("shape.direct")}</span>
            <span data-kind="reflected">{t("shape.reflected")}</span>
            <span data-kind="heat">{t("shape.weakStrong")}</span>
            {treatments.length > 0 && (
              <label className="ms-auto">
                {t("shape.before")}
                <input type="range" className="aq-range" min={0} max={1} step={0.01} value={compare} disabled={!layer.before} onChange={(e) => setCompare(Number(e.target.value))} aria-label={t("shape.beforeAfter")} {...sliderReset(t, t("shape.after"), () => setCompare(COMPARE_AFTER))} data-testid="shape-fx-compare" />
                {t("shape.after")}
              </label>
            )}
          </div>
        )}
        <p className="aq-shape-note">{t(stage === "plan" ? "shape.hintPlan" : stage === "heat" ? "shape.hintHeat" : "shape.hint3d")}</p>
      </Card>

      <Card aria-label={t("roomplan.curveTitle")} className="aq-shape-curve">
        <div className="aq-shape-head">
          <h2>{t("roomplan.curveTitle")}</h2>
          <strong className="aq-shape-badge" data-testid="shape-calculated">
            {t("roomplan.notMeasured")}
          </strong>
          <span className="ms-auto inline-flex items-center gap-2 text-[12px] text-ink-muted">
            {t("roomplan.playing")}
            <SegmentedControl
              ariaLabel={t("roomplan.playing")}
              value={channel}
              onChange={st.setChannel}
              options={[
                { value: "left", label: t("meas.ch.left"), testId: "shape-ch-left" },
                { value: "right", label: t("meas.ch.right"), testId: "shape-ch-right" },
                { value: "both", label: t("roomplan.both"), testId: "shape-ch-both" },
              ]}
            />
          </span>
        </div>
        <p className="m-0 mb-2 text-[12px] text-ink-muted">
          <b className="text-ink">{t("roomplan.notReplace")}</b> {t("shape.modelNote")}
          {by && !busy && ` ${t(by === "gpu" ? "shape.byGpu" : "shape.byCpu")}`}
        </p>
        <MeasureChart testId="shape-chart" label={`${t("roomplan.curveTitle")} – ${t("roomplan.notMeasured")}`} xAxis={xAxis} yAxis={yAxis} series={series} state={state} heightClass="h-[230px]" exportName="aqulify-room-3d" exportNote={t("roomplan.notMeasured")} />
        {curveNote}
      </Card>

      <Card aria-label={t("shape.decay")} className="aq-shape-decay">
        <div className="aq-shape-head">
          <h2>{t("shape.decay")}</h2>
          <strong className="aq-shape-badge">{t("shape.estimate")}</strong>
        </div>
        <div className="aq-shape-legend">
          {bars.map((b) => (
            <span key={b.kind} data-kind={b.kind}>
              {t(b.label)}
            </span>
          ))}
          <span className="ms-auto">{t("shape.seconds")}</span>
        </div>
        <div className="aq-shape-bars" style={{ gridTemplateColumns: `repeat(${bandsHz.length}, 1fr)` }} role="img" aria-label={bandsHz.map((f, i) => `${f} Hz: ${bars.map((b) => sec(b.values[i] ?? 0)).join(" → ")}`).join("; ")} data-testid="shape-decay" data-source={fromRays ? "rays" : "table"}>
          {bandsHz.map((f, i) => (
            <div key={f}>
              <span className="aq-shape-bar">
                {bars.map((b) => (
                  <i key={b.kind} data-kind={b.kind} style={{ height: `${(100 * (b.values[i] ?? 0)) / most}%` }}>
                    <em>{b.values[i] == null ? "–" : sec(b.values[i])}</em>
                  </i>
                ))}
              </span>
              <small>{f >= 1000 ? `${f / 1000}k` : f}</small>
            </div>
          ))}
        </div>
        <p className="aq-shape-note">{t(fromRays ? "shape.decayRays" : "shape.decayNote")}</p>
      </Card>
      </div>

      <div className="aq-shape-side">
        {stage === "heat" && known === null && (
          <Card aria-label={t("shape.askTemperature")}>
            <h2>{t("shape.askTemperature")}</h2>
            <p className="aq-shape-note">{t("shape.whyTemperature")}</p>
            <Temperature celsius={asked.celsius} unit={asked.unit} onChange={(celsius, u) => setAsked({ celsius, unit: u })} t={t} />
            <button type="button" className="aq-btn aq-btn-primary mt-3" onClick={() => st.setTemperature(asked.celsius, asked.unit)} data-testid="shape-start">
              {t("shape.start")}
            </button>
          </Card>
        )}
        {stage === "heat" && known !== null && (
          <Card aria-label={t("shape.heatTitle")}>
            <div className="aq-shape-head">
              <h2>{t("shape.heatTitle")}</h2>
              <strong className="aq-shape-badge">{t("roomplan.notMeasured")}</strong>
            </div>
            <SegmentedControl
              ariaLabel={t("shape.heatRange")}
              value={heatRange}
              onChange={setHeatRange}
              options={[
                { value: "low", label: "250–500 Hz", testId: "shape-heat-low" },
                { value: "mid", label: "1–2 kHz", testId: "shape-heat-mid" },
                { value: "high", label: "4–8 kHz", testId: "shape-heat-high" },
              ]}
            />
            <p className="aq-shape-note" aria-live="polite" data-testid="shape-heat-state">
              {rays.failed ? t("shape.heatFailed") : rays.progress !== null ? t("shape.heatBusy", { p: Math.round(rays.progress * 100) }) : rays.by ? `${t("shape.heatRays", { n: (rays.result?.run.rays ?? 0).toLocaleString(lang) })} ${t(rays.by === "gpu" ? "shape.byGpu" : "shape.byCpu")}` : ""}
            </p>
            {layer?.spots.map((q, i) => {
              const f = layer.scene.faces[q.face]!;
              const name = f.kind === "wall" ? t("shape.wallN", { n: f.wall + 1 }) : f.kind === "floor" ? t("shape.floor") : f.kind === "slope" || f.kind === "cheek" ? t("shape.slopeOf", { n: f.wall + 1 }) : t("shape.ceiling");
              const where = f.kind === "wall" ? t("shape.spotWall", { a: num(q.u), z: num(q.at[2]) }) : "";
              return (
                <button key={i} type="button" className="aq-shape-spot-row" aria-pressed={i === chosenSpot} onClick={() => setSpotIndex(i)} data-testid={`shape-spot-row-${i}`}>
                  <b>{i + 1}</b>
                  <span>
                    {name}
                    {where && <small>{where}</small>}
                  </span>
                  <em>
                    {treatments.some((p) => covers(p, q)) && layer.before ? `${Math.round(q.share * 100)} → ` : ""}
                    {layer.shares[i]! < 0.005 ? "<1" : Math.round(layer.shares[i]! * 100)}%
                  </em>
                </button>
              );
            })}
          </Card>
        )}
        {stage === "heat" && layer?.spots[chosenSpot] && (
          <Card aria-label={t("shape.adviceTitle", { n: chosenSpot + 1 })}>
            <h2>{t("shape.adviceTitle", { n: chosenSpot + 1 })}</h2>
            {absorberEffects(layer.scene, layer.spots[chosenSpot], heatRange).map((e) => (
              <button key={e.key} type="button" className="aq-shape-advice" aria-pressed={onSpot?.alpha === ABSORBERS[e.key].alpha} onClick={() => tryPanel(ABSORBERS[e.key].alpha, ABSORBER_LOOK[e.key])} title={t("shape.tryIt")} data-testid={`shape-advice-${e.key}`}>
                <span>
                  {t(`shape.a.${e.key}`)}
                  {ABSORBERS[e.key].kg && <small>{ABSORBERS[e.key].kg} kg/m³</small>}
                </span>
                <i style={{ width: `${Math.min(100, (-100 * e.range) / 20)}%` }} />
                <em>{num1(e.range)} dB</em>
              </button>
            ))}
            <fieldset className="aq-shape-open">
              <legend>{t("shape.own")}</legend>
              <label className="aq-shape-field">
                <span>{t("roomplan.panelMaterial")}</span>
                <select className="aq-select" value={own.material} onChange={(e) => setOwn((o) => ({ ...o, material: e.target.value as PorousKey, kg: POROUS[e.target.value as PorousKey].start }))} data-testid="shape-own-material">
                  {(Object.keys(POROUS) as PorousKey[]).map((k) => (
                    <option key={k} value={k}>
                      {t(`shape.p.${k}`)}
                    </option>
                  ))}
                </select>
              </label>
              <Row label={t("roomplan.panelThickness")} value={own.cm} def={DEFAULT_OWN.cm} min={PANEL_CM[0]} max={PANEL_CM[1]} unit="cm" onChange={(cm) => setOwn((o) => ({ ...o, cm }))} testId="shape-own-cm" />
              <Row label={t("roomplan.panelGap")} value={own.gapCm} def={DEFAULT_OWN.gapCm} min={GAP_CM[0]} max={GAP_CM[1]} unit="cm" onChange={(gapCm) => setOwn((o) => ({ ...o, gapCm }))} testId="shape-own-gap" />
              <Row label={t("shape.density")} value={own.kg} def={POROUS[own.material].start} min={POROUS[own.material].kg[0]} max={POROUS[own.material].kg[1]} unit="kg/m³" onChange={(kg) => setOwn((o) => ({ ...o, kg }))} testId="shape-own-kg" />
              <button type="button" className="aq-shape-advice" onClick={() => tryPanel(ownAlpha, { kind: "fabric", cm: own.cm, gapCm: own.gapCm })} title={t("shape.tryIt")} data-testid="shape-own-try">
                <span>{t("shape.tryIt")}</span>
                <i style={{ width: `${Math.min(100, (-100 * effectOf(layer.scene, layer.spots[chosenSpot], ownAlpha, heatRange)) / 20)}%` }} />
                <em>{num1(effectOf(layer.scene, layer.spots[chosenSpot], ownAlpha, heatRange))} dB</em>
              </button>
              <p className="aq-shape-note">{t("shape.ownNote")}</p>
            </fieldset>
            {treatments.length > 0 && (
              <div className="aq-shape-thing-edit">
                {onSpot && (
                  <button type="button" className="aq-btn" onClick={() => tryPanel(null)} data-testid="shape-tried-off">
                    {t("shape.triedOff", { n: chosenSpot + 1 })}
                  </button>
                )}
                <button type="button" className="aq-btn" onClick={() => setTried({ base, list: [] })} data-testid="shape-tried-clear">
                  <Trash2 size={13} aria-hidden="true" /> {t("shape.triedClear", { n: treatments.length })}
                </button>
              </div>
            )}
            <p className="aq-shape-note">{t("shape.adviceNote")}</p>
          </Card>
        )}
        <Places t={t} />
        <Card aria-label={t("shape.form")}>
          <div className="aq-shape-head">
            <h2>{t("shape.form")}</h2>
            <span className="ms-auto">
              <SegmentedControl
                ariaLabel={t("shape.form")}
                value={kind}
                onChange={(v) => (v === "custom" ? st.setStage("plan") : st.usePreset(v))}
                options={[
                  { value: "rect", label: t("shape.rect"), testId: "shape-kind-rect" },
                  { value: "l", label: t("shape.l"), testId: "shape-kind-l" },
                  { value: "custom", label: t("shape.custom"), testId: "shape-kind-custom" },
                ]}
              />
            </span>
          </div>
          {stage === "3d" && <ShapePlanEditor t={t} compact />}
          <Row label={t("roomplan.height")} value={shape.height} def={DEFAULT_ROOM_PLAN.room.height} min={ROOM_LIMITS.height.min} max={ROOM_LIMITS.height.max} onChange={st.setHeight} testId="shape-height" />
          {known !== null && <Temperature celsius={known} unit={unit} onChange={(c, u) => st.setTemperature(c, u)} t={t} />}
          <div className="aq-shape-thing-edit">
            <button type="button" className="aq-btn" onClick={save} data-testid="shape-save">
              <Save size={13} aria-hidden="true" /> {t("shape.save")}
            </button>
            <button type="button" className="aq-btn" onClick={() => file.current?.click()} data-testid="shape-open">
              <FolderOpen size={13} aria-hidden="true" /> {t("shape.open")}
            </button>
            <input
              ref={file}
              type="file"
              accept=".json,application/json"
              hidden
              data-testid="shape-file"
              onChange={(e) => {
                const f = e.target.files?.[0];
                e.target.value = "";
                if (f) void f.text().then((text) => setFileBad(!st.load(text)), () => setFileBad(true));
              }}
            />
            {fileBad && <span role="alert">{t("shape.openBad")}</span>}
          </div>
        </Card>

        <Card aria-label={t("shape.wallN", { n: w + 1 })}>
          <div className="aq-shape-head">
            <h2>{t("shape.wallN", { n: w + 1 })}</h2>
            <span className="ms-auto inline-flex gap-1.5">
              <button type="button" className="aq-btn" onClick={() => st.selectWall((w + n - 1) % n)} aria-label={t("shape.prevWall")} data-testid="shape-prev-wall">
                ‹
              </button>
              <button type="button" className="aq-btn" onClick={() => st.selectWall((w + 1) % n)} aria-label={t("shape.nextWall")} data-testid="shape-next-wall">
                ›
              </button>
            </span>
          </div>
          <Row label={t(arc ? "shape.chord" : "shape.wallLength")} value={Math.round(length * 100) / 100} def={null} min={0.2} max={SHAPE_LIMITS.extent.max} onChange={(v) => void st.setWallLength(w, v)} testId="shape-wall-length" />
          <Row label={t("shape.angle")} value={angle} def={null} min={20} max={340} unit="°" onChange={(v) => void st.setWallAngle(w, v)} testId="shape-wall-angle" />
          <MaterialSelect label={t("shape.wallMaterial")} value={walls[w] ?? null} options={WALL_MATERIALS} none={t("shape.sameAsOthers", { m: t(`shape.m.${wall}`) })} onChange={(x) => st.setWallMaterial(w, x)} testId="shape-wall-material" t={t} />
          <label className="aq-shape-check">
            <input type="checkbox" checked={arc !== undefined} onChange={(e) => void st.setArc(w, e.target.checked ? {} : null)} data-testid="shape-arc" />
            {t("shape.arc")}
          </label>
          {arc && (
            <>
              <Row label={t("shape.radius")} value={Math.max(arc.radius, Math.ceil(length * 50) / 100)} def={length} min={Math.ceil(length * 50) / 100} max={Math.max(10, Math.ceil(length * 3))} onChange={(radius) => void st.setArc(w, { radius })} testId="shape-arc-radius" />
              <div className="aq-shape-field">
                <span>{t("shape.arcSide")}</span>
                <SegmentedControl
                  ariaLabel={t("shape.arcSide")}
                  value={arc.out ? "out" : "in"}
                  onChange={(v) => void st.setArc(w, { out: v === "out" })}
                  options={[
                    { value: "out", label: t("shape.arcOut"), testId: "shape-arc-out" },
                    { value: "in", label: t("shape.arcIn"), testId: "shape-arc-in" },
                  ]}
                />
              </div>
            </>
          )}
          <label className="aq-shape-check">
            <input type="checkbox" checked={slope !== undefined} onChange={(e) => st.setSlope(w, e.target.checked ? {} : null)} data-testid="shape-slope" />
            {t("shape.slope")}
          </label>
          {slope && (
            <>
              <Row label={t("shape.slopeLow")} value={slope.low} def={newSlope(shape.height).low} min={0} max={Math.round((shape.height - 0.05) * 100) / 100} onChange={(low) => st.setSlope(w, { low })} testId="shape-slope-low" />
              <Row label={t("shape.slopeWidth")} value={slope.width} def={newSlope(shape.height).width} min={SHAPE_LIMITS.slopeWidth.min} max={SHAPE_LIMITS.slopeWidth.max} onChange={(width) => st.setSlope(w, { width })} testId="shape-slope-width" />
            </>
          )}
          {!arc && (
            <div className="aq-shape-thing-edit">
              <button type="button" className="aq-btn" onClick={() => st.addOpening(w, false)} data-testid="shape-add-door">
                <DoorOpen size={13} aria-hidden="true" /> {t("shape.addDoor")}
              </button>
              <button type="button" className="aq-btn" onClick={() => st.addOpening(w, true)} data-testid="shape-add-window">
                + {t("shape.window")}
              </button>
            </div>
          )}
          {openings.map(({ o, i }) => (
            <fieldset key={i} className="aq-shape-open" data-testid={`shape-opening-edit-${i}`}>
              <legend>{t(o.window ? "shape.window" : "shape.door")}</legend>
              <Row label={t("shape.openStart")} value={o.start} def={(length - o.width) / 2} min={0} max={Math.max(0, Math.floor((length - o.width) * 100) / 100)} onChange={(start) => st.updateOpening(i, { start })} testId={`shape-opening-${i}-start`} />
              <Row label={t("roomplan.width")} value={o.width} def={(o.window ? NEW_WINDOW : NEW_DOOR).width} min={SHAPE_LIMITS.opening.min} max={Math.floor(length * 100) / 100} onChange={(width) => st.updateOpening(i, { width })} testId={`shape-opening-${i}-width`} />
              <Row label={t("roomplan.height")} value={o.height} def={(o.window ? NEW_WINDOW : NEW_DOOR).height} min={SHAPE_LIMITS.opening.min} max={shape.height} onChange={(height) => st.updateOpening(i, { height })} testId={`shape-opening-${i}-height`} />
              {o.window && <Row label={t("shape.fromFloor")} value={o.sill} def={NEW_WINDOW.sill} min={0} max={Math.max(0, Math.round((shape.height - o.height) * 100) / 100)} onChange={(sill) => st.updateOpening(i, { sill })} testId={`shape-opening-${i}-sill`} />}
              <button type="button" className="aq-btn" onClick={() => st.removeOpening(i)} data-testid={`shape-opening-${i}-remove`}>
                <Trash2 size={13} aria-hidden="true" /> {t("shape.remove")}
              </button>
            </fieldset>
          ))}
        </Card>

        <Card aria-label={t("shape.things")}>
          <h2 className="mb-2">{t("shape.things")}</h2>
          <div className="aq-shape-mats">
            <MaterialSelect label={t("shape.walls")} value={wall} options={WALL_MATERIALS} onChange={(x) => x && st.setMaterial("wall", x)} testId="shape-mat-wall" t={t} />
            <MaterialSelect label={t("shape.floor")} value={floor} options={FLOOR_MATERIALS} onChange={(x) => x && st.setMaterial("floor", x)} testId="shape-mat-floor" t={t} />
            <MaterialSelect label={t("shape.ceiling")} value={ceiling} options={CEILING_MATERIALS} onChange={(x) => x && st.setMaterial("ceiling", x)} testId="shape-mat-ceiling" t={t} />
          </div>
          <Swatches label={t("shape.wallColor")} value={colors.wall} fallback={t("shape.plainColor")} onChange={(c) => st.setColor("wall", c)} testId="shape-color-wall" t={t} />
          <Swatches label={t("shape.floorColor")} value={colors.floor} fallback={t("shape.plainColor")} onChange={(c) => st.setColor("floor", c)} testId="shape-color-floor" t={t} />
          <Swatches label={t("shape.speakerColor")} value={colors.speaker} fallback={t("shape.plainColor")} onChange={(c) => st.setColor("speaker", c)} testId="shape-color-speaker" t={t} />
          <div className="aq-shape-chips">
            {furniture.map((f, i) => (
              <button key={i} type="button" className="aq-shape-chip" aria-pressed={i === picked} onClick={() => st.selectFurniture(i === picked ? null : i)} data-testid={`shape-chip-${i}`}>
                {t(`shape.f.${f.kind}`)}
              </button>
            ))}
            {furniture.length < MAX_FURNITURE && (
              <select className="aq-select aq-shape-add-thing" value="" onChange={(e) => e.target.value && st.addFurniture(e.target.value as FurnitureKind)} aria-label={t("shape.addThing")} data-testid="shape-add-furniture">
                <option value="">+ {t("shape.addThing")}</option>
                {FURNITURE_KINDS.map((k) => (
                  <option key={k} value={k}>
                    {t(`shape.f.${k}`)}
                  </option>
                ))}
              </select>
            )}
          </div>
          {chosen && picked !== null && (
            <div className="aq-shape-thing-edit" data-testid="shape-thing-edit">
              {(["width", "depth", "height"] as const).map((k, i) => {
                const r = spec?.[k];
                return r && <Row key={k} label={t(`roomplan.${k}`)} value={furnitureSize(chosen)[i]!} def={spec.size[i]!} min={r[0]} max={r[1]} onChange={(v) => st.updateFurniture(picked, { [k]: v })} testId={`shape-thing-${k}`} />;
              })}
              {spec?.wall !== undefined && <Row label={t("shape.fromFloor")} value={furnitureBase(chosen)} def={spec.wall} min={0} max={Math.max(0, Math.round((shape.height - furnitureSize(chosen)[2]) * 100) / 100)} onChange={(z) => st.updateFurniture(picked, { z })} testId="shape-thing-z" />}
              <Swatches label={t("shape.color")} value={chosen.color ?? spec?.color ?? null} onChange={(c) => c && st.updateFurniture(picked, { color: c })} testId="shape-thing-color" t={t} />
              {spec?.wall === undefined && (
                <button type="button" className="aq-btn" onClick={() => st.updateFurniture(picked, { turn: chosen.turn + 45 })} data-testid="shape-thing-turn">
                  <RotateCw size={13} aria-hidden="true" /> {t("shape.turn")}
                </button>
              )}
              <button type="button" className="aq-btn" onClick={() => st.removeFurniture(picked)} data-testid="shape-thing-remove">
                <Trash2 size={13} aria-hidden="true" /> {t("shape.remove")}
              </button>
            </div>
          )}
        </Card>
      </div>
    </div>
  );
}
