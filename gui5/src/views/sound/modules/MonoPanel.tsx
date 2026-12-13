import { useEffect } from "react";
import {
  ModulePanelHeader,
  ParamSelect,
  ParamSlider,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { sendEngineMessage } from "@/ws/session";
import { QualityNote } from "../SoundQualityCard";

const MONO_SUB_OPTS = [
  { value: 0, key: "mono.subOff" },
  { value: 10, key: "mono.sub10" },
  { value: 15, key: "mono.sub15" },
  { value: 20, key: "mono.sub20" },
  { value: 25, key: "mono.sub25" },
  { value: 30, key: "mono.sub30" },
  { value: 35, key: "mono.sub35" },
] as const;

const MODE_IIR = 0;
const MODE_FIR = 1;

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
 * A motor a `set_mono` után a küldőnek nem küld új állapotot, ezért a futó módot és a késleltetést a panel kéri le
 * (`get_state`): egyszer a változás után, amíg nincs adat 2 s-onként, FIR mellett 10 s-onként (a menet közbeni
 * FIR-leállás észlelése).
 * Lenyomott egérgomb (húzás) közben nem kér, hogy a válasz ne írja felül a félkész állítást.
 */
function useRuntimeRefresh(needed: boolean, unknown: boolean, fir: boolean, settings: string) {
  useEffect(() => {
    if (!needed) return;
    let pressed = false;
    const down = () => (pressed = true);
    const up = () => (pressed = false);
    window.addEventListener("pointerdown", down);
    window.addEventListener("pointerup", up);
    window.addEventListener("pointercancel", up);
    const request = () => {
      if (!pressed) sendEngineMessage({ type: "get_state" });
    };
    const first = setTimeout(request, 600);
    const repeat = unknown || fir ? setInterval(request, unknown ? 2000 : 10000) : undefined;
    return () => {
      clearTimeout(first);
      clearInterval(repeat);
      window.removeEventListener("pointerdown", down);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", up);
    };
  }, [needed, unknown, fir, settings]);
}

type T = (key: string, vars?: Record<string, string | number>) => string;

function ModeSelect({ t, value, onChange, testId }: { t: T; value: number; onChange: (m: number) => void; testId: string }) {
  return (
    <div className="flex flex-col gap-1">
      <span className="text-[12px] text-ink-muted leading-tight">{t("mono.mode")}</span>
      <div className="aq-seg" role="group" aria-label={t("mono.mode")} data-testid={testId}>
        {[MODE_IIR, MODE_FIR].map((m) => (
          <button
            key={m}
            type="button"
            aria-pressed={value === m}
            onClick={() => onChange(m)}
            data-testid={`${testId}-${m === MODE_FIR ? "fir" : "iir"}`}
          >
            {t(m === MODE_FIR ? "mono.modeFir" : "mono.modeIir")}
          </button>
        ))}
      </div>
    </div>
  );
}

/** A ténylegesen futó mód és késleltetés. `active` / `latencyMs` hiányzik: a motor még nem jelentette. */
function RunningStatus({
  t,
  selected,
  active,
  latencyMs,
  bypassed,
  testId,
}: {
  t: T;
  selected: number;
  active: number | undefined;
  latencyMs: number | undefined;
  bypassed: boolean;
  testId: string;
}) {
  let text: string;
  let warn = "";
  if (bypassed) {
    text = t("mono.rateBypass");
  } else if (active === undefined || latencyMs === undefined) {
    text = t("mono.waiting");
  } else {
    text = t("mono.running", {
      mode: t(active === MODE_FIR ? "mono.modeFir" : "mono.modeIir"),
      ms: Math.round(latencyMs),
    });
    // Átvett beállításnál FIR helyett IIR akkor fut, ha a FIR-példány nem indult el vagy leállt (nem CPU-terhelés miatt)
    if (selected === MODE_FIR && active === MODE_IIR) warn = t("mono.firFallback");
    else if (selected !== active) warn = t("mono.runningDiffers");
  }
  return (
    <div className="flex flex-col gap-1 text-[11px] leading-snug" role="status" data-testid={testId}>
      <p className="m-0 tabular-nums text-ink-muted">{text}</p>
      {warn && <p className="m-0 font-medium text-ink">{warn}</p>}
      {!bypassed && !!latencyMs && <p className="m-0 text-ink-subtle">{t("mono.latencyVideoHint")}</p>}
    </div>
  );
}

/**
 * Mono & Mélyvágás paraméterpanel (F-040): külön mélyvágás- és mono-rész, mindkettő saját IIR/FIR móddal.
 * A subsonic mező közvetlenül Hz-értéket (0, 10..35) küld. A javasolt beállítás akkor aktív, ha a mód, a határ és a
 * keverés is egyezik. Ha a motor nem küld módot (régebbi motor), a módválasztó nem jelenik meg.
 */
export function MonoPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.mono);
  const compare = useDspStore((s) => s.ab.mono);
  const mono = useDspStore((s) => s.monoBass);
  const runtime = useDspStore((s) => s.monoRuntime);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setMono = useDspStore((s) => s.setMono);
  const bypassed = useSystemStore(
    (s) => (s.lastStatus?.sr ?? 0) > 384000 || Boolean(s.lastStatus?.loadAdvisor?.dspBypassed)
  );

  const applyMonoPreset = useDspStore((s) => s.applyMonoPreset);
  const revertMonoPreset = useDspStore((s) => s.revertMonoPreset);
  const setMonoManual = useDspStore((s) => s.setMonoManual);

  const t: T = (key, vars) => translate(lang, key, vars);

  const { mode, subMode } = mono;
  const supported = mode !== undefined && subMode !== undefined;
  const visiblePresets = MONO_PRESETS.filter((p) => supported || p.mode === MODE_IIR);
  const isPresetActive = (p: (typeof MONO_PRESETS)[number]) =>
    (!supported || mode === p.mode) && mono.amount === p.amount && mono.freqHz === p.freqHz;
  const anyPresetActive = visiblePresets.some(isPresetActive);
  const subOn = mono.subsonicHz > 0;
  useRuntimeRefresh(
    supported && (enabled || subOn),
    runtime === null,
    (enabled && mode === MODE_FIR) || (subOn && subMode === MODE_FIR),
    `${enabled}|${mono.subsonicHz}|${mode}|${subMode}`
  );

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
      <QualityNote id="subsonic" />
      <QualityNote id="mono" />

      <div className="flex flex-col gap-2.5 border-t border-border pt-2.5">
        <ParamSelect
          label={t("ctl.monoSubsonic")}
          value={mono.subsonicHz}
          options={MONO_SUB_OPTS.map((o) => ({ value: o.value, label: t(o.key) }))}
          hint={t("mono.subHint")}
          onChange={(subsonicHz) => setMono({ subsonicHz })}
          testId="select-mono-subsonic"
        />
        {supported && (
          <>
            <ModeSelect t={t} value={subMode} onChange={(m) => setMono({ subMode: m })} testId="seg-sub-mode" />
            {subOn && (
              <RunningStatus
                t={t}
                selected={subMode}
                active={runtime?.subModeActive}
                latencyMs={runtime?.subLatencyMs}
                bypassed={bypassed}
                testId="status-sub-mode"
              />
            )}
          </>
        )}
      </div>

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
