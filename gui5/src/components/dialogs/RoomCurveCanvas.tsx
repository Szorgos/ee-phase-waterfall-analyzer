import { useMemo } from "react";
import { computeRoomCorrectedCurve } from "@/dsp/roomMath";
import { smoothSpectrum, smoothingToFraction, type DisplaySmoothing } from "@/dsp/roomSmoothing";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { isSumVerifyRound, useToolsStore, type RoomEqMode } from "@/store/toolsStore";
import type { MeasurementResultMessage } from "@/ws/protocol";
import { MeasureChart, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries } from "@/components/chart/chartModel";
import { isSeriesHidden, useChartPrefs } from "@/components/chart/chartPrefs";
import { CHANNEL_TOKENS, type SeriesPaint } from "@/theme/chartSeries";

export interface RoomCurveCanvasProps {
  result: MeasurementResultMessage;
  eqMode: RoomEqMode;
  /** F3: a Mérés nézetben a grafikon kitölti a színpadot */
  heightClass?: string;
  className?: string;
  /** J3: görgős nagyítási mód (alap: „ctrl”). */
  wheelZoom?: ChartWheelZoom;
  /**
   * J4b: a megjelenítés simítása a nyers görbéből (ha a hívó átadja és van egyező hosszúságú nyers görbe).
   * Ha nincs megadva (pl. RoomCorrectionDialog), a mai `measured_dbs` tömbökből rajzol.
   */
  displaySmoothing?: DisplaySmoothing;
  /** J4b: opcionális export-megjegyzés (pl. megjelenítési simítás a szöveges és képexporthoz). */
  exportNote?: string;
}

/** Igaz, ha a mérésben az aktuális (közös vagy osztott) módhoz megvan a teljes, `freqs`-szel egyező hosszúságú nyers görbe. */
export function hasRoomRawCurves(result: MeasurementResultMessage | null | undefined, eqMode: RoomEqMode): boolean {
  if (!result || !Array.isArray(result.freqs) || result.freqs.length < 2) return false;
  const n = result.freqs.length;
  const splitActive =
    result.channel === "both" &&
    eqMode === "split" &&
    Array.isArray(result.measured_left_dbs) &&
    Array.isArray(result.measured_right_dbs) &&
    Array.isArray(result.bands_left) &&
    Array.isArray(result.bands_right);
  if (splitActive) {
    return (
      Array.isArray(result.measured_raw_left_dbs) &&
      result.measured_raw_left_dbs.length === n &&
      Array.isArray(result.measured_raw_right_dbs) &&
      result.measured_raw_right_dbs.length === n
    );
  }
  return Array.isArray(result.measured_raw_dbs) && result.measured_raw_dbs.length === n;
}

/**
 * U3c: van-e kirajzolható ellenőrző görbe (korrekcióval mért pont, a `freqs` rácsán). A motor a görbét a korrekció
 * simításával küldi (`cfg.smoothingFraction`, simítatlan változat nincs), ezért ilyenkor a Frekvenciamenet minden
 * görbéje a korrekció simításával látszik: a megjelenítési simítás hamis összevetést adna.
 */
export function hasRoomVerifyCurve(result: MeasurementResultMessage | null | undefined): boolean {
  if (!result || !Array.isArray(result.freqs) || result.freqs.length < 2) return false;
  return (
    (result.verify_point_count ?? 0) > 0 &&
    Array.isArray(result.verify_measured_dbs) &&
    result.verify_measured_dbs.length === result.freqs.length
  );
}

/**
 * B2: a Frekvenciamenet alap függőleges tartománya. A mély letörése (−30 dB körül) is belefér, ezért nem
 * „szakad be” a görbe a keret aljára. A rács az R20 1-2-5 szabálya szerint automatikus (10 dB-es felirat, 5 dB-es
 * vonal; nagyítva 5, 2, 1 dB).
 */
export const ROOM_CURVE_RANGE_DB: [number, number] = [-30, 20];

const CHART_ID = "room-curve-canvas";
/** A Frekvenciamenet grafikonjának azonosítója: az alá tett kép (Spektrogram) ebből veszi a közös frekvenciatartományt. */
export const ROOM_CURVE_CHART_ID = CHART_ID;

/** Van-e kirajzolható zajgörbe (a mérés előtti csendből, a `freqs` rácsán). */
export function hasRoomNoiseCurve(result: MeasurementResultMessage): boolean {
  return (
    Array.isArray(result.noise_dbs) &&
    result.noise_dbs.length === (result.freqs?.length ?? 0) &&
    result.noise_dbs.some((v) => typeof v === "number")
  );
}

/**
 * A függőleges tartomány, ha a zajgörbe látszik: 10 dB-es lépésben lefelé bővül, hogy a zaj is beleférjen (legfeljebb
 * −90 dB-ig). Nélküle az alaptartomány alá eső zaj a keret alján futna, mintha ott volna az értéke.
 */
export function roomRangeWithNoise(noise: ReadonlyArray<number | null>): [number, number] {
  const lo = Math.min(...noise.filter((v): v is number => typeof v === "number" && Number.isFinite(v)));
  const [base, hi] = ROOM_CURVE_RANGE_DB;
  return [Math.max(-90, Math.min(base, Math.floor(lo / 10) * 10)), hi];
}

/**
 * A csatornaszínek (R20-kivétel, 2026-12-18): a bal / mono csatorna kék (`--series-1`), a jobb piros
 * (`--series-red`, nem a `--danger`), a célgörbe sárga (`--series-6`, világoson okker). A fajtát a vonalminta
 * mutatja (mért = folytonos, cél = pont-vonal, korrigált = sűrű pont, ellenőrző = hosszú szaggatás, U3c).
 */
const COLOR: Record<"left" | "right" | "target" | "noise", { colorIndex: number; paint?: SeriesPaint }> = {
  left: { colorIndex: 0, paint: { token: CHANNEL_TOKENS.left } },
  right: { colorIndex: 1, paint: { token: CHANNEL_TOKENS.right } },
  target: { colorIndex: 5, paint: { token: CHANNEL_TOKENS.target } },
  noise: { colorIndex: 3 },
};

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
  displaySmoothing,
  exportNote,
}: RoomCurveCanvasProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  // L4: az ellenőrző görbe az összeg-mérésé (a két hangfal együtt): nincs bal / jobb vagy átlag felirat
  const sumIds = useToolsStore((s) => s.room.verifySumIds);
  const sumVerify = isSumVerifyRound(result, sumIds);

  const series = useMemo<ChartSeries[]>(() => {
    const freqs = result.freqs ?? [];
    if (freqs.length < 2) return [];
    const tr = (key: string, vars?: Record<string, string | number>) => clean(translate(lang, key, vars));
    const out: ChartSeries[] = [];
    // U3c: ellenőrző mérés mellett a számolt „Korrigált” görbe alapból rejtett (a jelmagyarázatban bekapcsolható)
    const verify = hasRoomVerifyCurve(result);
    const add = (
      id: string,
      label: string,
      color: (typeof COLOR)[keyof typeof COLOR],
      kind: ChartSeries["kind"],
      vals: ReadonlyArray<number | null> | null | undefined
    ) => {
      if (vals && vals.length === freqs.length)
        out.push({ id, label, ...color, kind, x: freqs, y: vals, ...((kind === "corrected" && verify) || kind === "noise" ? { defaultHidden: true } : {}) });
    };
    // A zajgörbe alapból rejtett, a jelmagyarázat jelölőnégyzetével kapcsolható; ahol a motor null-t ad, nincs vonal
    const addNoise = () => {
      if (hasRoomNoiseCurve(result)) add("noise", tr("rw.legendNoise"), COLOR.noise, "noise", result.noise_dbs);
    };
    const round = result.verify_round;
    const vLabel = (key: string) =>
      typeof round === "number" && round > 0 ? tr(`${key}Round`, { round }) : tr(key);
    const splitActive =
      result.channel === "both" &&
      eqMode === "split" &&
      Array.isArray(result.measured_left_dbs) &&
      Array.isArray(result.measured_right_dbs) &&
      Array.isArray(result.bands_left) &&
      Array.isArray(result.bands_right);
    // U3c (3.1): ellenőrző görbe mellett a megjelenítési simítás nem érvényes (a motor görbéi a korrekció simításával)
    const frac = displaySmoothing && !verify ? smoothingToFraction(displaySmoothing) : null;
    if (splitActive) {
      const hasRawLr =
        frac !== null &&
        Array.isArray(result.measured_raw_left_dbs) &&
        result.measured_raw_left_dbs.length === freqs.length &&
        Array.isArray(result.measured_raw_right_dbs) &&
        result.measured_raw_right_dbs.length === freqs.length;
      const dispL = hasRawLr ? smoothSpectrum(freqs, result.measured_raw_left_dbs!, frac) : result.measured_left_dbs!;
      const dispR = hasRawLr ? smoothSpectrum(freqs, result.measured_raw_right_dbs!, frac) : result.measured_right_dbs!;
      add("measured-l", tr("rw.legendMeasuredL"), COLOR.left, "measured", dispL);
      add("measured-r", tr("rw.legendMeasuredR"), COLOR.right, "measured", dispR);
      add("target", tr("rw.legendTarget"), COLOR.target, "target", result.target_dbs);
      if (verify && sumVerify) {
        add("verified", vLabel("verify.legendSum"), COLOR.left, "verified", result.verify_measured_dbs);
      } else if (verify) {
        // Csatornánként csak ha a motor küldi (minden ellenőrző pont „both”); különben az átlag, és a felirat ezt mondja
        const hasLr =
          Array.isArray(result.verify_measured_left_dbs) &&
          result.verify_measured_left_dbs.length === freqs.length &&
          Array.isArray(result.verify_measured_right_dbs) &&
          result.verify_measured_right_dbs.length === freqs.length;
        if (hasLr) {
          add("verified-l", vLabel("verify.legendL"), COLOR.left, "verified", result.verify_measured_left_dbs);
          add("verified-r", vLabel("verify.legendR"), COLOR.right, "verified", result.verify_measured_right_dbs);
        } else {
          add("verified", vLabel("verify.legendAvg"), COLOR.left, "verified", result.verify_measured_dbs);
        }
      }
      addNoise();
      if (seriesUsesPhoneMic(result)) return out;   // K30: nincs korrekció, így „korrigált” görbe sem
      add("corrected-l", tr("rw.legendCorrectedL"), COLOR.left, "corrected", computeRoomCorrectedCurve(dispL, result.bands_left!, freqs));
      add("corrected-r", tr("rw.legendCorrectedR"), COLOR.right, "corrected", computeRoomCorrectedCurve(dispR, result.bands_right!, freqs));
    } else {
      const hasRaw =
        frac !== null &&
        Array.isArray(result.measured_raw_dbs) &&
        result.measured_raw_dbs.length === freqs.length;
      const disp = hasRaw ? smoothSpectrum(freqs, result.measured_raw_dbs!, frac) : result.measured_dbs;
      add("measured", tr("rw.legendMeasured"), COLOR.left, "measured", disp);
      add("target", tr("rw.legendTarget"), COLOR.target, "target", result.target_dbs);
      if (verify)
        add("verified", vLabel(sumVerify ? "verify.legendSum" : "verify.legend"), COLOR.left, "verified", result.verify_measured_dbs);
      if (result.bands && result.bands.length > 0)
        add("corrected", tr("rw.legendCorrected"), COLOR.left, "corrected", computeRoomCorrectedCurve(disp, result.bands, freqs));
      addNoise();
    }
    return out;
  }, [result, eqMode, lang, displaySmoothing, sumVerify]);

  const noiseShown = useChartPrefs((s) => hasRoomNoiseCurve(result) && !isSeriesHidden(s.hidden, CHART_ID, "noise", true));
  const range = useMemo(() => (noiseShown ? roomRangeWithNoise(result.noise_dbs!) : ROOM_CURVE_RANGE_DB), [noiseShown, result]);

  // U3c: az export (szöveg és kép) lábléce ellenőrző mérés mellett a kört és a pontszámot is mondja
  const verifyNote = hasRoomVerifyCurve(result)
    ? sumVerify
      ? t("verify.exportNoteSum")
      : typeof result.verify_round === "number" && result.verify_round > 0
      ? t("verify.exportNoteRound", { round: result.verify_round, n: result.verify_point_count ?? 0 })
      : t("verify.exportNote", { n: result.verify_point_count ?? 0 })
    : null;
  const note = [exportNote, verifyNote].filter((s): s is string => !!s).join(" · ") || undefined;

  return (
    <MeasureChart
      testId={CHART_ID}
      label={t("chart.roomCurve")}
      xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [20, 20000] }}
      yAxis={{ title: t("chart.axis.level"), unit: "dB", range, decimals: 1, signed: true }}
      series={series}
      heightClass={heightClass}
      className={className}
      wheelZoom={wheelZoom}
      exportName="aqulify_room_curves"
      exportNote={note}
      imageTitle={t("meas.view.response")}
    />
  );
}
