import { act } from "react";
import { createRoot } from "react-dom/client";
import { describe, expect, it } from "vitest";
import { MeasSummaryList, parseMeasSummary } from "@/views/measure/MeasSummaryList";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

// A motor szövegének alakja (measurement_manager.hpp + measurement_session.hpp)
const TEXT =
  "A mérés elkészült (jel-zaj viszony: 41 dB).\n" +
  "• Javaslat: a 63 Hz körüli szobai kiemelés csökkentése 5.0 dB-lel.\n" +
  "A javaslat a „Korrekció alkalmazása” gombbal kapcsolható be, és egy kattintással visszavonható.\n" +
  "• Bal–jobb összevetés: a két hangszóró hangja egyszerre érkezik.\n" +
  "• Figyelem: a két hangszóró polaritása eltér – ellenőrizd a hangszórókábelek bekötését (+/−).";

function render(text: string) {
  const el = document.createElement("div");
  const root = createRoot(el);
  act(() => root.render(<MeasSummaryList text={text} />));
  return { el, done: () => act(() => root.unmount()) };
}

describe("Olvasható mérési eredmény", () => {
  it("a figyelmeztetés kerül elöre, a kísérő sorok a lista alá", () => {
    const { items, notes } = parseMeasSummary(TEXT);
    expect(items.map((i) => i.warn)).toEqual([true, false, false]);
    expect(items[1]!.text.startsWith("Javaslat:")).toBe(true);
    expect(notes).toHaveLength(2);
  });

  it("listaként rajzolja ki, levágás nélkül, a teljes szöveggel", () => {
    const { el, done } = render(TEXT);
    const li = [...el.querySelectorAll("li")];
    expect(li).toHaveLength(3);
    expect(li[0]!.textContent).toContain("polaritása eltér");
    expect(el.querySelector('[class*="line-clamp"]')).toBeNull();
    expect(el.textContent).toContain("jel-zaj viszony: 41 dB");
    done();
  });

  it("tétel nélküli szövegnél a teljes szöveg látszik", () => {
    const { el, done } = render("Egyszerű mondat.");
    expect(el.querySelector("ul")).toBeNull();
    expect(el.textContent).toBe("Egyszerű mondat.");
    done();
  });
});
