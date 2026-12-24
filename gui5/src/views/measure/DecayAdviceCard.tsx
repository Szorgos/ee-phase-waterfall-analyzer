import { useId, useMemo, useState } from "react";
import { MeasureChart, seriesStroke, uiColor, type ChartLayers, type LayerGeom } from "@/components/chart/MeasureChart";
import type { ChartSeries } from "@/components/chart/chartModel";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import {
  DECAY_AVG_HZ,
  HOME_DECAY_S,
  decayAdvice,
  homeVerdict,
  referenceBand,
  ROOM_VOLUME_M3,
  studioAtShortest,
  studioCheck,
  studioDecay,
  STUDIO_DECAY_S,
  type DecayAdvice,
  type DecayRef,
} from "@/dsp/decayAdvice";
import { useAppStore } from "@/store/appStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { planVolume, useRoomPlanStore } from "@/views/measure/roomPlanStore";
import type { T } from "@/views/measure/useMeasureModel";
import type { AnalysisAcousticsResult } from "@/ws/protocol";

const BAND_ALPHA = 0.16;

/** Az ajánlott sáv: zöld kitöltés szaggatott éllel és felirattal, hogy szín nélkül is felismerhető legyen. */
function drawBand(ctx: CanvasRenderingContext2D, g: LayerGeom, tm: number | null, label: string) {
  ctx.save();
  const { upper, lower } = referenceBand(tm);
  const line = (pts: ReadonlyArray<[number, number]>, start: boolean) =>
    pts.forEach(([f, s], i) => (start && i === 0 ? ctx.moveTo(g.xOf(f), g.yOf(s)) : ctx.lineTo(g.xOf(f), g.yOf(s))));
  const green = uiColor(g.colors, "--ok");
  ctx.beginPath();
  line(upper, true);
  line([...lower].reverse(), false);
  ctx.closePath();
  ctx.globalAlpha = BAND_ALPHA;
  ctx.fillStyle = green;
  ctx.fill();
  ctx.globalAlpha = 1;
  ctx.strokeStyle = green;
  ctx.lineWidth = 1.5;
  ctx.setLineDash([6, 4]);
  for (const edge of [upper, lower.filter(([, s]) => s > 0)]) {
    ctx.beginPath();
    line(edge, true);
    ctx.stroke();
  }
  ctx.setLineDash([]);
  ctx.fillStyle = g.colors.strong;
  ctx.font = "11px Inter, system-ui, sans-serif";
  ctx.textAlign = "center";
  // A sáv alá, az üres helyre (ne a görbére), és az 1 kHz-en induló kurzortól jobbra
  ctx.textBaseline = "top";
  const f1 = DECAY_AVG_HZ[1];
  ctx.fillText(label, g.xOf(f1 / 2), g.yOf((tm === null ? HOME_DECAY_S[0] : tm - 0.05)) + 4);
  ctx.restore();
}

/** A mért sávok pontjai a görbe színével: a vonal csak összeköti őket. */
function drawDots(ctx: CanvasRenderingContext2D, g: LayerGeom, bands: DecayAdvice["bands"], color: string) {
  ctx.fillStyle = color;
  for (const { f, s } of bands) {
    if (s === null) continue;
    ctx.beginPath();
    ctx.arc(g.xOf(f), g.yOf(s), 3.5, 0, Math.PI * 2);
    ctx.fill();
  }
}

/** A szoba térfogata: a beállított szobarajzból, különben kézzel beírva. */
function VolumeRow({ fromPlan, t }: { fromPlan: number | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const typed = useMeasureStore((s) => s.roomVolume);
  const setPref = useMeasureStore((s) => s.setPref);
  const [draft, setDraft] = useState<string | null>(null);
  const errId = useId();
  if (fromPlan !== null)
    return (
      <p className="m-0" data-testid="decay-volume-plan">
        {t("decay.volumePlan", { v: fromPlan.toLocaleString(lang, { maximumFractionDigits: 0 }) })}
      </p>
    );
  const [min, max] = ROOM_VOLUME_M3;
  const ok = (v: number) => v >= min && v <= max;
  const bad = draft !== null && draft.trim() !== "" && !ok(Number(draft));
  return (
    <div className="flex flex-col gap-1">
      {typed === null && <p className="m-0">{t("decay.volumeNone")}</p>}
      <label className="flex items-center gap-2">
        {t("decay.volume")}
        <input
          type="number"
          className="aq-num-input w-[84px]"
          step={1}
          value={draft ?? typed ?? ""}
          aria-invalid={bad || undefined}
          aria-describedby={bad ? errId : undefined}
          onChange={(e) => {
            setDraft(e.target.value);
            const text = e.target.value.trim();
            if (text === "") setPref("roomVolume", null);
            else if (ok(Number(text))) setPref("roomVolume", Number(text));
          }}
          onBlur={() => !bad && setDraft(null)}
          data-testid="decay-volume"
        />
      </label>
      {bad && (
        <p id={errId} role="status" className="m-0 text-danger-text" data-testid="decay-volume-error">
          {t("decay.volumeRange", { min, max })}
        </p>
      )}
    </div>
  );
}

/**
 * Ajánlott lecsengés az utózengési idők fölött: a sávonkénti lecsengés az ajánlott sávval, és egy mondat arról, hogy a
 * szoba száraz, kellemes vagy visszhangos. Az otthoni és a stúdió-viszonyítás közül egyszerre egy látszik.
 */
export function DecayAdviceCard({ result, colorIndex, t }: { result: AnalysisAcousticsResult; colorIndex: number; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const ref = useMeasureStore((s) => s.decayRef);
  const typed = useMeasureStore((s) => s.roomVolume);
  const setPref = useMeasureStore((s) => s.setPref);
  const room = useRoomPlanStore((s) => s.room);
  const fromPlan = planVolume(room);
  const volume = fromPlan ?? typed;
  // Térfogat nélkül a stúdió célértéke nem számolható: addig az otthoni sáv látszik
  const tm = ref === "studio" && volume !== null ? studioDecay(volume) : null;

  const advice = useMemo(() => decayAdvice(result), [result]);
  const curve = t("decay.curve");
  const series = useMemo<ChartSeries[]>(
    () => [
      { id: "decay", label: curve, colorIndex, kind: "measured", x: advice.bands.map((b) => b.f), y: advice.bands.map((b) => b.s) },
    ],
    [advice, curve, colorIndex]
  );
  const bandLabel = t("decay.band");
  const layers = useMemo<ChartLayers>(
    () => ({
      under: (ctx, g) => {
        drawBand(ctx, g, tm, bandLabel);
        drawDots(ctx, g, advice.bands, seriesStroke(g.colors, series[0]!));
      },
    }),
    [tm, bandLabel, advice, series]
  );
  if (advice.bands.length < 2) return null;

  const top = Math.max(0.6, ...advice.bands.map((b) => b.s ?? 0));
  const f0 = advice.bands[0]!.f;
  const f1 = advice.bands[advice.bands.length - 1]!.f;
  const sec = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  const hz = (f: number) => (f >= 1000 ? `${(f / 1000).toLocaleString(lang)} kHz` : `${f.toLocaleString(lang)} Hz`);
  const studio = tm === null ? null : studioCheck(advice, tm);

  return (
    <Card className="flex shrink-0 flex-col gap-2 text-[12px] text-ink" aria-label={t("decay.title")} data-testid="decay-advice">
      <div className="flex flex-wrap items-center gap-x-3 gap-y-1.5">
        <h3 className="m-0 text-[13px] font-semibold">{t("decay.title")}</h3>
        <SegmentedControl<DecayRef>
          ariaLabel={t("decay.ref")}
          value={ref}
          onChange={(v) => setPref("decayRef", v)}
          options={[
            { value: "home", label: t("decay.home"), testId: "decay-ref-home" },
            { value: "studio", label: t("decay.studio"), testId: "decay-ref-studio" },
          ]}
        />
      </div>
      {ref === "studio" && <VolumeRow fromPlan={fromPlan} t={t} />}
      <div role="status" data-testid="decay-verdict">
        {advice.avg === null ? (
          <p className="m-0">{t("decay.none")}</p>
        ) : (
          <>
            <strong className="block text-[14px]">
              {studio ? t(`decay.studio.${studio.avg}`) : t(`decay.home.${homeVerdict(advice.avg)}`)}
            </strong>
            <span>
              {t("decay.avg", { s: sec(advice.avg) })}
              {tm !== null && ` ${t("decay.studioTarget", { s: sec(tm), tol: sec(0.05) })}`}
              {tm !== null && studioAtShortest(volume!) && ` ${t("decay.studioShortest", { s: STUDIO_DECAY_S[0].toLocaleString(lang) })}`}
            </span>
          </>
        )}
        {studio && studio.outside.length > 0 && (
          <span className="block">{t("decay.outside", { list: studio.outside.map(([a, b]) => (a === b ? hz(a) : `${hz(a)} – ${hz(b)}`)).join(", ") })}</span>
        )}
        {advice.jumpAt !== null && <span className="block">{t("decay.jump", { f: hz(advice.jumpAt) })}</span>}
      </div>
      <MeasureChart
        testId="room-decay-chart"
        label={t("decay.title")}
        xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [Math.floor(f0 / Math.SQRT2), Math.ceil(f1 * Math.SQRT2)] }}
        yAxis={{ title: t("decay.axis"), unit: "s", range: [0, Math.ceil(top * 5 + 0.5) / 5], decimals: 2 }}
        series={series}
        layers={layers}
        heightClass="h-[220px]"
        className="aq-decay-chart"
        exportName="aqulify_room_decay"
        imageTitle={t("decay.title")}
      />
      <p className="m-0 text-ink-muted">
        {t("decay.low")} {t("decay.eq")}
      </p>
      <details className="text-ink-muted">
        <summary className="cursor-pointer">{t("decay.sources")}</summary>
        <p className="m-0 mt-1">{t("decay.sourcesText")}</p>
      </details>
    </Card>
  );
}
