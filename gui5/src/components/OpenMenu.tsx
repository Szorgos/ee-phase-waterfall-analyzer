import { Dialog } from "@base-ui/react/dialog";
import { Menu } from "@base-ui/react/menu";
import { ChevronUp, Clapperboard, FolderOpen, FolderPlus, Globe, Music, X } from "lucide-react";
import { useEffect, useRef, useState } from "react";
import { formatDuration } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { useVideoStore } from "@/store/videoStore";
import { FilmThumb } from "@/views/nowplaying/VideoQueue";
import { hasNativeAudioFilePicker, hasNativeVideoPicker, pickNativeAudioFile, pickNativeVideoFile } from "@/ws/nativeBridge";
import { comboOf, keyActionOf, keyLabel, useKeysStore } from "@/store/keysStore";

/** Csak http és https nyitható; a motor és a lejátszó is ellenőrzi (include/video_types.hpp). */
export function isVideoUrl(text: string): boolean {
  if (!/^https?:\/\/[^\s"\\<>]+$/i.test(text) || text.length > 2048) return false;
  try {
    return new URL(text).hostname !== "";
  } catch {
    return false;
  }
}

/** Ennyi legutóbbi film fér a menübe; a többi a lejátszási sorból és a telefonról érhető el. */
const MAX_RECENT = 3;

/** Nyitható-e innen film fájlból: az ablaknak le kell tudnia játszani, és a motornak ezen a gépen kell lennie. */
export function useCanOpenFilm(): boolean {
  const here = useAppStore((s) => s.activeTargetId === "local");
  return useVideoStore((s) => s.engine !== null) && here && hasNativeVideoPicker();
}

/**
 * „Megnyitás”: film, zene, hálózati cím, mappa a Zenetárba és a legutóbbi filmek. Az alsó sávon minden lapon ott van
 * (alapból a Ctrl+O is ezt nyitja), és az üres Most szól lapon is. Csak az a pont látszik, ami ebben az ablakban működik:
 * böngészőben és távoli gépnél fájl nem nyitható, videó nélküli rendszeren film sem.
 */
export function OpenMenu({ stage = false }: { stage?: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const local = useAppStore((s) => s.activeTargetId === "local");
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const hasEngine = useVideoStore((s) => s.engine !== null);
  const recent = useVideoStore((s) => s.recent);
  const openFiles = useVideoStore((s) => s.openFiles);
  const openUrl = useVideoStore((s) => s.openUrl);
  const playKnown = useVideoStore((s) => s.playKnown);
  const openMusicFile = usePlayerStore((s) => s.openMusicFile);
  const openModal = useSystemStore((s) => s.openModal);
  const [open, setOpen] = useState(false);
  const [asking, setAsking] = useState(false);
  const [text, setText] = useState("");
  const [bad, setBad] = useState(false);
  const urlInput = useRef<HTMLInputElement | null>(null);
  const canFilm = useCanOpenFilm() && connected;
  const canMusic = local && connected && hasNativeAudioFilePicker();
  const films = hasEngine && connected ? recent.filter((x) => x.available).slice(0, MAX_RECENT) : [];
  const t = (key: string) => translate(lang, key);
  const combo = useKeysStore((s) => s.keys.open);
  const keys = keyLabel(combo, t("key.space"));
  const tip = keys ? `${t("video.open")} (${keys})` : t("video.open");

  useEffect(() => {
    if (stage) return;
    const onKey = (e: KeyboardEvent) => {
      if (comboOf(e) === "Mod+O") e.preventDefault();   // a webnézet saját fájlmegnyitása a program helyére töltené a fájlt
      if (keyActionOf(e) !== "open") return;
      e.preventDefault();
      if (useVideoStore.getState().fullscreen || document.querySelector(':is([role="dialog"], [role="alertdialog"]):not([data-closed])')) return;
      setOpen(true);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [stage]);

  const pickFilm = () => void pickNativeVideoFile().then((path) => { if (path) openFiles([path]); });
  const pickMusic = () => void pickNativeAudioFile().then((path) => { if (path) openMusicFile(path); });
  return (
    <>
      <Menu.Root open={open} onOpenChange={setOpen}>
        <Menu.Trigger
          className={stage ? "aq-btn aq-btn-primary aq-open-stage" : "aq-btn aq-pb-btn aq-open-bar"}
          title={stage ? undefined : tip}
          aria-label={stage ? undefined : tip}
          data-testid={stage ? "btn-open-stage" : "player-open"}
        >
          <FolderOpen size={stage ? 17 : 15} aria-hidden="true" />
          <span>{t("video.open")}{stage && "…"}</span>
          {!stage && <ChevronUp size={12} aria-hidden="true" />}
        </Menu.Trigger>
        <Menu.Portal>
          <Menu.Positioner className="aq-popover-positioner" side={stage ? "bottom" : "top"} sideOffset={8} align="center">
            <Menu.Popup className="aq-menu-popup aq-open-menu" data-testid="open-menu">
              {canFilm && <Menu.Item className="aq-menu-item" onClick={pickFilm} data-testid="open-film"><Clapperboard size={16} aria-hidden="true" />{t("open.film")}</Menu.Item>}
              {canMusic && <Menu.Item className="aq-menu-item" onClick={pickMusic} data-testid="open-music"><Music size={16} aria-hidden="true" />{t("open.music")}</Menu.Item>}
              {canFilm && (
                <Menu.Item className="aq-menu-item" onClick={() => { setText(""); setBad(false); setAsking(true); }} data-testid="open-url">
                  <Globe size={16} aria-hidden="true" />{t("video.openUrl")}
                </Menu.Item>
              )}
              {(canFilm || canMusic) && <Menu.Separator className="aq-menu-separator" />}
              <Menu.Item className="aq-menu-item" onClick={() => openModal("libraryRoots")} data-testid="open-folder"><FolderPlus size={16} aria-hidden="true" />{t("open.folder")}</Menu.Item>
              {films.length > 0 && (
                <Menu.Group>
                  <Menu.Separator className="aq-menu-separator" />
                  <Menu.GroupLabel className="aq-open-label">{t("open.recent")}</Menu.GroupLabel>
                  {films.map((f) => (
                    <Menu.Item key={f.id} className="aq-menu-item" onClick={() => playKnown(f.id)} title={f.title} data-testid="open-recent">
                      <FilmThumb id={f.id} />
                      <span className="aq-open-name" dir="auto">{f.title}</span>
                      {f.duration > 0 && <small>{f.position > 0 ? `−${formatDuration(f.duration - f.position)}` : formatDuration(f.duration)}</small>}
                    </Menu.Item>
                  ))}
                </Menu.Group>
              )}
            </Menu.Popup>
          </Menu.Positioner>
        </Menu.Portal>
      </Menu.Root>
      <Dialog.Root open={asking} onOpenChange={setAsking}>
        <Dialog.Portal>
          <Dialog.Backdrop className="aq-dialog-backdrop" />
          <Dialog.Popup className="aq-dialog-popup" initialFocus={urlInput} data-testid="dialog-video-url">
            <div className="flex items-center justify-between gap-2">
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("video.urlTitle")}</Dialog.Title>
              <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")} data-testid="btn-video-url-close">
                <X size={14} aria-hidden="true" />
              </Dialog.Close>
            </div>
            <Dialog.Description className="m-0 mt-2 text-[13px] text-ink-muted">{t("video.urlHint")}</Dialog.Description>
            <form
              onSubmit={(e) => {
                e.preventDefault();
                const url = text.trim();
                if (!isVideoUrl(url)) { setBad(true); return; }
                setAsking(false);
                openUrl(url);
              }}
            >
              <input
                ref={urlInput}
                className="aq-input w-full aq-vid-url"
                value={text}
                dir="ltr"
                spellCheck={false}
                autoComplete="off"
                placeholder="https://"
                aria-label={t("video.urlTitle")}
                aria-invalid={bad}
                onChange={(e) => { setText(e.target.value); setBad(false); }}
                data-testid="video-url-input"
              />
              {bad && <p className="m-0 mt-2 text-[12px] text-danger" role="alert" data-testid="video-url-bad">{t("video.urlBad")}</p>}
              <div className="flex items-center justify-end gap-2 aq-actions mt-5">
                <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
                <button type="submit" className="aq-btn aq-btn-primary" data-testid="btn-video-url-open">{t("video.open")}</button>
              </div>
            </form>
          </Dialog.Popup>
        </Dialog.Portal>
      </Dialog.Root>
    </>
  );
}
