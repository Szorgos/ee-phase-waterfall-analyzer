/**
 * Az egérgörgő ne írja át a kijelölt számmezőt.
 *
 * A böngésző a fókuszban lévő `input[type=number]` értékét görgetéskor lépteti. A mező fölött görgetve ezt letiltjuk, és
 * a görgetést magunk adjuk tovább a legközelebbi görgethető panelnek. A fókusz és a félig beírt szöveg megmarad (a fókusz
 * elvétele a félkész számot elkötelezné). A figyelő csak a fókuszban lévő számmezőn van fent, máshol nem lassít.
 */
const LINE_PX = 40;

function deltaPx(delta: number, mode: number, page: number): number {
  return mode === 1 ? delta * LINE_PX : mode === 2 ? delta * page : delta;
}

function scrollable(overflow: string): boolean {
  return overflow === "auto" || overflow === "scroll" || overflow === "overlay";
}

/** Az első olyan ős görgetése, amelyik a kért irányba még tud mozdulni (mint a böngésző saját görgetésénél). */
function scrollNearest(from: Element, e: WheelEvent): void {
  let left = e.deltaX !== 0;
  let top = e.deltaY !== 0;
  for (let el: Element | null = from.parentElement; el && (left || top); el = el.parentElement) {
    const root = el === document.scrollingElement;
    const cs = getComputedStyle(el);
    if (top && (root || scrollable(cs.overflowY))) {
      const before = el.scrollTop;
      el.scrollTop = before + deltaPx(e.deltaY, e.deltaMode, el.clientHeight);
      if (el.scrollTop !== before) top = false;
    }
    if (left && (root || scrollable(cs.overflowX))) {
      const before = el.scrollLeft;
      el.scrollLeft = before + deltaPx(e.deltaX, e.deltaMode, el.clientWidth);
      if (el.scrollLeft !== before) left = false;
    }
  }
}

function onNumberWheel(e: WheelEvent): void {
  if (e.defaultPrevented) return;
  e.preventDefault();
  if (!e.ctrlKey) scrollNearest(e.currentTarget as Element, e);
}

function numberInput(target: EventTarget | null): HTMLInputElement | null {
  return target instanceof HTMLInputElement && target.type === "number" ? target : null;
}

/** Az egész felületre érvényes, a program indulásakor egyszer hívjuk. */
export function installNumberWheelGuard(): void {
  document.addEventListener("focusin", (e) =>
    numberInput(e.target)?.addEventListener("wheel", onNumberWheel, { passive: false })
  );
  document.addEventListener("focusout", (e) => numberInput(e.target)?.removeEventListener("wheel", onNumberWheel));
}
