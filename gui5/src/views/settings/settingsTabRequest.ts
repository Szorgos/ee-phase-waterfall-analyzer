import { create } from "zustand";
import type { SettingsTabId } from "@/views/SettingsView";

/** Kívülről (a Súgóból) kért Beállítások-fül; a nézet átveszi és törli, akár nyitva volt, akár most nyílik. */
export const useSettingsTabRequest = create<{ tab: SettingsTabId | null }>(() => ({ tab: null }));

export const requestSettingsTab = (tab: SettingsTabId): void => useSettingsTabRequest.setState({ tab });
