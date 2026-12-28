import { Pause } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useQuietPaused, useQuietStore } from "@/store/quietStore";
import "@/styles/views/quiet.css";

/**
 * „A grafikon szünetel … · Mutasd most”. `over`: a rajz alján, a rajz fölött; `row`: külön sor a rajz alatt; `stage`: a
 * folyamatosan mozgó nézetek helyén, amelyek szünetben nem is készülnek el (így nem is terhelnek).
 */
export function QuietNotice({ place }: { place: "over" | "row" | "stage" }) {
  const lang = useAppStore((s) => s.lang);
  const paused = useQuietPaused();
  const show = useQuietStore((s) => s.show);
  if (!paused) return null;
  return (
    <div className="aq-quiet" data-place={place} data-testid="quiet-notice">
      <div>
        <Pause size={14} aria-hidden="true" />
        <span>{translate(lang, "quiet.paused", { name: translate(lang, "quiet.name") })}</span>
        <button type="button" className="aq-btn" onClick={show} data-testid="btn-quiet-show">
          {translate(lang, "quiet.showNow")}
        </button>
      </div>
    </div>
  );
}