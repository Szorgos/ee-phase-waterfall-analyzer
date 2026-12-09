import {
  ModulePanelHeader,
  ParamSelect,
  ParamSlider,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { MaxQualityNote } from "../MaxQualityCard";

const MONO_SUB_OPTS = [
  { value: 0, key: "mono.subOff" },
  { value: 10, key: "mono.sub10" },
  { value: 15, key: "mono.sub15" },
  { value: 20, key: "mono.sub20" },
  { value: 25, key: "mono.sub25" },
  { value: 30, key: "mono.sub30" },
  { value: 35, key: "mono.sub35" },
] as const;

/**
 * Javasolt beállítások. Zenehallgatás: a hallható mély érintetlen, a lemezről vagy a felvételből jövő
 * hallhatatlan mélyzörej és a sztereó mélyek szétszóródása nélkül. Bakelit: a lemezjátszó dübörgése (rumble) ellen
 * erősebb vágás, és a bakelitvágásnál szokásos módon 150 Hz-ig mono basszus (a tű függőleges mozgásából eredő zaj ellen).
 */
const MONO_PRESETS = [
  { id: "music", key: "mono.presetMusic", subsonicHz: 15, amount: 100, freqHz: 80 },
  { id: "vinyl", key: "mono.presetVinyl", subsonicHz: 25, amount: 100, freqHz: 150 },
] as const;

/**
 * Mono & Mélyvágás paraméterpanel (F-040): A/B + javasolt beállítások + 3 paraméter.
 * A subsonic mező közvetlenül Hz-értéket (0, 10..35) küld. A javasolt beállítás akkor aktív, ha mindhárom érték egyezik.
 */
export function MonoPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.mono);
  const compare = useDspStore((s) => s.ab.mono);
  const mono = useDspStore((s) => s.monoBass);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setMono = useDspStore((s) => s.setMono);

  const t = (key: string) => translate(lang, key);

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
      <MaxQualityNote id="subsonic" />
      <MaxQualityNote id="mono" />

      <div className="flex flex-col gap-1.5">
        <span className="text-[11px] font-medium text-ink-muted">{t("mono.presets")}</span>
        <div className="flex flex-col gap-1">
          {MONO_PRESETS.map((p) => {
            const active =
              mono.subsonicHz === p.subsonicHz && mono.amount === p.amount && mono.freqHz === p.freqHz;
            return (
              <button
                key={p.id}
                type="button"
                className={`aq-btn justify-between ${active ? "aq-btn-primary" : ""}`}
                aria-pressed={active}
                onClick={() => setMono({ subsonicHz: p.subsonicHz, amount: p.amount, freqHz: p.freqHz })}
                data-testid={`btn-mono-preset-${p.id}`}
              >
                <span>{t(p.key)}</span>
                <span className="tabular-nums opacity-70">
                  {p.subsonicHz} Hz · mono {p.freqHz} Hz
                </span>
              </button>
            );
          })}
        </div>
      </div>

      <div className="flex flex-col gap-2.5 border-t border-border pt-2.5">
        <ParamSelect
          label={t("ctl.monoSubsonic")}
          value={mono.subsonicHz}
          options={MONO_SUB_OPTS.map((o) => ({ value: o.value, label: t(o.key) }))}
          onChange={(subsonicHz) => setMono({ subsonicHz })}
          testId="select-mono-subsonic"
        />
        <ParamSlider
          label={t("ctl.monoAmount")}
          value={mono.amount}
          min={0}
          max={100}
          step={1}
          unit="%"
          hint={t("ctl.monoAmountHint")}
          onChange={(amount) => setMono({ amount })}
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
          onChange={(freqHz) => setMono({ freqHz })}
          testId="input-mono-freq"
        />
      </div>
    </section>
  );
}
