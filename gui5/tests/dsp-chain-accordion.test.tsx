import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { buildSoundViewSlots } from "@/views/SoundView";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/**
 * 5.1.1: a DSP-lánc listája a teljes sávot kapja, a kijelölt modul beállítása a modulsora alatt
 * nyílik le (harmonika). A valódi SoundView inspektorát rendereli, a valódi paneleket.
 */
describe("DSP-lánc harmonika (5.1.1)", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
    useDspStore.setState({ selectedModule: "eq", moduleParamsOpen: false, hasEngineState: true });
    const slots = buildSoundViewSlots();
    act(() => {
      root.render(<div>{slots.inspector}</div>);
    });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  const nameBtn = (id: string) =>
    container.querySelector<HTMLButtonElement>(`[data-dsp-row="${id}"] button:first-child`)!;
  const openRegions = () =>
    Array.from(container.querySelectorAll<HTMLElement>("[data-dsp-params]")).map(
      (el) => el.dataset.dspParams
    );

  it("induláskor be van csukva: minden modulsor látszik, beállításpanel nincs a DOM-ban", () => {
    expect(container.querySelectorAll("[data-dsp-row]").length).toBeGreaterThanOrEqual(11);
    expect(openRegions()).toEqual([]);
    expect(container.querySelector('[data-testid="eq-inspector-panel"]')).toBeNull();
    expect(nameBtn("eq").getAttribute("aria-expanded")).toBe("false");
    // egyetlen görgetés: a SoundView már nem ad saját görgetődobozt a listának
    expect(container.querySelector(".overflow-y-auto")).toBeNull();
  });

  it("a kijelölt modul nevére kattintva lenyílik a sora alatt, újabb kattintásra becsukódik", () => {
    act(() => nameBtn("eq").click());
    expect(openRegions()).toEqual(["eq"]);
    expect(nameBtn("eq").getAttribute("aria-expanded")).toBe("true");
    expect(nameBtn("eq").getAttribute("aria-controls")).toBe("dsp-params-eq");
    const region = container.querySelector('[data-dsp-params="eq"]')!;
    expect(region.getAttribute("role")).toBe("region");
    expect(region.querySelector('[data-testid="eq-inspector-panel"]')).not.toBeNull();
    // a lenyíló rész közvetlenül a modulsor után van
    expect(container.querySelector('[data-dsp-row="eq"]')!.nextElementSibling).toBe(region);

    act(() => nameBtn("eq").click());
    expect(openRegions()).toEqual([]);
    expect(nameBtn("eq").getAttribute("aria-expanded")).toBe("false");
    expect(useDspStore.getState().selectedModule).toBe("eq");
  });

  it("másik modulra kattintva az kijelölődik és lenyílik, egyszerre csak egy van nyitva; a BE/KI nem változik", () => {
    const modulesBefore = { ...useDspStore.getState().modules };
    act(() => nameBtn("eq").click());
    act(() => nameBtn("crossfeed").click());
    expect(useDspStore.getState().selectedModule).toBe("crossfeed");
    expect(openRegions()).toEqual(["crossfeed"]);
    expect(nameBtn("eq").getAttribute("aria-expanded")).toBe("false");
    expect(useDspStore.getState().modules).toEqual(modulesBefore);
  });

  it("a lenyíló panelben nincs második név + BE/KI sor; az A/B választó megmarad", () => {
    for (const id of ["eq", "crossfeed", "convolver", "loudness", "magic", "stereo", "bass", "mono", "subsonic", "autogain", "limiter", "outstage"]) {
      act(() => nameBtn(id).click());
      const region = container.querySelector(`[data-dsp-params="${id}"]`)!;
      expect(region, id).not.toBeNull();
      // a fejléc kapcsolója (data-testid="<előtag>-toggle"; az EQ-é testid nélküli) nincs ott; a panel
      // saját, más célú kapcsolói (pl. a konvolver „toggle-conv-autogain”) maradnak
      expect(region.querySelector('[role="switch"][data-testid$="-toggle"]'), `${id}: fejléc-kapcsoló`).toBeNull();
      if (id === "eq") expect(region.querySelector('[role="switch"]'), "eq: kapcsoló a panelben").toBeNull();
      expect(region.querySelector("h3"), `${id}: ismételt név`).toBeNull();
      // a modulsor kapcsolója marad az egyetlen
      expect(container.querySelectorAll(`[data-dsp-switch="${id}"]`).length).toBe(1);
    }
    // A/B: a hangszínmodulok panelje megtartja (kikapcsolt modulnál tiltva, de ott van)
    act(() => nameBtn("loudness").click());
    expect(container.querySelector('[data-dsp-params="loudness"] [data-testid$="-ab-processed"]')).not.toBeNull();
  });

  it("a programból történő kijelölés (pl. zóna szerkesztése) lenyitja a célmodult", () => {
    act(() => useDspStore.getState().setSelectedModule("mono"));
    expect(openRegions()).toEqual(["mono"]);
  });

  it("ha a fókusz a becsukódó panelben volt, a modul nevére kerül vissza", () => {
    act(() => nameBtn("eq").click());
    const inner = container.querySelector<HTMLElement>(
      // az első használható (nem tiltott) vezérlő: a G2 óta a Preamp a fejlécben van, a panel a sávválasztóval kezdődik
      '[data-dsp-params="eq"] input:not(:disabled), [data-dsp-params="eq"] select:not(:disabled), [data-dsp-params="eq"] button:not(:disabled)'
    )!;
    inner.focus();
    expect(document.activeElement).toBe(inner);
    act(() => useDspStore.setState({ moduleParamsOpen: false }));
    expect(openRegions()).toEqual([]);
    expect(document.activeElement).toBe(nameBtn("eq"));
  });
});
