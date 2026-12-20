import type { ReactNode } from "react";
import { Menu } from "@base-ui/react/menu";
import { MoreHorizontal } from "lucide-react";

export interface ActionMenuEntry {
  id: string;
  label: string;
  icon?: ReactNode;
  danger?: boolean;
  disabled?: boolean;
  separatorBefore?: boolean;
  /** F3: a menüpont `data-testid`-je (pl. a mérési pont IR-műveletei) */
  testId?: string;
  onSelect: () => void;
}

export interface ActionMenuProps {
  ariaLabel: string;
  entries: readonly ActionMenuEntry[];
  triggerClassName?: string;
  /** A „⋯” ikon mérete (px); alapból 14. */
  iconSize?: number;
  testId?: string;
}

/**
 * Kontextus- és műveletmenü Base UI Menu-vel (F-057, R11).
 * Billentyűzettel navigálható, fókuszkezelt, RTL-kompatibilis.
 */
export function ActionMenu({
  ariaLabel,
  entries,
  triggerClassName = "aq-btn aq-btn-ghost h-7 w-7 p-0",
  iconSize = 14,
  testId,
}: ActionMenuProps) {
  if (entries.length === 0) return null;

  return (
    <Menu.Root>
      <Menu.Trigger
        className={triggerClassName}
        aria-label={ariaLabel}
        title={ariaLabel}
        data-testid={testId}
        onClick={(e) => e.stopPropagation()}
      >
        <MoreHorizontal size={iconSize} aria-hidden="true" />
      </Menu.Trigger>
      <Menu.Portal>
        {/* A réteg a pozicionálón van (R1, --z-popover): a felugró z-indexe helyzet nélkül nem hat, a törzs
            (.e2-body) pedig saját rétegrendet nyit, így osztály nélkül a menü a tartalom alá kerülne (L9). */}
        <Menu.Positioner className="aq-popover-positioner" sideOffset={4} align="end">
          <Menu.Popup className="aq-menu-popup">
            {entries.map((entry) => (
              <div key={entry.id}>
                {entry.separatorBefore && <Menu.Separator className="aq-menu-sep" />}
                <Menu.Item
                  className={`aq-menu-item ${entry.danger ? "aq-menu-item-danger" : ""}`}
                  disabled={entry.disabled}
                  data-testid={entry.testId}
                  onClick={() => entry.onSelect()}
                >
                  {entry.icon && <span aria-hidden="true">{entry.icon}</span>}
                  <span className="truncate">{entry.label}</span>
                </Menu.Item>
              </div>
            ))}
          </Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );
}
