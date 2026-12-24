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

/** A nyílások listája: fal, kezdete, szélessége, magassága. */
export function RoomPlanOpenings({
  room,
  openings,
  onAdd,
  onChange,
  onRemove,
  t,
}: {
  room: RoomSize;
  openings: readonly RoomOpening[];
  onAdd: () => void;
  onChange: (index: number, patch: Partial<RoomOpening>) => void;
  onRemove: (index: number) => void;
  t: T;
}) {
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
                        onChange={(e) => onChange(i, { wall: e.target.value as RoomWall })}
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
                          onChange={(v) => onChange(i, { [c.field]: v })}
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
                        onClick={() => onRemove(i)}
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
          <p className="m-0 text-[12px] text-ink-muted">{t("roomplan.openingStartNote")}</p>
          <p className="m-0 text-[12px] text-ink" data-testid="room-plan-opening-note">{t("roomplan.openingNote")}</p>
        </>
      )}
    </section>
  );
}
