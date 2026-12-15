import { Disc3 } from "lucide-react";
import { type CSSProperties, useEffect, useState } from "react";
import { formatMediaFmt } from "@/components/PlayerBar";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { buildCoverBackdrop } from "@/utils/coverBackdrop";
import { COVER_SMALL_PX, coverKey, imageShortSide, searchCover, useCoverOnlineEnabled } from "@/utils/coverSearch";
import { upscaleCover } from "@/utils/coverUpscale";
import { currentGfx } from "@/utils/hostEnv";
import type { DspModuleId } from "@/ws/protocol";

const ALL_DSP_MODULES: readonly DspModuleId[] = [
  "eq",
  "convolver",
  "loudness",
  "magic",
  "crossfeed",
  "stereo",
  "bass",
  "mono",
  "autogain",
  "limiter",
  "outstage",
];

/**
 * Most szól borító-kártya (V3 2. lépés, DESIGN.md 2.0):
 * - Tömör kártya, alatta a jelvénysor (állapot, formátum, forrásalkalmazás, online borító forrás).
 * - R6: kicsinyített (24×24 offscreen canvas) statikus borítóháttér, filter: blur és backdrop-filter nélkül;
 *   alacsony grafikánál és CORS hiba esetén nincs képháttér (csak a téma színe).
 * - Külön „Most szól” címkártya nincs: a cím, az előadó, a vezérlés és az idő a lejátszósávban van.
 */
export function CoverCard() {
  const lang = useAppStore((s) => s.lang);
  const gfxMode = useAppStore((s) => s.gfxMode);
  const lowGfx = gfxMode === "low" || currentGfx() === "low";
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const artCache = usePlayerStore((s) => s.artCache);
  const modules = useDspStore((s) => s.modules);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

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

  // Kis felbontású borító felskálázása
  const [upscaledFor, setUpscaledFor] = useState<{ src: string; out: string } | null>(null);
  useEffect(() => {
    if (!artSrc) return;
    let alive = true;
    void upscaleCover(artSrc).then((out) => {
      if (alive && out) setUpscaledFor({ src: artSrc, out });
    });
    return () => {
      alive = false;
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
  const activeDspCount = ALL_DSP_MODULES.filter((id) => modules[id]).length;
  const stateBadgeText = streaming
    ? t("streamer.originalFile")
    : media.playing
      ? t("cover.playingBadge", { n: activeDspCount })
      : t("cover.idleBadge", { n: activeDspCount });

  return (
    <Card
      as="article"
      className="aq-np-cover-card"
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
            data-upscaled={upscaled ? "1" : undefined}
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

      <div className="aq-np-cover-meta">
        <span
          className="px-2 py-0.5 rounded-sm border border-border bg-surface-2 font-mono text-[11px] text-ink-muted max-w-full whitespace-normal break-words leading-tight"
          title={stateBadgeText}
          data-testid="cover-state-badge"
        >
          {stateBadgeText}
        </span>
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
    </Card>
  );
}
