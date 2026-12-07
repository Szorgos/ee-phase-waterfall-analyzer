import { Disc3, SlidersHorizontal } from "lucide-react";
import { formatMediaFmt } from "@/components/PlayerBar";
import { QueuePanel } from "@/components/QueuePanel";
import { SignalPathCard } from "@/components/SignalPathCard";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import type { ViewSlots } from "@/types/layout";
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

  const artSrc = mediaArtUrl || (media.artId ? artCache[media.artId] : null);
  const fmtBadge = media.live ? "LIVE" : formatMediaFmt(media.fmt);
  const activeDspCount = ALL_DSP_MODULES.filter((id) => modules[id]).length;
  const presetNames = Object.keys(presetsDoc.presets);

  return (
    <div
      className="relative flex flex-col gap-5 min-h-full overflow-hidden rounded-md"
      data-testid="now-playing-stage"
    >
      {/* Statikus elmosott borító háttér (R6: nem animált!) */}
      {artSrc && (
        <div
          className="pointer-events-none absolute inset-0 overflow-hidden opacity-20"
          aria-hidden="true"
        >
          <img
            src={artSrc}
            alt=""
            className="w-full h-full object-cover scale-110 blur-[44px]"
          />
        </div>
      )}

      {/* Fő blokk: borító + metaadatok + formátumcímkék */}
      <div className="relative z-10 flex flex-col lg:flex-row items-center lg:items-start gap-6 pt-2">
        <div
          className="flex items-center justify-center w-full max-w-[320px] xl:max-w-[380px] aspect-square rounded-lg border border-border-strong bg-surface-1 text-ink-muted shadow-[var(--shadow-md)] overflow-hidden shrink-0"
          data-testid="cover-artwork"
        >
          {artSrc ? (
            <img src={artSrc} alt={media.album || media.title || ""} className="w-full h-full object-cover" />
          ) : (
            <Disc3 size={72} className="opacity-50" aria-hidden="true" />
          )}
        </div>

        <div className="flex flex-col gap-4 flex-1 min-w-0 w-full">
          <div>
            <div className="flex flex-wrap items-center gap-1.5 mb-2">
              <span className="px-2 py-0.5 rounded-sm border border-border bg-surface-2 font-mono text-[11px] text-ink-muted">
                {media.playing
                  ? t("cover.playingBadge", { n: activeDspCount })
                  : t("cover.idleBadge", { n: activeDspCount })}
              </span>
              {fmtBadge && (
                <span className="px-2 py-0.5 rounded-sm border border-accent/50 bg-accent/12 font-mono text-[11px] text-ink">
                  {fmtBadge}
                </span>
              )}
              {media.app && (
                <span className="px-2 py-0.5 rounded-sm border border-border bg-surface-1 font-mono text-[11px] text-ink-subtle">
                  {media.app}
                </span>
              )}
            </div>

            <h1 className="m-0 text-[22px] font-semibold text-ink leading-tight break-words">
              {media.available && media.title ? media.title : t("np.nothing")}
            </h1>
            {(media.artist || media.album) && (
              <p className="m-0 mt-1 text-[14px] text-ink-muted break-words">
                {[media.artist, media.album].filter(Boolean).join(" — ")}
              </p>
            )}
          </div>

          {/* F-050: Aktív jelút kártya */}
          <SignalPathCard />

          {/* Gyorskártya (DESIGN.md 2. pont): profil, A/B, fő DSP modulkapcsolók — meglévő üzenetek */}
          <section
            className="rounded-md border border-border bg-surface-1 p-3.5 flex flex-col gap-3"
            aria-label={t("view.sound")}
            data-testid="cover-quick-card"
          >
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex items-center gap-2 min-w-0 flex-1">
                <label
                  htmlFor="cover-preset-select"
                  className="text-[11px] font-mono uppercase tracking-wide text-ink-subtle shrink-0"
                >
                  {t("dev.profileTitle")}
                </label>
                <select
                  id="cover-preset-select"
                  className="aq-select h-[30px] flex-1 max-w-[240px] text-[12px]"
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

              <div className="aq-eqbtns">
                <button
                  type="button"
                  className={`aq-btn h-[28px] text-[11px] ${modules.eq && !eqCompare ? "aq-btn-active" : ""}`}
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
                  className={`aq-btn h-[28px] text-[11px] ${modules.eq && eqCompare ? "aq-btn-active" : ""}`}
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

            <div className="grid grid-cols-2 sm:grid-cols-3 gap-1.5">
              {QUICK_MODULES.map((m) => {
                const on = modules[m.id];
                return (
                  <button
                    key={m.id}
                    type="button"
                    className={`aq-btn h-[28px] w-full min-w-0 text-[12px] ${on ? "aq-btn-active" : ""}`}
                    disabled={offline}
                    aria-disabled={offline || undefined}
                    onClick={() => setModuleEnabled(m.id, !on)}
                    aria-pressed={on}
                    data-testid={`cover-quick-mod-${m.id}`}
                  >
                    <span
                      className="inline-block w-1.5 h-1.5 rounded-full"
                      style={{ backgroundColor: on ? "var(--ok)" : "var(--ink-subtle)" }}
                      aria-hidden="true"
                    />
                    <span>{t(m.labelKey)}</span>
                  </button>
                );
              })}
            </div>

            <div className="flex justify-end pt-1 border-t border-border">
              <button
                type="button"
                className="aq-btn h-[30px] text-[12px]"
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
