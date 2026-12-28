import { Disc3, Download } from "lucide-react";
import { OpenMenu, useCanOpenFilm } from "@/components/OpenMenu";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useVideoStore } from "@/store/videoStore";
import { ResumeRow } from "@/views/nowplaying/VideoQueue";

/**
 * Most szól, ha nem szól semmi (elfogadott rajz, 2026-12-28): ide húzható a film (és a zene, ha az ablak azt is átadja), alatta a Megnyitás gomb, a Zenetár és
 * a félbehagyott film. A behúzást a VideoDrop fogadja, az egész ablakon. Ahol film nem nyitható, a lap nem ígér behúzást.
 */
export function EmptyStage() {
  const lang = useAppStore((s) => s.lang);
  const setActiveView = useAppStore((s) => s.setActiveView);
  const canFilm = useCanOpenFilm();
  const audioDrop = useVideoStore((s) => s.audioDrop);
  const [before = "", link = "", after = ""] = translate(lang, "open.library").split(/[[\]]/);
  const Icon = canFilm ? Download : Disc3;
  return (
    <div className="aq-np-empty" data-drop={canFilm} data-testid="np-empty">
      <Icon size={42} aria-hidden="true" />
      <h2 data-testid="np-title">{translate(lang, canFilm ? (audioDrop ? "open.dropAny" : "open.drop") : "np.nothing")}</h2>
      <OpenMenu stage />
      <p>
        {before}
        <button type="button" onClick={() => setActiveView("library")} data-testid="btn-empty-library">{link}</button>
        {after}
      </p>
      <ResumeRow />
    </div>
  );
}
