import { Disc3 } from "lucide-react";
import { usePlayerStore } from "@/store/playerStore";
import { LyricsText, useCurrentLyrics } from "@/views/nowplaying/Lyrics";
import { StageFullscreen } from "@/views/sound/StageFullscreen";

/**
 * Dalszöveg teljes képernyőn, a közös kerettel (vezérlősáv, Esc / F11 / Kilépés, elhalványulás): balra a borító és a
 * cím, jobbra a szöveg. Szöveg nélküli számnál a nézet nyitva marad, és kiírja, hogy ehhez a számhoz nincs szöveg.
 */
export function LyricsFullscreen({
  art,
  backdrop,
  t,
  onClose,
}: {
  art: string | null;
  backdrop: string | null;
  t: (key: string, vars?: Record<string, string | number>) => string;
  onClose: () => void;
}) {
  const media = usePlayerStore((s) => s.media);
  const { doc, waiting } = useCurrentLyrics();
  const hasTrack = media.available && Boolean(media.title);
  return (
    <StageFullscreen
      dialogLabel={t("lyrics.dialogLabel")}
      dialogTestId="lyrics-fullscreen"
      dialogClassName="aq-ly-fs"
      barTestIdPrefix="lyrics-fs"
      exitBtnTestId="btn-lyrics-fs-exit"
      live={false}
      t={t}
      onClose={onClose}
    >
      <div className="aq-ly-fs-stage">
        {backdrop && (
          <div className="aq-ly-fs-backdrop" aria-hidden="true">
            <img src={backdrop} alt="" />
          </div>
        )}
        <div className="aq-ly-fs-side">
          <div className="aq-ly-fs-cover">
            {art ? <img src={art} alt="" /> : <Disc3 size={96} className="opacity-50" aria-hidden="true" />}
          </div>
          <div className="aq-ly-fs-meta">
            <h2 title={hasTrack ? media.title : undefined}>{hasTrack ? media.title : t("np.nothing")}</h2>
            {hasTrack && media.artist && <p title={media.artist}>{media.artist}</p>}
          </div>
        </div>
        <div className="aq-ly-pane">
          <LyricsText doc={doc} t={t} none={!waiting} />
        </div>
      </div>
    </StageFullscreen>
  );
}
