import { useEffect, useLayoutEffect, type RefObject } from "react";

/** Ennél keskenyebb fejlécben a menük a második sorban maradnak, a teljes feliratukkal. */
const ONE_ROW_MIN_PX = 1000;
export const HEADER_TIGHT_MAX = 3;

/** Egy sorban áll-e a fejléc: a vezérlők és a menük függőleges sávja közös. */
function inOneRow(items: Element[]): boolean {
  const r = items.map((e) => e.getBoundingClientRect()).filter((b) => b.width > 0);
  return Math.max(...r.map((b) => b.top)) < Math.min(...r.map((b) => b.bottom));
}

/**
 * Az EQ-fejléc nyelvfüggetlen tömörítése: a legkisebb fokozat (`data-tight`), amelyben a sor egy sorban elfér. A
 * fokozatok tartalma az app.css-ben van. Ha a legtömörebb sem fér el, marad a teljes feliratú, kétsoros fejléc.
 */
export function fitHeader(header: HTMLElement): void {
  delete header.dataset.tight;
  if (header.clientWidth < ONE_ROW_MIN_PX) return;
  const items = [...header.querySelectorAll(".aq-eq-header-main > *, .aq-eq-header-menus > *")];
  for (let level = 0; level <= HEADER_TIGHT_MAX; level++) {
    if (level > 0) header.dataset.tight = String(level);
    if (inOneRow(items)) return;
  }
  delete header.dataset.tight;
}

/** `content`: ami a feliratok hosszát adja (nyelv, állapot); változására újramér. */
export function useHeaderFit(ref: RefObject<HTMLElement | null>, content: string): void {
  useLayoutEffect(() => {
    if (ref.current) fitHeader(ref.current);
  }, [ref, content]);
  useEffect(() => {
    const el = ref.current;
    if (!el || typeof ResizeObserver === "undefined") return;
    // A Preamp mezője és a figyelmeztető jele a fejléctől függetlenül változik, ezért a gyerekeket is figyeljük
    const ro = new ResizeObserver(() => fitHeader(el));
    ro.observe(el);
    for (const c of el.querySelectorAll(".aq-eq-header-main, .aq-preamp")) ro.observe(c);
    return () => ro.disconnect();
  }, [ref]);
}
