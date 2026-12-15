import { useMemo, useState } from "react";
import { Plus, Scissors, ShieldAlert, Trash2 } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { useModuleTitleRowHidden } from "@/components/ParamControls";
import { PromptDialog } from "@/components/PromptDialog";
import {
  EQ_FILTER_MODES,
  EQ_FILTER_TYPES,
  EQ_SLOPES,
  bandHasGain,
  bandHasWidth,
  computeAutoPreamp,
} from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_UNDO_TOAST_TAG, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";

function fmtHz(f: number): string {
  return f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(f)} Hz`;
}

/**
 * Equalizer paraméterpanel az inspektorban (F-032, F-033).
 * - Preamp + állapotjelvény + Auto Preamp
 * - Sávválasztó, + Új Sáv, Sávcsökkentő (PromptDialog), Törlés (AlertDialog)
 * - 7 sávparaméter (jobbra igazított tabular-nums monospace mezők)
 */
export function EqInspectorPanel() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);
  const offline = phase !== "connected";

  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const eqOn = useDspStore((s) => s.modules.eq);
  const preamp = useDspStore((s) => s.preamp);
  const preampOrigin = useDspStore((s) => s.preampOrigin);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const selectedBandIndex = useDspStore((s) => s.selectedBandIndex);

  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setPreamp = useDspStore((s) => s.setPreamp);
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
  const [preampDraft, setPreampDraft] = useState<string | null>(null);
  const commitPreamp = (raw: string) => {
    setPreampDraft(null);
    const v = parseFloat(raw);
    if (Number.isFinite(v)) setPreamp(v, "manual");
  };

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const activeBands = eqSplit && eqActiveChannel === "R" ? bandsR : bands;
  const band = selectedBandIndex >= 0 ? activeBands[selectedBandIndex] ?? null : null;
  // Sáv- vagy csatornaváltáskor új példány indul, hogy az előző sáv gépelt piszkozata ne maradjon a mezőben
  const bandFieldKey = `${eqSplit ? eqActiveChannel : "S"}-${selectedBandIndex}`;

  const autoInfo = useMemo(
    () => computeAutoPreamp(bands, bandsR, eqSplit, sampleRate),
    [bands, bandsR, eqSplit, sampleRate]
  );

  const preampBadgeText =
    preampOrigin === "clean"
      ? t("preamp.clean")
      : preampOrigin === "auto"
        ? t("preamp.auto", { v: preamp.toFixed(1) })
        : preampOrigin === "profile"
          ? t("preamp.profile", { v: preamp.toFixed(1) })
          : t("preamp.manual", { v: preamp.toFixed(1) });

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

      {/* Preamp (F-032) */}
      <div className="rounded-[var(--r-ctl)] border border-border bg-surface-2 p-2.5 flex flex-col gap-2 e2-eq-preamp">
        <div className="flex items-center justify-between gap-2">
          <label htmlFor="ui5-preamp" className="text-[12px] text-ink-muted font-medium">
            {t("eq.preamp")}
          </label>
          <div className="flex items-center gap-1.5">
            <input
              id="ui5-preamp"
              type="number"
              min={-36}
              max={12}
              step={0.1}
              value={preampDraft ?? preamp}
              onChange={(e) => {
                // A léptető nyilak (nincs inputType) azonnal hatnak; a gépelt érték Enterre vagy a mező elhagyásakor
                // kerül a motorba, különben a túlvezérlés elleni védelem a félig beírt értéket (pl. „-1”) írná felül
                const typed = Boolean((e.nativeEvent as InputEvent).inputType);
                if (typed) setPreampDraft(e.target.value);
                else commitPreamp(e.target.value);
              }}
              onBlur={() => preampDraft !== null && commitPreamp(preampDraft)}
              onKeyDown={(e) => {
                if (e.key === "Enter" && preampDraft !== null) commitPreamp(preampDraft);
                if (e.key === "Escape") setPreampDraft(null);
              }}
              className="aq-num-input w-[76px]"
              data-testid="input-preamp"
            />
            <span className="text-[11px] font-mono text-ink-subtle">dB</span>
          </div>
        </div>
        <div className="flex items-center justify-between gap-2 flex-wrap">
          <span className="text-[11px] font-mono text-ink-muted tabular-nums" title={t("preamp.badgeTitle")}>
            {preampBadgeText}
          </span>
          <button
            type="button"
            className="aq-btn"
            title={
              eqOn && autoInfo.peakDb > 0
                ? t("preamp.autoBtnTip", {
                    peak: autoInfo.peakDb.toFixed(1),
                    rec: Math.abs(autoInfo.recommendedPreamp).toFixed(1),
                  })
                : t("preamp.autoBtnTitle")
            }
            onClick={() => setPreamp(autoInfo.recommendedPreamp, "auto")}
            data-testid="btn-auto-preamp"
          >
            {eqOn && autoInfo.peakDb + preamp > 0.1 && (
              <ShieldAlert size={13} className="text-warn" aria-hidden="true" data-testid="auto-preamp-clip-warn" />
            )}
            <span>{t("preamp.autoBtn", { v: autoInfo.recommendedPreamp.toFixed(1) })}</span>
          </button>
        </div>
      </div>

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
