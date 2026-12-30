import { useCallback, useEffect, useMemo } from "react";
import { Disc3, Library, Settings, SlidersHorizontal, Wrench } from "lucide-react";
import { DiagFpsBadge } from "@/components/DiagFpsBadge";
import { GlobalDialogs } from "@/components/dialogs/GlobalDialogs";
import { GlobalBanners } from "@/components/GlobalBanners";
import { PlayerBar } from "@/components/PlayerBar";
import { StopSoon } from "@/components/PlayExtras";
import { ToastHost } from "@/components/ToastHost";
import { TopRightControls } from "@/components/TopRightControls";
import { useQueueKeys } from "@/components/useQueueKeys";
import { translate } from "@/i18n";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { PiShell } from "@/shell/pi/PiShell";
import { useNativeFullscreenSync } from "@/shell/pi/useNativeFullscreenSync";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore, type ToolsPage, type WorkspaceId } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { buildSoundViewSlots } from "@/views/SoundView";
import { buildToolsViewSlots } from "@/views/ToolsView";
import { VideoPackageDialog } from "@/views/nowplaying/VideoPackage";
import { VideoDrop } from "@/views/nowplaying/VideoQueue";
import { ScreenChooser } from "@/views/nowplaying/VideoScreen";
import { startEngineSession } from "@/ws/session";
import { type KeyAction, keyLabel, useKeysStore } from "@/store/keysStore";

function getSlotsForView(view: WorkspaceId, toolsPage: ToolsPage) {
  switch (view) {
    case "sound":
      return buildSoundViewSlots();
    case "library":
      return buildLibraryViewSlots();
    case "cover":
      return buildNowPlayingViewSlots();
    case "tools":
      return buildToolsViewSlots(toolsPage);
    case "settings":
      return buildSettingsViewSlots();
  }
}

export function App() {
  const lang = useAppStore((s) => s.lang);
  const activeView = useAppStore((s) => s.activeView);
  const toolsPage = useAppStore((s) => s.toolsPage);
  const setActiveView = useAppStore((s) => s.setActiveView);
  const inspectorOpen = useAppStore((s) => s.inspectorOpen);
  const toggleInspector = useAppStore((s) => s.toggleInspector);
  const setInspectorOpen = useAppStore((s) => s.setInspectorOpen);
  const displayMode = useAppStore((s) => s.displayMode);

  useEffect(() => {
    return startEngineSession();
  }, []);

  useNativeFullscreenSync();
  useQueueKeys();

  const keys = useKeysStore((s) => s.keys);
  const navItems: readonly ShellNavItem[] = useMemo(() => {
    const key = (a: KeyAction) => keyLabel(keys[a], translate(lang, "key.space"));
    return [
      {
        id: "sound",
        label: translate(lang, "view.sound"),
        shortcut: key("viewSound"),
        icon: <SlidersHorizontal size={14} />,
      },
      {
        id: "library",
        label: translate(lang, "view.library"),
        shortcut: key("viewLibrary"),
        icon: <Library size={14} />,
      },
      {
        id: "cover",
        label: translate(lang, "nav.cover"),
        shortcut: key("viewCover"),
        icon: <Disc3 size={14} />,
      },
      {
        id: "tools",
        label: translate(lang, "nav.tools"),
        shortcut: key("viewTools"),
        icon: <Wrench size={14} />,
      },
      {
        id: "settings",
        label: translate(lang, "nav.settings"),
        shortcut: key("viewSettings"),
        icon: <Settings size={14} />,
      },
    ];
  }, [lang, keys]);

  const slots = useMemo(() => getSlotsForView(activeView, toolsPage), [activeView, toolsPage]);

  const handleSpacePlayPause = useCallback(() => {
    usePlayerStore.getState().togglePlay();
  }, []);

  // Kis kijelző (Pi): saját, egyszerű keret; a WS-kapcsolat és a tárak közösek, a váltás újratöltés nélküli
  if (displayMode === "pi") {
    return (
      <>
        <PiShell />
        <ToastHost />
        <GlobalDialogs />
        <DiagFpsBadge />
      </>
    );
  }

  return (
    <InspektorShell
      navItems={navItems}
      activeView={activeView}
      onSelectView={setActiveView}
      slots={slots}
      topRight={<TopRightControls />}
      banners={<GlobalBanners />}
      overlays={
        <>
          <VideoDrop />
          <VideoPackageDialog />
          <ScreenChooser />
          <StopSoon />
          <ToastHost />
          <GlobalDialogs />
          <DiagFpsBadge />
        </>
      }
      playerBar={<PlayerBar />}
      inspectorOpen={inspectorOpen}
      onToggleInspector={toggleInspector}
      onCloseInspector={() => setInspectorOpen(false)}
      onSpacePlayPause={handleSpacePlayPause}
      inspectorToggleLabel={translate(lang, "ui5.inspectorToggle")}
      mainNavAriaLabel={translate(lang, "nav.mainAria")}
      closeLabel={translate(lang, "np.close")}
      inspectorResizeLabel={translate(lang, "ui5.inspectorResize")}
      inspectorResizeHeightLabel={translate(lang, "ui5.inspectorResizeH")}
    />
  );
}
