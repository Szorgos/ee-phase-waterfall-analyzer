import { useEffect, useMemo, useRef, useState } from "react";
import { Search } from "lucide-react";
import { HelpLink } from "@/help/HelpLink";
import { LANG_LIST, stripLeadingDecorativeSymbol, translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { KEY_ACTIONS, KEY_DEFAULTS, useKeysStore } from "@/store/keysStore";
import { useSystemStore } from "@/store/systemStore";
import { THEME_OPTIONS } from "@/theme/themes";
import type { ViewSlots } from "@/types/layout";
import { DeviceTab } from "./settings/DeviceTab";
import { GeneralTab } from "./settings/GeneralTab";
import { KeysTab } from "./settings/KeysTab";
import { OutputTab } from "./settings/OutputTab";
import { PlayerTab } from "./settings/PlayerTab";
import { RateTab } from "./settings/RateTab";
import { SETTINGS_SEARCH_KEYS } from "./settings/settingsSearchKeys";
import { useSettingsTabRequest } from "./settings/settingsTabRequest";

export type SettingsTabId = "device" | "output" | "player" | "rate" | "general" | "keys";

const STORAGE_PANE = "aqDevPane";
const VALID_TABS: readonly SettingsTabId[] = ["device", "output", "player", "rate", "general", "keys"];
const MAX_HITS = 8;

const TAB_META: ReadonlyArray<{ id: SettingsTabId; labelKey: string }> = [
  { id: "device", labelKey: "dev.tabDevice" },
  { id: "output", labelKey: "dev.tabOutput" },
  { id: "player", labelKey: "dev.tabPlayer" },
  { id: "rate", labelKey: "dev.tabRate" },
  { id: "general", labelKey: "dev.tabGeneral" },
  { id: "keys", labelKey: "keys.title" },
];

const RATE_MODE_KEYS = { system: "ao.rateSystem", follow: "ao.rateFollow" } as const;
const RG_KEYS = { off: "ao.rgOff", track: "ao.rgTrack", album: "ao.rgAlbum" } as const;
const RULE_KEYS = ["ups.ruleOff", "ups.ruleDoubleSync", "ups.ruleSync", "ups.ruleDacMax", "ups.ruleCustom"] as const;

function readInitialSettingsTab(): SettingsTabId {
  try {
    const raw = localStorage.getItem(STORAGE_PANE);
    if (raw && (VALID_TABS as readonly string[]).includes(raw)) {
      return raw as SettingsTabId;
    }
  } catch {
    // Figyelmen kívül hagyható
  }
  return "device";
}

function khz(hz: number): string {
  const k = hz / 1000;
  return `${k % 1 === 0 ? k.toFixed(0) : k.toFixed(1)} kHz`;
}

/**
 * A csoportok állapotsora a bal oldali listában: a csoport legfontosabb beállításának mostani értéke, a lapok
 * saját felirataival (ugyanaz a szöveg, mint a lapon a választóban).
 */
function useGroupStatus(): Record<SettingsTabId, string> {
  const lang = useAppStore((s) => s.lang);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const themePref = useAppStore((s) => s.themePref);
  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);
  const opts = useSystemStore((s) => s.audioOpts);
  const statusRate = useSystemStore((s) => s.lastStatus?.sr);
  const changedKeys = useKeysStore((s) => KEY_ACTIONS.filter((a) => s.keys[a] !== KEY_DEFAULTS[a]).length);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const sink = outputSinks.find((s) => s.name === currentSink);
  const sinkName = currentSink === "" || !sink ? t("sink.systemDefault") : sink.label || sink.desc || sink.name;
  const rate = statusRate ?? sampleRate;

  const rateMode = opts.rateMode ?? "system";
  const rateModeText =
    rateMode === "fixed" ? t("ao.rateFixed", { rate: khz(opts.fixedRate ?? 48000) }) : t(RATE_MODE_KEYS[rateMode]);

  const theme = THEME_OPTIONS.find((item) => item.id === themePref);
  const themeName = stripLeadingDecorativeSymbol(t(theme ? theme.i18nKey : "theme.system"));
  const langName = LANG_LIST.find((item) => item.code === lang)?.nativeName ?? lang;

  return {
    device: rate ? `${sinkName} · ${khz(rate)}` : sinkName,
    output: `${opts.buffer ? opts.buffer : t("ao.auto")} · ${rateModeText}`,
    player: `${t("ao.replayGain")}: ${t(RG_KEYS[opts.replayGain ?? "off"])}`,
    rate: t(RULE_KEYS[opts.upsampleRule ?? 0] ?? "ups.ruleOff"),
    general: `${langName} · ${themeName}`,
    keys: changedKeys ? t("keys.changed", { n: changedKeys }) : t("keys.unchanged"),
  };
}

function SettingsWorkspace() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const hasQuiet = useSystemStore((s) => s.audioCaps?.quietPlayback === true);
  const admin = useDspStore((s) => s.admin);

  const [activeTab, setActiveTab] = useState<SettingsTabId>(readInitialSettingsTab);
  const tabRefs = useRef<Array<HTMLButtonElement | null>>([]);
  const panelRef = useRef<HTMLDivElement | null>(null);
  const [query, setQuery] = useState("");
  const [mark, setMark] = useState<{ text: string; n: number; opened?: boolean } | null>(null);
  const status = useGroupStatus();

  const t = (key: string) => translate(lang, key);
  const isRemote = activeTargetId !== "local";
  const remoteReadOnly = isRemote && !admin;
  const readOnly = offline || remoteReadOnly;

  const selectTab = (id: SettingsTabId) => {
    setActiveTab(id);
    try {
      localStorage.setItem(STORAGE_PANE, id);
    } catch {
      // Figyelmen kívül hagyható
    }
  };

  // A Súgóból kért fül (egyszer, utána a kérés törlődik)
  const requested = useSettingsTabRequest((s) => s.tab);
  useEffect(() => {
    if (!requested) return;
    selectTab(requested);
    useSettingsTabRequest.setState({ tab: null });
  }, [requested]);

  // F-071 / F-019: nyílbillentyűs váltás (ArrowLeft / ArrowRight / Home / End); a függőleges listában a le és a
  // fel nyíl is a következő, illetve az előző csoportra lép
  const onTabKeyDown = (e: React.KeyboardEvent, idx: number) => {
    const isRtl = document.documentElement.dir === "rtl";
    let nextIdx: number | null = null;
    if (e.key === "ArrowRight") {
      nextIdx = isRtl
        ? (idx - 1 + TAB_META.length) % TAB_META.length
        : (idx + 1) % TAB_META.length;
    } else if (e.key === "ArrowLeft") {
      nextIdx = isRtl
        ? (idx + 1) % TAB_META.length
        : (idx - 1 + TAB_META.length) % TAB_META.length;
    } else if (e.key === "ArrowDown") {
      nextIdx = (idx + 1) % TAB_META.length;
    } else if (e.key === "ArrowUp") {
      nextIdx = (idx - 1 + TAB_META.length) % TAB_META.length;
    } else if (e.key === "Home") {
      nextIdx = 0;
    } else if (e.key === "End") {
      nextIdx = TAB_META.length - 1;
    }
    if (nextIdx !== null) {
      e.preventDefault();
      const target = TAB_META[nextIdx];
      if (target) {
        selectTab(target.id);
        tabRefs.current[nextIdx]?.focus();
      }
    }
  };

  // Keresés a lapok saját felirataiban; a találat a lapjára visz, és megjelöli a helyét
  const needle = query.trim().toLocaleLowerCase(lang);
  const hits = useMemo(() => {
    if (needle.length < 2) return [];
    const out: Array<{ tab: SettingsTabId; text: string }> = [];
    for (const meta of TAB_META) {
      const seen = new Set<string>();
      for (const key of SETTINGS_SEARCH_KEYS[meta.id]) {
        if (key === "quiet.name" && !hasQuiet) continue;   // a sora sem látszik ennél a motornál
        const text = translate(lang, key);
        if (seen.has(text) || !text.toLocaleLowerCase(lang).includes(needle)) continue;
        seen.add(text);
        out.push({ tab: meta.id, text });
      }
    }
    return out;
  }, [needle, lang, hasQuiet]);

  useEffect(() => {
    if (!mark) return;
    const panel = panelRef.current;
    if (!panel) return;
    let found: HTMLElement | null = null;
    for (const el of panel.querySelectorAll<HTMLElement>("*")) {
      const own = [...el.childNodes].filter((n) => n.nodeType === 3).map((n) => n.textContent ?? "").join("").trim();
      if (own === mark.text) {
        found = el;
        break;
      }
    }
    if (!found) {
      // A szöveg egy csukott részben lehet, amelynek a tartalma csukva nincs a dokumentumban (haladó szűrő, súgó):
      // egyszer kinyitja a lap csukott részeit, és újra keres
      if (!mark.opened) {
        panel.querySelectorAll<HTMLButtonElement>('button[aria-expanded="false"]').forEach((btn) => btn.click());
        setMark({ ...mark, opened: true });
      }
      return;
    }
    // Ha a találat a csukott „További beállítások” részben van, előbb kinyílik
    const body = found.closest<HTMLElement>("[data-set-more-body]");
    if (body?.hidden) body.parentElement?.querySelector<HTMLButtonElement>(":scope > .aq-set-more-btn")?.click();
    // Egy választó lehetősége maga nem látszik: a választója kapja a jelölést
    if (found.tagName === "OPTION" || found.tagName === "OPTGROUP") found = found.closest<HTMLElement>("select") ?? found;
    found.setAttribute("data-set-hit", "true");
    found.scrollIntoView?.({ block: "center" });
    const timer = window.setTimeout(() => found?.removeAttribute("data-set-hit"), 2500);
    return () => {
      window.clearTimeout(timer);
      found?.removeAttribute("data-set-hit");
    };
  }, [mark, activeTab]);

  const openHit = (hit: { tab: SettingsTabId; text: string }) => {
    selectTab(hit.tab);
    setMark({ text: hit.text, n: Date.now() });
  };

  return (
    <div className="aq-set" data-testid="settings-workspace">
      <div className="aq-set-side">
        <label className="aq-set-search">
          <Search size={14} aria-hidden="true" />
          <input
            type="search"
            value={query}
            onChange={(e) => setQuery(e.target.value)}
            placeholder={t("set.search")}
            aria-label={t("set.search")}
            data-testid="settings-search"
          />
        </label>

        {needle.length >= 2 && (
          <div className="aq-card aq-set-hits" data-testid="settings-search-hits">
            {hits.length === 0 ? (
              <p data-testid="settings-search-none">{t("set.searchNone")}</p>
            ) : (
              <>
                {hits.slice(0, MAX_HITS).map((hit, i) => (
                  <button
                    key={`${hit.tab}-${hit.text}`}
                    type="button"
                    className="aq-set-hit"
                    onClick={() => openHit(hit)}
                    data-testid={`settings-search-hit-${i}`}
                  >
                    <small>{t(TAB_META.find((m) => m.id === hit.tab)!.labelKey)}</small>
                    <span>{hit.text}</span>
                  </button>
                ))}
                {hits.length > MAX_HITS && <p data-testid="settings-search-more">{t("set.searchMore")}</p>}
              </>
            )}
          </div>
        )}

        {/* A hat csoport: név és alatta a mostani állapot egy sorban */}
        <div className="aq-card aq-set-nav-card">
          <div
            className="aq-set-nav"
            role="tablist"
            aria-orientation="vertical"
            aria-label={t("nav.settings")}
            data-testid="settings-tablist"
          >
            {TAB_META.map((tab, idx) => {
              const selected = activeTab === tab.id;
              return (
                <button
                  key={tab.id}
                  ref={(el) => {
                    tabRefs.current[idx] = el;
                  }}
                  type="button"
                  role="tab"
                  id={`settings-tab-${tab.id}`}
                  aria-selected={selected}
                  tabIndex={selected ? 0 : -1}
                  data-active={selected ? "true" : "false"}
                  onClick={() => selectTab(tab.id)}
                  onKeyDown={(e) => onTabKeyDown(e, idx)}
                  data-testid={`settings-subtab-${tab.id}`}
                >
                  <span>{t(tab.labelKey)}</span>
                  <small title={status[tab.id]} data-testid={`settings-subtab-status-${tab.id}`}>
                    {status[tab.id]}
                  </small>
                </button>
              );
            })}
          </div>
          <div className="aq-set-nav-foot">
            <HelpLink topic={`settings.${activeTab}`} short />
          </div>
        </div>
      </div>

      <div className="aq-set-main">
        {remoteReadOnly && (
          <div className="aq-set-readonly" role="status">
            {t("ao.readOnlyTitle")} — {t("ao.adminRequired")}
          </div>
        )}

        {/* Az aktív csoport tartalma */}
        <div role="tabpanel" aria-labelledby={`settings-tab-${activeTab}`} ref={panelRef}>
          {activeTab === "device" && <DeviceTab offline={offline} />}
          {activeTab === "output" && <OutputTab readOnly={readOnly} />}
          {activeTab === "player" && <PlayerTab readOnly={readOnly} isRemote={isRemote} />}
          {activeTab === "rate" && <RateTab readOnly={readOnly} />}
          {activeTab === "general" && <GeneralTab readOnly={readOnly} isRemote={isRemote} offline={offline} />}
          {activeTab === "keys" && <KeysTab />}
        </div>
      </div>
    </div>
  );
}

/**
 * Beállítások munkaterület (F-071 – F-079), az elfogadott terv szerint: bal oldalt kereső és a hat csoport
 * állapotsorral (nyíllal váltható), jobbra a csoport kártyái. Oldalsó panel nincs (DESIGN.md 2. pont).
 */
export function buildSettingsViewSlots(): ViewSlots {
  return {
    stage: <SettingsWorkspace />,
  };
}
