import { Menu } from "@base-ui/react/menu";
import {
  Bug,
  Check,
  ChevronRight,
  CircleHelp,
  Globe,
  Heart,
  Monitor,
  MonitorUp,
  Moon,
  MoreHorizontal,
  Plus,
  Radio,
  Smartphone,
  Sun,
} from "lucide-react";
import { openHelp } from "@/help/helpStore";
import { LANG_LIST, stripLeadingDecorativeSymbol, translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useTopbarStore } from "@/store/topbarStore";
import { nextToggleTheme, switchThemeWithTransition, toggleStateOf } from "@/theme/themes";
import { engineSourceText } from "@/utils/engineTexts";
import { isDopActive } from "@/utils/signalPathBadge";
import { openedWithoutKey } from "@/ws/localKey";
import { changeLanguageAndSync, changeTargetAndReconnect } from "@/ws/session";

/** A Támogatás gomb tartalma két egymásra tett példányban: a nyugalmi és a rámutatáskor előtűnő rózsaszín (dísz). */
function SupportFaces({ label }: { label: string }) {
  return (
    <span className="aq-support-stack">
      {["aq-support-base", "aq-support-pink"].map((face) => (
        <span
          key={face}
          className={`aq-support-face ${face}`}
          aria-hidden={face === "aq-support-pink" ? true : undefined}
        >
          <Heart size={14} aria-hidden="true" />
          <span className="aq-support-label">{label}</span>
        </span>
      ))}
    </span>
  );
}

/**
 * A felső sáv jobb oldali vezérlői, az elfogadott A terv sorrendjében (K2, 2026-12-24):
 * gépválasztó · gép hozzáadása · „Élő · ráta” jelvény · nyelv · téma · „?” (Súgó) · „…”.
 * - A8 (a tulajdonos, 2026-12-24: „a támogatás gombot ne rejtsd el”): a jelvény után a ♥ Támogatás gomb is a sávban
 *   van; keskeny ablakban csak a szív. A „…” menüben is megmaradt.
 * - A jelvény látható szövege az állapot és a ráta; a motor verziója a márka melletti címkén (Shell.tsx,
 *   `engine-version-text`), a jelvény buboréksúgójában és hozzáférhető nevében, keskeny ablakban a „…” menüben van.
 * - Ami a terven nincs, de létezik, a „…” menüben van: Távirányító, Hibajelentés, Támogatás; keskeny fokozatban
 *   a nyelv és a gépválasztó is.
 * - A csak ikonos gombok buboréksúgót (title) és hozzáférhető nevet (aria-label) kapnak.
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
  const dopActive = isDopActive(lastStatus?.path);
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
  // DoP / natív DSD lejátszáskor a motor szándékosan dspActive=false értéket küld (a DSD jel DSP nélkül megy ki),
  // ezért ez nem „csak analízis” állapot.
  const isWinAnalysisOnly =
    phase === "connected" &&
    lastStatus?.platform === "windows" &&
    lastStatus?.dspActive === false &&
    !isWinIdle &&
    !dopActive &&
    lastStatus?.dspState !== "active";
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

  const srcName = lastStatus?.source ? engineSourceText(lang, lastStatus.source) : t("engine.src");
  const srSuffix = rateLabel ? ` · ${rateLabel}` : "";

  let statusText: string;
  let statusTitle = "";

  if (phase !== "connected" && openedWithoutKey()) {
    statusText = t("ui5.disconnected");
    statusTitle = t("engine.openFromApp");
  } else if (phase === "disconnected") {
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
    if (dopActive) {
      const dopText = dopInfo?.native ? t("ao.asioDsdNative") : t("ao.asioDsdDop");
      parts.push(lastStatus?.path?.transparent === true ? `${dopText} · ${t("sig.bitperfect")}` : dopText);
    }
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
    `Aqulify · ${statusSummary}`,
    statusTitle,
  ]
    .filter(Boolean)
    .join("\n");
  // Élő állapotban a jelvényen „Élő” áll (a terv szerint); a verzió a névben és a buboréksúgóban marad
  const liveState =
    phase === "connected" && !isWinIdle && !isWinAnalysisOnly && !isMacProblem;
  const badgeText = liveState ? t("sig.live") : statusText;
  const statusAriaLabel = liveState ? `${t("sig.live")} · ${statusSummary}` : statusSummary;
  const currentLangName = LANG_LIST.find((item) => item.code === lang)?.nativeName ?? lang;
  const activeTargetName =
    activeTargetId === "local"
      ? t("target.thisMachine")
      : (targets.find((tgt) => tgt.id === activeTargetId)?.name || activeTargetId);

  // az ikonos gomb neve a menüpont felirata a vezető  jel nélkül
  const addTargetLabel = t("target.addMachine").replace(/^\+\s*/, "");

  const handleTargetChange = (val: string) => {
    changeTargetAndReconnect(val);
  };

  const moreMenu = (
    <Menu.Root>
      <Menu.Trigger
        className="aq-btn aq-btn-ghost e2-top-icon"
        aria-label={t("ui5.moreMenu")}
        title={t("ui5.moreMenu")}
        data-testid="btn-top-more"
      >
        <MoreHorizontal size={16} aria-hidden="true" />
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
            {/* Támogatás: motor nélkül is működik; a rózsaszín kiemelés csak rámutatáskor és fókusznál jelenik meg
                (styles/support.css) */}
            <Menu.Item
              className="aq-menu-item aq-support"
              onClick={() => openModal("support")}
              title={t("support.btnTitle")}
              data-testid="btn-open-support"
            >
              <SupportFaces label={t("support.btn")} />
            </Menu.Item>

            {topbarTier >= 2 && (
              <>
                <Menu.Separator className="aq-menu-separator" />
                <Menu.SubmenuRoot>
                  <Menu.SubmenuTrigger className="aq-menu-item justify-between" data-testid="menu-language-trigger">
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
                            <Menu.RadioItem key={item.code} value={item.code} className="aq-menu-item e2-dock-item">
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
                <Menu.SubmenuTrigger className="aq-menu-item justify-between" data-testid="menu-target-trigger">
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
                          <Menu.RadioItem key={tgt.id} value={tgt.id} className="aq-menu-item e2-dock-item">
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

            {topbarTier >= 2 && (
              <>
                <Menu.Separator className="aq-menu-separator" />
                <div className="e2-menu-meta" data-testid="top-more-version">
                  Aqulify · {statusSummary}
                </div>
              </>
            )}
          </Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );

  return (
    <div className="e2-topright-inner">
      {/* Vezérelt gép választó (csak gépek) és külön gomb új gép párosításához; a legkeskenyebb fokozatban a „…”
          menüben vannak */}
      <div className="e2-target-wrap">
        <select
          className="aq-select e2-top-select e2-target-select"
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
        <button
          type="button"
          className="aq-btn aq-btn-ghost e2-top-icon"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => openModal("targetPair")}
          title={addTargetLabel}
          aria-label={addTargetLabel}
          data-testid="btn-add-target"
        >
          <MonitorUp size={16} aria-hidden="true" />
        </button>
      </div>

      {/* Motorjelvény: állapotpont és „Élő · ráta”; a részletek (verzió, eszköz, útvonal) a buboréksúgóban vannak */}
      <div
        className="e2-engine-badge"
        role="status"
        aria-live="polite"
        aria-label={statusAriaLabel}
        title={fullStatusTitle}
        data-testid="engine-status"
      >
        <span className="e2-engine-dot" style={{ backgroundColor: statusDotColor }} aria-hidden="true" />
        <span className="e2-engine-text" data-testid="engine-status-text">
          {badgeText}
        </span>
        {showRateSuffix && <span className="e2-engine-rate e2-compact-rate">· <bdi>{rateLabel}</bdi></span>}
      </div>

      {/* Támogatás: motor nélkül is működik; keskeny ablakban a felirat elmarad (shell.css), a neve megmarad */}
      <button
        type="button"
        className="aq-btn aq-btn-ghost aq-support e2-top-support"
        onClick={() => openModal("support")}
        aria-label={t("support.btn")}
        title={t("support.btnTitle")}
        data-testid="btn-top-support"
      >
        <SupportFaces label={t("support.btn")} />
      </button>

      {/* Nyelvválasztó (ugyanaz a set_language, mint a Beállításokban; tömör fokozatban a „…” menüből érhető el) */}
      <select
        className="aq-select e2-top-select e2-lang-select e2-compact-hide"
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

      {/* Egy kattintásos témaváltó (sötét → világos → rendszer, a családon belül), kör alakú áttűnéssel */}
      <button
        type="button"
        className="aq-btn aq-btn-ghost aq-theme-toggle e2-top-icon"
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
          <Moon size={16} aria-hidden="true" />
        ) : themeState === "light" ? (
          <Sun size={16} aria-hidden="true" />
        ) : (
          <Monitor size={16} aria-hidden="true" />
        )}
      </button>

      {/* Súgó: a tartalomjegyzékkel nyílik; motor nélkül is működik */}
      <button
        type="button"
        className="aq-btn aq-btn-ghost e2-top-icon"
        onClick={() => openHelp()}
        aria-label={t("help.title")}
        title={t("help.title")}
        data-testid="btn-open-help"
      >
        <CircleHelp size={16} aria-hidden="true" />
      </button>

      {moreMenu}
    </div>
  );
}
