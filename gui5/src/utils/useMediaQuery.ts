import { useEffect, useState } from "react";

/**
 * Egy CSS média-lekérdezés (pl. `(max-width: 767px)`) élő értéke. Ha a környezet nem ismeri a `matchMedia`-t
 * (régi motor, tesztkörnyezet), `false`: ilyenkor az asztali elrendezés marad.
 */
export function useMediaQuery(query: string): boolean {
  const get = () => (typeof window !== "undefined" && typeof window.matchMedia === "function" ? window.matchMedia(query).matches : false);
  const [matches, setMatches] = useState(get);
  useEffect(() => {
    if (typeof window.matchMedia !== "function") return;
    const mq = window.matchMedia(query);
    const onChange = () => setMatches(mq.matches);
    onChange();
    mq.addEventListener("change", onChange);
    return () => mq.removeEventListener("change", onChange);
  }, [query]);
  return matches;
}

/** Telefon: 768 px alatt (a Tailwind `md` küszöbe). Az Eszközök › Mérés nézet itt alsó fiókot és lenyílós nézetválasztót kap. */
export const PHONE_QUERY = "(max-width: 767px)";
/** Az eszköztár egy sorban csak ennél szélesebb ablakban fér el kétszintű választóval; alatta lenyílós nézetválasztó. */
export const COMPACT_QUERY = "(max-width: 1023px)";
