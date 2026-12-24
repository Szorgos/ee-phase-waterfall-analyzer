import { useState } from "react";
import { ShieldAlert } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useAutoPreamp } from "./useAutoPreamp";

/** A − / + gomb lépése dB-ben (a mező nyilai és a billentyűk 0,1 dB-t lépnek). */
export const PREAMP_BTN_STEP_DB = 0.5;

/**
 * Az érték forrásának szava a meglévő fordításból (pl. „−3.0 dB (Kézi)” → „Kézi”): az érték a mezőben már ott van,
 * a jelvény nem ismétli meg. Ha a szövegből a szám és a „dB” elhagyása után nem marad szó, a teljes szöveg látszik.
 */
export function preampOriginWord(full: string): string {
  const word = full
    .replace(/[-−+]?\d+(?:[.,]\d+)?/g, " ")
    .replace(/\bdB\b/gi, " ")
    .replace(/[()（）]/g, " ")
    .replace(/\s+/g, " ")
    .trim();
  return word.length >= 2 ? word : full;
}

/**
 * Preamp egy sorban, csúszka nélkül (G2): felirat, − gomb, pontos érték mezője, + gomb, az érték forrása és „Auto”.
 * - A mezőbe gépelt érték Enterre vagy a mező elhagyásakor megy a motorba; a nyilak és a − / + azonnal hatnak.
 * - Egy nézetben egyszer szerepel: az EQ-fejlécben, vagy ha a fejléc nem látszik (vízesés, analóg), az EQ-panelben.
 */
export function PreampControl({ className = "" }: { className?: string }) {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const eqOn = useDspStore((s) => s.modules.eq);
  const preamp = useDspStore((s) => s.preamp);
  const preampOrigin = useDspStore((s) => s.preampOrigin);
  const setPreamp = useDspStore((s) => s.setPreamp);
  const autoInfo = useAutoPreamp();

  const [draft, setDraft] = useState<string | null>(null);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const commit = (raw: string) => {
    setDraft(null);
    const v = parseFloat(raw);
    if (Number.isFinite(v)) setPreamp(v, "manual");
  };
  const step = (dir: 1 | -1) => {
    setDraft(null);
    setPreamp(Number((preamp + dir * PREAMP_BTN_STEP_DB).toFixed(1)), "manual");
  };

  const v = preamp.toFixed(1);
  const originFull =
    preampOrigin === "clean"
      ? t("preamp.clean")
      : preampOrigin === "auto"
        ? t("preamp.auto", { v })
        : preampOrigin === "profile"
          ? t("preamp.profile", { v })
          : t("preamp.manual", { v });
  const originText = preampOriginWord(originFull);
  const clipWarn = eqOn && autoInfo.peakDb + preamp > 0.1;
  const name = t("eq.preamp");

  return (
    <div className={`aq-preamp ${className}`} role="group" aria-label={name} data-testid="preamp-control">
      <label htmlFor="ui5-preamp" className="aq-preamp-label">
        {name}
      </label>
      <div className="aq-preamp-stepper">
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-preamp-step"
          disabled={offline || preamp <= -36}
          aria-label={`${name} −${PREAMP_BTN_STEP_DB} dB`}
          title={`${name} −${PREAMP_BTN_STEP_DB} dB`}
          onClick={() => step(-1)}
          data-testid="btn-preamp-dec"
        >
          −
        </button>
        <input
          id="ui5-preamp"
          type="number"
          min={-36}
          max={12}
          step={0.1}
          disabled={offline}
          value={draft ?? preamp}
          onChange={(e) => {
            // A léptető nyilak (nincs inputType) azonnal hatnak; a gépelt érték Enterre vagy a mező elhagyásakor
            // kerül a motorba, különben a túlvezérlés elleni védelem a félig beírt értéket (pl. „-1”) írná felül
            const typed = Boolean((e.nativeEvent as InputEvent).inputType);
            if (typed) setDraft(e.target.value);
            else commit(e.target.value);
          }}
          onBlur={() => draft !== null && commit(draft)}
          onKeyDown={(e) => {
            if (e.key === "Enter" && draft !== null) commit(draft);
            if (e.key === "Escape") setDraft(null);
          }}
          className="aq-num-input aq-preamp-input"
          title={originFull}
          data-testid="input-preamp"
        />
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-preamp-step"
          disabled={offline || preamp >= 12}
          aria-label={`${name} +${PREAMP_BTN_STEP_DB} dB`}
          title={`${name} +${PREAMP_BTN_STEP_DB} dB`}
          onClick={() => step(1)}
          data-testid="btn-preamp-inc"
        >
          +
        </button>
      </div>
      <span className="aq-preamp-unit">dB</span>
      <span className="aq-preamp-origin" title={t("preamp.badgeTitle")} data-testid="preamp-origin">
        {originText}
      </span>
      <button
        type="button"
        className="aq-btn aq-eq-ctl-sm aq-preamp-auto"
        disabled={offline}
        aria-disabled={offline || undefined}
        data-warn={clipWarn ? "true" : undefined}
        title={
          eqOn && autoInfo.peakDb > 0
            ? t("preamp.autoBtnTip", {
                peak: autoInfo.peakDb.toFixed(1),
                rec: Math.abs(autoInfo.recommendedPreamp).toFixed(1),
              })
            : t("preamp.autoBtnTitle")
        }
        onClick={() => {
          setDraft(null);
          setPreamp(autoInfo.recommendedPreamp, "auto");
        }}
        data-testid="btn-auto-preamp"
      >
        {clipWarn && (
          <ShieldAlert size={13} className="text-warn" aria-hidden="true" data-testid="auto-preamp-clip-warn" />
        )}
        <span>{t("preamp.autoBtn", { v: autoInfo.recommendedPreamp.toFixed(1) })}</span>
      </button>
    </div>
  );
}
