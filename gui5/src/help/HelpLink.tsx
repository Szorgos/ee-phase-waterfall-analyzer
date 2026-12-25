import { CircleHelp } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { helpArticle, helpLangOf } from "./articles";
import { openHelp } from "./helpStore";
import { HELP_TOPICS, type HelpTopic } from "./topics";
import "./help.css";

/**
 * Kis hivatkozás a nézethez illő súgócikkre. Mindig felirattal: `short` esetén csak „Súgó” (szűk eszköztárba), különben a
 * cikk címével együtt. A `textKey` saját feliratot ad (i18n-kulcs). Az oldalsó panel sarkába egyetlen „?” gomb fér
 * (shell.css): ha a panelen második hivatkozás is van, az `inline`, és a saját helyén marad, felirattal.
 */
export function HelpLink({
  topic,
  short = false,
  inline = false,
  textKey,
}: {
  topic: HelpTopic;
  short?: boolean;
  inline?: boolean;
  textKey?: string;
}) {
  const lang = useAppStore((s) => s.lang);
  const id = HELP_TOPICS[topic];
  const title = helpArticle(helpLangOf(lang), id)?.title ?? "";
  const full = translate(lang, "help.linkTitle", { title });
  return (
    <button
      type="button"
      className="aq-help-link"
      data-short={short || undefined}
      data-inline={inline || undefined}
      onClick={() => openHelp(id)}
      aria-label={textKey ? undefined : full}
      title={full}
      data-testid={`help-link-${topic}`}
    >
      <CircleHelp size={13} aria-hidden="true" />
      <span>{textKey ? translate(lang, textKey) : short ? translate(lang, "help.title") : full}</span>
    </button>
  );
}
