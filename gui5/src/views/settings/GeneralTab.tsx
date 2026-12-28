import { useState } from "react";
import { Bug, Download, FileText, Radio, RefreshCw, Smartphone } from "lucide-react";
import { useReducedMotion } from "@/analog/useAnalogFeed";
import { DisplayModeSettings, PiLayoutSettings } from "@/components/PiLayoutSettings";
import { ReasonButton } from "@/components/ReasonButton";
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
import { changeLanguageAndSync } from "@/ws/session";
import { SetCard, SetMore, SetRow, SetSwitch } from "./SettingsRows";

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
    <div className="aq-set-page" data-testid="settings-tab-general">
      {/* Megjelenés: téma, nyelv, grafika, az oldalsáv helye */}
      <SetCard title={t("pref.appearance")} testId="settings-appearance-grid">
        <SetRow as="label" label={t("ui5.themeFamily")}>
          <select
            id="ui5-theme-select"
            className="aq-select"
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
        </SetRow>

        <SetRow as="label" label={t("ui5.language")}>
          <select
            id="ui5-lang-select"
            className="aq-select"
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
        </SetRow>

        {/* Oldalsáv helye (V3 1b – közös beállítás minden nézetre) */}
        <SetRow
          testId="settings-inspector-dock"
          label={<span id="settings-inspector-dock-label">{t("dock.title")}</span>}
          hint={<span data-testid="settings-inspector-dock-narrow-hint">{t("dock.narrowHint")}</span>}
        >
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
        </SetRow>
      </SetCard>

      {/* Frissítések (F-078) */}
      <SetCard
        title={t("upd.section")}
        aside={<span className="aq-set-value">{engineVersion ? `v${engineVersion}` : ""}</span>}
      >
        <SetRow label={t("upd.auto")} hint={t("upd.autoHint")}>
          <ReasonButton
            className="aq-btn"
            reason={offline ? t("mcal.err.not_sent") : isRemote ? t("why.readOnly") : updChecking ? t("why.busy") : null}
            onClick={handleManualUpdateCheck}
            data-testid="btn-update-check"
          >
            <RefreshCw size={12} aria-hidden="true" />
            <span>{updChecking ? t("upd.checking") : t("upd.checkNow")}</span>
          </ReasonButton>
          <SetSwitch
            disabled={isRemote}
            checked={updAuto}
            onChange={(e) => handleToggleUpdAuto(e.target.checked)}
            aria-label={t("upd.auto")}
            data-testid="settings-update-auto"
          />
        </SetRow>

        {updateAvail?.ver && (
          <SetRow>
            <button type="button" className="aq-btn aq-btn-primary" onClick={() => openModal("update")}>
              <Download size={12} aria-hidden="true" />
              <span>{t("upd.available", { ver: updateAvail.ver })}</span>
            </button>
          </SetRow>
        )}
      </SetCard>

      {/* Hibajelentés (F-079) és távoli elérés */}
      <SetCard
        title={t("er.section")}
        aside={
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openErrorReport("manual")}
            data-testid="btn-settings-report-bug"
          >
            <Bug size={12} aria-hidden="true" />
            <span>{t("er.reportBtn")}</span>
          </button>
        }
      >
        <SetRow label={t("er.setting")} hint={t("er.privacyShort")}>
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openErrorReport("previewOnly")}
          >
            <span>{t("er.whatSends")}</span>
          </button>
          <SetSwitch
            disabled={readOnly}
            checked={Boolean(audioOpts.errorReports)}
            onChange={(e) => sendErrorReportToggle(e.target.checked)}
            aria-label={t("er.setting")}
            data-testid="settings-er-toggle"
          />
        </SetRow>

        <SetRow label={t("set.remote")}>
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("remote")}
          >
            <Smartphone size={13} aria-hidden="true" />
            <span>{t("remote.btn")}</span>
          </button>
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("targetPair")}
          >
            <Radio size={13} aria-hidden="true" />
            <span>{t("target.modalTitle")}</span>
          </button>
        </SetRow>
      </SetCard>

      {/* Ritkán kell: gombstílus, lejátszósáv, kis kijelző, indítás és bezárás, napló */}
      <div className="aq-card aq-set-card">
        <SetMore count={11}>
          <SetRow as="label" label={t("pref.btnStyle")}>
            <select
              id="ui5-btn-select"
              className="aq-select"
              value={buttonStyle}
              onChange={(e) => setButtonStyle(e.target.value as ButtonStyle)}
              data-testid="settings-btn-style"
            >
              <option value="metal">{t("pref.btnMetal")}</option>
              <option value="flat">{t("pref.btnFlat")}</option>
            </select>
          </SetRow>

          {/* Grafika és mozgás (R22): ritkán kell, ezért a lenyitható részben; a két sor együtt marad a régi címe alatt */}
          <div className="aq-set-group">
            <h3 className="aq-set-subhead">{t("pref.gfxAndMotion")}</h3>
            {/* R22 – Alacsony grafika: kézi kapcsoló; a felirat a tényleges állapotot mondja (telepítői alapérték is) */}
            <SetRow
              testId="settings-gfx"
              label={<span id="settings-gfx-label">{t("pref.gfx")}</span>}
              hint={
                <>
                  <span data-testid="settings-gfx-now">
                    {gfxSource === "installer"
                      ? t("pref.gfxNowInstaller", { mode: gfxModeName })
                      : t("pref.gfxNow", { mode: gfxModeName })}
                  </span>
                  <span>{t("pref.gfxHint")}</span>
                </>
              }
            >
              <SegmentedControl<GfxMode>
                ariaLabel={t("pref.gfx")}
                value={gfxMode}
                onChange={setGfxMode}
                options={[
                  { value: "full", label: t("pref.gfxFull"), testId: "settings-gfx-full" },
                  { value: "low", label: t("pref.gfxLow"), testId: "settings-gfx-low" },
                ]}
              />
            </SetRow>

            {/* Rendszer-beállítás: csak kiírja a tényleges prefers-reduced-motion állapotot (nem interaktív elem) */}
            <SetRow label={t("pref.motion")} hint={t("pref.motionHint")}>
              <span className="aq-set-value" data-testid="settings-motion-now">
                {reducedMotion ? t("pref.motionOn") : t("pref.motionOff")}
              </span>
            </SetRow>
          </div>

          {/* Lejátszósáv-szintcsík (3c) és online borítókeresés */}
          <div className="aq-set-group">
            <h3 className="aq-set-subhead">{t("pref.playerExtras")}</h3>
            {/* V3 3c: kompakt sztereó szintcsík a lejátszósávban (alapból ki, R5) */}
            <SetRow as="label" label={t("pref.playerLevelMeter")} hint={t("pref.playerLevelMeterHint")}>
              <SetSwitch
                checked={playerLevelMeter}
                onChange={(e) => setPlayerLevelMeter(e.target.checked)}
                data-testid="settings-player-level-meter"
              />
            </SetRow>

            {/* Online borítókeresés (alapból KI): csak ez a felület kérdez, a motor nem */}
            <SetRow as="label" label={t("covsrch.toggle")} hint={t("covsrch.hint")}>
              <SetSwitch
                checked={coverOnline}
                onChange={(e) => setCoverOnlineEnabled(e.target.checked)}
                data-testid="settings-cover-online"
              />
            </SetRow>
          </div>

          {/* Kis kijelző (Pi) nézet: a nézet választása és az elrendezése (terv-pi-kis-kijelzo-2026-12-21) */}
          <div className="aq-set-group" data-testid="settings-pi">
            <h3 className="aq-set-subhead">{t("pi.mode.title")}</h3>
            <div className="aq-set-row" data-wide="true">
              <DisplayModeSettings />
            </div>
            <div className="aq-set-row" data-wide="true">
              <PiLayoutSettings />
            </div>
          </div>

          {/* Indításkor (restore_mode) és ablak bezárásakor (F-078) */}
          <div className="aq-set-group">
          <h3 className="aq-set-subhead">{t("restore.section")}</h3>
          <SetRow as="label" label={t("restore.setting")}>
            <select
              className="aq-select"
              disabled={readOnly || isRemote}
              value={restoreState.mode}
              onChange={(e) => sendRestoreMode(e.target.value as "ask" | "always" | "never", restoreState.parts)}
              data-testid="settings-restore-mode"
            >
              <option value="ask">{t("restore.optAsk")}</option>
              <option value="always">{t("restore.optAlways")}</option>
              <option value="never">{t("restore.optNever")}</option>
            </select>
          </SetRow>

          <SetRow sub label={t("restore.partsSetting")}>
            {(["chain", "multi", "audio"] as const).map((part) => (
              <label key={part} className="aq-set-inline">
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
          </SetRow>

          <SetRow as="label" label={t("close.setting")}>
            <select
              className="aq-select"
              value={closePref}
              onChange={(e) => setClosePref(e.target.value as CloseActionPref)}
              data-testid="settings-close-action"
            >
              <option value="ask">{t("close.optAsk")}</option>
              <option value="tray">{t("close.optTray")}</option>
              <option value="quit">{t("close.optQuit")}</option>
            </select>
          </SetRow>
          </div>

          {/* Napló (F-079) */}
          <SetRow label={t("er.section")}>
            <button
              type="button"
              className="aq-btn"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openErrorReport("log")}
              data-testid="btn-settings-error-log"
            >
              <FileText size={12} aria-hidden="true" />
              <span>{t("er.logBtn")}</span>
            </button>
          </SetRow>
        </SetMore>
      </div>
    </div>
  );
}