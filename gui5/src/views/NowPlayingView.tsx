import { Disc3 } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";

function NowPlayingStage() {
  const lang = useAppStore((s) => s.lang);
  const player = useAppStore((s) => s.player);
  const t = (key: string) => translate(lang, key);

  return (
    <div className="flex flex-col items-center justify-center min-h-[320px] h-full text-center">
      <div
        className="flex items-center justify-center w-36 h-36 rounded-lg border border-border bg-surface-1 text-ink-muted shadow-[var(--shadow-md)] mb-5"
        aria-hidden="true"
      >
        <Disc3 size={48} />
      </div>
      <h1 className="m-0 text-[18px] font-semibold text-ink">
        {player.title || t("nav.cover")}
      </h1>
      <p className="m-0 mt-1.5 text-[13px] text-ink-muted">
        {player.artist || t("ui5.stagePlaceholder")}
      </p>
    </div>
  );
}

/**
 * A „Most szól” nézet teljes színpados – szándékosan NEM tölti ki az inspector slotot (DESIGN.md 2.1).
 */
export function buildNowPlayingViewSlots(): ViewSlots {
  return {
    stage: <NowPlayingStage />,
  };
}
