import { useState, type ReactNode } from "react";
import { paintCss, SERIES_CAP, SERIES_DASH, SERIES_WIDTH, type SeriesKind, type SeriesPaint } from "@/theme/chartSeries";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";

/** B2b: a sáv alakú görbe mintája erősebb a vásznon kitöltött 14 %-nál, hogy a kis négyzet látsszon. */
const BAND_SWATCH_OPACITY = 0.3;

/** Szín- és vonalminta: ugyanaz a token, minta és vastagság, mint a vásznon. */
export function SeriesSwatch({
  colorIndex,
  kind,
  paint,
  area = false,
}: {
  colorIndex: number;
  kind: SeriesKind;
  paint?: SeriesPaint;
  /** B2b: sáv alakú görbe (szórássáv): halvány kitöltött téglalap, vonal nélkül. */
  area?: boolean;
}) {
  const dash = SERIES_DASH[kind];
  if (area)
    return (
      <svg width="26" height="8" aria-hidden="true" className="shrink-0" data-kind="area">
        <rect x="2" y="0.5" width="22" height="7" rx="1" fill={paintCss(colorIndex, paint)} fillOpacity={BAND_SWATCH_OPACITY} />
      </svg>
    );
  return (
    <svg width="26" height="8" aria-hidden="true" className="shrink-0" data-kind={kind}>
      <line
        x1="2"
        y1="4"
        x2="24"
        y2="4"
        stroke={paintCss(colorIndex, paint)}
        strokeWidth={SERIES_WIDTH[kind]}
        strokeLinecap={SERIES_CAP[kind]}
        strokeDasharray={dash.length ? dash.join(" ") : undefined}
      />
    </svg>
  );
}

export interface LegendItem {
  id: string;
  label: string;
  colorIndex: number;
  paint?: SeriesPaint;
  kind: SeriesKind;
  /** B2b: sáv alakú görbe (a minta kitöltött). */
  area?: boolean;
  /** Az érték a kurzornál, egységgel formázva; `null` = nincs érték ott. */
  value: string | null;
}

/** A sorok száma, ami alapból látszik (2 oszlop × 3 sor, R20); a többi a „Még N görbe” mögött. */
export const LEGEND_VISIBLE_ROWS = 6;
/** Telefonon (egy oszlop) a látható sorok száma (R20). */
export const LEGEND_VISIBLE_ROWS_PHONE = 4;

/**
 * Jelmagyarázat a grafikon alatt (R20): soronként jelölőnégyzet (látszik-e), szín- és vonalminta, név, érték a
 * kurzornál. Egyetlen görbénél egy sor jelölőnégyzet nélkül. A fejléc a kurzor helyét és a kezelést mondja.
 */
export function ChartLegend({
  items,
  isHidden,
  onToggle,
  cursorText,
  hint,
  actions,
  settings,
  t,
  testId,
}: {
  items: LegendItem[];
  isHidden: (id: string) => boolean;
  onToggle: (id: string) => void;
  /** „Kurzor 1,00 kHz” */
  cursorText: string;
  /** Kezelési tipp (billentyű, kattintás). */
  hint: string;
  /** A fejléc jobb oldalán (Táblázat, Export). */
  actions?: ReactNode;
  /** A fejléc alatt nyíló beállítássor („Kurzor és sávok”). */
  settings?: ReactNode;
  t: (key: string, vars?: Record<string, string | number>) => string;
  testId: string;
}) {
  const [more, setMore] = useState(false);
  // Telefonon egy oszlop van, ezért legfeljebb 4 sor látszik alapból (R20); máshol 2 oszlop × 3 sor
  const phone = useMediaQuery(PHONE_QUERY);
  const limit = phone ? LEGEND_VISIBLE_ROWS_PHONE : LEGEND_VISIBLE_ROWS;
  const single = items.length === 1;
  const shown = more ? items : items.slice(0, limit);
  const rest = items.length - shown.length;

  return (
    <div className="flex flex-col gap-1 text-[11px]" data-testid={`${testId}-legend`}>
      <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-ink-muted">
        <span className="font-mono tabular-nums text-ink" data-testid={`${testId}-cursor-x`}>
          {cursorText}
        </span>
        {/* Telefonon a súgó külön sorba kerül és sortörést kap, hogy a nagyítási tipp ne csonkolódjon (J3). */}
        <span className={phone ? "basis-full order-last whitespace-normal" : "min-w-0 truncate"} title={hint}>
          {hint}
        </span>
        {actions && <span className="ml-auto flex flex-wrap items-center justify-end gap-1.5">{actions}</span>}
      </div>
      {settings}
      <ul className={`grid gap-x-4 gap-y-0.5 ${single ? "grid-cols-1" : "grid-cols-1 sm:grid-cols-2"}`}>
        {shown.map((it) => {
          const hidden = !single && isHidden(it.id);
          return (
            <li
              key={it.id}
              className={`flex items-center gap-2 min-w-0 min-h-[22px] ${hidden ? "max-sm:hidden" : ""}`}
              data-testid={`${testId}-legend-${it.id}`}
            >
              {single ? (
                <SeriesSwatch colorIndex={it.colorIndex} kind={it.kind} paint={it.paint} area={it.area} />
              ) : (
                <label className="flex items-center gap-2 min-w-0 cursor-pointer">
                  <input
                    type="checkbox"
                    className="h-3.5 w-3.5 shrink-0 accent-accent"
                    checked={!hidden}
                    onChange={() => onToggle(it.id)}
                    data-testid={`${testId}-toggle-${it.id}`}
                  />
                  <SeriesSwatch colorIndex={it.colorIndex} kind={it.kind} paint={it.paint} area={it.area} />
                  <span className={`truncate ${hidden ? "text-ink-subtle" : "text-ink"}`} title={it.label}>
                    {it.label}
                  </span>
                </label>
              )}
              {single && (
                <span className="truncate text-ink" title={it.label}>
                  {it.label}
                </span>
              )}
              <span
                className="ml-auto pl-2 font-mono tabular-nums text-right whitespace-nowrap text-ink"
                data-testid={`${testId}-value-${it.id}`}
              >
                {hidden ? <span className="text-ink-subtle">{t("chart.hidden")}</span> : (it.value ?? "–")}
              </span>
            </li>
          );
        })}
      </ul>
      {(rest > 0 || more) && items.length > limit && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost self-start h-[24px] px-2 text-[11px]"
          aria-expanded={more}
          onClick={() => setMore((v) => !v)}
          data-testid={`${testId}-legend-more`}
        >
          {more ? t("chart.less") : t("chart.more", { n: rest })}
        </button>
      )}
    </div>
  );
}
