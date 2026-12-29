import { ShieldAlert } from "lucide-react";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { T } from "@/views/nowplaying/VideoPackageCopy";

/**
 * Mac: bekapcsolt aktív keresztváltónál a film nem szól, mert a hangja nem bomlik sávokra (a motor oka: `crossover`).
 * „Kikapcsolom és indítom” gomb szándékosan nincs: a saját erősítőn lévő magassugárzó éppen akkor kapna teljes sávú hangot.
 */
export function CrossoverStop({ t, stopped = false, small = false }: { t: T; stopped?: boolean; small?: boolean }) {
  return (
    <div className="aq-vid-xover" data-small={small} data-testid="video-crossover">
      {!small && <ShieldAlert size={30} aria-hidden="true" />}
      <h3>{t(stopped ? "video.xover.stopped" : "video.xover.blocked")}</h3>
      <p>{t("video.xover.why")}</p>
      <p><b>{t("video.xover.what")}</b> {t("video.xover.do")}</p>
      <button
        type="button"
        className="aq-btn aq-btn-primary"
        onClick={() => {
          useDspStore.getState().setSelectedModule("outputs");
          useAppStore.getState().setActiveView("sound");
        }}
        data-testid="btn-video-crossover"
      >
        {t("video.xover.open")}
      </button>
    </div>
  );
}
