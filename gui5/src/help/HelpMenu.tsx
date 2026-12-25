import { Menu } from "@base-ui/react/menu";
import { CircleHelp } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { helpArticle, helpLangOf } from "./articles";
import { openHelp } from "./helpStore";
import { HELP_TOPICS, type HelpTopic } from "./topics";
import "./help.css";

/**
 * Egy kártya közös súgója (K2, 2026-12-24): a kártyán egyetlen „Súgó” hivatkozás áll, és ez sorolja fel a kártya
 * sorainak cikkeit a címükkel. Így soronként nem ismétlődik a „Súgó” felirat, de minden cikk egy kattintással nyílik.
 * A menü pontjai ugyanazt a `help-link-<téma>` azonosítót kapják, mint a `HelpLink`.
 */
export function HelpMenu({ topics, testId }: { topics: ReadonlyArray<HelpTopic>; testId: string }) {
  const lang = useAppStore((s) => s.lang);
  const helpLang = helpLangOf(lang);
  return (
    <Menu.Root>
      <Menu.Trigger className="aq-help-link" data-short title={translate(lang, "help.title")} data-testid={testId}>
        <CircleHelp size={13} aria-hidden="true" />
        <span>{translate(lang, "help.title")}</span>
      </Menu.Trigger>
      <Menu.Portal>
        <Menu.Positioner className="e2-dock-positioner" sideOffset={6} align="end">
          <Menu.Popup className="aq-menu-popup aq-help-menu" data-testid={`${testId}-menu`}>
            {topics.map((topic) => {
              const id = HELP_TOPICS[topic];
              return (
                <Menu.Item
                  key={topic}
                  className="aq-menu-item"
                  onClick={() => openHelp(id)}
                  data-testid={`help-link-${topic}`}
                >
                  <span>{helpArticle(helpLang, id)?.title ?? id}</span>
                </Menu.Item>
              );
            })}
          </Menu.Popup>
        </Menu.Positioner>
      </Menu.Portal>
    </Menu.Root>
  );
}
