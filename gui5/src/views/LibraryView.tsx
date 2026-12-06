import { Library } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";

function LibraryStage() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <section className="rounded-md border border-border bg-surface-1 p-5 shadow-[var(--shadow-panel)] max-w-5xl">
      <div className="flex items-center gap-2 mb-3">
        <Library size={16} className="text-accent-text" aria-hidden="true" />
        <h1 className="m-0 text-[15px] font-semibold text-ink">{t("view.library")}</h1>
      </div>
      <p className="m-0 text-[13px] text-ink-muted">{t("ui5.stagePlaceholder")}</p>
    </section>
  );
}

function LibraryInspector() {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <div className="flex flex-col gap-3">
      <h2 className="m-0 text-[13px] font-semibold text-ink">{t("np.queue")}</h2>
      <p className="m-0 text-[12px] text-ink-muted">{t("np.queueEmpty")}</p>
    </div>
  );
}

export function buildLibraryViewSlots(): ViewSlots {
  return {
    stage: <LibraryStage />,
    inspector: <LibraryInspector />,
  };
}
