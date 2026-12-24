import { useEffect, useRef, useState } from "react";
import { Disc3, Settings2, Sliders, Speaker, Waves } from "lucide-react";
import { HelpLink } from "@/help/HelpLink";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { ViewSlots } from "@/types/layout";
import { DeviceTab } from "./settings/DeviceTab";
import { GeneralTab } from "./settings/GeneralTab";
import { OutputTab } from "./settings/OutputTab";
import { PlayerTab } from "./settings/PlayerTab";
import { RateTab } from "./settings/RateTab";
import { useSettingsTabRequest } from "./settings/settingsTabRequest";

export type SettingsTabId = "device" | "output" | "player" | "rate" | "general";

const STORAGE_PANE = "aqDevPane";
const VALID_TABS: readonly SettingsTabId[] = ["device", "output", "player", "rate", "general"];

const TAB_META: ReadonlyArray<{
  id: SettingsTabId;
  labelKey: string;
  icon: typeof Speaker;
}> = [
  { id: "device", labelKey: "dev.tabDevice", icon: Speaker },
  { id: "output", labelKey: "dev.tabOutput", icon: Sliders },
  { id: "player", labelKey: "dev.tabPlayer", icon: Disc3 },
  { id: "rate", labelKey: "dev.tabRate", icon: Waves },
  { id: "general", labelKey: "dev.tabGeneral", icon: Settings2 },
];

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

function SettingsWorkspace() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const admin = useDspStore((s) => s.admin);

  const [activeTab, setActiveTab] = useState<SettingsTabId>(readInitialSettingsTab);
  const tabRefs = useRef<Array<HTMLButtonElement | null>>([]);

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

  // F-071 / F-019: nyílbillentyűs fülváltás (ArrowLeft / ArrowRight / Home / End)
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

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] w-full max-w-4xl mx-auto" data-testid="settings-workspace">
      {/* 5 fül sáv */}
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div
          className="aq-seg aq-seg-full aq-seg-phone-icons"
          role="tablist"
          aria-label={t("nav.settings")}
          data-testid="settings-tablist"
        >
          {TAB_META.map((tab, idx) => {
            const Icon = tab.icon;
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
                title={t(tab.labelKey)}
                data-testid={`settings-subtab-${tab.id}`}
              >
                <Icon size={13} aria-hidden="true" />
                <span>{t(tab.labelKey)}</span>
              </button>
            );
          })}
        </div>

        <HelpLink topic={`settings.${activeTab}`} short />

        {remoteReadOnly && (
          <span className="px-2 py-1 rounded-sm border border-warn/60 bg-warn/15 text-[11px] text-ink">
            {t("ao.readOnlyTitle")} — {t("ao.adminRequired")}
          </span>
        )}
      </div>

      {/* Aktív fül tartalma */}
      <div role="tabpanel" aria-labelledby={`settings-tab-${activeTab}`}>
        {activeTab === "device" && <DeviceTab offline={offline} />}
        {activeTab === "output" && <OutputTab readOnly={readOnly} />}
        {activeTab === "player" && <PlayerTab readOnly={readOnly} isRemote={isRemote} />}
        {activeTab === "rate" && <RateTab readOnly={readOnly} />}
        {activeTab === "general" && <GeneralTab readOnly={readOnly} isRemote={isRemote} offline={offline} />}
      </div>
    </div>
  );
}

/**
 * Beállítások munkaterület (F-071 – F-079):
 * 5 fül (nyíllal váltható), inspektor nélkül (DESIGN.md 2. pont).
 */
export function buildSettingsViewSlots(): ViewSlots {
  return {
    stage: <SettingsWorkspace />,
  };
}
