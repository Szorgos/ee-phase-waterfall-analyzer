import { useState } from "react";
import { Plus, Scissors, Trash2 } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { useModuleTitleRowHidden } from "@/components/ParamControls";
import { PromptDialog } from "@/components/PromptDialog";
import {
  EQ_FILTER_MODES,
  EQ_FILTER_TYPES,
  EQ_SLOPES,
  bandHasGain,
  bandHasWidth,
} from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_UNDO_TOAST_TAG, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { PreampControl } from "./PreampControl";

/** A sávcsúszkák logaritmikus határai (a számmezők határaival azonos tartomány). */
const FREQ_LOG_MIN = 1; // 10 Hz
const FREQ_LOG_MAX = Math.log10(24000);
const Q_LOG_MIN = Math.log10(0.05);
const Q_LOG_MAX = 2; // 100

/** A mezőfelirat a záró kettőspont nélkül (a csúszka képernyőolvasós nevéhez). */
const plainName = (label: string) => label.replace(/[:：]\s*$/, "").trim();

function fmtHz(f: number): string {
  return f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(f)} Hz`;
}

/**
 * Equalizer paraméterpanel az inspektorban (F-032, F-033).
 * - Preamp (csak ha az EQ-fejléc nincs a színpadon; lásd PreampControl)
 * - Sávválasztó, + Új Sáv, Sávcsökkentő (PromptDialog), Törlés (AlertDialog)
 * - 7 sávparaméter (jobbra igazított tabular-nums monospace mezők)
 */
export function EqInspectorPanel() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const offline = phase !== "connected";

  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const eqOn = useDspStore((s) => s.modules.eq);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const selectedBandIndex = useDspStore((s) => s.selectedBandIndex);

  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setSelectedBandIndex = useDspStore((s) => s.setSelectedBandIndex);
  const updateActiveBands = useDspStore((s) => s.updateActiveBands);
  const addEqBand = useDspStore((s) => s.addEqBand);
  const deleteSelectedBand = useDspStore((s) => s.deleteSelectedBand);
  const restoreDeletedBand = useDspStore((s) => s.restoreDeletedBand);
  const reduceEqBands = useDspStore((s) => s.reduceEqBands);
  const showToast = useSystemStore((s) => s.showToast);

  const titleRowHidden = useModuleTitleRowHidden();
  const [reduceDialogOpen, setReduceDialogOpen] = useState(false);
  const [reduceMsg, setReduceMsg] = useState<string | null>(null);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const activeBands = eqSplit && eqActiveChannel === "R" ? bandsR : bands;
  const band = selectedBandIndex >= 0 ? activeBands[selectedBandIndex] ?? null : null;
  // Sáv- vagy csatornaváltáskor új példány indul, hogy az előző sáv gépelt piszkozata ne maradjon a mezőben
  const bandFieldKey = `${eqSplit ? eqActiveChannel : "S"}-${selectedBandIndex}`;


  const stageMode = useDspStore((s) => s.stageMode);
  const headerOnStage = stageMode !== "waterfall" && stageMode !== "analog";

  const patchBand = (patch: Partial<NonNullable<typeof band>>, immediate = false) => {
    if (selectedBandIndex < 0) return;
    updateActiveBands(
      (prev) => prev.map((b, i) => (i === selectedBandIndex ? { ...b, ...patch } : b)),
      immediate
    );
  };

  return (
    <section className="flex flex-col gap-3" data-testid="eq-inspector-panel">
      {/* Modul fejléc (a harmonikában nincs: ott a modulsor adja a nevet és a kapcsolót) */}
      {!titleRowHidden && (
      <div className="flex items-center justify-between gap-2">
        <h3 className="m-0 text-[13px] font-semibold text-ink">{t("mod.eq")}</h3>
        <button
          type="button"
          role="switch"
          aria-checked={eqOn}
          disabled={offline}
          aria-disabled={offline || undefined}
          className="aq-led-switch"
          onClick={() => setModuleEnabled("eq", !eqOn)}
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{hasEngineState ? (eqOn ? t("mod.btnOn") : t("mod.btnOff")) : "—"}</span>
        </button>
      </div>
      )}

      {/* Preamp: ha az EQ-fejléc látszik a színpadon, ott van; különben (vízesés, analóg) itt, hogy elérhető maradjon */}
      {!headerOnStage && <PreampControl className="e2-eq-preamp" />}

      {/* Sávválasztó + műveletek (F-032) */}
      <div className="flex flex-col gap-2 e2-eq-band-bar">
        <div className="flex items-center gap-1.5">
          <select
            className="aq-select flex-1 min-w-0 font-mono tabular-nums"
            value={selectedBandIndex >= 0 ? String(selectedBandIndex) : ""}
            onChange={(e) => setSelectedBandIndex(Number(e.target.value))}
            aria-label={t("band.pick")}
            disabled={activeBands.length === 0}
            data-testid="select-eq-band"
          >
            {activeBands.length === 0 ? (
              <option value="">{t("band.pick")}</option>
            ) : (
              activeBands.map((b, i) => (
                <option key={i} value={i}>
                  {t("band.title", { n: i + 1 })} · {fmtHz(b.freq)}
                </option>
              ))
            )}
          </select>
          <button
            type="button"
            className="aq-btn aq-btn-primary"
            title={t("eq.addBandTitle")}
            onClick={() => addEqBand()}
            disabled={offline || !hasEngineState || activeBands.length >= 32}
            aria-disabled={offline || !hasEngineState || activeBands.length >= 32 || undefined}
            data-testid="btn-add-band"
          >
            <Plus size={13} aria-hidden="true" />
            <span>{t("eq.addBand").replace(/^\+\s*/, "")}</span>
          </button>
        </div>

        <div className="grid grid-cols-2 gap-1.5">
          <button
            type="button"
            className="aq-btn min-w-0"
            disabled={activeBands.length <= 5}
            title={activeBands.length <= 5 ? t("eq.reduceMin") : t("eq.reduceBands")}
            onClick={() => {
              setReduceMsg(null);
              setReduceDialogOpen(true);
            }}
            data-testid="btn-reduce-bands"
          >
            <Scissors size={13} aria-hidden="true" />
            <span>{t("eq.reduceBands")}</span>
          </button>
          <button
            type="button"
            className="aq-btn aq-btn-danger-led"
            disabled={offline || !band}
            aria-disabled={offline || !band || undefined}
            title={activeBands.length === 1 ? t("band.deleteLast") : t("band.deleteTitle")}
            onClick={() => {
              const undo = deleteSelectedBand();
              if (undo) {
                showToast(
                  t("band.deletedUndo", {
                    n: undo.deletedIndex + 1,
                    freq: fmtHz(undo.deletedBand.freq),
                  }),
                  "info",
                  6500,
                  {
                    label: t("ui5.undo"),
                    onClick: () => {
                      const res = restoreDeletedBand(undo);
                      if (res === "full") {
                        showToast(t("band.max", { n: 32 }), "warn", 4000);
                      }
                    },
                  },
                  EQ_BAND_UNDO_TOAST_TAG
                );
              }
            }}
            data-testid="btn-delete-band"
          >
            <Trash2 size={13} aria-hidden="true" />
            <span>{t("band.delete")}</span>
          </button>
        </div>

        {reduceMsg && (
          <div className="text-[11px] text-accent-text rounded-sm border border-border bg-surface-2 px-2 py-1">
            {reduceMsg}
          </div>
        )}
      </div>

      {/* Sávszerkesztő (F-033), betöltés/nem elérhető (4b #4) vagy üres állapot (R17) */}
      {!hasEngineState ? (
        <div
          className="rounded-sm border border-border bg-surface-2 p-3 text-[12px] text-ink-muted e2-eq-band-state"
          role="status"
          data-testid={phase === "disconnected" ? "eq-state-unavailable" : "eq-state-loading"}
        >
          <p className="m-0">
            {phase === "disconnected" ? t("ui5.stateUnavailable") : t("ui5.stateLoading")}
          </p>
        </div>
      ) : !band ? (
        <div className="rounded-sm border border-border bg-surface-2 p-3 flex flex-col gap-2 text-[12px] text-ink-muted e2-eq-band-state">
          <p className="m-0">{t("band.none")}</p>
          <button
            type="button"
            className="aq-btn aq-btn-primary self-start"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => addEqBand()}
          >
            <Plus size={13} aria-hidden="true" />
            <span>{t("eq.addBand").replace(/^\+\s*/, "")}</span>
          </button>
        </div>
      ) : (
        <div className="grid grid-cols-[96px_1fr_auto] items-center gap-x-2 gap-y-2 text-[12px] e2-eq-band-grid">
          <label htmlFor="ui5-band-type" className="text-ink-muted">
            {t("band.type")}
          </label>
          <select
            id="ui5-band-type"
            className="aq-select col-span-2 w-full"
            value={band.type}
            onChange={(e) => patchBand({ type: Number(e.target.value) }, true)}
            data-testid="select-band-type"
          >
            {EQ_FILTER_TYPES.map((ft) => (
              <option key={ft.value} value={ft.value}>
                {ft.label}
              </option>
            ))}
          </select>

          <label htmlFor="ui5-band-mode" className="text-ink-muted">
            {t("band.mode")}
          </label>
          <select
            id="ui5-band-mode"
            className="aq-select col-span-2 w-full"
            value={band.mode}
            onChange={(e) => patchBand({ mode: Number(e.target.value) }, true)}
          >
            {EQ_FILTER_MODES.map((fm) => (
              <option key={fm.value} value={fm.value}>
                {fm.label}
              </option>
            ))}
          </select>

          <label htmlFor="ui5-band-slope" className="text-ink-muted">
            {t("band.slope")}
          </label>
          <select
            id="ui5-band-slope"
            className="aq-select col-span-2 w-full"
            value={band.slope}
            onChange={(e) => patchBand({ slope: Number(e.target.value) }, true)}
          >
            {EQ_SLOPES.map((sl) => (
              <option key={sl.value} value={sl.value}>
                {sl.label}
              </option>
            ))}
          </select>

          <label htmlFor="ui5-band-freq" className="text-ink-muted">
            {t("band.freq")}
          </label>
          <NumberField
            key={`freq-${bandFieldKey}`}
            id="ui5-band-freq"
            min={10}
            max={24000}
            step={1}
            value={band.freq}
            format={(v) => String(Math.round(v))}
            onChange={(freq) => patchBand({ freq })}
            className="aq-num-input w-full"
            data-testid="input-band-freq"
          />
          <span className="font-mono text-[11px] text-ink-subtle">Hz</span>
          {/* Csúszka a számmező alatt (G3b): a frekvencia logaritmikus, 10 Hz – 24 kHz */}
          <input
            type="range"
            className="aq-range col-span-3 e2-eq-band-slider"
            min={FREQ_LOG_MIN}
            max={FREQ_LOG_MAX}
            step={0.001}
            value={Math.log10(Math.min(24000, Math.max(10, band.freq)))}
            onChange={(e) => patchBand({ freq: Math.round(10 ** Number(e.target.value)) })}
            aria-label={t("band.sliderHint", { name: plainName(t("band.freq")) })}
            data-testid="slider-band-freq"
          />

          {bandHasGain(band.type) && (
            <>
              <label htmlFor="ui5-band-gain" className="text-ink-muted">
                {t("band.gain")}
              </label>
              <NumberField
                key={`gain-${bandFieldKey}`}
                id="ui5-band-gain"
                min={-36}
                max={36}
                step={0.1}
                value={band.gain}
                onChange={(gain) => patchBand({ gain })}
                className="aq-num-input w-full"
                data-testid="input-band-gain"
              />
              <span className="font-mono text-[11px] text-ink-subtle">dB</span>
              <input
                type="range"
                className="aq-range col-span-3 e2-eq-band-slider"
                min={-36}
                max={36}
                step={0.1}
                value={band.gain}
                onChange={(e) => patchBand({ gain: Number(e.target.value) })}
                aria-label={t("band.sliderHint", { name: plainName(t("band.gain")) })}
                data-testid="slider-band-gain"
              />
            </>
          )}

          <label htmlFor="ui5-band-q" className="text-ink-muted">
            Q
          </label>
          <NumberField
            key={`q-${bandFieldKey}`}
            id="ui5-band-q"
            min={0.05}
            max={100}
            step={0.01}
            value={band.q}
            onChange={(q) => patchBand({ q })}
            className="aq-num-input w-full"
            data-testid="input-band-q"
          />
          <span />
          {/* A Q csúszkája is logaritmikus (0,05 – 100), hogy a szokásos 0,5 – 5 tartomány jól állítható legyen */}
          <input
            type="range"
            className="aq-range col-span-3 e2-eq-band-slider"
            min={Q_LOG_MIN}
            max={Q_LOG_MAX}
            step={0.005}
            value={Math.log10(Math.min(100, Math.max(0.05, band.q)))}
            onChange={(e) => patchBand({ q: Number((10 ** Number(e.target.value)).toFixed(2)) })}
            aria-label={t("band.sliderHint", { name: "Q" })}
            data-testid="slider-band-q"
          />

          {bandHasWidth(band.type, band.mode) && (
            <>
              <label htmlFor="ui5-band-width" className="text-ink-muted">
                {t("band.width")}
              </label>
              <NumberField
                key={`width-${bandFieldKey}`}
                id="ui5-band-width"
                min={0.01}
                max={12}
                step={0.01}
                value={band.width}
                onChange={(width) => patchBand({ width })}
                className="aq-num-input w-full"
              />
              <span className="font-mono text-[11px] text-ink-subtle">{t("unit.oct")}</span>
            </>
          )}
        </div>
      )}

      {/* Dialógusok (Base UI, R11 + R12) */}
      <PromptDialog
        open={reduceDialogOpen}
        onOpenChange={setReduceDialogOpen}
        title={t("eq.reduceBands")}
        description={t("eq.reducePrompt")}
        inputType="number"
        min={1}
        max={Math.max(1, activeBands.length - 1)}
        initialValue="7"
        onSubmit={(val) => {
          const res = reduceEqBands(Number(val));
          if (res) {
            setReduceMsg(t("eq.reduceDone", { n: res.kept, diff: res.maxDiff }));
          }
        }}
      />
    </section>
  );
}
