import type { CSSProperties, ReactNode } from "react";

/**
 * Pirula-fülsor (DESIGN.md 2.0, 2. pont és 7. táblázat): `--tabs-bg` sáv, egyetlen csúszó `--pill-bg` pirula
 * 1 px `--pill-edge` kerettel. A fülek egyforma szélesek (rács, `1fr`), ezért a pirula csak `transform`-mal csúszik
 * (R2), a fül sorszáma szerint (`--tab-i`), `--dur-pill` idő alatt. A kijelölés nem csak szín: 600-as súly + keretes pirula.
 * Fémen az 1.x fém fülgombok maradnak (a végleges fém-kinézet a 4. lépésben dől el), a pirula ott rejtett.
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
  className,
  tabClassName,
}: PillTabsProps) {
  const activeIndex = items.findIndex((it) => it.id === activeId);
  const style = { "--tab-n": items.length, "--tab-i": Math.max(0, activeIndex) } as CSSProperties;
  return (
    <nav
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
