import { freqKnobAngle, gainDirectionKey, gainKnobAngle, slopeKnobAngle } from "@/dsp/subAlign";
import { fmtDb } from "@/views/measure/roomFormat";
import type { T } from "@/views/measure/useMeasureModel";
import type { SubAlignProposal } from "@/ws/protocol";

function polar(deg: number, r: number): string {
  const rad = (deg * Math.PI) / 180;
  return `${(50 + r * Math.sin(rad)).toFixed(1)} ${(44 - r * Math.cos(rad)).toFixed(1)}`;
}

/**
 * Forgó potméter SVG (a rajz stílusa, 100%-ban téma-tokenekkel, hogy sötét és világos témán is jó kontrasztú legyen).
 * `fromDeg` → `toDeg` közötti ív kiemelve mutatja, merre kell tekerni a gombot.
 */
function RotaryKnobSvg({ fromDeg, toDeg }: { fromDeg: number; toDeg: number }) {
  const a = Math.max(-130, Math.min(130, fromDeg));
  const b = Math.max(-130, Math.min(130, toDeg));
  const lo = Math.min(a, b);
  const hi = Math.max(a, b);
  const largeArc = hi - lo > 180 ? 1 : 0;
  return (
    <svg viewBox="0 0 100 82" className="aq-sub-knob-svg" aria-hidden="true">
      <path
        d={`M${polar(-130, 36)} A36 36 0 1 1 ${polar(130, 36)}`}
        fill="none"
        stroke="var(--border)"
        strokeWidth="5"
        strokeLinecap="round"
      />
      {Math.abs(hi - lo) >= 2 && (
        <path
          d={`M${polar(lo, 36)} A36 36 0 ${largeArc} 1 ${polar(hi, 36)}`}
          fill="none"
          stroke="var(--accent-text)"
          strokeWidth="5"
          strokeLinecap="round"
        />
      )}
      <circle cx="50" cy="44" r="25" fill="var(--surface-2)" stroke="var(--border-strong)" strokeWidth="1.2" />
      <path
        d={`M${polar(b, 9)} L${polar(b, 22)}`}
        stroke="var(--accent-text)"
        strokeWidth="4"
        strokeLinecap="round"
      />
    </svg>
  );
}

/** Kétállású 0° / 180° fáziskapcsoló SVG. */
function PhaseSwitchSvg({ deg }: { deg: "0" | "180" }) {
  const cx = deg === "180" ? 62 : 38;
  return (
    <svg viewBox="0 0 100 82" className="aq-sub-knob-svg" aria-hidden="true">
      <rect x="24" y="28" width="52" height="28" rx="14" fill="var(--surface-2)" stroke="var(--border-strong)" strokeWidth="1.2" />
      <circle cx={cx} cy="42" r="10" fill="var(--accent-text)" />
      <text x="24" y="74" fill={deg === "0" ? "var(--ink)" : "var(--ink-subtle)"} fontSize="12">
        0°
      </text>
      <text x="76" y="74" fill={deg === "180" ? "var(--ink)" : "var(--ink-subtle)"} fontSize="12" textAnchor="end">
        180°
      </text>
    </svg>
  );
}

/**
 * A 4. lépés „Állítsd be a mélynyomó gombjait” blokkja:
 * 3 gomb (vágás, hangerő, fázis egyelőre 0°) vagy — ha az 1. lépésben megadta, hogy van meredekség-kapcsoló —
 * 4 gomb (negyedik: a motor által javasolt `sub_slope_db_per_oct`).
 */
export function SubAlignKnobs({
  proposal,
  estimatedSubCutoffHz,
  showSlope,
  currentSlope,
  lang,
  t,
}: {
  proposal: SubAlignProposal;
  estimatedSubCutoffHz: number;
  showSlope: boolean;
  currentSlope: number;
  lang: string;
  t: T;
}) {
  const fc = Math.round(proposal.crossover_hz);
  const fromFc = estimatedSubCutoffHz > 0 ? estimatedSubCutoffHz : fc;
  const delta = proposal.sub_gain_delta_db;
  const roundedDelta = Math.abs(delta) < 0.5 ? 0 : Math.round(delta * 2) / 2;
  const gainText =
    roundedDelta === 0
      ? "0 dB"
      : `${roundedDelta > 0 ? "+" : "−"}${fmtDb(Math.abs(roundedDelta), lang)} dB`;

  return (
    <div
      className={`aq-sub-knobs ${showSlope ? "aq-sub-knobs-4" : ""}`}
      data-testid="subalign-knobs"
    >
      <div className="aq-sub-knob" data-testid="subalign-knob-crossover">
        <RotaryKnobSvg fromDeg={freqKnobAngle(fromFc)} toDeg={freqKnobAngle(fc)} />
        <b className="aq-sub-knob-val">{fc} Hz</b>
        <span className="aq-sub-knob-lbl">{t("subalign.knob.crossover")}</span>
      </div>

      <div className="aq-sub-knob" data-testid="subalign-knob-gain">
        <RotaryKnobSvg fromDeg={0} toDeg={gainKnobAngle(delta)} />
        <b className="aq-sub-knob-val">{gainText}</b>
        <span className="aq-sub-knob-lbl">{t(gainDirectionKey(delta))}</span>
      </div>

      <div className="aq-sub-knob" data-testid="subalign-knob-phase">
        <PhaseSwitchSvg deg="0" />
        <b className="aq-sub-knob-val">0°</b>
        <span className="aq-sub-knob-lbl">{t("subalign.knob.phaseInitial")}</span>
      </div>

      {showSlope && (
        <div className="aq-sub-knob" data-testid="subalign-knob-slope">
          <RotaryKnobSvg
            fromDeg={slopeKnobAngle(currentSlope)}
            toDeg={slopeKnobAngle(proposal.sub_slope_db_per_oct)}
          />
          <b className="aq-sub-knob-val">
            {t("subalign.knob.slopeVal", { n: proposal.sub_slope_db_per_oct })}
          </b>
          <span className="aq-sub-knob-lbl">{t("subalign.knob.slope")}</span>
        </div>
      )}
    </div>
  );
}
