import { useState } from "react";
import { ChevronDown, ChevronRight } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { roomBandLists, roomFilterCounts, type RoomBandOff } from "@/dsp/roomMath";
import type { RoomEqMode } from "@/store/toolsStore";
import type { T } from "@/views/measure/useMeasureModel";
import { formatDb1 } from "@/views/measure/VerifyPanel";
import type { MeasurementResultMessage } from "@/ws/protocol";

/**
 * A szobakorrekció javasolt szűrői, szűrőnként BE/KI kapcsolóval. A kapcsoló csak a felület kiválasztását állítja
 * (a motornak nem küld semmit): a görbe-előnézet, az előerősítés és a „Korrekció alkalmazása” számol a bekapcsolt
 * szűrőkkel. A darabszám a fejlécben csukott listánál is látszik.
 */
export function SuggestedFilters({
  t,
  lang,
  result,
  eqMode,
  off,
  boostDb,
  preampDb,
  onToggle,
  onAllOn,
}: {
  t: T;
  lang: string;
  /** A motor teljes eredménye (nem a szűrt). */
  result: MeasurementResultMessage;
  eqMode: RoomEqMode;
  off: RoomBandOff;
  /** A bekapcsolt szűrők összegzett emelésének csúcsa és a belőle számolt előerősítés. */
  boostDb: number;
  preampDb: number;
  onToggle: (list: keyof RoomBandOff, index: number) => void;
  onAllOn: () => void;
}) {
  const [open, setOpen] = useState(false);
  const lists = roomBandLists(result, eqMode);
  const { on, total } = roomFilterCounts(result, eqMode, off);
  const q2 = new Intl.NumberFormat(lang || "en", { minimumFractionDigits: 2, maximumFractionDigits: 2, useGrouping: false });

  return (
    <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="room-filters">
      <button
        type="button"
        className="aq-btn aq-btn-ghost w-full justify-start"
        onClick={() => setOpen((v) => !v)}
        aria-expanded={open}
        data-testid="btn-room-filters-toggle"
      >
        {open ? <ChevronDown size={12} aria-hidden="true" /> : <ChevronRight size={12} aria-hidden="true" />}
        <span className="truncate">{t("rw.filtersTitle")}</span>
        <span className="ms-auto shrink-0 text-[11px] text-ink-muted tabular-nums" data-testid="room-filters-count">
          {total === 0 ? t("rw.filterListNone") : t("rw.filtersCount", { on, total })}
        </span>
      </button>

      {open && total > 0 && (
        <>
          <div className="flex max-h-[260px] flex-col gap-2 overflow-y-auto">
            {lists.map(({ key, bands }) => (
              <div key={key} className="flex flex-col gap-1">
                {key !== "common" && (
                  <span className="text-[11px] text-ink-muted">
                    {t(key === "left" ? "rw.filterListLeft" : "rw.filterListRight")}
                  </span>
                )}
                {bands.length === 0 ? (
                  <span className="text-[11px] text-ink-muted">{t("rw.filterListNone")}</span>
                ) : (
                  <ul className="m-0 flex list-none flex-col gap-1 p-0">
                    {bands.map((b, i) => {
                      const enabled = !off[key].includes(i);
                      const vars = { f: formatDb1(b.freq, lang), g: formatDb1(b.gainDb, lang, true), q: q2.format(b.q) };
                      return (
                        <li
                          key={i}
                          className={`grid grid-cols-[1fr_1fr_0.8fr_auto] items-center gap-1.5 font-mono text-[11px] tabular-nums ${
                            enabled ? "text-ink" : "text-ink-muted"
                          }`}
                          data-testid={`room-filter-${key}-${i}`}
                        >
                          <span className="whitespace-nowrap text-end">{vars.f} Hz</span>
                          <span className="whitespace-nowrap text-end">{vars.g} dB</span>
                          <span className="whitespace-nowrap text-end">Q {vars.q}</span>
                          <button
                            type="button"
                            role="switch"
                            aria-checked={enabled}
                            aria-label={t("rw.filterRowAria", vars)}
                            className="aq-led-switch shrink-0"
                            onClick={() => onToggle(key, i)}
                            data-testid={`room-filter-switch-${key}-${i}`}
                          >
                            <span className="aq-led-dot" aria-hidden="true" />
                            <span>{enabled ? t("mod.btnOn") : t("mod.btnOff")}</span>
                          </button>
                        </li>
                      );
                    })}
                  </ul>
                )}
              </div>
            ))}
          </div>
          <p className="m-0 text-[11px] text-ink" data-testid="room-filters-summary">
            {t("rw.filtersSummary", { boost: formatDb1(boostDb, lang, true), preamp: formatDb1(preampDb, lang, true) })}
          </p>
          <ReasonButton
            className="aq-btn w-full"
            reason={on === total ? t("why.allFiltersOn") : null}
            onClick={onAllOn}
            data-testid="btn-room-filters-all-on"
          >
            {t("rw.filtersAllOn")}
          </ReasonButton>
          <p className="m-0 text-[11px] text-ink-muted">{t("rw.filtersHint")}</p>
        </>
      )}
    </div>
  );
}
