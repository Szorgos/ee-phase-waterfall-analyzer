import { useId, useState } from "react";
import { NumberField } from "@/components/NumberField";
import { ModulePanelHeader, ParamSelect } from "@/components/ParamControls";
import { sliderReset } from "@/components/sliderReset";
import {
  hasSubsonic1HzCap,
  isSubsonicOn,
  SUBSONIC_DEFAULT_HZ,
  SUBSONIC_MAX_HZ,
  SUBSONIC_MIN_HZ,
} from "@/dsp/subsonic";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { QualityNote } from "../SoundQualityCard";
import { MODE_FIR, ModeSelect, RunningStatus, useDspRateBypassed, useRuntimeRefresh, type T } from "./filterModeUi";

/** Az 1 Hz-es lépést nem ismerő motor választója. */
const LEGACY_OPTS = [
  { value: 0, key: "mono.subOff" },
  { value: 10, key: "mono.sub10" },
  { value: 15, key: "mono.sub15" },
  { value: 20, key: "mono.sub20" },
  { value: 25, key: "mono.sub25" },
  { value: 30, key: "mono.sub30" },
  { value: 35, key: "mono.sub35" },
] as const;

/**
 * S2c: a vágás 1 Hz-es lépésben („subsonic_1hz” képességű motornál), 10–60 Hz-es csúszkával és számmezővel. A csúszka
 * húzás közben csak a kijelzett értéket mozgatja; a motornak elengedéskor (egér, érintés, billentyű felengedése vagy a
 * fókusz elhagyása) megy ki, mert minden értékváltás a FIR-ágon rövid elhalkítással jár. A számmező csak tartományon
 * belüli, kész számot küld (Enter / elhagyás, vagy érvényes gépelés).
 */
function FrequencyControl({ t, value, onCommit }: { t: T; value: number; onCommit: (hz: number) => void }) {
  const id = useId();
  const [draft, setDraft] = useState<number | null>(null);
  const shown = draft ?? value;
  const commit = () => {
    if (draft === null) return;
    setDraft(null);
    if (draft !== value) onCommit(draft);
  };
  return (
    <div className="flex flex-col gap-1.5" data-testid="subsonic-1hz">
      <div className="flex flex-col gap-1">
        <div className="flex items-center justify-between gap-2 text-[12px]">
          <label htmlFor={id} className="text-ink-muted leading-tight">
            {t("mono.subFreq")}
          </label>
          <span className="font-mono text-[11px] font-semibold text-accent-text tabular-nums" data-testid="subsonic-shown">
            {shown} Hz
          </span>
        </div>
        <div className="flex items-center gap-2">
          <input
            type="range"
            min={SUBSONIC_MIN_HZ}
            max={SUBSONIC_MAX_HZ}
            step={1}
            value={shown}
            onChange={(e) => setDraft(Number(e.target.value))}
            onPointerUp={commit}
            onKeyUp={commit}
            onBlur={commit}
            className="aq-range flex-1 min-w-0"
            aria-label={t("mono.subFreq")}
            {...sliderReset(t, `${SUBSONIC_DEFAULT_HZ} Hz`, () => {
              setDraft(null);
              if (value !== SUBSONIC_DEFAULT_HZ) onCommit(SUBSONIC_DEFAULT_HZ);
            })}
            data-testid="range-mono-subsonic"
          />
          <NumberField
            id={id}
            min={SUBSONIC_MIN_HZ}
            max={SUBSONIC_MAX_HZ}
            step={1}
            value={value}
            format={(v) => String(Math.round(v))}
            onChange={(v) => onCommit(Math.round(v))}
            className="aq-num-input w-[74px] shrink-0"
            data-testid="input-mono-subsonic"
          />
        </div>
      </div>
      <p className="m-0 text-[11px] leading-snug text-ink-subtle">{t("mono.subHint1hz")}</p>
    </div>
  );
}

/**
 * Mélyvágás: a DSP-lánc saját sora (2026-12-28, a tulajdonos: „Igen, külön sort”). A motornak a `set_mono` üzenet
 * `subsonic` mezője megy: 0 = ki, „subsonic_1hz” képességgel 10..60 (1 Hz-es lépés), régebbi motornál 10..35 a
 * választóból. Kikapcsolva a frekvencia előre beállítható, bekapcsoláskor szólal meg. Ha a motor nem küld módot
 * (régebbi motor), a módválasztó nem jelenik meg.
 */
export function SubsonicPanel() {
  const lang = useAppStore((s) => s.lang);
  const on = useDspStore(isSubsonicOn);
  const mono = useDspStore((s) => s.monoBass);
  const lastHz = useDspStore((s) => s.subsonicLastHz);
  const runtime = useDspStore((s) => s.monoRuntime);
  const sub1Hz = useDspStore((s) => hasSubsonic1HzCap(s.caps));
  // A motorban nincs külön A/B: bekapcsolt Mono mellett a Mono „Eredeti” állása a mélyvágást is kihagyja
  const monoOriginal = useDspStore((s) => s.modules.mono && s.ab.mono);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setSubsonicHz = useDspStore((s) => s.setSubsonicHz);
  const setMono = useDspStore((s) => s.setMono);
  const bypassed = useDspRateBypassed();
  const t: T = (key, vars) => translate(lang, key, vars);

  const { subMode } = mono;
  const supported = mono.mode !== undefined && subMode !== undefined;
  useRuntimeRefresh(supported && on, runtime === null, subMode === MODE_FIR, `${mono.subsonicHz}|${subMode}`);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-subsonic">
      <ModulePanelHeader
        title={t("ctl.monoSubsonic")}
        enabled={on}
        onToggle={(next) => setModuleEnabled("subsonic", next)}
        testIdPrefix="subsonic"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("sub.desc")}</p>
      <QualityNote id="subsonic" />

      {sub1Hz ? (
        <FrequencyControl t={t} value={on ? mono.subsonicHz : lastHz} onCommit={setSubsonicHz} />
      ) : (
        <ParamSelect
          label={t("mono.subFreq")}
          value={mono.subsonicHz}
          options={LEGACY_OPTS.map((o) => ({ value: o.value, label: t(o.key) }))}
          hint={t("mono.subHint")}
          onChange={(subsonicHz) => setMono({ subsonicHz })}
          testId="select-mono-subsonic"
        />
      )}

      {supported && (
        <>
          <ModeSelect t={t} value={subMode} onChange={(m) => setMono({ subMode: m })} testId="seg-sub-mode" />
          <p className="m-0 text-[11px] leading-snug text-ink-subtle">{t("mono.modeHint")}</p>
          {on && (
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
      {on && monoOriginal && (
        <p className="m-0 text-[11px] font-medium leading-snug text-ink" role="status" data-testid="subsonic-ab-note">
          {t("sub.abOriginal")}
        </p>
      )}
    </section>
  );
}
