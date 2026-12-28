import { Clapperboard } from "lucide-react";
import { useEffect, useState } from "react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useVideoStore } from "@/store/videoStore";

/** Film kis képe a sorban. A natív rész készíti és tárolja; ahol nincs (böngésző, ismeretlen fájl), filmikon látszik. */
export function FilmThumb({ id, library = false }: { id: string; library?: boolean }) {
  const src = useVideoStore((s) => s.posters[id]);
  const ask = useVideoStore((s) => (library ? s.askLibraryPoster : s.askPoster));
  useEffect(() => ask(id), [id, ask]);
  return (
    <span className="aq-vid-thumb" aria-hidden="true" data-testid="video-thumb">
      {src ? <img src={src} alt="" /> : <Clapperboard size={13} />}
    </span>
  );
}

/** A sor tetején az utoljára félbehagyott film (ha nem épp az megy): kattintásra onnan folytatódik. */
export function ResumeRow() {
  const lang = useAppStore((s) => s.lang);
  const recent = useVideoStore((s) => s.recent);
  const current = useVideoStore((s) => (s.engine && s.engine.status !== "idle" ? s.engine.id : ""));
  const play = useVideoStore((s) => s.playKnown);
  const film = recent.find((x) => x.available && x.position > 0 && x.id !== current);
  if (!film) return null;
  const left = Math.max(1, Math.ceil((film.duration - film.position) / 60));
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const text = film.duration <= 0 ? "" : left >= 60 ? t("video.leftHM", { h: Math.floor(left / 60), m: left % 60 }) : t("video.leftM", { m: left });
  return (
    <button type="button" className="aq-vid-resume" onClick={() => play(film.id)} title={film.title} data-testid="btn-video-resume-row">
      <FilmThumb id={film.id} />
      <span className="aq-vid-resume-body">
        <span className="aq-vid-resume-head">
          <b>{t("video.resumeRow")}</b>
          <span>{text}</span>
        </span>
        <strong dir="auto">{film.title}</strong>
        <i aria-hidden="true"><i style={{ width: `${film.duration > 0 ? Math.min(100, (100 * film.position) / film.duration) : 0}%` }} /></i>
      </span>
    </button>
  );
}

/** Videófájl húzása az ablak fölött: nagy célterület. Csak akkor jelenik meg, ha a húzottak között van videó. */
export function VideoDrop() {
  const lang = useAppStore((s) => s.lang);
  const drag = useVideoStore((s) => s.dragVideo);
  const drop = useVideoStore((s) => s.dropFiles);
  const [over, setOver] = useState(false);
  // Fájl elengedése ott, ahol semmi nem várja: a WebKit különben a fájlt nyitná meg az Aqulify helyén
  useEffect(() => {
    const block = (e: DragEvent) => {
      if (e.defaultPrevented || !Array.from(e.dataTransfer?.types ?? []).some((x) => x === "Files" || x === "text/uri-list")) return;
      e.preventDefault();
      if (e.dataTransfer) e.dataTransfer.dropEffect = "none";
    };
    window.addEventListener("dragover", block);
    window.addEventListener("drop", block);
    return () => {
      window.removeEventListener("dragover", block);
      window.removeEventListener("drop", block);
    };
  }, []);
  useEffect(() => {
    if (!drag) return;
    setOver(false);
    const allow = (e: DragEvent) => { e.preventDefault(); setOver(true); };
    const take = (e: DragEvent) => { e.preventDefault(); e.stopPropagation(); drop(); };
    // a dragleave az elemek között is jön: csak az ablak elhagyása számít
    const leave = (e: DragEvent) => { if (e.relatedTarget === null) useVideoStore.setState({ dragVideo: false }); };
    window.addEventListener("dragover", allow, true);
    window.addEventListener("drop", take, true);
    window.addEventListener("dragleave", leave, true);
    return () => {
      window.removeEventListener("dragover", allow, true);
      window.removeEventListener("drop", take, true);
      window.removeEventListener("dragleave", leave, true);
    };
  }, [drag, drop]);
  if (!drag) return null;
  return (
    <div className="aq-vid-drop" data-over={over} data-testid="video-drop">
      <Clapperboard size={34} aria-hidden="true" />
      <p>{translate(lang, "video.drop")}</p>
    </div>
  );
}
