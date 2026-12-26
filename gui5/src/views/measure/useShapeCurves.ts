/**
 * A tetszőleges alakú szoba mélyhang-görbéje a felületnek: videokártyán, ha lehet, különben processzoron. Húzás közben
 * durva, elengedéskor finom rács. Egyszerre egy számítás fut; ami közben elavult, annak az eredménye nem jelenik meg.
 */
import { useEffect, useRef, useState } from "react";
import { bassGrid, toBassCurves, type BassCurves, type RoomPlace, type RoomPoint } from "@/dsp/roomModes";
import { validatePlaces, validateShape, type RoomShape, type ShapeIssue } from "@/dsp/roomShape";
import { runWaveCpu, solveAt, type WaveBackend } from "@/dsp/roomWave";
import { createWaveGpu, type WaveGpu } from "@/dsp/roomWaveGpu";

/** A rács cellaméretei (m): húzás közben, kész rajznál, és processzoron. */
export const SHAPE_STEP = { drag: 0.2, gpu: 0.1, cpu: 0.15 } as const;

export interface ShapeCurves {
  curves: BassCurves | null;
  issues: ShapeIssue[];
  busy: boolean;
  /** Mi számolt: videokártya vagy processzor; `null`, amíg nincs eredmény. */
  by: "gpu" | "cpu" | null;
  failed: boolean;
}

/** Egy közös videokártyás számoló; az utolsó használó után rövid idővel elengedjük a WebGL-t. */
let gpu: WaveGpu | null | undefined;
let users = 0;
let release: ReturnType<typeof setTimeout> | null = null;

function shareGpu(): WaveGpu | null {
  if (gpu === undefined) {
    try {
      gpu = createWaveGpu(document.createElement("canvas"));
    } catch {
      gpu = null;
    }
  }
  return gpu;
}

function dropGpu() {
  gpu?.dispose();
  gpu = undefined;
}

export function useShapeCurves(shape: RoomShape, places: Record<RoomPlace, RoomPoint>, t60: number, dragging: boolean, celsius: number): ShapeCurves {
  const [state, setState] = useState<ShapeCurves>({ curves: null, issues: [], busy: true, by: null, failed: false });
  const want = useRef({ shape, places, t60, dragging, celsius });
  const turn = useRef(0);
  const running = useRef(false);
  const alive = useRef(true);
  want.current = { shape, places, t60, dragging, celsius };

  useEffect(() => {
    alive.current = true;
    users++;
    if (release) {
      clearTimeout(release);
      release = null;
    }
    return () => {
      alive.current = false;
      if (--users === 0) release = setTimeout(dropGpu, 3000);
    };
  }, []);

  useEffect(() => {
    turn.current++;
    const start = async () => {
      if (running.current) return; // a futó befejezésekor úgyis a legújabb kérés jön
      running.current = true;
      try {
        while (alive.current) {
          const mine = turn.current;
          const w = want.current;
          const issues = [...validateShape(w.shape)];
          if (issues.length === 0) issues.push(...validatePlaces(w.shape, w.places));
          if (issues.length > 0) {
            setState({ curves: null, issues, busy: false, by: null, failed: false });
          } else {
            setState((s) => ({ ...s, issues: [], busy: true, failed: false }));
            const card = shareGpu();
            const layout = { shape: w.shape, ...w.places };
            const solve = (backend: WaveBackend, step: number) => solveAt(layout, bassGrid(), w.celsius, { t60: w.t60, step, backend });
            let by: "gpu" | "cpu" = "cpu";
            let r;
            try {
              if (!card) throw new Error("no_gpu");
              r = await solve(card.run, w.dragging ? SHAPE_STEP.drag : SHAPE_STEP.gpu);
              by = "gpu";
            } catch {
              if (card) {
                dropGpu();
                gpu = null; // ebben a munkamenetben a processzor számol tovább
              }
              await new Promise((ok) => setTimeout(ok, 0));
              if (mine === turn.current) r = await solve(runWaveCpu, w.dragging ? SHAPE_STEP.drag : SHAPE_STEP.cpu);
            }
            if (!alive.current) return;
            if (r && mine === turn.current) setState({ curves: toBassCurves(r), issues: [], busy: false, by, failed: false });
            else if (r) setState((s) => ({ ...s, curves: toBassCurves(r), by }));
          }
          if (mine === turn.current) return;
        }
      } catch {
        if (alive.current) setState({ curves: null, issues: [], busy: false, by: null, failed: true });
      } finally {
        running.current = false;
      }
    };
    void start();
  }, [shape, places, t60, dragging, celsius]);

  return state;
}
