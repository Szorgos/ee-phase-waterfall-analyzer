/**
 * Szobarajz, „Bármilyen alak · 3D” mód (kísérleti): tetszőleges alaprajz, falanként ferde mennyezettel, anyagokkal és
 * bútorokkal. Balra a szoba térben vagy felülnézetben, jobbra a beállítások, alatta a számított mélyhang-görbe és a
 * becsült lecsengés. Csak a letett helyekkel számol; helyet nem keres és nem javasol.
 */
import { useEffect, useMemo, type ReactNode } from "react";
import { RotateCw, Trash2 } from "lucide-react";
import { MeasureChart, type ChartState } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { NumberField } from "@/components/NumberField";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import {
  CEILING_MATERIALS,
  estimateDecay,
  FLOOR_MATERIALS,
  FURNITURE,
  FURNITURE_KINDS,
  WALL_MATERIALS,
  type FurnitureKind,
  type RoomMaterial,
} from "@/dsp/roomFurnish";
import { BASS_F_MAX, BASS_F_MIN, DEFAULT_T60, ROOM_LIMITS } from "@/dsp/roomModes";
import { SHAPE_LIMITS, wallAngle } from "@/dsp/roomShape";
import { useAppStore } from "@/store/appStore";
import { PLACE_LABEL_KEY } from "@/views/measure/RoomPlanDrawing";
import { alignMeasured, type RoomPlanViewProps } from "@/views/measure/RoomPlanView";
import { MAX_FURNITURE, shapeKind, useRoomShapeStore } from "@/views/measure/roomShapeStore";
import { ShapePlanEditor } from "@/views/measure/ShapePlanEditor";
import { ShapeRoom3d } from "@/views/measure/ShapeRoom3d";
import { useT, type T } from "@/views/measure/useMeasureModel";
import { useShapeCurves } from "@/views/measure/useShapeCurves";

const meters = (v: number) => v.toFixed(2);

function Row({ label, value, min, max, onChange, testId, unit = "m" }: { label: string; value: number; min: number; max: number; onChange: (v: number) => void; testId: string; unit?: "m" | "°" }) {
  const step = unit === "m" ? 0.05 : 1;
  const format = unit === "m" ? meters : (v: number) => String(Math.round(v));
  return (
    <div className="aq-shape-row">
      <span>{label}</span>
      <input type="range" className="aq-range" min={min} max={max} step={step} value={value} onChange={(e) => onChange(Number(e.target.value))} aria-label={label} data-testid={`${testId}-range`} />
      <NumberField value={value} min={min} max={max} step={step} format={format} onChange={onChange} className="aq-num-input w-[76px]" aria-label={`${label} (${unit})`} data-testid={testId} />
      <span className="text-ink-muted">{unit}</span>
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

  const { curves, issues, busy, by, failed } = useShapeCurves(shape, places, t60 ?? DEFAULT_T60, dragging);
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
  const most = Math.max(...decay.empty, 0.5);
  const sec = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 1, maximumFractionDigits: 1 });
  const chosen = picked !== null ? furniture[picked] : undefined;
  const range = chosen ? FURNITURE[chosen.kind].width : undefined;

  return (
    <div className={`aq-shape-room text-[13px] ${className}`} data-testid="shape-room">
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
              ]}
            />
          </span>
        </div>
        <div className="aq-shape-canvas">{stage === "plan" ? <ShapePlanEditor t={t} /> : <ShapeRoom3d t={t} />}</div>
        <p className="aq-shape-note">{t(stage === "plan" ? "shape.hintPlan" : "shape.hint3d")}</p>
      </Card>

      <div className="aq-shape-side">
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
          <Row label={t("roomplan.height")} value={shape.height} min={ROOM_LIMITS.height.min} max={ROOM_LIMITS.height.max} onChange={st.setHeight} testId="shape-height" />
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
          <Row label={t(arc ? "shape.chord" : "shape.wallLength")} value={Math.round(length * 100) / 100} min={0.2} max={SHAPE_LIMITS.extent.max} onChange={(v) => void st.setWallLength(w, v)} testId="shape-wall-length" />
          <Row label={t("shape.angle")} value={angle} min={20} max={340} unit="°" onChange={(v) => void st.setWallAngle(w, v)} testId="shape-wall-angle" />
          <MaterialSelect label={t("shape.wallMaterial")} value={walls[w] ?? null} options={WALL_MATERIALS} none={t("shape.sameAsOthers", { m: t(`shape.m.${wall}`) })} onChange={(x) => st.setWallMaterial(w, x)} testId="shape-wall-material" t={t} />
          <label className="aq-shape-check">
            <input type="checkbox" checked={arc !== undefined} onChange={(e) => void st.setArc(w, e.target.checked ? {} : null)} data-testid="shape-arc" />
            {t("shape.arc")}
          </label>
          {arc && (
            <>
              <Row label={t("shape.radius")} value={Math.max(arc.radius, Math.ceil(length * 50) / 100)} min={Math.ceil(length * 50) / 100} max={Math.max(10, Math.ceil(length * 3))} onChange={(radius) => void st.setArc(w, { radius })} testId="shape-arc-radius" />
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
              <Row label={t("shape.slopeLow")} value={slope.low} min={0} max={Math.round((shape.height - 0.05) * 100) / 100} onChange={(low) => st.setSlope(w, { low })} testId="shape-slope-low" />
              <Row label={t("shape.slopeWidth")} value={slope.width} min={SHAPE_LIMITS.slopeWidth.min} max={SHAPE_LIMITS.slopeWidth.max} onChange={(width) => st.setSlope(w, { width })} testId="shape-slope-width" />
            </>
          )}
        </Card>

        <Card aria-label={t("shape.things")}>
          <h2 className="mb-2">{t("shape.things")}</h2>
          <div className="aq-shape-mats">
            <MaterialSelect label={t("shape.walls")} value={wall} options={WALL_MATERIALS} onChange={(x) => x && st.setMaterial("wall", x)} testId="shape-mat-wall" t={t} />
            <MaterialSelect label={t("shape.floor")} value={floor} options={FLOOR_MATERIALS} onChange={(x) => x && st.setMaterial("floor", x)} testId="shape-mat-floor" t={t} />
            <MaterialSelect label={t("shape.ceiling")} value={ceiling} options={CEILING_MATERIALS} onChange={(x) => x && st.setMaterial("ceiling", x)} testId="shape-mat-ceiling" t={t} />
          </div>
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
              {range && <Row label={t("roomplan.width")} value={chosen.width ?? FURNITURE[chosen.kind].size[0]} min={range[0]} max={range[1]} onChange={(width) => st.updateFurniture(picked, { width })} testId="shape-thing-width" />}
              <button type="button" className="aq-btn" onClick={() => st.updateFurniture(picked, { turn: chosen.turn + 45 })} data-testid="shape-thing-turn">
                <RotateCw size={13} aria-hidden="true" /> {t("shape.turn")}
              </button>
              <button type="button" className="aq-btn" onClick={() => st.removeFurniture(picked)} data-testid="shape-thing-remove">
                <Trash2 size={13} aria-hidden="true" /> {t("shape.remove")}
              </button>
            </div>
          )}
        </Card>
      </div>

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
          <span data-kind="empty">{t("shape.empty")}</span>
          <span data-kind="full">{t("shape.furnished")}</span>
          <span className="ms-auto">{t("shape.seconds")}</span>
        </div>
        <div className="aq-shape-bars" role="img" aria-label={decay.bands.map((f, i) => `${f} Hz: ${sec(decay.empty[i]!)} → ${sec(decay.furnished[i]!)}`).join("; ")} data-testid="shape-decay">
          {decay.bands.map((f, i) => (
            <div key={f}>
              <span className="aq-shape-bar">
                <i data-kind="empty" style={{ height: `${(100 * decay.empty[i]!) / most}%` }}>
                  <em>{sec(decay.empty[i]!)}</em>
                </i>
                <i data-kind="full" style={{ height: `${(100 * decay.furnished[i]!) / most}%` }}>
                  <em>{sec(decay.furnished[i]!)}</em>
                </i>
              </span>
              <small>{f >= 1000 ? `${f / 1000}k` : f}</small>
            </div>
          ))}
        </div>
        <p className="aq-shape-note">{t("shape.decayNote")}</p>
      </Card>
    </div>
  );
}
