import { useEffect, useRef } from "react";
import { PanelRight, X } from "lucide-react";
import { PillTabs } from "@/components/ui/PillTabs";
import type { ShellProps } from "@/shell/types";
import type { WorkspaceId } from "@/store/appStore";
import { hasLinuxWindowBridge, isWebKitGtk } from "@/utils/hostEnv";
import { runStaggerEnter } from "@/utils/staggerEnter";
import { InspectorResizer, useInspectorWidth } from "./InspectorResizer";
import "./shell.css";

/**
 * E2 · Inspektor keret (DESIGN.md 2. és 2.1 pont)
 * - Felső sáv: márka, 5 munkaterület fül (Alt+1…5), jobb oldali slot
 * - Középső terület: színpad (+ opcionális eszköztár) és opcionális inspektor
 * - Alsó lejátszósáv
 */
export function InspektorShell({
  navItems,
  activeView,
  onSelectView,
  slots,
  topRight,
  banners,
  overlays,
  playerBar,
  inspectorOpen,
  onToggleInspector,
  onCloseInspector,
  onSpacePlayPause,
  inspectorToggleLabel,
  mainNavAriaLabel,
  closeLabel,
  inspectorResizeLabel,
}: ShellProps) {
  const hasInspector = Boolean(slots.inspector);
  const asideRef = useRef<HTMLElement | null>(null);
  const inspectorWidth = useInspectorWidth();
  const returnFocusTo = useRef<HTMLElement | null>(null);
  const stageRef = useRef<HTMLElement | null>(null);
  const prevView = useRef<WorkspaceId | null>(null);

  // WebKitGTK-n (Linux-ablak, Pi) a lépcsős belépő és a témaváltó kör kimarad; egyszer naplózzuk, a híd csak megerősítés
  useEffect(() => {
    if (isWebKitGtk()) {
      console.info("[aqulify] WebKitGTK: lépcsős belépés és kör alakú témaváltás kikapcsolva", {
        linuxBridge: hasLinuxWindowBridge(),
      });
    }
  }, []);

  // Lépcsős belépés: csak nézetváltáskor (az első megjelenéskor nem), legfeljebb 6 kártyán (DESIGN.md 3.1)
  useEffect(() => {
    if (prevView.current !== null && prevView.current !== activeView) {
      runStaggerEnter(stageRef.current);
    }
    prevView.current = activeView;
  }, [activeView]);

  // F4: fiókként (< 1180 px) megnyitva a fókusz a fiók bezárógombjára kerül, bezáráskor vissza oda, ahonnan nyitották
  // (különben a billentyűzetes felhasználó a rejtett fiók mögött maradna).
  useEffect(() => {
    if (!hasInspector) return;
    const drawer = typeof window.matchMedia === "function" && window.matchMedia("(max-width: 1179px)").matches;
    if (inspectorOpen && drawer) {
      returnFocusTo.current = document.activeElement instanceof HTMLElement ? document.activeElement : null;
      asideRef.current?.querySelector<HTMLElement>(".e2-inspector-drawer-header button")?.focus();
    } else if (!inspectorOpen && returnFocusTo.current) {
      returnFocusTo.current.focus();
      returnFocusTo.current = null;
    }
  }, [inspectorOpen, hasInspector]);

  // Alt+1…5 munkaterület-váltás, Space lejátszás/szünet és Escape az inspektor fiók bezárásához (F-019)
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "Escape" && inspectorOpen) {
        onCloseInspector();
        return;
      }
      if (e.altKey && !e.ctrlKey && !e.metaKey && !e.shiftKey) {
        const idx = Number.parseInt(e.key, 10) - 1;
        if (idx >= 0 && idx < navItems.length) {
          const item = navItems[idx];
          if (item) {
            e.preventDefault();
            onSelectView(item.id);
          }
        }
        return;
      }
      // Szóköz: lejátszás/szünet, ha nincs aktív beviteli mező, gomb vagy nyitott dialógus
      if (
        e.code === "Space" &&
        !e.altKey &&
        !e.ctrlKey &&
        !e.metaKey &&
        !e.shiftKey &&
        onSpacePlayPause
      ) {
        const target = e.target as HTMLElement | null;
        const tag = target?.tagName?.toLowerCase() ?? "";
        const isEditable =
          tag === "input" ||
          tag === "textarea" ||
          tag === "select" ||
          tag === "button" ||
          tag === "a" ||
          Boolean(target?.isContentEditable) ||
          target?.getAttribute("role") === "slider" ||
          target?.getAttribute("role") === "tab" ||
          target?.getAttribute("role") === "menuitem";
        const hasDialog = Boolean(document.querySelector('[role="dialog"], [role="alertdialog"]'));
        if (!isEditable && !hasDialog) {
          e.preventDefault();
          onSpacePlayPause();
        }
      }
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [navItems, onSelectView, inspectorOpen, onCloseInspector, onSpacePlayPause]);

  return (
    <div className="e2-shell" data-shell="inspektor" style={inspectorWidth.style}>
      {/* R23: egyetlen álló atmoszféra-réteg a kártyák alatt; alacsony grafikánál rejtett */}
      <div className="e2-atmo" aria-hidden="true" data-testid="shell-atmosphere" />
      <header className="e2-topbar">
        <div className="e2-brand">
          <span className="e2-brand-mark" aria-hidden="true">
            Aq
          </span>
          <span className="e2-brand-name">Aqulify</span>
          <span className="e2-beta-badge">5.0 β</span>
        </div>

        <PillTabs
          items={navItems}
          activeId={activeView}
          onSelect={(id) => onSelectView(id as WorkspaceId)}
          ariaLabel={mainNavAriaLabel}
          className="e2-nav"
          tabClassName="e2-tab"
        />

        <div className="e2-topright">
          {hasInspector && (
            <button
              type="button"
              data-testid="btn-inspector-toggle"
              className="aq-btn e2-inspector-mobile-btn"
              onClick={onToggleInspector}
              aria-expanded={inspectorOpen}
              aria-controls="e2-inspector-pane"
              aria-label={inspectorToggleLabel}
              title={inspectorToggleLabel}
            >
              <PanelRight size={14} aria-hidden="true" />
              <span className="e2-inspector-mobile-label">{inspectorToggleLabel}</span>
            </button>
          )}
          {topRight}
        </div>
      </header>

      <div className="e2-banners">{banners}</div>

      <div className="e2-body">
        <div className="e2-stage-col">
          {slots.toolbar && <div className="e2-toolbar">{slots.toolbar}</div>}
          <main
            ref={stageRef}
            id={`panel-${activeView}`}
            role="tabpanel"
            aria-labelledby={`tab-${activeView}`}
            className="e2-stage"
          >
            {slots.stage}
          </main>
        </div>

        {hasInspector && (
          <>
            <div
              className="e2-inspector-backdrop"
              data-open={inspectorOpen ? "true" : "false"}
              onClick={onCloseInspector}
              aria-hidden="true"
            />
            {inspectorResizeLabel && (
              <InspectorResizer
                label={inspectorResizeLabel}
                userW={inspectorWidth.userW}
                onChange={inspectorWidth.set}
                asideRef={asideRef}
                open={inspectorOpen}
              />
            )}
            <aside
              ref={asideRef}
              id="e2-inspector-pane"
              className="e2-inspector"
              data-open={inspectorOpen ? "true" : "false"}
              aria-label={inspectorToggleLabel}
            >
              <div className="e2-inspector-drawer-header">
                <span className="font-mono text-[11px] uppercase tracking-wide text-ink-subtle">
                  {inspectorToggleLabel}
                </span>
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost"
                  onClick={onCloseInspector}
                  aria-label={closeLabel}
                >
                  <X size={14} aria-hidden="true" />
                </button>
              </div>
              {slots.inspector}
            </aside>
          </>
        )}
      </div>

      <footer className="e2-playerbar">{playerBar}</footer>
      {overlays}
    </div>
  );
}
