import { useCallback, useLayoutEffect, useRef, type CSSProperties, type ReactNode } from "react";

/**
 * Pirula-fülsor (DESIGN.md 2.0, 2. pont és 7. táblázat; V3 1d): `--tabs-bg` sáv, egyetlen csúszó `--pill-bg` pirula
 * 1 px `--pill-edge` kerettel. A fülek tartalomhoz igazodó szélességűek; a pirula a kijelölt fül tényleges pozícióját
 * és szélességét követi (`--pill-x`, `--pill-w`, `transform` + `width`, `--dur-pill`). A kijelölés nem csak szín:
 * 600-as súly + keretes pirula. Fémen az 1.x fém fülgombok maradnak, a pirula ott rejtett.
 */
export interface PillTabItem {
  id: string;
  label: string;
  icon?: ReactNode;
  shortcut?: string;
}

export interface PillTabsProps {
  items: ReadonlyArray<PillTabItem>;
  activeId: string;
  onSelect: (id: string) => void;
  ariaLabel: string;
  /** a gombok `id`-je és testid-je: `${idPrefix}-${id}` (DESIGN.md 2.0: minden fül `tab-{id}` testid-et kap) */
  idPrefix?: string;
  /** a vezérelt panel azonosítója: `${panelPrefix}-${id}` */
  panelPrefix?: string;
  /** külső elrendezésváltozás (pl. felső sáv fokozatváltása), amelyre a pirula azonnal újramér */
  layoutKey?: string | number;
  className?: string;
  tabClassName?: string;
}

export function PillTabs({
  items,
  activeId,
  onSelect,
  ariaLabel,
  idPrefix = "tab",
  panelPrefix = "panel",
  layoutKey,
  className,
  tabClassName,
}: PillTabsProps) {
  const navRef = useRef<HTMLElement | null>(null);
  const activeIndex = items.findIndex((it) => it.id === activeId);
  const style = { "--tab-n": items.length, "--tab-i": Math.max(0, activeIndex) } as CSSProperties;

  const measurePill = useCallback(() => {
    const nav = navRef.current;
    if (!nav || activeIndex < 0) return;
    const activeBtn = nav.querySelectorAll<HTMLElement>('[role="tab"]')[activeIndex];
    if (!activeBtn) return;
    const navRect = nav.getBoundingClientRect();
    const btnRect = activeBtn.getBoundingClientRect();
    if (navRect.width <= 0 || btnRect.width <= 0) return;
    const x = btnRect.left - navRect.left - nav.clientLeft;
    nav.style.setProperty("--pill-x", `${x.toFixed(1)}px`);
    nav.style.setProperty("--pill-w", `${btnRect.width.toFixed(1)}px`);
    nav.setAttribute("data-pill-measured", "true");
  }, [activeIndex]);

  useLayoutEffect(() => {
    measurePill();
  }, [measurePill, items, layoutKey]);

  useLayoutEffect(() => {
    const nav = navRef.current;
    if (!nav || typeof ResizeObserver === "undefined") return;
    let rafId = 0;
    const schedule = () => {
      if (rafId) cancelAnimationFrame(rafId);
      rafId = requestAnimationFrame(() => {
        rafId = 0;
        measurePill();
      });
    };
    const ro = new ResizeObserver(schedule);
    ro.observe(nav);
    return () => {
      if (rafId) cancelAnimationFrame(rafId);
      ro.disconnect();
    };
  }, [measurePill]);

  return (
    <nav
      ref={navRef}
      className={["aq-tabs", className ?? ""].filter(Boolean).join(" ")}
      aria-label={ariaLabel}
      role="tablist"
      style={style}
    >
      {activeIndex >= 0 && <span className="aq-pill" aria-hidden="true" data-testid="tabs-pill" />}
      {items.map((item) => {
        const selected = item.id === activeId;
        const title = item.shortcut ? `${item.label} (${item.shortcut})` : item.label;
        return (
          <button
            key={item.id}
            type="button"
            role="tab"
            id={`${idPrefix}-${item.id}`}
            data-testid={`${idPrefix}-${item.id}`}
            aria-selected={selected}
            aria-controls={`${panelPrefix}-${item.id}`}
            aria-label={title}
            title={title}
            className={["aq-tab", tabClassName ?? ""].filter(Boolean).join(" ")}
            onClick={() => onSelect(item.id)}
          >
            {item.icon !== undefined && (
              <span className="aq-tab-icon" aria-hidden="true">
                {item.icon}
              </span>
            )}
            <span className="aq-tab-label e2-tab-label" data-label={item.label}>
              {item.label}
            </span>
            {item.shortcut && (
              <span className="e2-tab-kbd" aria-hidden="true">
                {item.shortcut}
              </span>
            )}
          </button>
        );
      })}
    </nav>
  );
}
