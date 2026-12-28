import type { MouseEvent } from "react";

type T = (key: string, vars?: Record<string, string | number>) => string;

/**
 * Dupla kattintás a csúszkán: vissza az alapértékre. A buborék a mozdulatot és a számot is kiírja; `shown` az alapérték
 * úgy, ahogy a csúszka mellett látszana. A `reset` ugyanazt a műveletet hívja, mint a csúszka húzása, ezért a mentése és
 * a visszavonása is ugyanaz. `hint`: a csúszka saját buborékszövege, ez marad az első sorban.
 */
export function sliderReset(t: T, shown: string, reset: () => void, hint?: string) {
  const text = t("ctl.resetDefault", { v: shown });
  return {
    title: hint ? `${hint}\n${text}` : text,
    onDoubleClick: (e: MouseEvent<HTMLElement>) => {
      if (!e.currentTarget.matches(":disabled, [aria-disabled='true']")) reset();
    },
  };
}
