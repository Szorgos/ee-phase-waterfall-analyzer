import { useEffect, useState } from "react";
import { Clapperboard, Play } from "lucide-react";
import { wantPosterNow } from "@/store/libraryPosters";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { filmPos, useVideoStore } from "@/store/videoStore";
import type { T } from "@/views/nowplaying/VideoPanels";
import { sendEngineMessage } from "@/ws/session";

/** A film vége előtt ennyivel jön elő a kártya; ha a végére tekernek, ennél kevesebb idővel már nem villan fel. */
export const NEXT_PART_S = 10;
const TOO_LATE_S = 3;
/** Ennél rövidebb filmnél nincs kártya. */
const SHORT_FILM_S = 30;
/** A kis kép ennyivel a vége előtt készül el, egyetlen kép a film közben. */
const POSTER_S = 60;

/**
 * Mennyi idő múlva indul a sorozat következő része (egész mp); null: a kártya nem látszik. A motor mondja meg, hogy magától indul-e valami
 * (`nextEpisode`): „Megállás a film végén” és elalvásidőzítő mellett, meg az utolsó résznél nem.
 */
export function useNextPart(): { left: number | null; index: number; id: string; title: string } {
  const index = useSystemStore((s) => s.lastStatus?.queue?.nextEpisode ?? -1);
  const item = usePlayerStore((s) => (index >= 0 ? s.queueItems[index] : undefined));
  const token = useVideoStore((s) => s.engine?.token ?? 0);
  const status = useVideoStore((s) => s.engine?.status);
  const id = item?.kind === "video" ? item.id : "";
  const [shown, setShown] = useState<{ token: number; left: number } | null>(null);
  const [soon, setSoon] = useState(false);
  const running = id !== "" && status === "playing";
  useEffect(() => {
    if (!running) return;
    const look = () => {
      const e = useVideoStore.getState().engine;
      const duration = e?.duration ?? 0;
      // részváltás után egy pillanatig a lejátszó állapota még az előző filmé: annak a helyéből nem számolunk
      if (!e || duration < SHORT_FILM_S || usePlayerStore.getState().media.title !== e.title) return;
      const speed = typeof e.settings?.speed === "number" && e.settings.speed > 0 ? e.settings.speed : 1;
      const left = (duration - filmPos()) / speed;
      setSoon(left <= POSTER_S);
      setShown((was) => {
        const open = was?.token === e.token;
        if (left > NEXT_PART_S || (!open && left < TOO_LATE_S)) return null;
        const n = Math.max(0, Math.ceil(left));
        return open && was.left === n ? was : { token: e.token, left: n };
      });
    };
    look();
    const h = setInterval(look, 200);
    return () => clearInterval(h);
  }, [running]);
  useEffect(() => { if (soon && id) wantPosterNow(id); }, [soon, id]);
  // a film végén a kártya a következő rész megnyitásáig ott marad
  const visible = shown !== null && shown.token === token && id !== "" && (status === "playing" || status === "ended");
  return { left: visible ? shown.left : null, index, id, title: item?.title ?? "" };
}

/** „Következő rész”: a film utolsó másodperceiben, a kép sarkában (elfogadott rajz: _eszkozok/epizodok-580/A-sarokkartya.png). Fókuszt nem kér. */
export function NextPartCard({ t, next, raised }: { t: T; next: ReturnType<typeof useNextPart>; raised: boolean }) {
  const src = useVideoStore((s) => s.posters[next.id]);
  const queueJump = usePlayerStore((s) => s.queueJump);
  if (next.left === null) return null;
  return (
    <section className="aq-vid-next" data-raised={raised} aria-label={t("video.nextPart")} data-testid="video-next-part">
      <div className="aq-vid-next-film">
        <span className="aq-vid-next-pic" aria-hidden="true">{src ? <img src={src} alt="" /> : <Clapperboard size={22} />}</span>
        <span className="aq-vid-next-text">
          <span role="status">
            <small>{t("video.nextPart")}</small>
            <strong dir="auto" title={next.title}>{next.title}</strong>
          </span>
          <small className="aq-vid-next-left">{t("video.nextIn", { n: next.left })}</small>
        </span>
      </div>
      <i className="aq-vid-next-bar" aria-hidden="true"><i style={{ width: `${100 * (1 - next.left / NEXT_PART_S)}%` }} /></i>
      <div className="aq-vid-next-btns">
        <button type="button" data-main="" onClick={() => queueJump(next.index)} data-testid="btn-next-part-now"><Play size={15} aria-hidden="true" />{t("video.playNow")}</button>
        <button type="button" onClick={() => sendEngineMessage({ type: "stop_after", mode: "item", only: true })} data-testid="btn-next-part-cancel">{t("common.cancel")}</button>
      </div>
    </section>
  );
}
