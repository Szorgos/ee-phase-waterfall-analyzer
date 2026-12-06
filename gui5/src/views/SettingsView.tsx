import { ArrowLeft, Globe, Palette, Settings2 } from "lucide-react";
import { LANG_LIST, stripLeadingDecorativeSymbol, translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { THEME_OPTIONS, type ButtonStyle, type ThemePreference } from "@/theme/themes";
import type { ViewSlots } from "@/types/layout";
import { changeLanguageAndSync, switchToClassicUi } from "@/ws/session";

function SettingsStage() {
  const lang = useAppStore((s) => s.lang);
  const themePref = useAppStore((s) => s.themePref);
  const buttonStyle = useAppStore((s) => s.buttonStyle);
  const setThemePref = useAppStore((s) => s.setThemePref);
  const setButtonStyle = useAppStore((s) => s.setButtonStyle);

  const t = (key: string) => translate(lang, key);
  const darkThemes = THEME_OPTIONS.filter((item) => item.mode === "dark");
  const lightThemes = THEME_OPTIONS.filter((item) => item.mode === "light");

  return (
    <div className="flex flex-col gap-4 max-w-3xl">
      <section className="rounded-md border border-border bg-surface-1 p-5 shadow-[var(--shadow-panel)]">
        <div className="flex items-center gap-2 mb-4">
          <Palette size={16} className="text-accent-text" aria-hidden="true" />
          <h1 className="m-0 text-[15px] font-semibold text-ink">{t("pref.appearance")}</h1>
        </div>

        <div className="flex flex-col gap-3">
          <div className="flex items-center justify-between gap-4">
            <label htmlFor="ui5-theme-select" className="text-[13px] text-ink">
              {t("ui5.themeFamily")}
            </label>
            <select
              id="ui5-theme-select"
              className="aq-select min-w-[240px]"
              value={themePref}
              onChange={(e) => setThemePref(e.target.value as ThemePreference)}
            >
              <option value="system">{stripLeadingDecorativeSymbol(t("theme.system"))}</option>
              <optgroup label={stripLeadingDecorativeSymbol(t("theme.groupDark"))}>
                {darkThemes.map((item) => (
                  <option key={item.id} value={item.id}>
                    {stripLeadingDecorativeSymbol(t(item.i18nKey))}
                  </option>
                ))}
              </optgroup>
              <optgroup label={stripLeadingDecorativeSymbol(t("theme.groupLight"))}>
                {lightThemes.map((item) => (
                  <option key={item.id} value={item.id}>
                    {stripLeadingDecorativeSymbol(t(item.i18nKey))}
                  </option>
                ))}
              </optgroup>
            </select>
          </div>

          <div className="flex items-center justify-between gap-4">
            <label htmlFor="ui5-btn-select" className="text-[13px] text-ink">
              {t("pref.btnStyle")}
            </label>
            <select
              id="ui5-btn-select"
              className="aq-select min-w-[240px]"
              value={buttonStyle}
              onChange={(e) => setButtonStyle(e.target.value as ButtonStyle)}
            >
              <option value="metal">{t("pref.btnMetal")}</option>
              <option value="flat">{t("pref.btnFlat")}</option>
            </select>
          </div>

          <div className="flex items-center justify-between gap-4">
            <label htmlFor="ui5-lang-select" className="flex items-center gap-1.5 text-[13px] text-ink">
              <Globe size={14} className="text-ink-muted" aria-hidden="true" />
              <span>{t("ui5.language")}</span>
            </label>
            <select
              id="ui5-lang-select"
              className="aq-select min-w-[240px]"
              value={lang}
              onChange={(e) => changeLanguageAndSync(e.target.value as LangCode)}
            >
              {LANG_LIST.map((item) => (
                <option key={item.code} value={item.code}>
                  {item.nativeName}
                </option>
              ))}
            </select>
          </div>

          <div className="flex items-center justify-between gap-4 pt-2 border-t border-border">
            <span className="text-[13px] text-ink">{t("ui5.layoutLabel")}</span>
            <span className="font-mono text-[12px] text-ink-muted">{t("ui5.layoutInspektor")}</span>
          </div>
        </div>
      </section>

      <section className="rounded-md border border-border bg-surface-1 p-5 shadow-[var(--shadow-panel)]">
        <div className="flex items-center gap-2 mb-2">
          <Settings2 size={16} className="text-accent-text" aria-hidden="true" />
          <h2 className="m-0 text-[14px] font-semibold text-ink">{t("ui5.betaLabel")}</h2>
        </div>
        <p className="m-0 mb-3 text-[12px] text-ink-muted">{t("ui5.backToClassicHint")}</p>
        <div className="flex items-center gap-2 flex-wrap">
          <button
            type="button"
            className="aq-btn aq-btn-primary"
            onClick={switchToClassicUi}
          >
            <ArrowLeft size={14} aria-hidden="true" />
            <span>{t("ui5.backToClassic")}</span>
          </button>
        </div>
      </section>
    </div>
  );
}

export function buildSettingsViewSlots(): ViewSlots {
  return {
    stage: <SettingsStage />,
  };
}
