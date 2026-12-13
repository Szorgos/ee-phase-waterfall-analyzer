import { useState, type KeyboardEvent as ReactKeyboardEvent, type RefObject } from "react";
import { Menu } from "@base-ui/react/menu";
import { Check, PanelBottom, PanelLeft, PanelRight, RotateCcw } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import {
  dockFromAltShiftKey,
  dockToVisualSide,
  isRtlDocument,
  visualSideToDock,
  type InspectorDock,
} from "./useInspectorDock";

export interface InspectorDockProps {
  dock: InspectorDock;
  onSelectDock: (next: InspectorDock) => void;
  onReset: () => void;
  triggerRef: RefObject<HTMLButtonElement | null>;
}

/**
 * Az inspektor fejlécében lévő helyválasztó gomb és rádiógombos menü (V3 1b).
 * - Helyek: Jobbra / Balra / Alul / Alaphelyzet (RTL-ben a Jobbra és Balra a tényleges oldalra mutat).
 * - Egérrel és billentyűzettel kezelhető (Enter/Szóköz, nyilak, Escape a hely változtatása nélkül zár).
 * - Alt+Shift+← / → / ↓ közvetlenül áthelyez, ha a fókusz ezen a gombon van.
 */
export function InspectorDockMenu({ dock, onSelectDock, onReset, triggerRef }: InspectorDockProps) {
  const [open, setOpen] = useState(false);
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  const rtl = isRtlDocument();
  const rightValue = visualSideToDock("right", rtl);
  const leftValue = visualSideToDock("left", rtl);
  const visualSide = dockToVisualSide(dock, rtl);

  const TriggerIcon =
    visualSide === "bottom" ? PanelBottom : visualSide === "left" ? PanelLeft : PanelRight;

  const handleTriggerKeyDown = (e: ReactKeyboardEvent<HTMLButtonElement>) => {
    const next = dockFromAltShiftKey(e, rtl);
    if (!next) return;
    e.preventDefault();
    e.stopPropagation();
    onSelectDock(next);
  };

  return (
    <Menu.Root open={open} onOpenChange={setOpen}>
      <Menu.Trigger
        ref={triggerRef}
        className="aq-btn aq-btn-ghost e2-dock-btn"
        aria-label={t("dock.title")}
        title={t("dock.title")}
        data-testid="btn-inspector-dock"
        onKeyDown={handleTriggerKeyDown}
      >
        <TriggerIcon size={14} aria-hidden="true" />
      </Menu.Trigger>
      <Menu.Portal>
        <Menu.Positioner className="e2-dock-positioner" sideOffset={4} align="end">
          <Menu.Popup className="aq-menu-popup e2-dock-menu" data-testid="inspector-dock-menu">
            <Menu.RadioGroup
              value={dock}
              onValueChange={(value) => {
                if (value === "end" || value === "start" || value === "bottom") {
                  setOpen(false);
                  onSelectDock(value);
                }
              }}
            >
              <Menu.RadioItem
                value={rightValue}
                className="aq-menu-item e2-dock-item"
                data-testid="inspector-dock-right"
              >
                <span className="e2-dock-check" aria-hidden="true">
                  {dock === rightValue && <Check size={13} />}
                </span>
                <PanelRight size={13} aria-hidden="true" />
                <span>{t("dock.right")}</span>
              </Menu.RadioItem>

              <Menu.RadioItem
                value={leftValue}
                className="aq-menu-item e2-dock-item"
                data-testid="inspector-dock-left"
              >
                <span className="e2-dock-check" aria-hidden="true">
                  {dock === leftValue && <Check size={13} />}
                </span>
                <PanelLeft size={13} aria-hidden="true" />
                <span>{t("dock.left")}</span>
              </Menu.RadioItem>

              <Menu.RadioItem
                value="bottom"
                className="aq-menu-item e2-dock-item"
                data-testid="inspector-dock-bottom"
              >
                <span className="e2-dock-check" aria-hidden="true">
                  {dock === "bottom" && <Check size={13} />}
                </span>
                <PanelBottom size={13} aria-hidden="true" />
                <span>{t("dock.bottom")}</span>
              </Menu.RadioItem>
            </Menu.RadioGroup>

            <Menu.Separator className="aq-menu-sep" />

            <Menu.Item
              className="aq-menu-item e2-dock-item"
              data-testid="inspector-dock-reset"
              onClick={() => {
                setOpen(false);
                onReset();
              }}
            >
              <span className="e2-dock-check" aria-hidden="true" />
              <RotateCcw size={13} aria-hidden="true" />
              <span>{t("dock.reset")}</span>
            </Menu.Item>

            <Menu.Separator className="aq-menu-sep" />

            <div className="e2-dock-narrow-hint" data-testid="inspector-dock-narrow-hint">
              {t("dock.narrowHint")}
            </div>
          </Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );
}
