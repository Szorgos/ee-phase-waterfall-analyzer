import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePiStore } from "@/store/piStore";
import type { DisplayModePref } from "@/utils/displayMode";
import { PI_ELEMENTS, PI_PRESETS, presetOf, type PiPreset } from "@/utils/piLayout";

/**
 * A Pi-nézet elrendezése: előre megadott elrendezés + elemenként kapcsolható részek. Ugyanez a komponens jelenik meg
 * a Pi-nézet fogaskerekes paneljén (`touch`: 48 px-es sorok) és az asztali Beállítások → Általános oldalon.
 * A választás azonnal mentődik (utils/piLayout.ts), a Pi-nézet újratöltés nélkül követi.
 */
export function PiLayoutSettings({ touch = false }: { touch?: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const layout = usePiStore((s) => s.layout);
  const setPreset = usePiStore((s) => s.setPreset);
  const setElement = usePiStore((s) => s.setElement);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const preset = presetOf(layout);

  return (
    <div className={`aq-pi-settings${touch ? " aq-pi-settings-touch" : ""}`} data-testid="pi-layout-settings">
      <div className="aq-pi-settings-row">
        <span className="aq-pi-settings-label" id="pi-layout-label">
          {t("pi.layout")}
        </span>
        <SegmentedControl<PiPreset | "custom">
          ariaLabel={t("pi.layout")}
          className="aq-seg-wrap aq-pi-preset-seg"
          value={preset}
          onChange={(p) => {
            if (p !== "custom") setPreset(p);
          }}
          options={PI_PRESETS.map((p) => ({ value: p, label: t(`pi.preset.${p}`), testId: `pi-preset-${p}` }))}
        />
        {preset === "custom" && (
          <span className="aq-pi-settings-hint" data-testid="pi-preset-custom">
            {t("pi.preset.custom")}
          </span>
        )}
      </div>
      <div className="aq-pi-settings-checks">
        {PI_ELEMENTS.map((el) => (
          <label key={el} className="aq-pi-check">
            <input
              type="checkbox"
              className="accent-accent"
              checked={layout[el]}
              onChange={(e) => setElement(el, e.target.checked)}
              data-testid={`pi-el-${el}`}
            />
            <span>
              <span className="aq-pi-check-name">{t(`pi.el.${el}`)}</span>
              {el === "controls" && <span className="aq-pi-settings-hint">{t("pi.el.controlsHint")}</span>}
            </span>
          </label>
        ))}
      </div>
      <p className="aq-pi-settings-hint">{t("pi.swipeHint")}</p>
    </div>
  );
}

/** Kis kijelző / Automatikus / Asztali választó (az asztali Beállításokhoz). */
export function DisplayModeSettings() {
  const lang = useAppStore((s) => s.lang);
  const pref = useAppStore((s) => s.displayModePref);
  const mode = useAppStore((s) => s.displayMode);
  const setPref = useAppStore((s) => s.setDisplayModePref);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  return (
    <div className="flex flex-col gap-1.5" data-testid="settings-display-mode">
      <SegmentedControl<DisplayModePref>
        ariaLabel={t("pi.mode.title")}
        value={pref}
        onChange={setPref}
        options={[
          { value: "auto", label: t("pi.mode.auto"), testId: "settings-display-auto" },
          { value: "pi", label: t("pi.mode.pi"), testId: "settings-display-pi" },
          { value: "desktop", label: t("pi.mode.desktop"), testId: "settings-display-desktop" },
        ]}
      />
      <div className="text-[11px] text-ink-muted" data-testid="settings-display-now">
        {mode === "pi" ? t("pi.mode.nowPi") : t("pi.mode.nowDesktop")}
      </div>
      <div className="text-[11px] text-ink-muted">{t("pi.mode.hint")}</div>
    </div>
  );
}
