import { useMemo } from "react";
import { MeasureChart, uiColor, type ChartLayers, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { levelToTarget, subAlignYRange } from "@/dsp/subAlign";
import { CHANNEL_TOKENS } from "@/theme/chartSeries";
import type { T } from "@/views/measure/useMeasureModel";
import type { AnalysisSubAlignPolarityResult, AnalysisSubAlignResult, SubAlignProposal } from "@/ws/protocol";

const X_DOMAIN: [number, number] = [20, 250];

/**
 * A 2.1 mélynyomó-illesztés grafikonja a meglévő `MeasureChart` eszközeivel (tengely, kurzor, témák, nagyítás).
 *
 * A rajz szerinti rétegek:
 * - zöld kitöltött várható sáv (`band_worst_db` .. `band_best_db`, felső kontúrral);
 * - két függőleges szaggatott jelölő: a hangfal alsó határa (kék) és a váltás (sárga/accent);
 * - ha a motor küld külön mért hangfal (`sat_db`) és mélynyomó (`sub_db`) görbét, azok is megjelennek;
 *   különben a motor által küldött várható energiaösszeg (`energy_sum_db`) és a cél (`target_db`) látszik.
 * - az 5. lépésben, ha a motor küld együtt mért görbét (`together_0_db` / `together_180_db`), az is a sávra kerül.
 */
export function SubAlignChart({
  result: rawResult,
  proposal: rawProposal,
  polarity: rawPolarity,
  mode,
  wheelZoom = "plain",
  t,
}: {
  result: AnalysisSubAlignResult;
  proposal: SubAlignProposal | null;
  polarity?: AnalysisSubAlignPolarityResult | null;
  mode: "proposal" | "verify";
  wheelZoom?: ChartWheelZoom;
  t: T;
}) {
  // A mért görbék a célhoz illesztve: a cél a megszokott 0 dB körüli szinten marad
  const { res: result, prop: proposal, pol: polarity } = useMemo(() => levelToTarget(rawResult, rawProposal, rawPolarity ?? null), [rawResult, rawProposal, rawPolarity]);
  const freqs = result.freq;
  const hasMeasuredPair =
    Array.isArray(result.sat_db) &&
    result.sat_db.length === freqs.length &&
    Array.isArray(result.sub_db) &&
    result.sub_db.length === freqs.length;
  const hasTogetherCurves =
    mode === "verify" &&
    polarity != null &&
    Array.isArray(polarity.freq) &&
    polarity.freq.length > 0 &&
    ((Array.isArray(polarity.together_0_db) && polarity.together_0_db.length === polarity.freq.length) ||
      (Array.isArray(polarity.together_180_db) && polarity.together_180_db.length === polarity.freq.length));

  const series = useMemo<ChartSeries[]>(() => {
    const out: ChartSeries[] = [];
    // Az ellenőrzésnél az együtt mért görbék a lényegesek, a két külön mért görbe ott elmarad
    if (hasTogetherCurves) {
      // lent
    } else if (hasMeasuredPair) {
      out.push({
        id: "mains",
        label: t("subalign.chart.mains"),
        colorIndex: 0,
        paint: { token: CHANNEL_TOKENS.left },
        kind: "measured",
        x: freqs,
        y: result.sat_db!,
      });
      out.push({
        id: "sub",
        label: t("subalign.chart.sub"),
        colorIndex: 1,
        paint: { token: CHANNEL_TOKENS.right },
        kind: "measured",
        x: freqs,
        y: result.sub_db!,
      });
    } else if (proposal && proposal.energy_sum_db.length === freqs.length) {
      out.push({
        id: "expected",
        label: t("subalign.chart.expectedSum"),
        colorIndex: 2,
        paint: { token: "--ok" },
        kind: "measured",
        x: freqs,
        y: proposal.energy_sum_db,
      });
      if (result.baseline_energy_sum_db.length === freqs.length) {
        out.push({
          id: "baseline",
          label: t("subalign.chart.baselineSum"),
          colorIndex: 0,
          paint: { token: CHANNEL_TOKENS.left },
          kind: "modelled",
          alpha: 0.55,
          x: freqs,
          y: result.baseline_energy_sum_db,
        });
      }
    } else if (result.baseline_energy_sum_db.length === freqs.length) {
      out.push({
        id: "baseline",
        label: t("subalign.chart.baselineSum"),
        colorIndex: 0,
        paint: { token: CHANNEL_TOKENS.left },
        kind: "measured",
        x: freqs,
        y: result.baseline_energy_sum_db,
      });
    }

    if (hasTogetherCurves && polarity?.freq) {
      if (Array.isArray(polarity.together_0_db) && polarity.together_0_db.length === polarity.freq.length) {
        out.push({
          id: "together0",
          label: t("subalign.chart.together0"),
          colorIndex: 0,
          paint: { token: CHANNEL_TOKENS.left },
          kind: "measured",
          x: polarity.freq,
          y: polarity.together_0_db,
        });
      }
      if (Array.isArray(polarity.together_180_db) && polarity.together_180_db.length === polarity.freq.length) {
        out.push({
          id: "together180",
          label: t("subalign.chart.together180"),
          colorIndex: 1,
          paint: { token: CHANNEL_TOKENS.right },
          kind: "measured",
          x: polarity.freq,
          y: polarity.together_180_db,
        });
      }
    }

    if (result.target_db.length === freqs.length) {
      out.push({
        id: "target",
        label: t("subalign.chart.target"),
        colorIndex: 5,
        paint: { token: CHANNEL_TOKENS.target },
        kind: "target",
        x: freqs,
        y: result.target_db,
      });
    }
    return out;
  }, [freqs, result, proposal, polarity, hasMeasuredPair, hasTogetherCurves, t]);

  const yRange = useMemo(() => subAlignYRange(result, proposal), [result, proposal]);
  const yAxis: YAxisSpec = useMemo(
    () => ({ title: t("chart.axis.level"), unit: "dB", range: yRange, decimals: 1 }),
    [yRange, t]
  );

  const spkLabel =
    result.speaker_low_cutoff_hz > 0
      ? t("subalign.chart.speakerMarker", { hz: Math.round(result.speaker_low_cutoff_hz) })
      : null;
  const xoverLabel =
    proposal && proposal.crossover_hz > 0
      ? t("subalign.chart.crossoverMarker", { hz: Math.round(proposal.crossover_hz) })
      : null;

  // Várható zöld sáv + két függőleges jelölő (hangfal alsó határa és váltás)
  const layers = useMemo<ChartLayers>(() => {
    return {
      under: (ctx, g) => {
        // 1. Várható zöld sáv: band_best_db .. band_worst_db
        if (
          proposal &&
          proposal.band_best_db.length === freqs.length &&
          proposal.band_worst_db.length === freqs.length &&
          freqs.length > 1
        ) {
          const okCol = uiColor(g.colors, "--ok");
          ctx.save();
          ctx.beginPath();
          let started = false;
          for (let i = 0; i < freqs.length; i++) {
            const f = freqs[i]!;
            const v = proposal.band_best_db[i]!;
            if (!Number.isFinite(f) || !Number.isFinite(v)) continue;
            const x = g.xOf(f);
            const y = Math.max(g.plot.t, Math.min(g.plot.t + g.plot.h, g.yOf(v)));
            if (!started) {
              ctx.moveTo(x, y);
              started = true;
            } else {
              ctx.lineTo(x, y);
            }
          }
          for (let i = freqs.length - 1; i >= 0; i--) {
            const f = freqs[i]!;
            const v = proposal.band_worst_db[i]!;
            if (!Number.isFinite(f) || !Number.isFinite(v)) continue;
            const x = g.xOf(f);
            const y = Math.max(g.plot.t, Math.min(g.plot.t + g.plot.h, g.yOf(v)));
            ctx.lineTo(x, y);
          }
          if (started) {
            ctx.closePath();
            ctx.fillStyle = okCol;
            ctx.globalAlpha = 0.2;
            ctx.fill();
          }

          // Felső sávszegély (a rajz 1,5 px-es zöld kontúrja)
          ctx.beginPath();
          started = false;
          for (let i = 0; i < freqs.length; i++) {
            const f = freqs[i]!;
            const v = proposal.band_best_db[i]!;
            if (!Number.isFinite(f) || !Number.isFinite(v)) continue;
            const x = g.xOf(f);
            const y = Math.max(g.plot.t, Math.min(g.plot.t + g.plot.h, g.yOf(v)));
            if (!started) {
              ctx.moveTo(x, y);
              started = true;
            } else {
              ctx.lineTo(x, y);
            }
          }
          ctx.strokeStyle = okCol;
          ctx.lineWidth = 1.5;
          ctx.globalAlpha = 0.75;
          ctx.stroke();
          ctx.restore();
        }

        // 2. Függőleges jelölők: hangfal alsó határa (balra lent) és váltás (jobbra fent)
        const drawMarker = (hz: number, label: string, color: string, align: "left" | "right", yPos: number) => {
          if (!(hz >= g.domain[0] && hz <= g.domain[1])) return;
          const x = Math.round(g.xOf(hz)) + 0.5;
          ctx.save();
          ctx.strokeStyle = color;
          ctx.lineWidth = 1.5;
          ctx.setLineDash([4, 4]);
          ctx.beginPath();
          ctx.moveTo(x, g.plot.t);
          ctx.lineTo(x, g.plot.t + g.plot.h);
          ctx.stroke();
          ctx.setLineDash([]);
          ctx.font = "600 12px Inter, system-ui, sans-serif";
          ctx.fillStyle = color;
          ctx.textBaseline = "middle";
          const tw = ctx.measureText(label).width;
          if (align === "left") {
            // Ha nem fér ki balra, átteszi jobbra
            if (x - 8 - tw >= g.plot.l + 4) {
              ctx.textAlign = "right";
              ctx.fillText(label, x - 8, yPos);
            } else {
              ctx.textAlign = "left";
              ctx.fillText(label, x + 8, yPos);
            }
          } else {
            if (x + 8 + tw <= g.plot.l + g.plot.w - 4) {
              ctx.textAlign = "left";
              ctx.fillText(label, x + 8, yPos);
            } else {
              ctx.textAlign = "right";
              ctx.fillText(label, x - 8, yPos);
            }
          }
          ctx.restore();
        };

        if (spkLabel) {
          const spkCol = g.colors.tokens[CHANNEL_TOKENS.left] || g.colors.series[0] || g.colors.strong;
          drawMarker(result.speaker_low_cutoff_hz, spkLabel, spkCol, "left", g.plot.t + g.plot.h - 24);
        }
        if (xoverLabel && proposal) {
          const xoverCol = uiColor(g.colors, "--accent-text");
          drawMarker(proposal.crossover_hz, xoverLabel, xoverCol, "right", g.plot.t + 18);
        }
      },
    };
  }, [freqs, proposal, result.speaker_low_cutoff_hz, spkLabel, xoverLabel]);

  const badgeKey = hasTogetherCurves ? "subalign.badge.measured" : "subalign.badge.expected";

  return (
    <div className="aq-sub-chart-wrap" data-testid="subalign-chart-wrap">
      <div className="aq-sub-chart-head">
        <div className="aq-sub-chart-title-row">
          <h2 className="aq-sub-card-h">
            {t(mode === "verify" ? "subalign.verify.chartTitle" : "subalign.chart.title")}
          </h2>
          <span
            className={`aq-sub-pill-badge ${hasTogetherCurves ? "aq-sub-pill-badge-ok" : "aq-sub-pill-badge-warn"}`}
            data-testid="subalign-chart-badge"
          >
            {t(badgeKey)}
          </span>
        </div>
        <div className="aq-sub-chart-legend" aria-hidden="true">
          {hasMeasuredPair && !hasTogetherCurves && (
            <>
              <span className="aq-sub-lg-item">
                <i className="aq-sub-lg-line" style={{ borderColor: `var(${CHANNEL_TOKENS.left})` }} />
                {t("subalign.chart.mains")}
              </span>
              <span className="aq-sub-lg-item">
                <i className="aq-sub-lg-line" style={{ borderColor: `var(${CHANNEL_TOKENS.right})` }} />
                {t("subalign.chart.sub")}
              </span>
            </>
          )}
          {proposal && (
            <span className="aq-sub-lg-item">
              <i className="aq-sub-lg-band" />
              {t("subalign.chart.band")}
            </span>
          )}
          <span className="aq-sub-lg-item">
            <i className="aq-sub-lg-line aq-sub-lg-dash" style={{ borderColor: "var(--ink-subtle)" }} />
            {t("subalign.chart.target")}
          </span>
        </div>
      </div>

      <MeasureChart
        testId="subalign-chart"
        label={t("subalign.chart.title")}
        xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: X_DOMAIN }}
        yAxis={yAxis}
        series={series}
        layers={layers}
        wheelZoom={wheelZoom}
        exportName="aqulify_melynyomo_illesztes"
        imageTitle={t("subalign.chart.title")}
        heightClass="flex-1 min-h-[280px]"
        className="flex-1 min-h-0"
      />
    </div>
  );
}
