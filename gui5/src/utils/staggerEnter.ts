import { enterAnimationAllowed } from "@/utils/hostEnv";

/**
 * Lépcsős belépés (DESIGN.md 2.0, 3.1 pont):
 * - csak nézetváltáskor fut (a hívó dönti el), legfeljebb 6 kártyán; a 7.-től nincs animáció;
 * - `opacity` 0 → 1 és `translateY(--rise)` → 0, `--dur-enter` idő, kártyánként `--stagger` késleltetés (R2);
 * - nem fut WebKitGTK-n, alacsony grafikánál és csökkentett mozgásnál;
 * - `will-change` nincs (WebKitGTK-n 6 nagy réteg ~400 ms-os kockát okozott, mérve).
 * Visszaadja, hány kártyára indult animáció (teszteléshez).
 */
export const ENTER_MAX_CARDS = 6;

function msVar(style: CSSStyleDeclaration, name: string, fallback: number): number {
  const raw = style.getPropertyValue(name).trim();
  const n = Number.parseFloat(raw);
  if (!Number.isFinite(n)) return fallback;
  return raw.endsWith("s") && !raw.endsWith("ms") ? n * 1000 : n;
}

export function runStaggerEnter(container: Element | null, ua?: string): number {
  if (!container || !enterAnimationAllowed(ua)) return 0;
  const cards = Array.from(container.querySelectorAll<HTMLElement>(".aq-card")).slice(0, ENTER_MAX_CARDS);
  if (cards.length === 0) return 0;
  const root = window.getComputedStyle(document.documentElement);
  const dur = msVar(root, "--dur-enter", 260);
  const step = msVar(root, "--stagger", 50);
  const rise = root.getPropertyValue("--rise").trim() || "10px";
  if (dur <= 0) return 0;
  let started = 0;
  cards.forEach((card, i) => {
    if (typeof card.animate !== "function") return;
    card.animate(
      [
        { opacity: 0, transform: `translateY(${rise})` },
        { opacity: 1, transform: "none" },
      ],
      { duration: dur, delay: i * step, easing: "cubic-bezier(0.2, 0, 0, 1)", fill: "backwards" },
    );
    started += 1;
  });
  return started;
}
