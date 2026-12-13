import type { ReactNode } from "react";
import type { WorkspaceId } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";

export type { ViewSlots };

export interface ShellNavItem {
  id: WorkspaceId;
  label: string;
  shortcut: string;
  icon: ReactNode;
}

export interface ShellProps {
  navItems: readonly ShellNavItem[];
  activeView: WorkspaceId;
  onSelectView: (id: WorkspaceId) => void;
  slots: ViewSlots;
  topRight: ReactNode;
  banners?: ReactNode;
  overlays?: ReactNode;
  playerBar: ReactNode;
  inspectorOpen: boolean;
  onToggleInspector: () => void;
  onCloseInspector: () => void;
  onSpacePlayPause?: () => void;
  inspectorToggleLabel: string;
  mainNavAriaLabel: string;
  closeLabel: string;
  /** Az inspektor szélességét állító fogantyú felirata (ha nincs megadva, a keret nem ad fogantyút) */
  inspectorResizeLabel?: string;
  /** Az inspektor magasságát állító fogantyú felirata alsó elhelyezésnél */
  inspectorResizeHeightLabel?: string;
}
