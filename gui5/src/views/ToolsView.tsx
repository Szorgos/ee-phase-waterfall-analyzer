import { Wrench } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";

function ToolsStage() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <section className="rounded-md border border-border bg-surface-1 p-5 shadow-[var(--shadow-panel)] max-w-5xl">
      <div className="flex items-center gap-2 mb-3">
        <Wrench size={16} className="text-accent-text" aria-hidden="true" />
        <h1 className="m-0 text-[15px] font-semibold text-ink">{t("nav.tools")}</h1>
      </div>
      <p className="m-0 text-[13px] text-ink-muted">{t("ui5.stagePlaceholder")}</p>
    </section>
  );
}

function ToolsInspector() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <div className="flex flex-col gap-3">
      <h2 className="m-0 text-[13px] font-semibold text-ink">{t("nav.tools")}</h2>
      <p className="m-0 text-[12px] text-ink-muted">{t("ui5.inspectorPlaceholder")}</p>
    </div>
  );
}

export function buildToolsViewSlots(): ViewSlots {
  return {
    stage: <ToolsStage />,
    inspector: <ToolsInspector />,
  };
}
