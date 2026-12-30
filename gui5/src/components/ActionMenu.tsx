import type { KeyboardEvent, MouseEvent, ReactNode } from "react";
import { create } from "zustand";
import { Menu } from "@base-ui/react/menu";
import { ChevronRight, MoreHorizontal } from "lucide-react";

export interface ActionMenuEntry {
  id: string;
  label: string;
  icon?: ReactNode;
  danger?: boolean;
  disabled?: boolean;
  /** Letiltott pontnál: miért nem választható (buborék) */
  reason?: string;
  separatorBefore?: boolean;
  /** Csoportcím a menüpont fölött */
  heading?: string;
  /** Halk felirat a sor végén: billentyű vagy darabszám */
  hint?: string;
  /** Almenü; ilyenkor az `onSelect` nem fut le */
  children?: readonly ActionMenuEntry[];
  /** F3: a menüpont `data-testid`-je (pl. a mérési pont IR-műveletei) */
  testId?: string;
  onSelect?: () => void;
}

export interface ActionMenuProps {
  ariaLabel: string;
  /** Függvényként csak nyitáskor készülnek el: több száz soros listánál így a zárt menük nem kerülnek semmibe */
  entries: readonly ActionMenuEntry[] | (() => readonly ActionMenuEntry[]);
  triggerClassName?: string;
  /** A „⋯” ikon mérete (px); alapból 14. */
  iconSize?: number;
  testId?: string;
}

/** A menü sorai: ugyanaz a „⋯” gomb, a jobb gomb és a menü billentyű alatt. */
export function ActionItems({ entries }: { entries: ActionMenuProps["entries"] }) {
  return (typeof entries === "function" ? entries() : entries).map((entry) => {
    const inner = (
      <>
        {entry.icon && <span className="aq-menu-ikon" aria-hidden="true">{entry.icon}</span>}
        <span className="truncate">{entry.label}</span>
      </>
    );
    return (
      <div key={entry.id}>
        {entry.separatorBefore && <Menu.Separator className="aq-menu-sep" />}
        {entry.heading && <div className="aq-menu-fej" aria-hidden="true">{entry.heading}</div>}
        {entry.children ? (
          <Menu.SubmenuRoot>
            <Menu.SubmenuTrigger className="aq-menu-item" disabled={entry.disabled} title={entry.disabled ? entry.reason : undefined} data-testid={entry.testId}>
              {inner}
              <span className="aq-menu-jobb" aria-hidden="true"><ChevronRight size={13} className="aq-menu-nyil" /></span>
            </Menu.SubmenuTrigger>
            <Menu.Portal>
              <Menu.Positioner className="aq-popover-positioner" sideOffset={2} alignOffset={-4}>
                <Menu.Popup className="aq-menu-popup aq-menu-hosszu"><ActionItems entries={entry.children} /></Menu.Popup>
              </Menu.Positioner>
            </Menu.Portal>
          </Menu.SubmenuRoot>
        ) : (
          <Menu.Item
            className={`aq-menu-item ${entry.danger ? "aq-menu-item-danger" : ""}`}
            disabled={entry.disabled}
            title={entry.disabled ? entry.reason : undefined}
            data-testid={entry.testId}
            onClick={() => entry.onSelect?.()}
          >
            {inner}
            {entry.hint && <span className="aq-menu-jobb" aria-hidden="true">{entry.hint}</span>}
          </Menu.Item>
        )}
      </div>
    );
  });
}

/**
 * Műveletmenü a „⋯” gombbal, Base UI Menu-vel (F-057, R11).
 * Billentyűzettel navigálható, fókuszkezelt, RTL-kompatibilis.
 */
export function ActionMenu({
  ariaLabel,
  entries,
  triggerClassName = "aq-btn aq-btn-ghost h-7 w-7 p-0",
  iconSize = 14,
  testId,
}: ActionMenuProps) {
  if (typeof entries !== "function" && entries.length === 0) return null;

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
          <Menu.Popup className="aq-menu-popup"><ActionItems entries={entries} /></Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );
}

/* ---- Jobb gomb és menü billentyű ---- */

interface ContextMenuState {
  open: boolean;
  label: string;
  entries: readonly ActionMenuEntry[];
  anchor: { getBoundingClientRect: () => DOMRect } | null;
  /** Bezárás után ide tér vissza a fókusz */
  back: HTMLElement | null;
}

/** Egyetlen menü az egész nézetnek: több száz sornál nem kell soronként külön menüt építeni. */
const useContextMenu = create<ContextMenuState>(() => ({ open: false, label: "", entries: [], anchor: null, back: null }));

/** A mutató helyén nyit; billentyűről a fókuszban lévő elem alatt. */
function openContextMenu(label: string, entries: readonly ActionMenuEntry[], from: HTMLElement, at?: { x: number; y: number }): void {
  if (entries.length === 0) return;
  const active = document.activeElement;
  const back = active instanceof HTMLElement && from.contains(active) ? active : from.querySelector<HTMLElement>("button");
  const rect = at
    ? ({ x: at.x, y: at.y, left: at.x, right: at.x, top: at.y, bottom: at.y, width: 0, height: 0, toJSON: () => at } as DOMRect)
    : (back ?? from).getBoundingClientRect();
  useContextMenu.setState({ open: true, label, entries, anchor: { getBoundingClientRect: () => rect }, back });
}

/**
 * Az elem jobb gombos menüje. A pontokat függvény adja, így csak megnyitáskor készülnek el.
 * A szövegmezők saját (másolás, beillesztés) menüje megmarad.
 */
export function contextMenuProps(label: string, entries: () => readonly ActionMenuEntry[]) {
  return {
    onContextMenu: (e: MouseEvent<HTMLElement>) => {
      if ((e.target as Element).closest?.("input, textarea")) return;
      e.preventDefault();
      e.stopPropagation();
      // A menü billentyű után a böngésző külön eseményt is küld, a mutató helye nélkül: a menü akkor már nyitva van
      if (useContextMenu.getState().open && e.button !== 2) return;
      openContextMenu(label, entries(), e.currentTarget, e.clientX || e.clientY ? { x: e.clientX, y: e.clientY } : undefined);
    },
    onKeyDown: (e: KeyboardEvent<HTMLElement>) => {
      if (e.key !== "ContextMenu" && !(e.key === "F10" && e.shiftKey)) return;
      if ((e.target as Element).closest?.("input, textarea")) return;
      e.preventDefault();
      e.stopPropagation();
      openContextMenu(label, entries(), e.currentTarget);
    },
  };
}

/** A jobb gombos menü helye: nézetenként egyszer kell kitenni. */
export function ContextMenuHost() {
  const { open, label, entries, anchor, back } = useContextMenu();
  return (
    <Menu.Root open={open} onOpenChange={(o) => { if (!o) useContextMenu.setState({ open: false }); }}>
      <Menu.Portal>
        <Menu.Positioner className="aq-popover-positioner" anchor={anchor} side="bottom" align="start" sideOffset={2}>
          <Menu.Popup className="aq-menu-popup" aria-label={label} data-testid="context-menu" finalFocus={() => (back?.isConnected ? back : false)}>
            <ActionItems entries={entries} />
          </Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );
}
