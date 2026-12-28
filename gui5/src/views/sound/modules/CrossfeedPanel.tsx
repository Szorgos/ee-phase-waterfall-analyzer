import { ModulePanelHeader, ParamSlider } from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_CROSSFEED, useDspStore } from "@/store/dspStore";

const CF_PRESETS = [
  { id: 0, key: "cf.bauer", fcut: 700, feed: 4.5 },
  { id: 1, key: "cf.meier", fcut: 650, feed: 9.5 },
  { id: 2, key: "cf.studio", fcut: 600, feed: 3.5 },
] as const;

/**
 * Crossfeed paraméterpanel (F-034).
 */
export function CrossfeedPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.crossfeed);
  const crossfeed = useDspStore((s) => s.crossfeed);
  const preset = useDspStore((s) => s.crossfeedPreset);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const applyCrossfeedPreset = useDspStore((s) => s.applyCrossfeedPreset);
  const revertCrossfeedPreset = useDspStore((s) => s.revertCrossfeedPreset);
  const setCrossfeedManual = useDspStore((s) => s.setCrossfeedManual);

  const t = (key: string) => translate(lang, key);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-crossfeed">
      <ModulePanelHeader
        title={t("cf.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("crossfeed", next)}
        testIdPrefix="cf"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("cf.desc")}</p>

      <div className="flex flex-col gap-1.5">
        <span className="text-[11px] font-medium text-ink-muted">{t("cf.presets")}</span>
        <div className="flex flex-col gap-1">
          {CF_PRESETS.map((p) => (
            <button
              key={p.id}
              type="button"
              className={`aq-btn justify-start ${preset === p.id ? "aq-btn-primary" : ""}`}
              aria-pressed={preset === p.id}
              // Az aktív gomb kikapcsol: vissza a megnyomás előtti állapotra (5.1.1)
              onClick={() =>
                preset === p.id ? revertCrossfeedPreset() : applyCrossfeedPreset(p.id, { fcut: p.fcut, feed: p.feed })
              }
              data-testid={`btn-cf-preset-${p.id}`}
            >
              {t(p.key)}
            </button>
          ))}
        </div>
      </div>

      <div className="flex flex-col gap-2.5 border-t border-border pt-2.5 e2-mod-params">
        <ParamSlider
          label={t("ctl.cfFcut")}
          value={crossfeed.fcut}
          def={DEFAULT_CROSSFEED.fcut}
          min={300}
          max={2000}
          step={1}
          unit="Hz"
          hint={t("ctl.cfFcutHint")}
          onChange={(fcut) => setCrossfeedManual({ fcut })}
          testId="input-cf-fcut"
        />
        <ParamSlider
          label={t("ctl.cfFeed")}
          value={crossfeed.feed}
          def={DEFAULT_CROSSFEED.feed}
          min={1}
          max={15}
          step={0.1}
          unit="dB"
          hint={t("ctl.cfFeedHint")}
          onChange={(feed) => setCrossfeedManual({ feed })}
          testId="input-cf-feed"
        />
      </div>
    </section>
  );
}
