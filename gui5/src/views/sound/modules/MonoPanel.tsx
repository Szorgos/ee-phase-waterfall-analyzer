import { ModulePanelHeader, ParamSlider } from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_MONO, useDspStore } from "@/store/dspStore";
import { QualityNote } from "../SoundQualityCard";
import {
  MODE_FIR,
  MODE_IIR,
  ModeSelect,
  RunningStatus,
  useDspRateBypassed,
  useRuntimeRefresh,
  type T,
} from "./filterModeUi";

/**
 * Javasolt beállítások a mono-keveréshez (a mélyvágást nem állítják). Zenehallgatás: a sztereó mélyek 80 Hz alatt
 * monóban. Bakelit: 150 Hz-ig mono basszus (a tű függőleges mozgásából eredő zaj ellen). Lineáris fázis: FIR mód.
 */
const MONO_PRESETS = [
  { id: "music", key: "mono.presetMusic", mode: MODE_IIR, amount: 100, freqHz: 80 },
  { id: "vinyl", key: "mono.presetVinyl", mode: MODE_IIR, amount: 100, freqHz: 150 },
  { id: "linear", key: "mono.presetLinear", mode: MODE_FIR, amount: 100, freqHz: 100 },
] as const;

/**
 * Mono paraméterpanel (F-040): a basszus mono-keverése, saját IIR/FIR móddal. A mélyvágás a lánc külön sora
 * (`SubsonicPanel`), ez a panel nem nyúl hozzá. A javasolt beállítás akkor aktív, ha a mód, a határ és a keverés is
 * egyezik. Ha a motor nem küld módot (régebbi motor), a módválasztó nem jelenik meg.
 */
export function MonoPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.mono);
  const compare = useDspStore((s) => s.ab.mono);
  const mono = useDspStore((s) => s.monoBass);
  const runtime = useDspStore((s) => s.monoRuntime);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const bypassed = useDspRateBypassed();

  const applyMonoPreset = useDspStore((s) => s.applyMonoPreset);
  const revertMonoPreset = useDspStore((s) => s.revertMonoPreset);
  const setMonoManual = useDspStore((s) => s.setMonoManual);

  const t: T = (key, vars) => translate(lang, key, vars);

  const { mode } = mono;
  const supported = mode !== undefined && mono.subMode !== undefined;
  const visiblePresets = MONO_PRESETS.filter((p) => supported || p.mode === MODE_IIR);
  const isPresetActive = (p: (typeof MONO_PRESETS)[number]) =>
    (!supported || mode === p.mode) && mono.amount === p.amount && mono.freqHz === p.freqHz;
  const anyPresetActive = visiblePresets.some(isPresetActive);
  useRuntimeRefresh(supported && enabled, runtime === null, mode === MODE_FIR, `${enabled}|${mode}`);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-mono">
      <ModulePanelHeader
        title={t("mono.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("mono", next)}
        compare={compare}
        onCompareChange={(orig) => setModuleCompare("mono", orig)}
        testIdPrefix="mono"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("mono.desc")}</p>
      <QualityNote id="mono" />

      <div className="flex flex-col gap-2.5 border-t border-border pt-2.5">
        <div className="flex flex-col gap-1.5">
          <span className="text-[11px] font-medium text-ink-muted">{t("mono.presets")}</span>
          <div className="flex flex-col gap-1">
            {visiblePresets.map((p) => {
              const active = isPresetActive(p);
              return (
                <button
                  key={p.id}
                  type="button"
                  className={`aq-btn justify-between ${active ? "aq-btn-primary" : ""}`}
                  aria-pressed={active}
                  // Az aktív gomb kikapcsol: vissza a megnyomás előtti állapotra (5.1.1)
                  onClick={() =>
                    active
                      ? revertMonoPreset()
                      : applyMonoPreset(
                          { amount: p.amount, freqHz: p.freqHz, ...(supported ? { mode: p.mode } : {}) },
                          !anyPresetActive
                        )
                  }
                  data-testid={`btn-mono-preset-${p.id}`}
                >
                  <span>{t(p.key)}</span>
                  <span className="tabular-nums opacity-70">
                    {p.mode === MODE_FIR ? "FIR" : "IIR"} · {p.freqHz} Hz
                  </span>
                </button>
              );
            })}
          </div>
        </div>

        {supported && (
          <>
            <ModeSelect t={t} value={mode} onChange={(m) => setMonoManual({ mode: m })} testId="seg-mono-mode" />
            <p className="m-0 text-[11px] leading-snug text-ink-subtle">{t("mono.modeHint")}</p>
            {enabled && (
              <RunningStatus
                t={t}
                selected={mode}
                active={runtime?.modeActive}
                latencyMs={runtime?.latencyMs}
                bypassed={bypassed}
                testId="status-mono-mode"
              />
            )}
          </>
        )}

        <ParamSlider
          label={t("ctl.monoAmount")}
          value={mono.amount}
          def={DEFAULT_MONO.amount}
          min={0}
          max={100}
          step={1}
          unit="%"
          // A fázisforgatásról szóló súgó csak az IIR módra igaz
          hint={(runtime?.modeActive ?? mode) === MODE_FIR ? undefined : t("ctl.monoAmountHint")}
          onChange={(amount) => setMonoManual({ amount })}
          testId="input-mono-amount"
        />
        <ParamSlider
          label={t("ctl.monoFreq")}
          value={mono.freqHz}
          def={DEFAULT_MONO.freqHz}
          min={40}
          max={250}
          step={1}
          unit="Hz"
          hint={t("ctl.monoFreqHint")}
          onChange={(freqHz) => setMonoManual({ freqHz })}
          testId="input-mono-freq"
        />
      </div>
    </section>
  );
}
