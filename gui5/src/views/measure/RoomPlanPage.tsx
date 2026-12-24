import { useMemo } from "react";
import { roomPlanMeasured } from "@/dsp/roomResultView";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useToolsStore } from "@/store/toolsStore";
import { RoomPlanView } from "@/views/measure/RoomPlanView";
import type { T } from "@/views/measure/useMeasureModel";

/**
 * G4-1: a szobarajz a Mérés nézetben. A rajz számított mélyhang-görbéjére a tárolt mérés görbéje rákerül
 * (oldalanként, ha a mérésben megvan). Telefonos mérés nem kerül rá: a telefon a mély hangokat levághatja, és a
 * rajz éppen a mély tartományt mutatja.
 */
export function RoomPlanPage({ t }: { t: T }) {
  const result = useToolsStore((s) => s.room.result);
  const phone = !!result && seriesUsesPhoneMic(result);
  const measured = useMemo(
    () =>
      result && !phone
        ? roomPlanMeasured(result, { left: t("res.plan.left"), right: t("res.plan.right"), both: t("res.plan.both") })
        : undefined,
    [result, phone, t]
  );
  return (
    <div data-testid="meas-plan">
      <RoomPlanView
        measured={measured}
        curveNote={
          <p className="m-0 mt-2 text-[11px] text-ink-muted" data-testid="meas-plan-note">
            {t(phone ? "res.plan.phone" : measured ? "res.plan.withMeasured" : "res.plan.noMeasured")}
          </p>
        }
      />
    </div>
  );
}