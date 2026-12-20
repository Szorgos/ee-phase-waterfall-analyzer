import { ExternalLink } from "lucide-react";
import { openExternalUrl } from "@/ws/nativeBridge";

type TFn = (key: string, vars?: Record<string, string | number>) => string;

export interface ExternalMeasurementSource {
  readonly id: "crinacle" | "rtings" | "raa" | "squiglink";
  readonly labelKey: string;
  readonly url: string;
}

/**
 * Külső mérési források listája (C lépés, a terv 5. pontjának 6. döntése).
 * Modellenkénti mély link nincs: minden gomb a forrás oldalát nyitja meg a rendszerböngészőben.
 * A forrásnevek adatforrás-hivatkozásként szerepelnek.
 */
export const EXTERNAL_MEASUREMENT_SOURCES: readonly ExternalMeasurementSource[] = [
  {
    id: "crinacle",
    labelKey: "hpc.extSrcCrinacle",
    url: "https://graph.hangout.audio/",
  },
  {
    id: "rtings",
    labelKey: "hpc.extSrcRtings",
    url: "https://www.rtings.com/headphones",
  },
  {
    id: "raa",
    labelKey: "hpc.extSrcRaa",
    url: "https://reference-audio-analyzer.pro/en/",
  },
  {
    id: "squiglink",
    labelKey: "hpc.extSrcSquig",
    url: "https://squig.link/",
  },
] as const;

/**
 * „További mérések a forrás oldalán” szakasz az import-ablakban (C lépés).
 * A kattintás a meglévő `openExternalUrl()` hídon át nyitja meg az oldalt; letöltés nem történik.
 */
export function ExternalMeasurementLinks({ t }: { t: TFn }) {
  return (
    <section
      className="rounded-md border border-border bg-surface-0 px-3 py-2.5 flex flex-col gap-2"
      aria-labelledby="ext-measurement-links-title"
      data-testid="ext-measurement-links"
    >
      <div className="flex items-center gap-1.5 text-[12px] font-medium text-ink">
        <ExternalLink size={13} className="text-ink-subtle shrink-0" aria-hidden="true" />
        <h3 id="ext-measurement-links-title" className="m-0 text-[12px] font-medium text-ink">
          {t("hpc.extSourcesTitle")}
        </h3>
      </div>
      <div className="flex flex-wrap gap-1.5">
        {EXTERNAL_MEASUREMENT_SOURCES.map((src) => (
          <button
            key={src.id}
            type="button"
            className="aq-btn h-[26px] text-[11px] inline-flex items-center gap-1"
            onClick={() => openExternalUrl(src.url)}
            title={src.url}
            data-testid={`ext-src-${src.id}`}
          >
            <span>{t(src.labelKey)}</span>
            <ExternalLink size={10} className="text-ink-subtle shrink-0" aria-hidden="true" />
          </button>
        ))}
      </div>
      <p className="m-0 text-[11px] text-ink-muted" data-testid="ext-measurement-links-note">
        {t("hpc.extSourcesNote")}
      </p>
    </section>
  );
}
