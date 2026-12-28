import type { MouseEvent, PointerEvent } from "react";

type T = (key: string, vars?: Record<string, string | number>) => string;

/**
 * Emlék a lenyomás előtti állapotról. A visszaadott függvény a visszaállítást hajtja végre úgy, hogy előtte leveszi, amit a
 * dupla kattintás első kattintásának pillanatnyi értéke máshol okozott.
 */
export type SliderTrace = () => (reset: () => void) => void;

/** A legutóbbi két lenyomás emléke egy csúszkán: a dupla kattintásnál az első lenyomás előtti állapot kell. */
let press: { el: EventTarget; prev: ReturnType<SliderTrace> | null; last: ReturnType<SliderTrace> } | null = null;

/**
 * Dupla kattintás a csúszkán: vissza az alapértékre. A buborék a mozdulatot és a számot is kiírja; `shown` az alapérték
 * úgy, ahogy a csúszka mellett látszana. A `reset` ugyanazt a műveletet hívja, mint a csúszka húzása, ezért a mentése és
 * a visszavonása is ugyanaz. `hint`: a csúszka saját buborékszövege, ez marad az első sorban. `trace`: ott kell, ahol a
 * csúszka értéke mást is átállít (az első kattintás egy pillanatra a kattintás helyére viszi a csúszkát).
 */
export function sliderReset(t: T, shown: string, reset: () => void, hint?: string, trace?: SliderTrace) {
  const text = t("ctl.resetDefault", { v: shown });
  return {
    title: hint ? `${hint}\n${text}` : text,
    ...(trace && {
      onPointerDown: (e: PointerEvent<HTMLElement>) => {
        press = { el: e.currentTarget, prev: press?.el === e.currentTarget ? press.last : null, last: trace() };
      },
    }),
    onDoubleClick: (e: MouseEvent<HTMLElement>) => {
      if (e.currentTarget.matches(":disabled, [aria-disabled='true']")) return;
      const run = trace && press?.el === e.currentTarget ? (press.prev ?? press.last) : null;
      press = null;
      if (run) run(reset);
      else reset();
    },
  };
}