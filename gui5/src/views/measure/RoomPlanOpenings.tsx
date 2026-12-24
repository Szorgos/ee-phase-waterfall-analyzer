import { useState } from "react";
import { Plus, Trash2 } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { MAX_OPENINGS, OPENING_MIN, wallLength, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";
import type { RoomSize } from "@/dsp/roomModes";
import type { T } from "@/views/measure/useMeasureModel";

export const WALLS: ReadonlyArray<{ wall: RoomWall; key: string }> = [
  { wall: "right", key: "roomplan.wallRight" },
  { wall: "left", key: "roomplan.wallLeft" },
  { wall: "back", key: "roomplan.wallBack" },
  { wall: "front", key: "roomplan.wallFront" },
];

/** Egyetlen nyílás neve „Nyílás”, többnél sorszámmal; a rajzon és a listában ugyanaz. */
export const openingName = (t: T, index: number, count: number) =>
  count === 1 ? t("roomplan.opening") : t("roomplan.openingN", { n: index + 1 });

const meters = (v: number) => v.toFixed(2);

type OpeningField = "start" | "width" | "height";

/** Egy beírt, de el nem férő érték: melyik nyílás melyik mezője, mit írt be a felhasználó, és mi lett belőle. */
interface OpeningLimit {
  index: number;
  field: OpeningField;
  typed: number;
  applied: number;
}

/**
 * A korlát kimondása (P5, 2026-12-24): ha a beírt méret nem fér el, a mező a határra áll, és ez a szöveg megmondja,
 * mi a határ és miből adódik (a fal hossza, a nyílás kezdete vagy szélessége, a belmagasság).
 */
export function openingLimitText(
  t: T,
  lang: string,
  room: RoomSize,
  o: RoomOpening,
  name: string,
  limit: Pick<OpeningLimit, "field" | "typed" | "applied">
): string {
  const m = (v: number) => v.toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  const vars = { name, typed: m(limit.typed), max: m(limit.applied), wall: m(wallLength(room, o.wall)) };
  if (limit.typed < limit.applied) return t("roomplan.limitMin", { name, typed: vars.typed, min: m(limit.applied) });
  if (limit.field === "width") return t("roomplan.limitWidth", { ...vars, start: m(o.start) });
  if (limit.field === "start") return t("roomplan.limitStart", { ...vars, width: m(o.width) });
  return t("roomplan.limitHeight", { name, typed: vars.typed, max: m(room.height) });
}

/** A nyílások listája: fal, kezdete, szélessége, magassága. */
export function RoomPlanOpenings({
  room,
  openings,
  onAdd,
  onChange,
  onRemove,
  t,
  lang = "hu",
}: {
  room: RoomSize;
  openings: readonly RoomOpening[];
  onAdd: () => void;
  onChange: (index: number, patch: Partial<RoomOpening>) => void;
  onRemove: (index: number) => void;
  t: T;
  /** A számok kiírásának nyelve a korlát szövegében. */
  lang?: string;
}) {
  // P5: az utoljára határra vágott érték; a következő érvényes változtatás vagy törlés eltünteti
  const [limit, setLimit] = useState<OpeningLimit | null>(null);
  const limited = limit && openings[limit.index] ? limit : null;
  return (
    <section className="flex flex-col gap-1.5" aria-label={t("roomplan.openings")}>
      <div className="flex items-center justify-between gap-2">
        <h3 className="m-0 text-[13px] font-semibold text-ink">{t("roomplan.openings")}</h3>
        <button
          type="button"
          className="aq-btn"
          onClick={onAdd}
          disabled={openings.length >= MAX_OPENINGS}
          title={openings.length >= MAX_OPENINGS ? t("roomplan.openingMax", { n: MAX_OPENINGS }) : undefined}
          data-testid="room-plan-opening-add"
        >
          <Plus size={14} aria-hidden="true" />
          {t("roomplan.openingAdd")}
        </button>
      </div>
      {openings.length === 0 ? (
        <p className="m-0 text-[12px] text-ink-muted">{t("roomplan.openingNone")}</p>
      ) : (
        <>
          <table className="w-full border-collapse">
            <thead>
              <tr className="text-[12px] text-ink-muted">
                <td />
                <th scope="col" className="ps-2 pb-1 text-start font-medium">{t("roomplan.openingWall")}</th>
                <th scope="col" className="ps-2 pb-1 text-end font-medium">{t("roomplan.openingStart")}</th>
                <th scope="col" className="ps-2 pb-1 text-end font-medium">{t("roomplan.openingWidth")}</th>
                <th scope="col" className="ps-2 pb-1 text-end font-medium">{t("roomplan.openingHeight")}</th>
                <td />
              </tr>
            </thead>
            <tbody>
              {openings.map((o, i) => {
                const name = openingName(t, i, openings.length);
                const len = wallLength(room, o.wall);
                const cols = [
                  { field: "start", min: 0, max: len - o.width, key: "roomplan.openingStart" },
                  { field: "width", min: OPENING_MIN.width, max: len - o.start, key: "roomplan.openingWidth" },
                  { field: "height", min: OPENING_MIN.height, max: room.height, key: "roomplan.openingHeight" },
                ] as const;
                return (
                  <tr key={i}>
                    <th scope="row" className="py-0.5 text-start font-medium text-ink-muted">{name}</th>
                    <td className="ps-2 py-0.5">
                      <select
                        className="aq-select w-full"
                        value={o.wall}
                        onChange={(e) => {
                          setLimit(null);
                          onChange(i, { wall: e.target.value as RoomWall });
                        }}
                        aria-label={`${name}, ${t("roomplan.openingWall")}`}
                        data-testid={`room-plan-opening-${i}-wall`}
                      >
                        {WALLS.map((w) => (
                          <option key={w.wall} value={w.wall}>{t(w.key)}</option>
                        ))}
                      </select>
                    </td>
                    {cols.map((c) => (
                      <td key={c.field} className="ps-2 py-0.5 w-[78px]">
                        <NumberField
                          value={o[c.field]}
                          min={c.min}
                          max={Math.round(c.max * 100) / 100}
                          step={0.05}
                          format={meters}
                          onChange={(v) => {
                            setLimit(null);
                            onChange(i, { [c.field]: v });
                          }}
                          onLimit={(typed, applied) => setLimit({ index: i, field: c.field, typed, applied })}
                          className="aq-num-input w-full"
                          aria-label={`${name}, ${t(c.key)}`}
                          data-testid={`room-plan-opening-${i}-${c.field}`}
                        />
                      </td>
                    ))}
                    <td className="ps-2 py-0.5 text-end">
                      <button
                        type="button"
                        className="aq-btn"
                        onClick={() => {
                          setLimit(null);
                          onRemove(i);
                        }}
                        aria-label={t("roomplan.openingRemoveAria", { name })}
                        data-testid={`room-plan-opening-${i}-remove`}
                      >
                        <Trash2 size={14} aria-hidden="true" />
                        {t("roomplan.openingRemove")}
                      </button>
                    </td>
                  </tr>
                );
              })}
            </tbody>
          </table>
          {limited && (
            <p
              role="status"
              className="m-0 rounded-(--r-ctl) border border-warn/60 bg-warn/10 px-2.5 py-1.5 text-[12px] text-ink"
              data-testid="room-plan-opening-limit"
            >
              {openingLimitText(
                t,
                lang,
                room,
                openings[limited.index]!,
                openingName(t, limited.index, openings.length),
                limited
              )}
            </p>
          )}
          <p className="m-0 text-[12px] text-ink-muted">{t("roomplan.openingStartNote")}</p>
          <p className="m-0 text-[12px] text-ink" data-testid="room-plan-opening-note">{t("roomplan.openingNote")}</p>
        </>
      )}
    </section>
  );
}
