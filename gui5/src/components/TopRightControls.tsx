import { Menu } from "@base-ui/react/menu";
import {
  ArrowLeft,
  Bug,
  Check,
  ChevronRight,
  Globe,
  Heart,
  Monitor,
  Moon,
  MoreHorizontal,
  Plus,
  Radio,
  Smartphone,
  Sun,
  Wifi,
  WifiOff,
} from "lucide-react";
import { UI_GEN_BRAND } from "@/constants/uiGen";
import { LANG_LIST, stripLeadingDecorativeSymbol, translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useTopbarStore } from "@/store/topbarStore";
import { nextToggleTheme, switchThemeWithTransition, toggleStateOf } from "@/theme/themes";
import { changeLanguageAndSync, changeTargetAndReconnect, switchToClassicUi } from "@/ws/session";

/**
 * A felső sáv jobb oldali vezérlői (F-004, F-007, F-010):
 * - „…” menü (Távirányító, Hibajelentés, vissza a 4.0 klasszikus felületre)
 * - Vezérelt gép választó (Ez a gép + mentett gépek + „+ Gép hozzáadása…”)
 * - Részletes élő motorjelvény (Live/Offline, mintavétel/DSD, verzió-eltérés tooltip)
 * - 2.0: nyelvválasztó és egy kattintásos témaváltó (DESIGN.md 2. pont)
 * - Támogatás gomb a sáv szélén
 */
export function TopRightControls() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const targets = useAppStore((s) => s.targets);
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const themePref = useAppStore((s) => s.themePref);
  const lastThemeFamily = useAppStore((s) => s.lastThemeFamily);
  const setThemePref = useAppStore((s) => s.setThemePref);

  const lastStatus = useSystemStore((s) => s.lastStatus);
  const openModal = useSystemStore((s) => s.openModal);
  const openErrorReport = useSystemStore((s) => s.openErrorReport);
  const topbarTier = useTopbarStore((s) => s.tier);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const themeState = toggleStateOf(themePref);
  const nextState = toggleStateOf(nextToggleTheme(themePref, lastThemeFamily));
  const stateName = (s: "dark" | "light" | "system") => stripLeadingDecorativeSymbol(t(`theme.${s}`));
  const themeToggleLabel = t("ui5.themeToggle", { cur: stateName(themeState), next: stateName(nextState) });

  const rateHz = lastStatus?.sr ?? outputRate ?? sampleRate;
  const dopInfo =
    lastStatus?.path?.dop && typeof lastStatus.path.dop === "object"
      ? lastStatus.path.dop
      : null;
  const dopActive =
    lastStatus?.path?.dop === true || Boolean(dopInfo?.active);
  const rateLabel = dopActive && dopInfo?.dsd
    ? dopInfo.dsd
    : rateHz
      ? `${(rateHz / 1000).toFixed(rateHz % 1000 === 0 ? 0 : 1)} kHz`
      : null;

  const isWinIdle =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    lastStatus?.dspState === "idle";
  const isWinAnalysisOnly =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    !isWinIdle;
  const isMacProblem =
    phase === "connected" &&
    lastStatus?.platform === "macos" &&
    lastStatus?.dspActive === false &&
    Boolean(lastStatus?.problem);

  const statusDotColor =
    phase === "disconnected"
      ? "var(--danger)"
      : phase === "connecting"
        ? "var(--warn)"
        : (isWinAnalysisOnly && lastStatus?.pluginExpected) || isMacProblem
          ? "var(--warn)"
          : isWinIdle
            ? "var(--accent)"
            : "var(--ok)";

  const srcName = lastStatus?.source || t("engine.src");
  const srSuffix = rateLabel ? ` · ${rateLabel}` : "";

  let statusText: string;
  let statusTitle = "";

  if (phase === "disconnected") {
    statusText = t("engine.offline");
    statusTitle = t("engine.offlineTitle");
  } else if (phase === "connecting") {
    statusText = t("ui5.connecting");
  } else if (isWinIdle) {
    statusText = t("engine.idle");
    statusTitle =
      (lastStatus?.device ? `${t("engine.device", { device: lastStatus.device })}\n` : "") +
      t("engine.idleTitle");
  } else if (isWinAnalysisOnly) {
    statusText = t("engine.liveAnalysis", { src: srcName, sr: srSuffix });
    statusTitle =
      (lastStatus?.device ? `${t("engine.device", { device: lastStatus.device })}\n` : "") +
      t("engine.analysisOnly");
  } else if (isMacProblem) {
    const key =
      lastStatus?.problem === "permission"
        ? "engine.macPermission"
        : lastStatus?.problem === "nosource"
          ? "engine.macNoSource"
          : "engine.macDevice";
    statusText = t(key);
    statusTitle = t(`${key}Title`);
  } else {
    statusText = engineVersion
      ? t("ui5.engineVersion", { ver: engineVersion })
      : t("engine.live", { src: srcName, sr: "" });
    const parts: string[] = [];
    if (lastStatus?.device) parts.push(t("engine.device", { device: lastStatus.device }));
    if (typeof lastStatus?.gr === "number" && lastStatus.gr < -0.05) {
      parts.push(t("engine.grTitle", { v: lastStatus.gr.toFixed(1) }));
    }
    if (lastStatus?.exe) {
      parts.push(t("ver.enginePath", { path: lastStatus.exe }));
    }
    statusTitle = parts.join("\n");
  }

  const offline = phase !== "connected";
  const showRateSuffix =
    phase === "connected" && Boolean(rateLabel) && !isWinIdle && !isWinAnalysisOnly && !isMacProblem;
  const statusSummary = showRateSuffix && rateLabel ? `${statusText} · ${rateLabel}` : statusText;
  const fullStatusTitle = [
    `${UI_GEN_BRAND} · ${statusSummary}`,
    statusTitle,
  ]
    .filter(Boolean)
    .join("\n");
  const statusAriaLabel = `${statusSummary} (${UI_GEN_BRAND})`;
  const currentLangName = LANG_LIST.find((item) => item.code === lang)?.nativeName ?? lang;
  const activeTargetName =
    activeTargetId === "local"
      ? t("target.thisMachine")
      : (targets.find((tgt) => tgt.id === activeTargetId)?.name || activeTargetId);

  const handleTargetChange = (val: string) => {
    changeTargetAndReconnect(val);
  };

  return (
    <div className="flex items-center gap-1.5 e2-topright-inner">
      {/* F-004 / 4b #1 / V3 1d: Gyors dialógusok „…” Base UI menüben (+ tömör fokozatban nyelv, gépválasztó és verzió) */}
      <Menu.Root>
        <Menu.Trigger
          className="aq-btn aq-btn-ghost h-[30px] px-2"
          aria-label={t("ui5.moreMenu")}
          title={t("ui5.moreMenu")}
          data-testid="btn-top-more"
        >
          <MoreHorizontal size={15} aria-hidden="true" />
        </Menu.Trigger>
        <Menu.Portal>
          <Menu.Positioner className="e2-dock-positioner" sideOffset={6} align="end">
            <Menu.Popup className="aq-menu-popup min-w-[220px]" data-testid="top-more-menu">
              <Menu.Item
                className="aq-menu-item"
                disabled={offline}
                aria-disabled={offline || undefined}
                onClick={() => openModal("remote")}
                data-testid="btn-open-remote"
              >
                <Smartphone size={14} aria-hidden="true" />
                <span>{t("remote.btn")}</span>
              </Menu.Item>
              <Menu.Item
                className="aq-menu-item"
                disabled={offline}
                aria-disabled={offline || undefined}
                onClick={() => openErrorReport("manual")}
                data-testid="btn-open-error-report"
              >
                <Bug size={14} aria-hidden="true" />
                <span>{t("er.reportBtn")}</span>
              </Menu.Item>

              {topbarTier >= 2 && (
                <>
                  <Menu.Separator className="aq-menu-separator" />
                  <Menu.SubmenuRoot>
                    <Menu.SubmenuTrigger
                      className="aq-menu-item justify-between"
                      data-testid="menu-language-trigger"
                    >
                      <span className="flex items-center gap-2 min-w-0">
                        <Globe size={14} aria-hidden="true" />
                        <span>{t("ui5.language")}</span>
                      </span>
                      <span className="ms-auto flex items-center gap-1 text-[11px] text-ink-muted shrink-0">
                        <span>{currentLangName}</span>
                        <ChevronRight size={13} aria-hidden="true" />
                      </span>
                    </Menu.SubmenuTrigger>
                    <Menu.Portal>
                      <Menu.Positioner className="e2-dock-positioner" sideOffset={4}>
                        <Menu.Popup
                          className="aq-menu-popup min-w-[180px] max-h-[260px] overflow-y-auto"
                          data-testid="menu-language-submenu"
                        >
                          <Menu.RadioGroup
                            value={lang}
                            onValueChange={(value) => changeLanguageAndSync(value as LangCode)}
                          >
                            {LANG_LIST.map((item) => (
                              <Menu.RadioItem
                                key={item.code}
                                value={item.code}
                                className="aq-menu-item e2-dock-item"
                              >
                                <span className="e2-dock-check" aria-hidden="true">
                                  {lang === item.code && <Check size={13} />}
                                </span>
                                <span>{item.nativeName}</span>
                              </Menu.RadioItem>
                            ))}
                          </Menu.RadioGroup>
                        </Menu.Popup>
                      </Menu.Positioner>
                    </Menu.Portal>
                  </Menu.SubmenuRoot>
                </>
              )}

              {topbarTier >= 4 && (
                <Menu.SubmenuRoot>
                  <Menu.SubmenuTrigger
                    className="aq-menu-item justify-between"
                    data-testid="menu-target-trigger"
                  >
                    <span className="flex items-center gap-2 min-w-0">
                      <Radio size={14} aria-hidden="true" />
                      <span>{t("ui5.targetLabel")}</span>
                    </span>
                    <span className="ms-auto flex items-center gap-1 text-[11px] text-ink-muted max-w-[100px] truncate shrink-0">
                      <span className="truncate">{activeTargetName}</span>
                      <ChevronRight size={13} aria-hidden="true" />
                    </span>
                  </Menu.SubmenuTrigger>
                  <Menu.Portal>
                    <Menu.Positioner className="e2-dock-positioner" sideOffset={4}>
                      <Menu.Popup className="aq-menu-popup min-w-[200px]" data-testid="menu-target-submenu">
                        <Menu.RadioGroup
                          value={activeTargetId}
                          onValueChange={(value) => handleTargetChange(String(value))}
                        >
                          <Menu.RadioItem
                            value="local"
                            className="aq-menu-item e2-dock-item"
                            disabled={offline && activeTargetId === "local"}
                          >
                            <span className="e2-dock-check" aria-hidden="true">
                              {activeTargetId === "local" && <Check size={13} />}
                            </span>
                            <span>{t("target.thisMachine")}</span>
                          </Menu.RadioItem>
                          {targets.map((tgt) => (
                            <Menu.RadioItem
                              key={tgt.id}
                              value={tgt.id}
                              className="aq-menu-item e2-dock-item"
                            >
                              <span className="e2-dock-check" aria-hidden="true">
                                {activeTargetId === tgt.id && <Check size={13} />}
                              </span>
                              <span>{tgt.name || tgt.id}</span>
                            </Menu.RadioItem>
                          ))}
                        </Menu.RadioGroup>
                        <Menu.Separator className="aq-menu-separator" />
                        <Menu.Item
                          className="aq-menu-item"
                          disabled={offline}
                          aria-disabled={offline || undefined}
                          onClick={() => openModal("targetPair")}
                          data-testid="menu-add-target"
                        >
                          <Plus size={14} aria-hidden="true" />
                          <span>{t("target.addMachine")}</span>
                        </Menu.Item>
                      </Menu.Popup>
                    </Menu.Positioner>
                  </Menu.Portal>
                </Menu.SubmenuRoot>
              )}

              <Menu.Separator className="aq-menu-separator" />
              <Menu.Item
                className="aq-menu-item"
                onClick={switchToClassicUi}
                title={t("ui5.backToClassicHint")}
                data-testid="btn-back-to-classic"
              >
                <ArrowLeft size={14} aria-hidden="true" />
                <span>{t("ui5.backToClassic")}</span>
              </Menu.Item>

              {topbarTier >= 2 && (
                <>
                  <Menu.Separator className="aq-menu-separator" />
                  <div className="e2-menu-meta" data-testid="top-more-version">
                    {UI_GEN_BRAND} · {statusSummary}
                  </div>
                </>
              )}
            </Menu.Popup>
          </Menu.Positioner>
        </Menu.Portal>
      </Menu.Root>

      {/* F-007 / 4b #11: Vezérelt gép választó (csak gépek) + külön gomb új gép párosításához */}
      <div className="flex items-center gap-1 e2-target-wrap">
        <label className="flex items-center gap-1" aria-label={t("ui5.targetLabel")}>
          <Radio size={13} className="text-ink-muted shrink-0 e2-classic-long" aria-hidden="true" />
          <select
            className="aq-select h-[30px] max-w-[144px] text-[12px] e2-target-select"
            value={activeTargetId}
            disabled={offline && activeTargetId === "local"}
            aria-disabled={offline && activeTargetId === "local" ? true : undefined}
            onChange={(e) => handleTargetChange(e.target.value)}
            aria-label={t("ui5.targetLabel")}
            title={activeTargetName}
            data-testid="select-target-machine"
          >
            <option value="local">{t("target.thisMachine")}</option>
            {targets.map((tgt) => (
              <option key={tgt.id} value={tgt.id}>
                {tgt.name || tgt.id}
              </option>
            ))}
          </select>
        </label>
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[30px] px-1.5"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => openModal("targetPair")}
          title={t("target.addMachine")}
          aria-label={t("target.addMachine")}
          data-testid="btn-add-target"
        >
          <Plus size={14} aria-hidden="true" />
        </button>
      </div>

      {/* F-010 / V3 1d: Részletes élő motorjelvény (mintavétel és 5.0 β a title/aria-label és sr-only szövegben marad) */}
      <div
        className="relative flex items-center gap-1.5 h-[30px] px-2.5 rounded-full border border-border bg-surface-1 text-[12px] tabular-nums e2-engine-badge"
        role="status"
        aria-live="polite"
        aria-label={statusAriaLabel}
        title={fullStatusTitle}
        data-testid="engine-status"
      >
        <span
          className="inline-block w-2 h-2 rounded-full shrink-0"
          style={{ backgroundColor: statusDotColor }}
          aria-hidden="true"
        />
        {phase === "connected" ? (
          <Wifi size={13} className="text-ink-muted shrink-0 e2-compact-icon" aria-hidden="true" />
        ) : (
          <WifiOff size={13} className="text-ink-muted shrink-0 e2-compact-icon" aria-hidden="true" />
        )}
        <span className="font-mono text-ink whitespace-nowrap" data-testid="engine-version-text">
          {statusText}
        </span>
        {showRateSuffix && (
          <span className="text-ink-subtle font-mono whitespace-nowrap e2-compact-rate">
            · {rateLabel}
          </span>
        )}
      </div>

      {/* 2.0: nyelvválasztó (ugyanaz a set_language, mint a Beállításokban; tömör fokozatban a „…” menüben is elérhető) */}
      <select
        className="aq-select h-[30px] max-w-[112px] text-[12px] e2-lang-select e2-compact-hide"
        value={lang}
        onChange={(e) => changeLanguageAndSync(e.target.value as LangCode)}
        aria-label={t("ui5.language")}
        title={t("ui5.language")}
        data-testid="top-lang-select"
      >
        {LANG_LIST.map((item) => (
          <option key={item.code} value={item.code}>
            {item.nativeName}
          </option>
        ))}
      </select>

      {/* 2.0: egy kattintásos témaváltó (sötét → világos → rendszer, a családon belül), kör alakú áttűnéssel */}
      <button
        type="button"
        className="aq-btn aq-btn-ghost aq-theme-toggle h-[30px] w-[30px] px-0"
        onClick={(e) => {
          const target = nextToggleTheme(themePref, lastThemeFamily);
          switchThemeWithTransition(() => setThemePref(target), e.currentTarget);
        }}
        aria-label={themeToggleLabel}
        title={themeToggleLabel}
        data-state={themeState}
        data-testid="btn-theme-toggle"
      >
        {themeState === "dark" ? (
          <Moon size={15} aria-hidden="true" />
        ) : themeState === "light" ? (
          <Sun size={15} aria-hidden="true" />
        ) : (
          <Monitor size={15} aria-hidden="true" />
        )}
      </button>

      {/* Támogatás: a sáv szélén, ritka rózsaszín felvillanással (styles/support.css) */}
      <button
        type="button"
        className="aq-btn aq-btn-ghost aq-support h-[30px] px-2"
        onClick={() => openModal("support")}
        title={t("support.btnTitle")}
        aria-label={t("support.btn")}
        data-testid="btn-open-support"
      >
        <span className="aq-support-stack" aria-hidden="true">
          {["aq-support-base", "aq-support-pink"].map((face) => (
            <span key={face} className={`aq-support-face ${face}`}>
              <Heart size={14} />
              <span className="e2-classic-long">{t("support.btn")}</span>
            </span>
          ))}
        </span>
      </button>
    </div>
  );
}
