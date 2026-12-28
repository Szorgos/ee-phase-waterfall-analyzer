import { useEffect, useMemo, type ReactNode } from "react";
import { MeasureChart, type ChartLayers, type ChartState } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { NumberField } from "@/components/NumberField";
import { sliderReset } from "@/components/sliderReset";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { panelPlan } from "@/dsp/firstReflections";
import { interpolateLogF } from "@/dsp/headphoneTarget";
import {
  BASS_F_MAX,
  BASS_F_MIN,
  DEFAULT_T60,
  layoutSymmetry,
  ROOM_LIMITS,
  SYMMETRY_TOLERANCE,
  validateLayout,
  type RoomLayout,
  type RoomPlace,
  type RoomPoint,
  type RoomSize,
} from "@/dsp/roomModes";
import { FIELD_F_MAX, snapToExtremum } from "@/dsp/roomField";
import { unmirroredOpenings, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";
import { useAppStore } from "@/store/appStore";
import { RoomPanelAbsorption, RoomPanelLegend, RoomPanelRankCard, RoomPanelSideCard } from "@/views/measure/RoomPanelCards";
import { RoomPanelDrawing } from "@/views/measure/RoomPanelDrawing";
import { PLACE_LABEL_KEY, RoomPlanDrawing } from "@/views/measure/RoomPlanDrawing";
import { RoomFieldStage, RoomMapPanel, RoomMapSelect, RoomMapSwitch, useMapPlaying, useRoomField } from "@/views/measure/RoomPlanMap";
import { RoomPlanOpenings } from "@/views/measure/RoomPlanOpenings";
import { CORNER_DISTANCE, DEFAULT_ROOM_PLAN, planLayout, planOpenings, useRoomPlanStore, type RoomPlanChannel } from "@/views/measure/roomPlanStore";
import { useRoomShapeStore } from "@/views/measure/roomShapeStore";
import { ShapeRoomView } from "@/views/measure/ShapeRoomView";
import { useT, type T } from "@/views/measure/useMeasureModel";
import { useRoomCurves } from "@/views/measure/useRoomCurves";

/** Mért görbe a rárakáshoz. A `freqs` növekvő (Hz), a `db` ugyanolyan hosszú. */
export interface RoomPlanMeasured {
  /** A mérés neve a jelmagyarázatban (pl. a pont neve). */
  label: string;
  freqs: readonly number[];
  db: readonly number[];
}

export interface RoomPlanViewProps {
  /**
   * Mért görbék aszerint, melyik hangfal szólt. Mindig csak a kiválasztott hangfalnak megfelelő látszik, így eltérő
   * oldalak nem kerülnek egymásra. Elhagyható.
   */
  measured?: Partial<Record<RoomPlanChannel, RoomPlanMeasured>>;
  /** A mély lecsengési ideje (s), ha mérésből ismert; különben a feltételezett 0,5 s. */
  t60?: number;
  className?: string;
  /** Megjegyzés a mélyhang-görbe alá (a Mérés oldalán: rajta van-e a tárolt mérés görbéje). */
  curveNote?: ReactNode;
}

/** Ekkora szoba (m³) fölött, nyílással pedig mindig, húzás közben gyorsabb, közelítő görbe készül; elengedéskor mindig a teljes jön. */
export const DRAFT_DRAG_VOLUME = 100;

const SIZE_ROWS: ReadonlyArray<{ field: keyof RoomSize; key: string }> = [
  { field: "width", key: "roomplan.width" },
  { field: "depth", key: "roomplan.depth" },
  { field: "height", key: "roomplan.height" },
];
const PLACE_ROWS = ["left", "right", "listener"] as const;
const AXIS_COLS: ReadonlyArray<{ axis: keyof RoomPoint; field: keyof RoomSize; key: string }> = [
  { axis: "x", field: "width", key: "roomplan.fromLeft" },
  { axis: "y", field: "depth", key: "roomplan.fromFront" },
  { axis: "z", field: "height", key: "roomplan.fromFloor" },
];

/** A mért görbe szintje a számítotthoz igazítva: a két görbe 40–200 Hz-es átlaga egyezik. */
const ALIGN_LO = 40;
const ALIGN_HI = 200;

export function alignMeasured(m: RoomPlanMeasured, freqs: readonly number[], calcDb: readonly number[]): ChartSeries | null {
  const n = Math.min(m.freqs.length, m.db.length);
  // Csak a közös sáv számít: a hiányzó részt az átlagolás ne töltse ki.
  if (n < 2 || m.freqs[0]! > ALIGN_LO || m.freqs[n - 1]! < ALIGN_HI) return null;
  const db = interpolateLogF({ freq: [...m.freqs.slice(0, n)], db: [...m.db.slice(0, n)] }, freqs);
  let sum = 0;
  let count = 0;
  freqs.forEach((f, i) => {
    if (f < ALIGN_LO || f > ALIGN_HI) return;
    sum += calcDb[i]! - db[i]!;
    count++;
  });
  const shift = sum / count;
  if (!Number.isFinite(shift)) return null;
  const lo = m.freqs[0]!;
  const hi = m.freqs[n - 1]!;
  return {
    id: "measured",
    label: m.label,
    colorIndex: 1,
    kind: "measured",
    x: freqs,
    y: freqs.map((f, i) => (f >= lo && f <= hi ? db[i]! + shift : null)),
  };
}

const OPENING_LINE_KEY: Record<RoomWall, string> = {
  left: "roomplan.symOpeningLeft",
  right: "roomplan.symOpeningRight",
  front: "roomplan.symOpeningFront",
  back: "roomplan.symOpeningBack",
};

/** Az eltérések mondatai; a tűrésen belüli eltérés nem szerepel. */
function symmetryLines(layout: RoomLayout, openings: readonly RoomOpening[], t: T, lang: string): string[] {
  const { offsets: o } = layoutSymmetry(layout);
  const cm = (v: number) => Math.round(Math.abs(v) * 100);
  const lines: string[] = [];
  const off = (v: number) => Math.abs(v) > SYMMETRY_TOLERANCE;
  if (off(o.sides)) lines.push(t(o.sides < 0 ? "roomplan.symSideCloser" : "roomplan.symSideFarther", { cm: cm(o.sides) }));
  if (off(o.depth)) lines.push(t(o.depth > 0 ? "roomplan.symDepthBack" : "roomplan.symDepthFront", { cm: cm(o.depth) }));
  if (off(o.height)) lines.push(t(o.height > 0 ? "roomplan.symHigher" : "roomplan.symLower", { cm: cm(o.height) }));
  if (off(o.listener)) {
    lines.push(t(o.listener > 0 ? "roomplan.symListenerRight" : "roomplan.symListenerLeft", { cm: cm(o.listener) }));
  }
  for (const op of unmirroredOpenings(layout.room, openings)) {
    const m = op.width.toLocaleString(lang, { minimumFractionDigits: 1, maximumFractionDigits: 2 });
    lines.push(t(OPENING_LINE_KEY[op.wall], { m }));
  }
  return lines;
}

const meters = (v: number) => v.toFixed(2);

/**
 * Szobarajz (mérőterv, 7. lépés): a szoba felülnézete húzható hangfalakkal és hallgatóval, alatta a számított
 * mélyhang-görbe. Önálló: minden állapotát maga őrzi (a böngésző tárában), a motornak nem küld semmit.
 * A modell csak a letett helyekkel számol, helyet nem keres és nem javasol.
 */
export function RoomPlanView(props: RoomPlanViewProps) {
  const t = useT();
  const shaped = useRoomShapeStore((s) => s.active);
  const { setActive } = useRoomShapeStore.getState();
  const modeSwitch = (
    <SegmentedControl
      ariaLabel={t("shape.mode")}
      value={shaped ? "shape" : "rect"}
      onChange={(v) => setActive(v === "shape")}
      options={[
        { value: "rect", label: t("shape.modeRect"), testId: "room-mode-rect" },
        { value: "shape", label: t("shape.modeShape"), testId: "room-mode-shape" },
      ]}
    />
  );
  return shaped ? <ShapeRoomView {...props} modeSwitch={modeSwitch} /> : <RectRoomView {...props} modeSwitch={modeSwitch} />;
}

function RectRoomView({ measured, t60 = DEFAULT_T60, className = "", curveNote, modeSwitch }: RoomPlanViewProps & { modeSwitch: ReactNode }) {
  const t = useT();
  const lang = useAppStore((s) => s.lang);
  const room = useRoomPlanStore((s) => s.room);
  const spots = useRoomPlanStore((s) => s.spots);
  const mirror = useRoomPlanStore((s) => s.mirror);
  const channel = useRoomPlanStore((s) => s.channel);
  const dragging = useRoomPlanStore((s) => s.dragging);
  const wishes = useRoomPlanStore((s) => s.openings);
  const map = useRoomPlanStore((s) => s.map);
  const mapFreq = useRoomPlanStore((s) => s.mapFreq);
  const panels = useRoomPlanStore((s) => s.panels);
  const { setPanels, setMap, setMapFreq, setSize, movePlace, setMirror, setChannel, setDragging, addOpening, updateOpening, removeOpening, placeInCorners, placeInCorner } =
    useRoomPlanStore.getState();

  // Ha a nézet húzás közben tűnik el, ne maradjon húzás (és mentés nélküli) állapotban.
  useEffect(() => () => useRoomPlanStore.getState().setDragging(false), []);

  const layout = useMemo(() => planLayout({ room, spots }), [room, spots]);
  const openings = useMemo(() => planOpenings({ room, openings: wishes }), [room, wishes]);
  const draft = dragging && (openings.length > 0 || room.width * room.depth * room.height > DRAFT_DRAG_VOLUME);
  const { result, busy } = useRoomCurves(layout, openings, t60, draft);
  const field = useRoomField(layout, openings, t60, channel, mapFreq, map !== "off");
  const [playing, setPlaying] = useMapPlaying();
  const lines = symmetryLines(layout, openings, t, lang);

  const m = measured?.[channel];
  const series = useMemo<ChartSeries[]>(() => {
    if (!result.ok) return [];
    const x = Array.from(result.curves.freqs);
    const y = Array.from(result.curves[channel]);
    const out: ChartSeries[] = [{ id: "calc", label: t("roomplan.calculated"), colorIndex: 0, kind: "modelled", x, y }];
    const over = m ? alignMeasured(m, x, y) : null;
    if (over) out.push({ ...over, label: t("roomplan.measuredAligned", { name: over.label }) });
    return out;
  }, [result, channel, m, t]);

  const xAxis = useMemo(
    () => ({ kind: "logFreq" as const, title: t("chart.axis.freq"), domain: [BASS_F_MIN, BASS_F_MAX] as [number, number] }),
    [t]
  );
  // Rögzített skála, hogy húzás közben a görbe mozogjon, ne a tengely; csak a 30 dB fölé nyúló csúcsnál bővül.
  const top = series.some((s) => s.y.some((v) => v !== null && v > 30)) ? 40 : 30;
  const yAxis = useMemo<YAxisSpec>(
    () => ({ title: t("roomplan.axisLevel"), unit: "dB", range: [-30, top], decimals: 1, signed: true }),
    [t, top]
  );

  let state: ChartState = { kind: busy ? "loading" : "ready" };
  if (!result.ok && result.issues.length === 0) state = { kind: "loading" };
  else if (!result.ok) {
    const near = result.issues.find((i) => i.code === "tooClose");
    state = {
      kind: "blocked",
      text: near
        ? t("roomplan.tooClose", { speaker: t(PLACE_LABEL_KEY[near.place]), m: near.min.toLocaleString(lang) })
        : t(result.issues.some((i) => i.code === "openingOverlap") ? "roomplan.openingOverlap" : "roomplan.notComputable"),
    };
  }

  // A térkép hangja a görbén: függőleges vonal felirattal; a görbére kattintva választható.
  const layers = useMemo<ChartLayers | undefined>(() => {
    if (map === "off") return undefined;
    const label = t("roomplan.mapMark", { f: mapFreq.toLocaleString(lang) });
    return {
      under: (ctx, g) => {
        const x = g.xOf(mapFreq);
        ctx.save();
        ctx.setLineDash([]);
        ctx.strokeStyle = ctx.fillStyle = g.colors.strong;
        ctx.lineWidth = 2;
        ctx.beginPath();
        ctx.moveTo(x, g.plot.t);
        ctx.lineTo(x, g.plot.t + g.plot.h);
        ctx.stroke();
        const right = x + 6 + ctx.measureText(label).width < g.plot.l + g.plot.w;
        ctx.textAlign = right ? "left" : "right";
        ctx.textBaseline = "bottom";
        ctx.fillText(label, right ? x + 6 : x - 6, g.plot.t + g.plot.h - 6);
        ctx.restore();
      },
    };
  }, [map, mapFreq, lang, t]);
  const pick = (f: number) => {
    if (map === "off" || !result.ok || f > FIELD_F_MAX) return;
    setMapFreq(snapToExtremum(result.curves.freqs, result.curves[channel], f));
  };

  const placeName = (place: RoomPlace) => t(PLACE_LABEL_KEY[place]);

  // Panelhelyek: ugyanabból az elrendezésből, a fő szálon (néhány művelet), ezért húzás közben is azonnal követi
  const near = panels ? validateLayout(layout, t60).find((i) => i.code === "tooClose") : undefined;
  const places = useMemo(() => (panels && !near ? panelPlan(layout, openings) : null), [panels, near !== undefined, layout, openings]);
  const panelSwitch = (
    <span className="ms-auto inline-flex items-center gap-2 text-[12px] text-ink-muted">
      <span id="room-panel-switch-label">{t("roomplan.panels")}</span>
      <button
        type="button"
        role="switch"
        aria-checked={panels}
        aria-labelledby="room-panel-switch-label"
        className="aq-led-switch aq-rp-switch"
        onClick={() => setPanels(!panels)}
        data-testid="room-panel-toggle"
      >
        <span className="aq-led-dot" aria-hidden="true" />
        <span>{t(panels ? "mod.btnOn" : "mod.btnOff")}</span>
      </button>
    </span>
  );

  if (panels) {
    const size = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 1, maximumFractionDigits: 2 });
    const blocked =
      near?.code === "tooClose" ? t("roomplan.tooClose", { speaker: t(PLACE_LABEL_KEY[near.place]), m: near.min.toLocaleString(lang) }) : null;
    return (
      <div className={`aq-roomplan text-[13px] ${className}`} data-panels data-testid="room-plan">
        <Card aria-label={t("roomplan.panelTitle")} className="aq-roomplan-draw">
          <div className="flex flex-wrap items-center gap-x-3 gap-y-1 mb-2.5">
            {modeSwitch}
            <h2 className="m-0 text-[13px] font-semibold text-ink">{t("roomplan.panelTitle")}</h2>
            <span className="aq-rp-spec" title={t("roomplan.dragHint")}>
              {t("roomplan.panelSpec", { w: size(room.width), d: size(room.depth) })}
            </span>
            <span className="ms-auto">
              <RoomMapSelect mode={map} onMode={setMap} t={t} />
            </span>
            {panelSwitch}
          </div>
          <RoomPanelDrawing layout={layout} openings={openings} plan={places} dragging={dragging} onMove={movePlace} onDragChange={setDragging} t={t} />
          <RoomPanelAbsorption plan={places} t={t} />
          <RoomPanelLegend plan={places} t={t} />
        </Card>
        <RoomPanelSideCard layout={layout} openings={openings} plan={places} t={t} />
        <RoomPanelRankCard layout={layout} plan={places} blocked={blocked} t={t} />
      </div>
    );
  }
  return (
    <div className={`aq-roomplan text-[13px] ${className}`} data-testid="room-plan">
      {/* A terv elrendezése: balra a rajz nagy kártyája, jobbra a mélyhang-görbe és a méretek kártyája */}
      <Card aria-label={t("roomplan.title")} className="aq-roomplan-draw">
        <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1 mb-3">
          {modeSwitch}
          <h2 className="m-0 text-[13px] font-semibold text-ink">{t("roomplan.title")}</h2>
          <span className="text-[12px] text-ink-muted">{t("roomplan.dragHint")}</span>
          {panelSwitch}
        </div>
          <div className="aq-roomplan-canvas min-w-0 rounded-(--r-ctl) bg-surface-0">
            <RoomMapSwitch mode={map} onMode={setMap} t={t} />
            <RoomFieldStage view={field} mode={map} layout={layout} playing={playing}>
              <RoomPlanDrawing
                layout={layout}
                openings={openings}
                onMove={movePlace}
                onOpening={updateOpening}
                onDragChange={setDragging}
                overMap={field !== null}
                t={t}
              />
            </RoomFieldStage>
            {map !== "off" && (
              <RoomMapPanel
                view={field}
                mode={map}
                layout={layout}
                freq={mapFreq}
                onFreq={setMapFreq}
                playing={playing}
                onPlaying={setPlaying}
                blocked={state.kind === "blocked" ? state.text : null}
                dragging={dragging}
                t={t}
              />
            )}
            <p className="m-0 px-3 pb-2.5 text-center text-[12px] text-ink-muted">{t("roomplan.facingNote")}</p>
          </div>
      </Card>

      <Card aria-label={t("roomplan.sizes")} className="aq-roomplan-set">
            <fieldset className="m-0 p-0 border-0 flex flex-col gap-1.5 min-w-0">
              <legend className="p-0 mb-1.5 font-semibold text-ink">{t("roomplan.sizes")}</legend>
              {SIZE_ROWS.map(({ field, key }) => {
                const { min, max } = ROOM_LIMITS[field];
                return (
                  <div key={field} className="flex items-center gap-2.5">
                    <span className="w-[76px] shrink-0 text-ink-muted">{t(key)}</span>
                    <input
                      type="range"
                      className="aq-range flex-1 min-w-0"
                      min={min}
                      max={max}
                      step={0.05}
                      value={room[field]}
                      onChange={(e) => setSize(field, Number(e.target.value))}
                      aria-label={t(key)}
                      {...sliderReset(t, `${meters(DEFAULT_ROOM_PLAN.room[field])} m`, () => setSize(field, DEFAULT_ROOM_PLAN.room[field]))}
                      data-testid={`room-plan-range-${field}`}
                    />
                    <NumberField
                      value={room[field]}
                      min={min}
                      max={max}
                      step={0.05}
                      format={meters}
                      onChange={(v) => setSize(field, v)}
                      className="aq-num-input w-[84px] shrink-0"
                      aria-label={`${t(key)} (m)`}
                      data-testid={`room-plan-num-${field}`}
                    />
                    <span className="text-ink-muted">m</span>
                  </div>
                );
              })}
            </fieldset>
            <table className="w-full border-collapse">
              <caption className="text-start pb-1 font-semibold text-ink">{t("roomplan.places")}</caption>
              <thead>
                <tr className="text-[12px] text-ink-muted">
                  <td />
                  {AXIS_COLS.map((c) => (
                    <th key={c.axis} scope="col" className="ps-2 pb-1 text-end font-medium">
                      {t(c.key)}
                    </th>
                  ))}
                </tr>
              </thead>
              <tbody>
                {PLACE_ROWS.map((place) => (
                  <tr key={place}>
                    <th scope="row" className="py-0.5 text-start font-medium text-ink-muted">
                      {placeName(place)}
                    </th>
                    {AXIS_COLS.map((c) => (
                      <td key={c.axis} className="ps-2 py-0.5 w-[92px]">
                        <NumberField
                          value={layout[place][c.axis]}
                          min={0}
                          max={room[c.field]}
                          step={0.05}
                          format={meters}
                          onChange={(v) => movePlace(place, { ...layout[place], [c.axis]: v })}
                          className="aq-num-input w-full"
                          aria-label={`${placeName(place)}, ${t(c.key)} (m)`}
                          data-testid={`room-plan-${place}-${c.axis}`}
                        />
                      </td>
                    ))}
                  </tr>
                ))}
              </tbody>
            </table>
            <label className="flex items-center gap-2 text-ink">
              <input
                type="checkbox"
                className="h-3.5 w-3.5 shrink-0 accent-accent"
                checked={mirror}
                onChange={(e) => setMirror(e.target.checked)}
                data-testid="room-plan-mirror"
              />
              {t("roomplan.mirror")}
            </label>
            <div className="flex flex-wrap items-center gap-2" role="group" aria-label={t("roomplan.cornerGroup")}>
              <button
                type="button"
                className="aq-btn"
                onClick={placeInCorners}
                data-testid="room-plan-corners"
              >
                {t("roomplan.corners", { m: CORNER_DISTANCE.toLocaleString(lang) })}
              </button>
              {/* P7: mindkét hangfal ugyanahhoz az elülső sarokhoz (a külső a sarokban, a másik mellette) */}
              {(["left", "right"] as const).map((side) => (
                <button
                  key={side}
                  type="button"
                  className="aq-btn"
                  title={t("roomplan.cornerSameTitle", { m: CORNER_DISTANCE.toLocaleString(lang) })}
                  onClick={() => placeInCorner(side)}
                  data-testid={`room-plan-corner-${side}`}
                >
                  {t(side === "left" ? "roomplan.cornerLeft" : "roomplan.cornerRight")}
                </button>
              ))}
            </div>
            <RoomPlanOpenings
              room={room}
              openings={openings}
              onAdd={addOpening}
              onChange={updateOpening}
              onRemove={removeOpening}
              t={t}
              lang={lang}
            />
            <div
              role="status"
              className={`rounded-(--r-ctl) border px-3 py-2 ${
                lines.length === 0 ? "border-accent bg-(--accent-soft)" : "border-border bg-surface-2"
              }`}
              data-testid="room-plan-symmetry"
            >
              <strong className={`block ${lines.length === 0 ? "text-accent-text" : "text-ink"}`}>
                {t(lines.length === 0 ? "roomplan.symOn" : "roomplan.symOff")}
              </strong>
              {lines.length === 0 ? (
                <span className="text-ink">{t("roomplan.symOnText")}</span>
              ) : (
                lines.map((line) => (
                  <span key={line} className="block text-ink">
                    {line}
                  </span>
                ))
              )}
            </div>
      </Card>

      <Card aria-label={t("roomplan.curveTitle")} className="aq-roomplan-curve">
        <div className="flex flex-wrap items-center gap-x-3 gap-y-2 mb-3">
          <h2 className="m-0 text-[13px] font-semibold text-ink">{t("roomplan.curveTitle")}</h2>
          <strong
            className="rounded-full border border-accent bg-(--accent-soft) px-3 py-0.5 text-accent-text"
            data-testid="room-plan-calculated"
          >
            {t("roomplan.notMeasured")}
          </strong>
          <span className="text-[12px] text-ink-muted">{t(openings.length > 0 ? "roomplan.modelNoteOpening" : "roomplan.modelNote")}</span>
          <span className="ms-auto flex items-center gap-2 text-[12px] text-ink-muted">
            {t("roomplan.playing")}
            <SegmentedControl
              ariaLabel={t("roomplan.playing")}
              value={channel}
              onChange={setChannel}
              options={[
                { value: "left", label: t("meas.ch.left"), testId: "room-plan-ch-left" },
                { value: "right", label: t("meas.ch.right"), testId: "room-plan-ch-right" },
                { value: "both", label: t("roomplan.both"), testId: "room-plan-ch-both" },
              ]}
            />
          </span>
        </div>
        <p className="mt-0 mb-3 text-[12px] font-semibold text-ink" data-testid="room-plan-not-replace">{t("roomplan.notReplace")}</p>
        <MeasureChart
          testId="room-plan-chart"
          label={`${t("roomplan.curveTitle")} – ${t("roomplan.notMeasured")}`}
          xAxis={xAxis}
          yAxis={yAxis}
          series={series}
          state={state}
          layers={layers}
          onPick={pick}
          heightClass="h-[240px]"
          exportName="aqulify-room-plan"
          exportNote={t("roomplan.notMeasured")}
        />
        {curveNote}
      </Card>
    </div>
  );
}
