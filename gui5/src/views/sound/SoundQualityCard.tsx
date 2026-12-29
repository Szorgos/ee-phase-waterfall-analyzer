import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { isLoadAdvisorV2, tierNameLabel } from "@/utils/loadAdvisor";
import type { EngineStatusMessage, QualityState } from "@/ws/protocol";
import { LIM_OVS_LABELS, LOUD_MODE_KEYS } from "./modules/moduleModeLabels";

/** A fokozat megjelenített neve (a translate kulcsai: sq.tierLow / sq.tierBalanced / sq.tierBest) */
export function tierLabel(tier: QualityState["tier"], t: (key: string) => string): string {
  switch (tier) {
    case "low":      return t("sq.tierLow");
    case "balanced": return t("sq.tierBalanced");
    case "best":     return t("sq.tierBest");
    case "custom":   return t("sq.badgeCustom");
  }
}

/**
 * Az élő korlát miatt leváltott modul ténylegesen futó módjának neve. A loudness és a limiter a panel
 * választójának feliratát kapja (fordítva), így a jelzősor ugyanazt írja, mint a választó.
 */
export function liveModeText(id: string, q: QualityState, t: (key: string) => string): string {
  const m = q.live.modes;
  switch (id) {
    case "eq": {
      const names = ["IIR", "FIR", "FFT", "SPM"];
      return names[m.eq] ?? "IIR";
    }
    case "subsonic":
      return m.subsonic === 0 ? "IIR" : "FIR";
    case "mono":
      return m.mono === 0 ? "IIR" : "FIR";
    case "loudness": {
      const key = LOUD_MODE_KEYS[m.loudness];
      return key ? t(key) : String(m.loudness);
    }
    case "limiter":
      return LIM_OVS_LABELS[m.limiterOversampling] ?? String(m.limiterOversampling);
    default:
      return "";
  }
}

/**
 * „Élő korlát" jelzősor egy modulpanel módválasztója alatt: akkor jelenik meg, ha az élő út
 * a késési korlát (a motor quality.liveCapMs értéke) miatt kisebb módban fut, mint ami be van állítva (state.quality.live.overrides).
 */
export function QualityNote({ id }: { id: string }) {
  const lang = useAppStore((s) => s.lang);
  const quality = useDspStore((s) => s.quality);
  if (!quality || !quality.live.overrides.includes(id)) return null;
  const mode = liveModeText(id, quality, (key) => translate(lang, key));
  const text = translate(lang, "sq.liveOverride", { mode, ms: quality.liveCapMs });
  return (
    <p
      className="m-0 text-[11px] leading-relaxed text-accent-text"
      data-testid={`quality-note-${id}`}
    >
      {text}
    </p>
  );
}

/** Windows, macOS: ott a böngésző képe nem igazodik a hang késéséhez, ezért a böngésző is korlátot kapcsol. */
export function browserCapPlatform(status: Pick<EngineStatusMessage, "platform"> | null | undefined): boolean {
  return status?.platform === "windows" || status?.platform === "macos";
}

type LiveDelayStatus = Pick<EngineStatusMessage, "liveUpsample" | "liveOutputMs"> | null | undefined;

/** Az élő út késésének részei (ms). `null`: ez a rész nem fut, vagy a motor nem ismeri. */
export interface LivePathParts {
  /** a DSP-lánc: a futó lánc késése (a motor AetherChain::audibleDelayMs-e), hang nélkül becslés */
  modules: number;
  /** a „Minden hang”: rögzítés, pufferek és felmintavételezés; a motor átlagolja */
  bridge: number | null;
  /** a kimenet puffere, Linuxon a rendszer által jelzett teljes kimeneti késés */
  output: number | null;
}

export function livePathParts(q: QualityState, status: LiveDelayStatus): LivePathParts {
  const lu = status?.liveUpsample;
  const known = (v: number | undefined): number | null => (typeof v === "number" && Number.isFinite(v) && v >= 0 ? v : null);
  const bridge = lu?.active ? known(lu.latencyMs) : null;
  return { modules: q.live.ms, bridge: bridge === 0 ? null : bridge, output: known(status?.liveOutputMs) };
}

/** Mennyivel később szól meg egy másik program hangja: a részek összege, amennyit a motor ismer. */
export function livePathMs(q: QualityState, status: LiveDelayStatus): number {
  const p = livePathParts(q, status);
  return p.modules + (p.bridge ?? 0) + (p.output ?? 0);
}

/** Késés kiírva, a valódi pontossága szerint: 100 ms fölött tízesre kerekítve. */
export function aboutMs(ms: number): string {
  return `≈ ${ms >= 100 ? 10 * Math.round(ms / 10) : Math.round(ms)} ms`;
}

/**
 * „Hangminőség" kis sor a DSP-lánc inspektorában (MaxQualityCard helyett, M6).
 * Régebbi motornál (nincs state.quality) nem jelenik meg.
 */
export function SoundQualityCard() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const quality = useDspStore((s) => s.quality);
  const openModal = useSystemStore((s) => s.openModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const la = lastStatus?.loadAdvisor;
  const tierApplied = isLoadAdvisorV2(la)
    ? la?.applied?.find((step) => step.id === "tier")
    : undefined;

  if (!quality) return null;

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const msText = aboutMs(livePathMs(quality, lastStatus));
  const reliefTo = tierApplied?.to ? tierNameLabel(tierApplied.to, t) : "";
  const reliefFrom = tierApplied?.from ? tierNameLabel(tierApplied.from, t) : "";

  return (
    <section
      className="flex flex-col gap-1 pb-3 border-b border-border"
      aria-label={t("sq.title")}
      data-testid="sound-quality-card"
    >
      <div className="flex items-center justify-between gap-2 flex-wrap">
        <span className="text-[12px] font-semibold text-ink">{t("sq.title")}</span>
        <span
          className="px-2 py-0.5 rounded-full font-mono text-[11px] border border-accent/60 bg-accent/15 text-ink shrink-0 truncate max-w-[180px]"
          title={tierLabel(quality.tier, t)}
          data-testid="sound-quality-badge"
        >
          {tierLabel(quality.tier, t)}
        </span>
      </div>
      {tierApplied && reliefTo && (
        <div
          className="inline-flex items-center self-start px-2 py-0.5 rounded-full text-[11px] font-medium border border-warn/50 bg-warn/10 text-warn-text"
          data-testid="sound-quality-relief-chip"
        >
          {reliefFrom
            ? t("la2.tierChip", { to: reliefTo, from: reliefFrom })
            : t("la2.tierChipNoFrom", { to: reliefTo })}
        </div>
      )}
      <div className="flex items-center justify-between gap-1 text-[11px] text-ink-muted">
        <span className="font-mono tabular-nums">
          {t("sq.liveMs")}: <bdi>{msText}</bdi>
          {quality.liveCap?.active && quality.liveCap.reason !== "unavailable" && (
            <span className="font-sans text-accent-text" data-testid="sound-quality-cap-badge">
              {" · "}
              {t(quality.liveCap.reason === "browser" ? "sq.cap.browserBadge" : "sq.cap.badge")}
            </span>
          )}
        </span>
        <button
          type="button"
          className="text-accent-text hover:underline bg-transparent border-0 p-0 cursor-pointer text-[11px] shrink-0"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={() => openModal("soundQuality")}
          data-testid="btn-sound-quality-details"
        >
          {t("sq.details")}
        </button>
      </div>
    </section>
  );
}
