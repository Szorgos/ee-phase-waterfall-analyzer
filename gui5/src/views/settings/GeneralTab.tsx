import { useState } from "react";
import {
  Activity,
  ArrowLeft,
  Bug,
  Download,
  FileText,
  Globe,
  Image as ImageIcon,
  LayoutPanelLeft,
  Monitor,
  Palette,
  Power,
  Radio,
  RefreshCw,
  RotateCcw,
  Settings2,
  Smartphone,
  Tablet,
} from "lucide-react";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { DisplayModeSettings, PiLayoutSettings } from "@/components/PiLayoutSettings";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { LANG_LIST, stripLeadingDecorativeSymbol, translate, type LangCode } from "@/i18n";
import {
  isRtlDocument,
  useInspectorDockStore,
  visualSideToDock,
  type InspectorDock,
} from "@/store/inspectorDockStore";
import { useAppStore } from "@/store/appStore";
import { useSystemStore, type CloseActionPref } from "@/store/systemStore";
import { THEME_OPTIONS, type ButtonStyle, type ThemePreference } from "@/theme/themes";
import { setCoverOnlineEnabled, useCoverOnlineEnabled } from "@/utils/coverSearch";
import type { GfxMode } from "@/utils/hostEnv";
import {
  currentVersion,
  fetchLatestRelease,
  fetchReleaseNotes,
  isNewer,
  readUpdAuto,
  runAutoUpdateCheck,
  writeUpdAuto,
} from "@/utils/updateCheck";
import { changeLanguageAndSync, switchToClassicUi } from "@/ws/session";

/**
 * Beállítások → Általános fül (F-078, F-079 + Megjelenés/Nyelv/Béta):
 * - Megjelenés (18 téma + Rendszer, Gombstílus, Grafika: Teljes / Alacsony, 23 nyelv)
 * - Indítási visszaállítás (`restore_mode`) és Ablak bezárásakor (`localStorage["aqulify_close_action"]`)
 * - Frissítések (`update_auto`, `update_check`, F-022 távoli tiltás)
 * - Hibajelentés (`set_audio_opts` részleges toggle, Mit küld?, Hibát jelentek, Napló)
 * - Távirányító & Távoli gép + 4.0 visszaváltás
 */
export function GeneralTab({
  readOnly,
  isRemote,
  offline = false,
}: {
  readOnly: boolean;
  isRemote: boolean;
  offline?: boolean;
}) {
  const lang = useAppStore((s) => s.lang);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const themePref = useAppStore((s) => s.themePref);
  const buttonStyle = useAppStore((s) => s.buttonStyle);
  const setThemePref = useAppStore((s) => s.setThemePref);
  const setButtonStyle = useAppStore((s) => s.setButtonStyle);
  const gfxMode = useAppStore((s) => s.gfxMode);
  const gfxSource = useAppStore((s) => s.gfxSource);
  const setGfxMode = useAppStore((s) => s.setGfxMode);
  const playerLevelMeter = useAppStore((s) => s.playerLevelMeter);
  const setPlayerLevelMeter = useAppStore((s) => s.setPlayerLevelMeter);
  const dock = useInspectorDockStore((s) => s.dock);
  const setDock = useInspectorDockStore((s) => s.setDock);

  const audioOpts = useSystemStore((s) => s.audioOpts);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const restoreState = useSystemStore((s) => s.restoreState);
  const closePref = useSystemStore((s) => s.closePref);
  const setClosePref = useSystemStore((s) => s.setClosePref);
  const sendRestoreMode = useSystemStore((s) => s.sendRestoreMode);
  const sendErrorReportToggle = useSystemStore((s) => s.sendErrorReportToggle);
  const openModal = useSystemStore((s) => s.openModal);
  const openErrorReport = useSystemStore((s) => s.openErrorReport);
  const showToast = useSystemStore((s) => s.showToast);

  const [updAuto, setUpdAuto] = useState(readUpdAuto);
  const coverOnline = useCoverOnlineEnabled();
  const [updChecking, setUpdChecking] = useState(false);
  const reducedMotion = useReducedMotion();

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const darkThemes = THEME_OPTIONS.filter((item) => item.mode === "dark");
  const lightThemes = THEME_OPTIONS.filter((item) => item.mode === "light");
  const updateAvail = lastStatus?.update_available;
  const gfxModeName = gfxMode === "low" ? t("pref.gfxLow") : t("pref.gfxFull");
  const rtl = lang === "he" || isRtlDocument();
  const dockRightVal = visualSideToDock("right", rtl);
  const dockLeftVal = visualSideToDock("left", rtl);

  const handleToggleUpdAuto = (enabled: boolean) => {
    setUpdAuto(enabled);
    writeUpdAuto(enabled);
    if (enabled) void runAutoUpdateCheck();
  };

  const handleManualUpdateCheck = async () => {
    if (isRemote || updChecking) return;
    setUpdChecking(true);
    try {
      const release = await fetchLatestRelease();
      const current = currentVersion();
      if (isNewer(release.ver, current)) {
        // Háttérben indul, hogy lassú hálózaton se tartsa fel a frissítési ablak megnyitását
        void fetchReleaseNotes(release.tag);
        showToast(t("upd.available", { ver: release.ver }), "ok");
        openModal("update");
      } else {
        showToast(t("upd.upToDate", { ver: current }), "info");
      }
    } catch {
      showToast(t("upd.failed"), "warn");
    } finally {
      setUpdChecking(false);
    }
  };

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] max-w-4xl" data-testid="settings-tab-general">
      {/* V3 4. lépés – Megjelenés kártyás (bento) elrendezés */}
      <div className="grid grid-cols-1 md:grid-cols-2 gap-[var(--gap-bento,12px)]" data-testid="settings-appearance-grid">
        {/* Témacsalád, gombstílus és nyelv */}
        <Card className="flex flex-col gap-3 text-[12px]">
          <div className="flex items-center gap-2">
            <Palette size={15} className="text-accent" aria-hidden="true" />
            <h2 className="m-0 text-[14px] font-semibold text-ink">{t("pref.appearance")}</h2>
          </div>

          <div className="flex flex-col gap-3">
            <label htmlFor="ui5-theme-select" className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("ui5.themeFamily")}</span>
              <select
                id="ui5-theme-select"
                className="aq-select w-full"
                value={themePref}
                onChange={(e) => setThemePref(e.target.value as ThemePreference)}
                data-testid="settings-theme-select"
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
            </label>

            <label htmlFor="ui5-btn-select" className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("pref.btnStyle")}</span>
              <select
                id="ui5-btn-select"
                className="aq-select w-full"
                value={buttonStyle}
                onChange={(e) => setButtonStyle(e.target.value as ButtonStyle)}
                data-testid="settings-btn-style"
              >
                <option value="metal">{t("pref.btnMetal")}</option>
                <option value="flat">{t("pref.btnFlat")}</option>
              </select>
            </label>

            <label htmlFor="ui5-lang-select" className="flex flex-col gap-1">
              <span className="flex items-center gap-1.5 text-ink-muted">
                <Globe size={13} aria-hidden="true" />
                <span>{t("ui5.language")}</span>
              </span>
              <select
                id="ui5-lang-select"
                className="aq-select w-full"
                value={lang}
                onChange={(e) => changeLanguageAndSync(e.target.value as LangCode)}
                data-testid="settings-lang-select"
              >
                {LANG_LIST.map((item) => (
                  <option key={item.code} value={item.code}>
                    {item.nativeName}
                  </option>
                ))}
              </select>
            </label>
          </div>
        </Card>

        {/* Grafika és Mozgás csökkentése (R22) */}
        <Card className="flex flex-col gap-3 text-[12px]">
          <div className="flex items-center gap-2">
            <Monitor size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("pref.gfxAndMotion")}</h3>
          </div>

          {/* R22 – Alacsony grafika: kézi kapcsoló; a felirat a tényleges állapotot mondja (telepítői alapérték is) */}
          <div className="flex flex-col gap-1.5" data-testid="settings-gfx">
            <div className="flex flex-wrap items-center justify-between gap-2">
              <span className="font-medium text-ink" id="settings-gfx-label">
                {t("pref.gfx")}
              </span>
              <SegmentedControl<GfxMode>
                ariaLabel={t("pref.gfx")}
                value={gfxMode}
                onChange={setGfxMode}
                options={[
                  { value: "full", label: t("pref.gfxFull"), testId: "settings-gfx-full" },
                  { value: "low", label: t("pref.gfxLow"), testId: "settings-gfx-low" },
                ]}
              />
            </div>
            <div className="text-[11px] text-ink-muted" data-testid="settings-gfx-now">
              {gfxSource === "installer"
                ? t("pref.gfxNowInstaller", { mode: gfxModeName })
                : t("pref.gfxNow", { mode: gfxModeName })}
            </div>
            <div className="text-[11px] text-ink-muted">{t("pref.gfxHint")}</div>
          </div>

          {/* Rendszer-beállítás: csak kiírja a tényleges prefers-reduced-motion állapotot (nem interaktív gomb) */}
          <div className="flex flex-col gap-1 pt-2.5 border-t border-border">
            <div className="font-medium text-ink">{t("pref.motion")}</div>
            <div className="text-[11px] text-ink-muted" data-testid="settings-motion-now">
              {reducedMotion ? t("pref.motionOn") : t("pref.motionOff")}
            </div>
            <div className="text-[11px] text-ink-muted">{t("pref.motionHint")}</div>
          </div>
        </Card>

        {/* Oldalsáv helye (V3 1b – közös beállítás minden nézetre) */}
        <Card className="flex flex-col gap-3 text-[12px]" data-testid="settings-inspector-dock">
          <div className="flex items-center gap-2">
            <LayoutPanelLeft size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink" id="settings-inspector-dock-label">
              {t("dock.title")}
            </h3>
          </div>
          <SegmentedControl<InspectorDock>
            ariaLabel={t("dock.title")}
            value={dock}
            onChange={(next) => setDock(next, true)}
            options={[
              { value: dockRightVal, label: t("dock.right"), testId: "settings-inspector-dock-right" },
              { value: dockLeftVal, label: t("dock.left"), testId: "settings-inspector-dock-left" },
              { value: "bottom", label: t("dock.bottom"), testId: "settings-inspector-dock-bottom" },
            ]}
          />
          <div className="text-[11px] text-ink-muted" data-testid="settings-inspector-dock-narrow-hint">
            {t("dock.narrowHint")}
          </div>
        </Card>

        {/* Lejátszósáv-szintcsík (3c) és Online borítókeresés */}
        <Card className="flex flex-col gap-3 text-[12px]">
          <div className="flex items-center gap-2">
            <Activity size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("pref.playerExtras")}</h3>
          </div>

          {/* V3 3c: kompakt sztereó szintcsík a lejátszósávban (alapból ki, R5) */}
          <label className="flex items-start gap-2.5 cursor-pointer">
            <input
              type="checkbox"
              className="mt-0.5"
              checked={playerLevelMeter}
              onChange={(e) => setPlayerLevelMeter(e.target.checked)}
              data-testid="settings-player-level-meter"
            />
            <div>
              <div className="font-medium text-ink">{t("pref.playerLevelMeter")}</div>
              <div className="text-[11px] text-ink-muted">{t("pref.playerLevelMeterHint")}</div>
            </div>
          </label>

          {/* Online borítókeresés (alapból KI): csak ez a felület kérdez, a motor nem */}
          <label className="flex items-start gap-2.5 cursor-pointer pt-2.5 border-t border-border">
            <input
              type="checkbox"
              className="mt-0.5"
              checked={coverOnline}
              onChange={(e) => setCoverOnlineEnabled(e.target.checked)}
              data-testid="settings-cover-online"
            />
            <div>
              <div className="flex items-center gap-1.5 font-medium text-ink">
                <ImageIcon size={13} className="text-ink-muted" aria-hidden="true" />
                <span>{t("covsrch.toggle")}</span>
              </div>
              <div className="text-[11px] text-ink-muted">{t("covsrch.hint")}</div>
            </div>
          </label>
        </Card>

        {/* Kis kijelző (Pi) nézet: a nézet választása és az elrendezése (terv-pi-kis-kijelzo-2026-12-21) */}
        <Card className="flex flex-col gap-3 text-[12px] md:col-span-2" data-testid="settings-pi">
          <div className="flex items-center gap-2">
            <Tablet size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("pi.mode.title")}</h3>
          </div>
          <DisplayModeSettings />
          <div className="pt-2.5 border-t border-border">
            <PiLayoutSettings />
          </div>
        </Card>
      </div>

      {/* Indításkor (restore_mode) és ablak bezárásakor (F-078) */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <RotateCcw size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("restore.section")}</h3>
        </div>

        <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("restore.setting")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly || isRemote}
              value={restoreState.mode}
              onChange={(e) =>
                sendRestoreMode(
                  e.target.value as "ask" | "always" | "never",
                  restoreState.parts
                )
              }
              data-testid="settings-restore-mode"
            >
              <option value="ask">{t("restore.optAsk")}</option>
              <option value="always">{t("restore.optAlways")}</option>
              <option value="never">{t("restore.optNever")}</option>
            </select>
          </label>

          <label className="flex flex-col gap-1">
            <span className="flex items-center gap-1 text-ink-muted">
              <Power size={12} aria-hidden="true" />
              <span>{t("close.setting")}</span>
            </span>
            <select
              className="aq-select w-full"
              value={closePref}
              onChange={(e) => setClosePref(e.target.value as CloseActionPref)}
              data-testid="settings-close-action"
            >
              <option value="ask">{t("close.optAsk")}</option>
              <option value="tray">{t("close.optTray")}</option>
              <option value="quit">{t("close.optQuit")}</option>
            </select>
          </label>
        </div>

        <div className="flex flex-wrap items-center gap-4 pt-1">
          <span className="text-ink-muted">{t("restore.partsSetting")}</span>
          {(["chain", "multi", "audio"] as const).map((part) => (
            <label key={part} className="flex items-center gap-1.5 cursor-pointer">
              <input
                type="checkbox"
                disabled={readOnly || isRemote}
                checked={restoreState.parts[part]}
                onChange={(e) =>
                  sendRestoreMode(restoreState.mode, {
                    ...restoreState.parts,
                    [part]: e.target.checked,
                  })
                }
              />
              <span>{t(`restore.${part}`)}</span>
            </label>
          ))}
        </div>
      </Card>

      {/* Frissítések (F-078) */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Download size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("upd.section")}</h3>
          </div>
          <span className="font-mono text-[11px] text-ink-subtle">
            {engineVersion ? `v${engineVersion}` : ""}
          </span>
        </div>

        <label className="flex items-start gap-2.5 cursor-pointer">
          <input
            type="checkbox"
            className="mt-0.5"
            disabled={isRemote}
            checked={updAuto}
            onChange={(e) => handleToggleUpdAuto(e.target.checked)}
            data-testid="settings-update-auto"
          />
          <div>
            <div className="font-medium text-ink">{t("upd.auto")}</div>
            <div className="text-[11px] text-ink-muted">{t("upd.autoHint")}</div>
          </div>
        </label>

        <div className="aq-eqbtns">
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={offline || isRemote || updChecking}
            aria-disabled={offline || isRemote || updChecking || undefined}
            onClick={handleManualUpdateCheck}
            data-testid="btn-update-check"
          >
            <RefreshCw size={12} aria-hidden="true" />
            <span>{updChecking ? t("upd.checking") : t("upd.checkNow")}</span>
          </button>

          {updateAvail?.ver && (
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[28px] text-[12px]"
              onClick={() => openModal("update")}
            >
              <Download size={12} aria-hidden="true" />
              <span>{t("upd.available", { ver: updateAvail.ver })}</span>
            </button>
          )}
        </div>
      </Card>

      {/* Hibajelentés és napló (F-079) */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <Bug size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("er.section")}</h3>
        </div>

        <label className="flex items-start gap-2.5 cursor-pointer">
          <input
            type="checkbox"
            className="mt-0.5"
            disabled={readOnly}
            checked={Boolean(audioOpts.errorReports)}
            onChange={(e) => sendErrorReportToggle(e.target.checked)}
            data-testid="settings-er-toggle"
          />
          <div>
            <div className="font-medium text-ink">{t("er.setting")}</div>
            <div className="text-[11px] text-ink-muted">{t("er.privacyShort")}</div>
          </div>
        </label>

        <div className="aq-eqbtns">
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openErrorReport("manual")}
            data-testid="btn-settings-report-bug"
          >
            <Bug size={12} aria-hidden="true" />
            <span>{t("er.reportBtn")}</span>
          </button>
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openErrorReport("previewOnly")}
          >
            <span>{t("er.whatSends")}</span>
          </button>
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openErrorReport("log")}
            data-testid="btn-settings-error-log"
          >
            <FileText size={12} aria-hidden="true" />
            <span>{t("er.logBtn")}</span>
          </button>
        </div>
      </Card>

      {/* Távirányító, Távoli gép és az 5.0-s felület */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <Settings2 size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ui5.interfaceLabel")}</h3>
        </div>
        <p className="m-0 text-ink-muted">{t("ui5.backToClassicHint")}</p>
        <div className="aq-eqbtns">
          <button
            type="button"
            className="aq-btn h-[30px] text-[12px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("remote")}
          >
            <Smartphone size={13} aria-hidden="true" />
            <span>{t("remote.btn")}</span>
          </button>
          <button
            type="button"
            className="aq-btn h-[30px] text-[12px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("targetPair")}
          >
            <Radio size={13} aria-hidden="true" />
            <span>{t("target.modalTitle")}</span>
          </button>
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[30px] text-[12px]"
            onClick={switchToClassicUi}
          >
            <ArrowLeft size={13} aria-hidden="true" />
            <span>{t("ui5.backToClassic")}</span>
          </button>
        </div>
      </Card>
    </div>
  );
}
