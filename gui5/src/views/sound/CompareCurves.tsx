import { useRef } from "react";
import { Diff, FileUp, X } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { importBaseName, parseImportText } from "@/dsp/importApply";
import { sortProfileNames } from "@/dsp/profileList";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { MAX_COMPARE_CURVES, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { SERIES_DASH, seriesToken } from "@/theme/chartSeries";
import { ensureImportParserLoaded } from "@/utils/sharedScripts";

/** Az EQ-vásznon mért kurzoradatok a J3 jelmagyarázat-pirulákhoz. */
export interface EqCompareCursorReadout {
  freqHz: number;
  activeDb: number;
  compareDb: Record<string, number>;
  diffDb: number | null;
}

const COMPARE_DASH_BY_IDX = [SERIES_DASH.minimum, SERIES_DASH.target] as const;

function fmtFreqShort(f: number): string {
  if (f >= 1000) return `${(f / 1000).toFixed(f >= 10000 ? 1 : 2)} kHz`;
  if (f < 10) return `${f.toFixed(1)} Hz`;
  return `${Math.round(f)} Hz`;
}

function fmtDbSigned(db: number): string {
  const rounded = Math.abs(db) < 0.05 ? 0 : db;
  return `${rounded > 0 ? "+" : ""}${rounded.toFixed(1)} dB`;
}

/**
 * J3 – Második és harmadik EQ-profil vizuális összevetése a grafikon alatt.
 * - Legfeljebb 2 további görbe, mentett profilból (`presetsDoc`) vagy EQ-fájlból (`parseImportText`).
 * - Kizárólag megjelenítésre szolgál, WS-üzenetet soha nem küld és a hangra nincs hatással.
 * - R20: közös `--series-*` színek és eltérő vonalminták, pirulák `aria-pressed` állapottal.
 */
export function CompareCurves({ cursor }: { cursor: EqCompareCursorReadout | null }) {
  const fileInputRef = useRef<HTMLInputElement | null>(null);

  const lang = useAppStore((s) => s.lang);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const compareCurves = useDspStore((s) => s.compareCurves);
  const compareDiffMode = useDspStore((s) => s.compareDiffMode);
  const compareDiffTargetId = useDspStore((s) => s.compareDiffTargetId);
  const addComparePreset = useDspStore((s) => s.addComparePreset);
  const addCompareFile = useDspStore((s) => s.addCompareFile);
  const removeCompareCurve = useDspStore((s) => s.removeCompareCurve);
  const toggleCompareCurveVisible = useDspStore((s) => s.toggleCompareCurveVisible);
  const setCompareDiffMode = useDspStore((s) => s.setCompareDiffMode);
  const showToast = useSystemStore((s) => s.showToast);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const atLimit = compareCurves.length >= MAX_COMPARE_CURVES;

  // Csak EQ-sávval rendelkező, még nem hozzáadott mentett profilok (tiszta IR-profilok kiszűrve)
  const comparable = Object.entries(presetsDoc.presets)
    .filter(([name, entry]) => {
      if (compareCurves.some((c) => c.id === `preset:${name}`)) return false;
      const hasL = Array.isArray(entry.bands) && entry.bands.length > 0;
      const hasR = Boolean(entry.eqSplit && Array.isArray(entry.bandsR) && entry.bandsR.length > 0);
      return hasL || hasR;
    })
    .map(([name]) => name);
  const availablePresets = sortProfileNames(comparable, lang);

  const handleFileChange = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    e.target.value = "";
    if (!file || atLimit) return;
    try {
      const api = await ensureImportParserLoaded();
      if (!api) {
        showToast(t("eq.compareEmptyFile"), "warn");
        return;
      }
      const text = await file.text();
      const parsed = parseImportText(text, api);
      if (parsed.bandsL.length === 0 && parsed.bandsR.length === 0) {
        showToast(t("eq.compareEmptyFile"), "warn");
        return;
      }
      addCompareFile({
        name: importBaseName(file.name) || file.name,
        bands: parsed.bandsL,
        ...(parsed.eqSplit && parsed.bandsR.length > 0
          ? { eqSplit: true, bandsR: parsed.bandsR }
          : {}),
        preamp: parsed.preamp ?? 0,
      });
    } catch {
      showToast(t("eq.compareEmptyFile"), "warn");
    }
  };

  return (
    <div className="aq-eq-compare" data-testid="eq-compare-bar">
      <div className="aq-eq-compare-controls">
        <span className="text-[11px] font-semibold text-ink-muted shrink-0">
          {t("eq.compareTitle")}
        </span>
        <span
          className="text-[11px] text-ink-subtle shrink-0"
          data-testid="eq-compare-readonly-note"
        >
          {t("eq.compareReadonly")}
        </span>

        <select
          className="aq-select aq-eq-ctl-sm max-w-[240px]"
          value=""
          disabled={atLimit || availablePresets.length === 0}
          aria-disabled={atLimit || availablePresets.length === 0 || undefined}
          aria-label={t("eq.compareAddPreset")}
          title={atLimit ? t("eq.compareMaxReached") : t("eq.compareAddPreset")}
          onChange={(e) => {
            if (e.target.value) addComparePreset(e.target.value);
          }}
          data-testid="select-eq-compare-preset"
        >
          <option value="">{t("eq.compareAddPreset")}</option>
          {availablePresets.map((name) => (
            <option key={name} value={name}>
              {name}
            </option>
          ))}
        </select>

        <input
          ref={fileInputRef}
          type="file"
          accept=".txt,.csv,.yml,.yaml"
          className="hidden"
          onChange={handleFileChange}
          data-testid="input-eq-compare-file"
        />
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
          disabled={atLimit}
          aria-disabled={atLimit || undefined}
          title={atLimit ? t("eq.compareMaxReached") : t("eq.compareAddFile")}
          onClick={() => fileInputRef.current?.click()}
          data-testid="btn-eq-compare-file"
        >
          <FileUp size={12} aria-hidden="true" />
          <span>{t("eq.compareAddFile")}</span>
        </button>

        <ReasonButton
          className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
          reason={compareCurves.length === 0 ? t("why.compare") : null}
          aria-pressed={compareDiffMode}
          title={t("eq.compareDiffTitle")}
          onClick={() => setCompareDiffMode(!compareDiffMode)}
          data-testid="btn-eq-compare-diff"
        >
          <Diff size={12} aria-hidden="true" />
          <span>{t("eq.compareDiff")}</span>
        </ReasonButton>

        {cursor && compareCurves.length > 0 && (
          <span
            role="status"
            className="ms-auto font-mono text-[11px] text-ink-muted tabular-nums whitespace-nowrap"
            data-testid="eq-compare-cursor-status"
          >
            {fmtFreqShort(cursor.freqHz)} · {t("eq.compareActive")}: {fmtDbSigned(cursor.activeDb)}
            {compareDiffMode && cursor.diffDb !== null ? ` · Δ ${fmtDbSigned(cursor.diffDb)}` : ""}
          </span>
        )}
      </div>

      {compareCurves.length > 0 && (
        <div className="aq-eq-compare-pills" role="list" aria-label={t("eq.compareTitle")}>
          {compareCurves.map((c, idx) => {
            const colorVar = `var(${seriesToken(idx)})`;
            const dash = COMPARE_DASH_BY_IDX[idx] ?? SERIES_DASH.minimum;
            const dashAttr = dash.length > 0 ? dash.join(",") : undefined;
            const isDiffTarget = compareDiffMode && compareDiffTargetId === c.id;
            const readout = cursor?.compareDb[c.id];
            return (
              <div
                key={c.id}
                role="listitem"
                className={`aq-eq-compare-pill ${!c.visible ? "opacity-55" : ""} ${
                  isDiffTarget ? "aq-eq-compare-pill-diff" : ""
                }`}
              >
                <button
                  type="button"
                  className="aq-eq-compare-pill-btn"
                  aria-pressed={c.visible}
                  title={c.name}
                  onClick={() => {
                    if (compareDiffMode && c.visible && compareDiffTargetId !== c.id) {
                      setCompareDiffMode(true, c.id);
                    } else {
                      toggleCompareCurveVisible(c.id);
                    }
                  }}
                  data-testid={`btn-eq-compare-toggle-${idx}`}
                >
                  <svg width="20" height="8" viewBox="0 0 20 8" aria-hidden="true" className="shrink-0">
                    <line
                      x1="0"
                      y1="4"
                      x2="20"
                      y2="4"
                      stroke={colorVar}
                      strokeWidth="2.4"
                      strokeDasharray={dashAttr}
                      strokeLinecap={dash.includes(0) ? "round" : "butt"}
                    />
                  </svg>
                  <span className="truncate max-w-[160px]">{c.name}</span>
                  {readout !== undefined && c.visible && (
                    <span className="font-mono text-[11px] text-ink-muted tabular-nums">
                      {fmtDbSigned(readout)}
                    </span>
                  )}
                </button>
                <button
                  type="button"
                  className="aq-eq-compare-pill-rm"
                  aria-label={t("common.close")}
                  title={t("common.close")}
                  onClick={() => removeCompareCurve(c.id)}
                  data-testid={`btn-eq-compare-remove-${idx}`}
                >
                  <X size={11} aria-hidden="true" />
                </button>
              </div>
            );
          })}
        </div>
      )}
    </div>
  );
}
