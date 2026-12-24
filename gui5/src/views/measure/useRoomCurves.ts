import { useEffect, useMemo, useRef, useState } from "react";
import { validateLayout, type RoomLayout } from "@/dsp/roomModes";
import { RoomCurvesRunner } from "@/dsp/roomCurvesRunner";
import { computeRoomCurves, validateOpenings, type RoomCurvesResult, type RoomOpening } from "@/dsp/roomOpening";

/** Ennél rövidebb számolásnál nincs „Számolás…” jelzés, mert csak villogna. */
const BUSY_AFTER_MS = 300;

/**
 * A szobarajz görbéje. Nyílás nélkül (és hibás bemenetnél) azonnal, a fő szálon; nyílással a háttérben. Amíg az új
 * görbe készül, az előző látszik; `busy`: ez 0,3 s-nál tovább tart.
 */
export function useRoomCurves(
  layout: RoomLayout,
  openings: readonly RoomOpening[],
  t60: number,
  draft: boolean
): { result: RoomCurvesResult; busy: boolean } {
  const direct = useMemo(() => {
    const invalid =
      openings.length > 0 && (validateLayout(layout, t60).length > 0 || validateOpenings(layout.room, openings).length > 0);
    return openings.length === 0 || invalid ? computeRoomCurves(layout, openings, t60, draft) : null;
  }, [layout, openings, t60, draft]);

  const [later, setLater] = useState<RoomCurvesResult | null>(null);
  const [busy, setBusy] = useState(false);
  const runner = useRef<RoomCurvesRunner | null>(null);
  const last = useRef<RoomCurvesResult | null>(null);

  useEffect(() => () => {
    runner.current?.dispose();
    runner.current = null;
  }, []);

  useEffect(() => {
    if (direct) return;
    let stale = false;
    runner.current ??= new RoomCurvesRunner();
    const timer = setTimeout(() => setBusy(true), BUSY_AFTER_MS);
    runner.current.run({ layout, openings, t60, draft }, (result) => {
      // Húzás közben a megelőzött, de lefutott görbe is hasznos; a legutolsó mindig megérkezik.
      setLater(result);
      if (stale) return;
      clearTimeout(timer);
      setBusy(false);
    });
    return () => {
      stale = true;
      clearTimeout(timer);
      setBusy(false);
    };
  }, [direct, layout, openings, t60, draft]);

  if (direct) {
    last.current = direct;
    // A korábbi nyílásos görbe ne villanjon fel, ha később újra lesz nyílás.
    if (later) setLater(null);
    return { result: direct, busy: false };
  }
  if (later) last.current = later;
  // Betöltéskor még nincs előző görbe: a nyílás nélkülit nem mutatjuk, mert az más szoba.
  return { result: last.current ?? { ok: false, issues: [] }, busy };
}
