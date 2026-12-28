import { useCallback, useEffect, useLayoutEffect, useRef, useState } from "react";
import { PanelRight, X } from "lucide-react";
import { PillTabs } from "@/components/ui/PillTabs";
import { translate } from "@/i18n";
import type { ShellProps } from "@/shell/types";
import { useAppStore, type WorkspaceId } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import {
  normalizeTierWidths,
  pickTopbarTier,
  useTopbarStore,
  type TopbarTier,
  type TopbarTierWidths,
} from "@/store/topbarStore";
import { hasLinuxWindowBridge, isWebKitGtk } from "@/utils/hostEnv";
import { runStaggerEnter } from "@/utils/staggerEnter";
import { InspectorDockMenu } from "./InspectorDock";
import { InspectorResizer } from "./InspectorResizer";
import { SkipToChain } from "./SkipToChain";
import {
  dockToVisualSide,
  useInspectorDock,
  useInspectorDockStore,
  useInspectorDrawerState,
  type InspectorDock,
} from "./useInspectorDock";
import "./shell.css";

/**
 * E2 · Inspektor keret (DESIGN.md 2. és 2.1 pont + V3 1b; a fejléc és a lejátszósáv az elfogadott A terv szerint, K2)
 * - Felső sáv: márka és verziócímke, 5 szöveges munkaterület fül egy pirulában (Alt+1…5), jobb oldali slot
 * - Középső terület: színpad (+ opcionális eszköztár) és opcionális inspektor (jobbra / balra / alul)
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
  inspectorResizeHeightLabel,
}: ShellProps) {
  const lang = useAppStore((s) => s.lang);
  const connectionPhase = useAppStore((s) => s.connectionPhase);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const targetsCount = useAppStore((s) => s.targets.length);
  const lastStatusSr = useSystemStore((s) => s.lastStatus?.sr ?? null);
  const lastStatusSource = useSystemStore((s) => s.lastStatus?.source ?? "");
  const lastStatusProblem = useSystemStore((s) => s.lastStatus?.problem ?? "");
  const lastStatusDspState = useSystemStore((s) => s.lastStatus?.dspState ?? "");

  const hasInspector = Boolean(slots.inspector);
  const headerRef = useRef<HTMLElement | null>(null);
  const bodyRef = useRef<HTMLDivElement | null>(null);
  const asideRef = useRef<HTMLElement | null>(null);
  const dockTriggerRef = useRef<HTMLButtonElement | null>(null);
  const returnFocusTo = useRef<HTMLElement | null>(null);
  const stageRef = useRef<HTMLElement | null>(null);
  const prevView = useRef<WorkspaceId | null>(null);

  const { dock, userW, userH, setDock, setUserW, setUserH, resetAll, style: inspectorStyle } = useInspectorDock();
  const { isDrawer, lowHeight } = useInspectorDrawerState(bodyRef);
  // A nézet kérésére (Mérés: Eredmény, Szobarajz) a dokkolt panel becsukható; fiók-módban ez nem hat
  const pagePanel = useInspectorDockStore((s) => s.pagePanel);
  const dockedPanel = hasInspector && !isDrawer ? pagePanel : null;
  const dockedHidden = dockedPanel !== null && !dockedPanel.open;
  useEffect(() => {
    useInspectorDockStore.getState().setPanelHidden(dockedHidden);
    return () => useInspectorDockStore.getState().setPanelHidden(false);
  }, [dockedHidden]);
  const [liveAnnouncement, setLiveAnnouncement] = useState("");
  const liveSeq = useRef(0);

  // V3 1d: a felső sáv alkalmazkodási fokozata (0..4) a fokozatonként mért max-content szélességek + hiszterézis alapján;
  // ha a 4. sem fér el egy sorban, 5. fokozat: kétsoros sáv (telefon)
  const [topbarTier, setTopbarTier] = useState<TopbarTier>(0);
  const tierRef = useRef<TopbarTier>(0);
  const tierWidthsRef = useRef<TopbarTierWidths | null>(null);

  const applyTopbarTier = useCallback((next: TopbarTier) => {
    const header = headerRef.current;
    if (header) header.setAttribute("data-topbar-tier", String(next));
    if (next === tierRef.current) return;
    tierRef.current = next;
    setTopbarTier(next);
    useTopbarStore.getState().setTier(next);
  }, []);

  const measureTopbarTiers = useCallback(() => {
    const header = headerRef.current;
    if (!header) return;
    const brand = header.querySelector<HTMLElement>(".e2-brand");
    const nav = header.querySelector<HTMLElement>(".e2-nav");
    const right = header.querySelector<HTMLElement>(".e2-topright");
    if (!brand || !nav || !right) return;

    const avail = header.getBoundingClientRect().width;
    if (avail <= 0) return;

    const prevAttr = header.getAttribute("data-topbar-tier") ?? "0";
    header.setAttribute("data-topbar-measure", "true");
    const raw: [number, number, number, number, number] = [0, 0, 0, 0, 0];
    for (let t = 0; t <= 4; t++) {
      header.setAttribute("data-topbar-tier", String(t));
      const cs = getComputedStyle(header);
      const gap = Number.parseFloat(cs.columnGap || cs.gap || "0") || 0;
      const pad = (Number.parseFloat(cs.paddingLeft || "0") || 0) + (Number.parseFloat(cs.paddingRight || "0") || 0);
      const bw = brand.getBoundingClientRect().width;
      const nw = Math.max(nav.getBoundingClientRect().width, nav.scrollWidth);
      const rw = right.getBoundingClientRect().width;
      raw[t] = Math.ceil(bw + nw + rw + 2 * gap + pad);
    }
    header.removeAttribute("data-topbar-measure");

    if (raw[0] <= 0) {
      header.setAttribute("data-topbar-tier", prevAttr);
      return;
    }

    const normalized = normalizeTierWidths(raw);
    tierWidthsRef.current = normalized;
    const next = pickTopbarTier(avail, normalized, tierRef.current);
    applyTopbarTier(next);
  }, [applyTopbarTier]);

  useLayoutEffect(() => {
    measureTopbarTiers();
  }, [
    measureTopbarTiers,
    lang,
    navItems,
    hasInspector,
    isDrawer,
    inspectorToggleLabel,
    connectionPhase,
    engineVersion,
    sampleRate,
    outputRate,
    activeTargetId,
    targetsCount,
    lastStatusSr,
    lastStatusSource,
    lastStatusProblem,
    lastStatusDspState,
  ]);

  useEffect(() => {
    const header = headerRef.current;
    if (!header) return;

    // Csak a tiszta szélességből + előre mért max-content táblából döntünk; a DOM/állapot frissítése rAF-ben fut,
    // így a ResizeObserver körben semmilyen méretváltozás nem történik (0 „ResizeObserver loop” hiba)
    let ro: ResizeObserver | null = null;
    let roRafId = 0;
    if (typeof ResizeObserver !== "undefined") {
      ro = new ResizeObserver((entries) => {
        const entry = entries[0];
        const width = entry?.borderBoxSize?.[0]?.inlineSize ?? header.getBoundingClientRect().width;
        const widths = tierWidthsRef.current;
        if (!widths || width <= 0) return;
        const next = pickTopbarTier(width, widths, tierRef.current);
        if (next !== tierRef.current) {
          if (roRafId) cancelAnimationFrame(roRafId);
          roRafId = requestAnimationFrame(() => {
            roRafId = 0;
            const curWidths = tierWidthsRef.current;
            if (!curWidths) return;
            const latestW = header.getBoundingClientRect().width;
            if (latestW <= 0) return;
            const latestNext = pickTopbarTier(latestW, curWidths, tierRef.current);
            if (latestNext !== tierRef.current) {
              applyTopbarTier(latestNext);
            }
          });
        }
      });
      ro.observe(header);
    }

    // Ha a gyökér attribútumai (data-btn, data-theme, dir) vagy a 1460 px media query változik, újramérjük a max-content táblát
    let mo: MutationObserver | null = null;
    if (typeof MutationObserver !== "undefined") {
      mo = new MutationObserver(() => {
        requestAnimationFrame(() => measureTopbarTiers());
      });
      mo.observe(document.documentElement, {
        attributes: true,
        attributeFilter: ["data-btn", "data-theme", "dir", "data-gfx"],
      });
    }

    const mq1460 = typeof window.matchMedia === "function" ? window.matchMedia("(max-width: 1460px)") : null;
    const onMq = () => measureTopbarTiers();
    mq1460?.addEventListener?.("change", onMq);

    let cancelled = false;
    if (typeof document !== "undefined" && "fonts" in document && document.fonts?.ready) {
      document.fonts.ready.then(() => {
        if (!cancelled) measureTopbarTiers();
      });
    }

    return () => {
      cancelled = true;
      if (roRafId) cancelAnimationFrame(roRafId);
      ro?.disconnect();
      mo?.disconnect();
      mq1460?.removeEventListener?.("change", onMq);
    };
  }, [applyTopbarTier, measureTopbarTiers]);

  useEffect(() => {
    useInspectorDockStore.getState().setIsDrawer(isDrawer);
  }, [isDrawer]);

  const announceDock = useCallback(
    (nextDock: InspectorDock, isReset: boolean) => {
      liveSeq.current += 1;
      const visual = dockToVisualSide(nextDock);
      const key = isReset
        ? "dock.announcedReset"
        : visual === "bottom"
          ? "dock.announcedBottom"
          : visual === "left"
            ? "dock.announcedLeft"
            : "dock.announcedRight";
      const text = translate(lang, key);
      // Ha kétszer egymás után ugyanaz a szöveg érkezik, láthatatlan karakterrel kényszerítjük a bejelentést
      setLiveAnnouncement(liveSeq.current % 2 === 0 ? `${text}\u200B` : text);
    },
    [lang]
  );

  const refocusDockTrigger = useCallback(() => {
    dockTriggerRef.current?.focus();
    if (typeof requestAnimationFrame === "function") {
      requestAnimationFrame(() => dockTriggerRef.current?.focus());
    }
  }, []);

  const handleSelectDock = useCallback(
    (nextDock: InspectorDock) => {
      setDock(nextDock, true);
      announceDock(nextDock, false);
      refocusDockTrigger();
    },
    [setDock, announceDock, refocusDockTrigger]
  );

  const handleResetDock = useCallback(() => {
    resetAll();
    announceDock("end", true);
    refocusDockTrigger();
  }, [resetAll, announceDock, refocusDockTrigger]);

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

  // F4: fiókként (< 1180 px vagy < 560 px törzsmagasság) megnyitva a fókusz a bezárógombra kerül, bezáráskor vissza
  useEffect(() => {
    if (!hasInspector) return;
    if (inspectorOpen && isDrawer) {
      returnFocusTo.current = document.activeElement instanceof HTMLElement ? document.activeElement : null;
      asideRef.current?.querySelector<HTMLElement>(".e2-inspector-close-btn")?.focus();
    } else if (!inspectorOpen && returnFocusTo.current) {
      returnFocusTo.current.focus();
      returnFocusTo.current = null;
    }
  }, [inspectorOpen, hasInspector, isDrawer]);

  // Alt+1…5 munkaterület-váltás, Space lejátszás/szünet és Escape az inspektor fiók bezárásához (F-019)
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "Escape" && !e.defaultPrevented && inspectorOpen && !document.querySelector('[role="menu"]')) {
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
          // A nem nyomható gomb (ReasonButton) fókuszban sem veszi el a szóközt: a Következő a sor végén ilyenné válik
          (tag === "button" && target?.getAttribute("aria-disabled") !== "true") ||
          tag === "a" ||
          Boolean(target?.isContentEditable) ||
          target?.getAttribute("role") === "slider" ||
          target?.getAttribute("role") === "tab" ||
          target?.getAttribute("role") === "menuitem" ||
          target?.getAttribute("role") === "menuitemradio";
        // Az EQ-fejléc menüi csukva is a lapon maradnak (keepMounted), `data-closed` jelöléssel: azok nem nyitott ablakok
        const hasDialog = Boolean(document.querySelector(':is([role="dialog"], [role="alertdialog"]):not([data-closed])'));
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
    <div
      className="e2-shell"
      data-shell="inspektor"
      data-drawer={isDrawer ? "true" : "false"}
      data-drawer-low={lowHeight ? "true" : "false"}
      style={inspectorStyle}
    >
      {/* R23: egyetlen álló atmoszféra-réteg a kártyák alatt; alacsony grafikánál rejtett */}
      <div className="e2-atmo" aria-hidden="true" data-testid="shell-atmosphere" />
      <SkipToChain />
      <header ref={headerRef} className="e2-topbar" data-topbar-tier={topbarTier}>
        {/* K2 (A terv): a márka szöveg, mellette a motor verziója; színes logódoboz nincs. Az „Aq” rövidítés csak a
            legkeskenyebb fokozatokban látszik, ahol a teljes név már nem fér el. */}
        <div className="e2-brand">
          <span className="e2-brand-mark" aria-hidden="true">
            Aq
          </span>
          <span className="e2-brand-name">Aqulify</span>
          {/* A motor verziója (A terv: címke a név mellett). Az azonosító a korábbi motorjelvényé: az élő tesztek
              ezen várják meg, hogy a felület a motorhoz csatlakozott. */}
          {connectionPhase === "connected" && engineVersion && (
            <span
              className="e2-brand-ver"
              title={translate(lang, "ui5.engineVersion", { ver: engineVersion })}
              data-testid="engine-version-text"
            >
              {engineVersion}
            </span>
          )}
        </div>

        <PillTabs
          items={navItems}
          activeId={activeView}
          onSelect={(id) => onSelectView(id as WorkspaceId)}
          ariaLabel={mainNavAriaLabel}
          layoutKey={topbarTier}
          className="e2-nav"
          tabClassName="e2-tab"
        />

        <div className="e2-topright">
          {hasInspector && (
            <button
              type="button"
              data-testid="btn-inspector-toggle"
              className="aq-btn e2-inspector-mobile-btn"
              data-docked={dockedPanel ? "true" : undefined}
              onClick={dockedPanel ? dockedPanel.toggle : onToggleInspector}
              aria-expanded={dockedPanel ? dockedPanel.open : inspectorOpen}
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

      <div
        ref={bodyRef}
        className="e2-body"
        data-has-inspector={hasInspector ? "true" : "false"}
        data-inspector-hidden={dockedHidden ? "true" : undefined}
      >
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
                horizontalLabel={inspectorResizeHeightLabel}
                dock={dock}
                isDrawer={isDrawer}
                userW={userW}
                userH={userH}
                onChange={setUserW}
                onChangeHeight={setUserH}
                onAltShiftDock={handleSelectDock}
                asideRef={asideRef}
                bodyRef={bodyRef}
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
              <div className="e2-inspector-header">
                <span className="font-mono text-[11px] uppercase tracking-wide text-ink-subtle truncate">
                  {inspectorToggleLabel}
                </span>
                <div className="e2-inspector-header-actions">
                  <InspectorDockMenu
                    dock={dock}
                    onSelectDock={handleSelectDock}
                    onReset={handleResetDock}
                    triggerRef={dockTriggerRef}
                  />
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost e2-inspector-close-btn"
                    onClick={onCloseInspector}
                    aria-label={closeLabel}
                  >
                    <X size={14} aria-hidden="true" />
                  </button>
                </div>
              </div>
              <div className="e2-inspector-content">{slots.inspector}</div>
            </aside>
          </>
        )}
      </div>

      <p className="sr-only" role="status" aria-live="polite" data-testid="inspector-dock-live">
        {liveAnnouncement}
      </p>

      <footer className="e2-playerbar">{playerBar}</footer>
      {overlays}
    </div>
  );
}
