import { Disc3, SlidersHorizontal } from "lucide-react";
import { useEffect, useState } from "react";
import { formatMediaFmt } from "@/components/PlayerBar";
import { QueuePanel } from "@/components/QueuePanel";
import { SignalPathCard } from "@/components/SignalPathCard";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import type { ViewSlots } from "@/types/layout";
import { COVER_SMALL_PX, coverKey, imageShortSide, searchCover, useCoverOnlineEnabled } from "@/utils/coverSearch";
import { upscaleCover } from "@/utils/coverUpscale";
import type { DspModuleId } from "@/ws/protocol";

const QUICK_MODULES: ReadonlyArray<{ id: DspModuleId; labelKey: string }> = [
  { id: "eq", labelKey: "mod.eq" },
  { id: "convolver", labelKey: "mod.convolver" },
  { id: "loudness", labelKey: "mod.loudness" },
  { id: "crossfeed", labelKey: "mod.crossfeed" },
  { id: "bass", labelKey: "mod.bass" },
  { id: "limiter", labelKey: "mod.limiter" },
];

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

function NowPlayingStage() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const setActiveView = useAppStore((s) => s.setActiveView);

  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const media = usePlayerStore((s) => s.media);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const artCache = usePlayerStore((s) => s.artCache);

  const modules = useDspStore((s) => s.modules);
  const eqCompare = useDspStore((s) => s.ab.eq);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const selectPreset = useDspStore((s) => s.selectPreset);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const localArt = mediaArtUrl || (media.artId ? artCache[media.artId] : null);

  // Online borítókeresés (Beállítások → Általános, alapból KI): ha nincs helyi borító, vagy kisebb 800 px-nél,
  // az előadó + album/cím alapján biztos találatot keres; ha nincs, a helyi kép marad.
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
    // a coverQuery a queryKey-ből következik, ezért nem kell külön függőségnek
  }, [queryKey, localArt]);
  const onlineUrl = queryKey && onlineArt?.key === queryKey ? onlineArt.url : null;
  const artSrc = onlineUrl || localArt;

  // Kis felbontású borítónál a felskálázott változat jelenik meg, amint elkészül; addig (és ha nem sikerül)
  // az eredeti. A háttér mindig az eredetiből készül, mert az úgyis el van mosva.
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

  // A borító kerete a kép arányát követi (1 … 16/9), így a széles videókép sem vágódik le; álló kép négyzetes marad.
  const [artAspect, setArtAspect] = useState<{ src: string; ar: number } | null>(null);
  const coverAr = artSrc && artAspect?.src === artSrc ? artAspect.ar : 1;
  const fmtBadge = media.live ? "LIVE" : formatMediaFmt(media.fmt);
  const activeDspCount = ALL_DSP_MODULES.filter((id) => modules[id]).length;
  const presetNames = Object.keys(presetsDoc.presets);

  return (
    <div
      className="aq-np relative flex flex-col justify-center overflow-hidden"
      data-testid="now-playing-stage"
    >
      {/* Ambient háttér: a borító színei a teljes színpadon (R6: statikus, nem animált) */}
      {artSrc && (
        <div className="aq-np-ambient pointer-events-none absolute inset-0 overflow-hidden" aria-hidden="true">
          <img src={artSrc} alt="" />
        </div>
      )}

      {/* Fő blokk: nagy borító + keskeny vezérlőoszlop */}
      <div className="aq-np-main relative z-10">
        <div
          className="aq-np-cover flex items-center justify-center rounded-lg border border-border-strong bg-surface-1 text-ink-muted shadow-[var(--shadow-md)] overflow-hidden"
          style={{ "--np-ar": coverAr.toFixed(4) } as React.CSSProperties}
          data-testid="cover-artwork"
        >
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
                if (artAspect?.src !== artSrc || Math.abs(artAspect.ar - ar) > 0.01) setArtAspect({ src: artSrc, ar });
              }}
            />
          ) : (
            <Disc3 size={72} className="opacity-50" aria-hidden="true" />
          )}
        </div>

        <div className="aq-np-side flex flex-col gap-3 min-w-0">
          <div>
            <div className="flex flex-wrap items-center gap-1.5 mb-2">
              <span
                className="px-2 py-0.5 rounded-sm border border-border bg-surface-2 font-mono text-[11px] text-ink-muted"
                data-testid="cover-state-badge"
              >
                {streaming
                  ? t("streamer.originalFile")
                  : media.playing
                    ? t("cover.playingBadge", { n: activeDspCount })
                    : t("cover.idleBadge", { n: activeDspCount })}
              </span>
              {fmtBadge && (
                <span className="px-2 py-0.5 rounded-sm border border-accent/50 bg-accent/12 font-mono text-[11px] text-ink">
                  {fmtBadge}
                </span>
              )}
              {onlineUrl && (
                <span
                  className="px-2 py-0.5 rounded-sm border border-border bg-surface-1 font-mono text-[11px] text-ink-subtle"
                  data-testid="cover-online-credit"
                >
                  {t("covsrch.credit")}
                </span>
              )}
              {media.app && (
                <span className="px-2 py-0.5 rounded-sm border border-border bg-surface-1 font-mono text-[11px] text-ink-subtle">
                  {media.app}
                </span>
              )}
            </div>

            <h1 className="m-0 text-[22px] font-semibold text-ink leading-tight break-words line-clamp-3">
              {media.available && media.title ? media.title : t("np.nothing")}
            </h1>
            {(media.artist || media.album) && (
              <p className="m-0 mt-1 text-[14px] text-ink-muted break-words">
                {[media.artist, media.album].filter(Boolean).join(" — ")}
              </p>
            )}
          </div>

          {/* F-050: Aktív jelút kártya (keskeny oszlopban egymás alatti lépésekkel) */}
          <SignalPathCard compact stacked />

          {/* Gyorskártya (DESIGN.md 2. pont): profil, A/B, fő DSP modulkapcsolók — meglévő üzenetek */}
          <section
            className="rounded-md border border-border bg-surface-1 p-2.5 flex flex-col gap-2"
            aria-label={t("view.sound")}
            data-testid="cover-quick-card"
          >
            {streaming && (
              <p className="m-0 text-[11px] text-ink-muted" data-testid="cover-streamer-note">
                {t("streamer.quickNote")}
              </p>
            )}
            <div className="flex flex-col gap-2">
              <div className="flex items-center gap-2 min-w-0">
                <label
                  htmlFor="cover-preset-select"
                  className="text-[11px] font-mono uppercase tracking-wide text-ink-subtle shrink-0"
                >
                  {t("dev.profileTitle")}
                </label>
                <select
                  id="cover-preset-select"
                  className="aq-select h-[28px] flex-1 min-w-0 text-[12px]"
                  disabled={offline}
                  aria-disabled={offline || undefined}
                  value={presetsDoc.active ?? ""}
                  onChange={(e) => {
                    if (e.target.value) selectPreset(e.target.value);
                  }}
                  data-testid="cover-preset-select"
                >
                  {!presetsDoc.active && <option value="">—</option>}
                  {presetNames.map((name) => (
                    <option key={name} value={name}>
                      {name}
                    </option>
                  ))}
                </select>
              </div>

              <div className="grid grid-cols-2 gap-1.5">
                <button
                  type="button"
                  className={`aq-btn h-[26px] w-full min-w-0 justify-center text-[11px] ${modules.eq && !eqCompare ? "aq-btn-active" : ""}`}
                  disabled={offline || !modules.eq}
                  aria-disabled={offline || !modules.eq || undefined}
                  onClick={() => setModuleCompare("eq", false)}
                  aria-pressed={modules.eq && !eqCompare}
                  data-testid="cover-ab-processed"
                >
                  {t("ab.processed")}
                </button>
                <button
                  type="button"
                  className={`aq-btn h-[26px] w-full min-w-0 justify-center text-[11px] ${modules.eq && eqCompare ? "aq-btn-active" : ""}`}
                  disabled={offline || !modules.eq}
                  aria-disabled={offline || !modules.eq || undefined}
                  onClick={() => setModuleCompare("eq", true)}
                  aria-pressed={modules.eq && eqCompare}
                  data-testid="cover-ab-original"
                >
                  {t("ab.original")}
                </button>
              </div>
            </div>

            <div className="grid grid-cols-3 gap-1.5">
              {QUICK_MODULES.map((m) => {
                const on = modules[m.id];
                return (
                  <button
                    key={m.id}
                    type="button"
                    title={t(m.labelKey)}
                    className={`aq-btn h-[26px] w-full min-w-0 justify-center px-1.5 text-[11px] ${on ? "aq-btn-active" : ""}`}
                    disabled={offline}
                    aria-disabled={offline || undefined}
                    onClick={() => setModuleEnabled(m.id, !on)}
                    aria-pressed={on}
                    data-testid={`cover-quick-mod-${m.id}`}
                  >
                    <span
                      className="inline-block w-1.5 h-1.5 rounded-full shrink-0"
                      style={{ backgroundColor: on ? "var(--ok)" : "var(--ink-subtle)" }}
                      aria-hidden="true"
                    />
                    <span className="truncate">{t(m.labelKey)}</span>
                  </button>
                );
              })}
            </div>

            <div className="grid pt-2 border-t border-border">
              <button
                type="button"
                className="aq-btn h-[28px] w-full justify-center text-[12px]"
                onClick={() => setActiveView("sound")}
                data-testid="cover-open-console"
              >
                <SlidersHorizontal size={13} aria-hidden="true" />
                <span>{t("cover.openConsole")}</span>
              </button>
            </div>
          </section>
        </div>
      </div>
    </div>
  );
}

/**
 * Most szól nézet (DESIGN.md 2. pont, F-049, F-050):
 * - Színpad: nagy borító, elmosott háttér, jelút, gyorskártya
 * - Inspektor: lejátszási sor lista-pillékkel és keverés/ismétlés gombokkal
 */
export function buildNowPlayingViewSlots(): ViewSlots {
  return {
    stage: <NowPlayingStage />,
    inspector: <QueuePanel />,
  };
}
