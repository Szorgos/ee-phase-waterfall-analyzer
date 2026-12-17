import { useMemo } from "react";
import { computeRoomCorrectedCurve } from "@/dsp/roomMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { RoomEqMode } from "@/store/toolsStore";
import type { MeasurementResultMessage } from "@/ws/protocol";
import { MeasureChart, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries } from "@/components/chart/chartModel";

export interface RoomCurveCanvasProps {
  result: MeasurementResultMessage;
  eqMode: RoomEqMode;
  /** F3: a Mérés nézetben a grafikon kitölti a színpadot */
  heightClass?: string;
  className?: string;
  /** J3: görgős nagyítási mód (alap: „ctrl”). */
  wheelZoom?: ChartWheelZoom;
}

const GRID_DBS = [-24, -12, 0, 12, 24];

/**
 * A színindex (R20): a bal / mono csatorna az 1., a jobb a 2. adatszín; a célgörbe a 3. A fajtát a vonalminta
 * mutatja (mért = folytonos, cél = pont-vonal, korrigált = sűrű pont).
 */
const COLOR = { left: 0, right: 1, target: 2 } as const;

/** A régi feliratkulcsok egy része „● ” jellel kezdődik; a jelmagyarázatban a szín- és vonalminta pótolja. */
const clean = (s: string) => s.replace(/^\s*[●•]\s*/, "");

/**
 * Szobakorrekció görbe-előnézet (F-066), a közös `MeasureChart`-on (F2). Kizárólag a motor `measurement_result`
 * tömbjeiből rajzol (mért / célgörbe / korrigált, L+R split módban is); a korrigált görbe a motor szűrőiből a
 * meglévő `computeRoomCorrectedCurve`-vel készül, saját korrekció-tervezés nélkül.
 */
export function RoomCurveCanvas({
  result,
  eqMode,
  heightClass = "h-[210px]",
  className,
  wheelZoom,
}: RoomCurveCanvasProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const series = useMemo<ChartSeries[]>(() => {
    const freqs = result.freqs ?? [];
    if (freqs.length < 2) return [];
    const tr = (key: string) => clean(translate(lang, key));
    const out: ChartSeries[] = [];
    const add = (id: string, label: string, colorIndex: number, kind: ChartSeries["kind"], vals: readonly number[] | null | undefined) => {
      if (vals && vals.length === freqs.length) out.push({ id, label, colorIndex, kind, x: freqs, y: vals });
    };
    const splitActive =
      result.channel === "both" &&
      eqMode === "split" &&
      Array.isArray(result.measured_left_dbs) &&
      Array.isArray(result.measured_right_dbs) &&
      Array.isArray(result.bands_left) &&
      Array.isArray(result.bands_right);
    if (splitActive) {
      add("measured-l", tr("rw.legendMeasuredL"), COLOR.left, "measured", result.measured_left_dbs);
      add("measured-r", tr("rw.legendMeasuredR"), COLOR.right, "measured", result.measured_right_dbs);
      add("target", tr("rw.legendTarget"), COLOR.target, "target", result.target_dbs);
      add("corrected-l", tr("rw.legendCorrectedL"), COLOR.left, "corrected", computeRoomCorrectedCurve(result.measured_left_dbs, result.bands_left, freqs));
      add("corrected-r", tr("rw.legendCorrectedR"), COLOR.right, "corrected", computeRoomCorrectedCurve(result.measured_right_dbs, result.bands_right, freqs));
    } else {
      add("measured", tr("rw.legendMeasured"), COLOR.left, "measured", result.measured_dbs);
      add("target", tr("rw.legendTarget"), COLOR.target, "target", result.target_dbs);
      if (result.bands && result.bands.length > 0)
        add("corrected", tr("rw.legendCorrected"), COLOR.left, "corrected", computeRoomCorrectedCurve(result.measured_dbs, result.bands, freqs));
    }
    return out;
  }, [result, eqMode, lang]);

  return (
    <MeasureChart
      testId="room-curve-canvas"
      label={t("chart.roomCurve")}
      xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [20, 20000] }}
      yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-24, 24], ticks: GRID_DBS, decimals: 1, signed: true }}
      series={series}
      heightClass={heightClass}
      className={className}
      wheelZoom={wheelZoom}
      exportName="aqulify_room_curves"
      imageTitle={t("meas.view.response")}
    />
  );
}
