/**
 * A visszavert hang térképe a felületnek. Csak kérésre fut (`active`), előbb gyorsan, aztán részletesen; ha közben
 * változik a szoba, újrakezdi. Videokártyán számol, ha lehet, különben processzoron, kevesebb sugárral.
 */
import { useEffect, useState } from "react";
import { buildRayScene, rayResult, traceRaysCpu, type RayLayout, type RayResult, type RayScene } from "@/dsp/roomRays";
import { createRayGpu, RAY_ROUND, type RayGpu } from "@/dsp/roomRaysGpu";

/** Körök száma a videokártyán: a gyors és a részletes számításnál. */
export const RAY_ROUNDS = { quick: 1, fine: 24 } as const;
export const RAYS_CPU = 60000;

export interface RayMap {
  /** Amelyik bemenethez az eredmény tartozik. */
  layout: RayLayout | null;
  scene: RayScene | null;
  result: RayResult | null;
  /** 0–1: a részletes számítás állása; `null`, ha nem fut. */
  progress: number | null;
  by: "gpu" | "cpu" | null;
  failed: boolean;
}

const IDLE: RayMap = { layout: null, scene: null, result: null, progress: null, by: null, failed: false };

export function useRayMap(layout: RayLayout, active: boolean, dragging: boolean): RayMap {
  const [state, setState] = useState<RayMap>(IDLE);
  useEffect(() => {
    if (!active || dragging) return;
    let gone = false;
    let gpu: RayGpu | null = null;
    const stop = () => gone;
    const timer = setTimeout(() => {
      void (async () => {
        try {
          const scene = buildRayScene(layout);
          setState((s) => ({ ...s, progress: 0, failed: false }));
          try {
            gpu = createRayGpu(document.createElement("canvas"));
          } catch {
            gpu = null;
          }
          const show = (run: Parameters<typeof rayResult>[1], by: "gpu" | "cpu", progress: number | null) => {
            if (!gone) setState({ layout, scene, result: rayResult(scene, run), by, progress, failed: false });
          };
          if (gpu) {
            try {
              show(await gpu.run(scene, RAY_ROUNDS.quick * RAY_ROUND, stop), "gpu", 0);
              show(await gpu.run(scene, RAY_ROUNDS.fine * RAY_ROUND, stop, (progress) => !gone && setState((s) => ({ ...s, progress }))), "gpu", null);
              return;
            } catch (e) {
              if (gone) return;
              console.warn("[szobarajz] a videokártyás sugárkövetés nem sikerült:", e);
            }
          }
          show(await traceRaysCpu(scene, RAYS_CPU, stop), "cpu", null);
        } catch {
          if (!gone) setState({ ...IDLE, failed: true });
        } finally {
          gpu?.dispose();
        }
      })();
    }, 250);
    return () => {
      gone = true;
      clearTimeout(timer);
    };
  }, [layout, active, dragging]);
  return state;
}
