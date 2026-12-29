import { Disc3, Maximize2, MicVocal } from "lucide-react";
import { type CSSProperties, useCallback, useEffect, useRef, useState } from "react";
import { ActiveExtras } from "@/components/PlayExtras";
import { formatMediaFmt } from "@/components/PlayerBar";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { setLyricsOn, useLyricsOn } from "@/store/lyricsStore";
import { usePlayerStore } from "@/store/playerStore";
import { useProfileMismatch } from "@/store/profileMatch";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { buildCoverBackdrop } from "@/utils/coverBackdrop";
import { COVER_SMALL_PX, coverKey, imageShortSide, searchCover, useCoverOnlineEnabled } from "@/utils/coverSearch";
import { UPSCALE_RETRY_MS, upscaleCover } from "@/utils/coverUpscale";
import { currentGfx } from "@/utils/hostEnv";
import { useNpDspOpen } from "@/views/nowplaying/DspCard";
import { LyricsText, lyricsSourceText, useCurrentLyrics } from "@/views/nowplaying/Lyrics";
import { LyricsFullscreen } from "@/views/nowplaying/LyricsFullscreen";
import "@/styles/views/dalszoveg.css";

/**
 * Most szól borító és cím (asztali újradizájn, G1; DESIGN.md 2.0):
 * - A borító mellett nagy betűvel a cím, alatta az előadó, az album, a profil és a jelvénysor (formátum,
 *   forrásalkalmazás, online borító forrása). A DSP állapota a jelút sorában van (DspCard), itt nem ismétlődik.
 * - R6: kicsinyített (24×24 offscreen canvas) statikus borítóháttér, filter: blur és backdrop-filter nélkül;
 *   alacsony grafikánál és CORS hiba esetén nincs képháttér (csak a téma színe).
 * - A cím és az előadó ebben a nézetben itt van, a lejátszósáv nem ismétli meg; a vezérlés és az idő ott marad.
 * - Dalszöveg (elfogadott rajz, 2026-12-26): ha a számhoz van szöveg, a jelvények alatt „Dalszöveg” kapcsoló; bekapcsolva
 *   a borító kisebb, a cím alá kerül, és mellette fut a szöveg. Szöveg nélkül a nézet változatlan, gomb sincs.
 */
export function CoverCard() {
  const lang = useAppStore((s) => s.lang);
  const gfxMode = useAppStore((s) => s.gfxMode);
  const lowGfx = gfxMode === "low" || currentGfx() === "low";
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const artCache = usePlayerStore((s) => s.artCache);
  const activePreset = useDspStore((s) => s.presetsDoc.active);
  const dspOpen = useNpDspOpen();
  const mismatch = useProfileMismatch();

  const t =(key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const localArt = mediaArtUrl || (media.artId ? artCache[media.artId] : null);

  // Online borítókeresés (Beállítások → Általános, alapból KI)
  const coverOnline = useCoverOnlineEnabled();
  const coverQuery = { artist: media.artist, album: media.album, title: media.title };
  const queryKey = coverOnline && media.available && media.artist ? coverKey(coverQuery) : "";
  const [onlineArt, setOnlineArt] = useState<{ key: string; url: string } | null>(null);
  useEffect(() => {
    if (!queryKey) return;
    let alive = true;
    void (async () => {
      if (localArt && (await imageShortSide(localArt)) >= COVER_SMALL_PX) return;
      const url = await searchCover(coverQuery);
      if (alive && url) setOnlineArt({ key: queryKey, url });
    })();
    return () => {
      alive = false;
    };
  }, [queryKey, localArt]);
  const onlineUrl = queryKey && onlineArt?.key === queryKey ? onlineArt.url : null;
  const artSrc = onlineUrl || localArt;

  // Kis felbontású borító felskálázása. Hiba után a tartalék-kép látszik, és amíg ez a borító van, újrapróbálja
  const [upscaledFor, setUpscaledFor] = useState<{ src: string; out: string; soft: boolean } | null>(null);
  useEffect(() => {
    if (!artSrc) return;
    let alive = true;
    let tries = 0;
    let timer: ReturnType<typeof setTimeout> | undefined;
    const run = () =>
      void upscaleCover(artSrc).then(({ url, retry }) => {
        if (!alive) return;
        if (url) setUpscaledFor({ src: artSrc, out: url, soft: retry });
        if (retry && tries < UPSCALE_RETRY_MS.length) timer = setTimeout(run, UPSCALE_RETRY_MS[tries++]);
      });
    run();
    return () => {
      alive = false;
      clearTimeout(timer);
    };
  }, [artSrc]);
  const upscaled = Boolean(artSrc && upscaledFor?.src === artSrc);
  const shownArt = upscaled ? upscaledFor!.out : artSrc;

  // R6: borítóváltáskor egyszer elkészített, kicsinyített (24×24) háttér; alacsony grafikánál és CORS hibánál nincs
  const [backdropFor, setBackdropFor] = useState<{ src: string; url: string } | null>(null);
  useEffect(() => {
    if (!artSrc || lowGfx) return;
    let alive = true;
    void buildCoverBackdrop(artSrc).then((url) => {
      if (alive && url) setBackdropFor({ src: artSrc, url });
    });
    return () => {
      alive = false;
    };
  }, [artSrc, lowGfx]);
  const backdropUrl = !lowGfx && artSrc && backdropFor?.src === artSrc ? backdropFor.url : null;

  // A borító képaránya (1 … 16/9): négyzetes alap, széles videóképnél nem vágódik le
  const [artAspect, setArtAspect] = useState<{ src: string; ar: number } | null>(null);
  const coverAr = artSrc && artAspect?.src === artSrc ? artAspect.ar : 1;

  const fmtBadge = media.live ? "LIVE" : formatMediaFmt(media.fmt);
  const hasTrack = media.available && Boolean(media.title);
  // A „Profil” sor csak csukott DSP-sávnál látszik: nyitva a jelút-kártya mutatja (egy adat egyszer)
  const showPreset = Boolean(activePreset) && !streaming && !dspOpen;

  // Dalszöveg: számváltáskor az osztott nézet megvárja az új szám szövegét, hogy a borító ne ugráljon
  const lyrics = useCurrentLyrics();
  const lyricsOn = useLyricsOn();
  const hasLyrics = lyrics.doc !== null || lyrics.waiting;
  const split = lyricsOn && hasLyrics;
  const [fullscreen, setFullscreen] = useState(false);
  const fsBtnRef = useRef<HTMLButtonElement | null>(null);
  const toggleRef = useRef<HTMLButtonElement | null>(null);
  // Állandó függvény: ha minden állapotüzenetnél új lenne, a teljes képernyős keret újraindulna, és azonnal kilépne
  const closeFullscreen = useCallback(() => {
    setFullscreen(false);
    // Ha közben szöveg nélküli szám jött, a teljes képernyő gombja már nincs a lapon
    (fsBtnRef.current ?? toggleRef.current)?.focus();
  }, []);

  return (
    <article
      className={split ? "aq-np-cover-card aq-np-cover-card--lyrics" : "aq-np-cover-card"}
      style={{ "--np-ar": coverAr.toFixed(4) } as CSSProperties}
      aria-label={t("cover.artTitle")}
      data-testid="cover-card"
    >
      {backdropUrl && (
        <div className="aq-np-backdrop" aria-hidden="true" data-testid="cover-backdrop">
          <img src={backdropUrl} alt="" />
        </div>
      )}

      <div className="aq-np-cover-frame" data-testid="cover-artwork">
        {shownArt ? (
          <img
            src={shownArt}
            alt={media.album || media.title || ""}
            className="w-full h-full object-cover"
            data-upscaled={upscaled ? (upscaledFor!.soft ? "2d" : "1") : undefined}
            onLoad={(e) => {
              const im = e.currentTarget;
              if (!artSrc || !im.naturalWidth || !im.naturalHeight) return;
              const ar = Math.min(16 / 9, Math.max(1, im.naturalWidth / im.naturalHeight));
              if (artAspect?.src !== artSrc || Math.abs(artAspect.ar - ar) > 0.01) {
                setArtAspect({ src: artSrc, ar });
              }
            }}
          />
        ) : (
          <Disc3 size={64} className="opacity-50" aria-hidden="true" />
        )}
      </div>

      {/* Mi szól: nagy cím, előadó, album, profil és a jelvények. A lejátszósáv ebben a nézetben nem ismétli meg. */}
      <div className="aq-np-info">
        <h2 className="aq-np-title" title={hasTrack ? media.title : undefined} data-testid="np-title">
          {hasTrack ? media.title : t("np.nothing")}
        </h2>
        {/* Előadó és album: szám közben mindig megvan a helye (a lejátszósáv alsó sorát váltja ebben a nézetben) */}
        {hasTrack && (
          <div className="aq-np-byline" data-testid="np-byline">
            {media.artist && (
              <div className="aq-np-artist" title={media.artist} data-testid="np-artist">
                {media.artist}
              </div>
            )}
            {media.album && (
              <div className="aq-np-album" title={media.album} data-testid="np-album">
                {media.album}
              </div>
            )}
          </div>
        )}
        {showPreset && (
          <div className="aq-np-preset" data-testid="np-preset">
            {t("sig.presetPrefix", { name: mismatch ? t("preset.modifiedName", { name: activePreset! }) : activePreset! })}
          </div>
        )}
      <div className="aq-np-cover-meta">
        {fmtBadge && (
          <span
            className="px-2 py-0.5 rounded-sm border border-accent/50 bg-accent/12 font-mono text-[11px] text-ink shrink-0"
            data-testid="cover-fmt-badge"
          >
            {fmtBadge}
          </span>
        )}
        {onlineUrl && (
          <span
            className="px-2 py-0.5 rounded-sm border border-border bg-surface-1 font-mono text-[11px] text-ink-subtle shrink-0"
            data-testid="cover-online-credit"
          >
            {t("covsrch.credit")}
          </span>
        )}
        {media.app && (
          <span
            className="px-2 py-0.5 rounded-sm border border-border bg-surface-1 font-mono text-[11px] text-ink-subtle shrink-0 max-w-full whitespace-normal break-words leading-tight"
            title={media.app}
            data-testid="cover-app-badge"
          >
            {media.app}
          </span>
        )}
      </div>
        {hasLyrics && (
          <button
            ref={toggleRef}
            type="button"
            className="aq-btn aq-ly-toggle"
            aria-pressed={lyricsOn}
            onClick={() => setLyricsOn(!lyricsOn)}
            data-testid="btn-np-lyrics"
          >
            <MicVocal size={14} aria-hidden="true" />
            <span>{t("lyrics.title")}</span>
          </button>
        )}
        <ActiveExtras />
      </div>

      {split && (
        <section className="aq-ly-pane" aria-label={t("lyrics.title")} data-testid="np-lyrics">
          <header className="aq-ly-head">
            <h3>{t("lyrics.title")}</h3>
            {lyrics.doc && <span data-testid="lyrics-source">{lyricsSourceText(lyrics.doc, t)}</span>}
            <button
              ref={fsBtnRef}
              type="button"
              className="aq-btn"
              onClick={() => setFullscreen(true)}
              data-testid="btn-lyrics-fullscreen"
            >
              <Maximize2 size={14} aria-hidden="true" />
              <span>{t("analog.fullscreen.enter")}</span>
            </button>
          </header>
          <LyricsText doc={lyrics.doc} t={t} />
        </section>
      )}

      {fullscreen && (
        <LyricsFullscreen
          art={shownArt ?? null}
          backdrop={backdropUrl}
          t={t}
          onClose={closeFullscreen}
        />
      )}
    </article>
  );
}
