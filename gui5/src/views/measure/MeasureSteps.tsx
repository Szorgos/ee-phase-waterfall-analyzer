import { ArrowRight, Check } from "lucide-react";
import { hasRoomVerifyCurve } from "@/components/dialogs/RoomCurveCanvas";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { hasRoomVerifyCap, useToolsStore } from "@/store/toolsStore";
import type { T } from "@/views/measure/useMeasureModel";

type StepId = "mic" | "level" | "measure" | "correct" | "verify";
const STEPS: readonly StepId[] = ["mic", "level", "measure", "correct", "verify"];

/**
 * A mérés öt lépése a Mérés fejlécsorában (A terv): pipa a kész lépésnél, a soron következő kiemelve. A lépés gombja a
 * mérés ablakának megfelelő lépését nyitja (a „Korrekció” maga az Eredmény oldal, ezért az nem gomb). A lépés eredménye
 * („3 pont”, „alkalmazva”) a gomb buboréksúgójában és a hozzáférhető nevében olvasható. Az állapot a tárolt mérésből
 * jön, nem külön nyilvántartásból.
 */
export function MeasureSteps({ t }: { t: T }) {
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const result = useToolsStore((s) => s.room.result);
  const pointCount = useToolsStore((s) => s.room.points.length);
  const applied = useToolsStore((s) => s.room.applied);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const verifyCap = useDspStore((s) => hasRoomVerifyCap(s.caps));

  const measured = !!result || pointCount > 0;
  const verified = hasRoomVerifyCurve(result);
  const done: Record<StepId, boolean> = { mic: measured, level: measured, measure: measured, correct: applied, verify: verified };
  const note: Record<StepId, string | null> = {
    mic: !result || result.restored ? null : t(result.cal_file || result.cal_id ? "res.step.micCal" : "res.step.micNoCal"),
    level: null,
    measure: pointCount > 0 ? t("res.step.points", { n: pointCount }) : null,
    correct: measured ? t(applied ? "res.step.applied" : "res.step.notApplied") : null,
    verify: measured ? t(verified ? "res.step.verified" : "res.step.notVerified") : null,
  };
  // A soron következő lépés (az első, ami nincs kész): ez kap kiemelést
  const next = STEPS.find((id) => !done[id]) ?? null;
  const open = (id: StepId) => {
    if (id === "verify") setRoomVerifyMode(true);
    else {
      setRoomVerifyMode(false);
      setRoomStep(id === "mic" ? 1 : id === "level" ? 2 : 3);
    }
    openModal("roomCorrection");
  };
  const disabledWhy = (id: StepId): string | null => {
    if (id === "correct") return null;
    if (!connected) return t("res.step.offline");
    if (sweepRunning) return t("res.step.busy");
    if (id === "verify" && !verifyCap) return t("res.step.noVerify");
    return null;
  };

  return (
    <ol className="aq-meas-steps" aria-label={t("res.steps")} data-testid="res-steps">
      {STEPS.map((id, i) => {
        const why = disabledWhy(id);
        const inner = (
          <>
            {done[id] && <Check size={12} className="aq-meas-step-check" aria-hidden="true" />}
            <span className="aq-meas-step-name">{t(`res.step.${id}`)}</span>
            {note[id] && <span className="sr-only aq-res-step-note">{note[id]}</span>}
          </>
        );
        return (
          <li
            key={id}
            className="aq-meas-step"
            data-done={done[id] || undefined}
            data-next={next === id || undefined}
            data-testid={`res-step-${id}`}
          >
            {id === "correct" ? (
              <span className="aq-meas-step-btn" aria-current="step" title={note[id] ?? undefined}>
                {inner}
              </span>
            ) : (
              <button
                type="button"
                className="aq-meas-step-btn"
                disabled={why !== null}
                title={why ?? note[id] ?? undefined}
                onClick={() => open(id)}
                data-testid={`btn-res-step-${id}`}
              >
                {inner}
              </button>
            )}
            {i < STEPS.length - 1 && <ArrowRight size={12} className="aq-meas-step-sep rtl:rotate-180" aria-hidden="true" />}
          </li>
        );
      })}
    </ol>
  );
}
