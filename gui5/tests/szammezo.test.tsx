import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, useState } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { parseNumberDraft } from "@/components/NumberField";
import { ParamSlider } from "@/components/ParamControls";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { EqInspectorPanel } from "@/views/sound/EqInspectorPanel";
import { OutputsPanel } from "@/views/sound/modules/OutputsPanel";
import type { MultiOutStatus } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL_DSP = useDspStore.getState();

/** Natív value-setter + input esemény: a felhasználó gépelését szimulálja lépésenként. */
function typeStep(el: HTMLInputElement, value: string) {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
}

function focusEl(el: HTMLInputElement) {
  act(() => {
    el.focus();
  });
}

function blurEl(el: HTMLInputElement) {
  act(() => {
    el.blur();
  });
}

function pressKey(el: HTMLInputElement, key: string) {
  act(() => {
    el.dispatchEvent(new KeyboardEvent("keydown", { key, bubbles: true, cancelable: true }));
  });
}

describe("parseNumberDraft egységtesztek", () => {
  it("tartományon belüli egészekre, törtekre és határokra ok-t ad", () => {
    expect(parseNumberDraft("8000", 10, 24000)).toEqual({ kind: "ok", value: 8000 });
    expect(parseNumberDraft("10", 10, 24000)).toEqual({ kind: "ok", value: 10 });
    expect(parseNumberDraft("24000", 10, 24000)).toEqual({ kind: "ok", value: 24000 });
    expect(parseNumberDraft("-3", -36, 36)).toEqual({ kind: "ok", value: -3 });
    expect(parseNumberDraft("0.7", 0.05, 100)).toEqual({ kind: "ok", value: 0.7 });
    expect(parseNumberDraft(".7", 0.05, 100)).toEqual({ kind: "ok", value: 0.7 });
    expect(parseNumberDraft("1e3", 10, 24000)).toEqual({ kind: "ok", value: 1000 });
    expect(parseNumberDraft("-0", -36, 36)).toEqual({ kind: "ok", value: 0 });
    expect(parseNumberDraft("  42.5  ", 0, 50)).toEqual({ kind: "ok", value: 42.5 });
  });

  it("tartományon kívüli számra out-ot és vágott értéket ad", () => {
    expect(parseNumberDraft("8", 10, 24000)).toEqual({ kind: "out", value: 8, clamped: 10 });
    expect(parseNumberDraft("5", 10, 24000)).toEqual({ kind: "out", value: 5, clamped: 10 });
    expect(parseNumberDraft("30000", 10, 24000)).toEqual({ kind: "out", value: 30000, clamped: 24000 });
    expect(parseNumberDraft("0", 0.05, 100)).toEqual({ kind: "out", value: 0, clamped: 0.05 });
    expect(parseNumberDraft("0.", 0.05, 100)).toEqual({ kind: "out", value: 0, clamped: 0.05 });
    expect(parseNumberDraft("-40", -36, 36)).toEqual({ kind: "out", value: -40, clamped: -36 });
  });

  it("üres és nem szám szövegre invalid-ot ad, soha nem 0-t", () => {
    for (const raw of ["", "   ", "-", "+", ".", "1e", "1e-", "abc", "0x10", "Infinity", "-Infinity", "NaN"]) {
      expect(parseNumberDraft(raw, -36, 36), `bemenet: "${raw}"`).toEqual({ kind: "invalid" });
    }
  });
});

describe("Számmezők (NumberField) – EqInspectorPanel, OutputsPanel, ParamSlider", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const i18nJsPath = path.resolve(process.cwd(), "../gui_i18n.js");
    const code = fs.readFileSync(i18nJsPath, "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    useDspStore.setState(INITIAL_DSP, true);
    useAppStore.setState({
      connectionPhase: "connected",
      activeTargetId: "local",
      lang: "hu",
    });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });

  afterEach(() => {
    act(() => {
      root.unmount();
    });
    container.remove();
    vi.restoreAllMocks();
  });

  function setupEqBand(override: Partial<{ type: number; mode: number; freq: number; gain: number; q: number; width: number }> = {}) {
    useDspStore.setState({
      hasEngineState: true,
      eqSplit: false,
      eqActiveChannel: "L",
      selectedBandIndex: 0,
      bands: [
        {
          type: override.type ?? 1,
          mode: override.mode ?? 0,
          slope: 0,
          freq: override.freq ?? 1000,
          gain: override.gain ?? 4,
          q: override.q ?? 2,
          width: override.width ?? 3,
        },
        {
          type: 1,
          mode: 0,
          slope: 0,
          freq: 250,
          gain: -2,
          q: 1.5,
          width: 4,
        },
      ],
      modules: { ...useDspStore.getState().modules, eq: true },
    });
    act(() => {
      root.render(<EqInspectorPanel />);
    });
  }

  it("Frekvencia: „8”, „80”, „800”, „8000” gépelésekor a store végül 8000, közben soha nem kerül bele 10", () => {
    setupEqBand({ freq: 1000 });
    const seenFreqs: number[] = [];
    const unsub = useDspStore.subscribe((s) => {
      const f = s.bands[0]?.freq;
      if (f !== undefined) seenFreqs.push(f);
    });

    try {
      const input = container.querySelector('[data-testid="input-band-freq"]') as HTMLInputElement;
      focusEl(input);

      typeStep(input, "8");
      expect(input.value).toBe("8");
      expect(input.getAttribute("aria-invalid")).toBe("true");
      expect(input.className).toContain("!border-danger");
      expect(useDspStore.getState().bands[0]!.freq).toBe(1000);

      typeStep(input, "80");
      expect(input.value).toBe("80");
      expect(input.getAttribute("aria-invalid")).toBeNull();
      expect(input.className).not.toContain("!border-danger");
      expect(useDspStore.getState().bands[0]!.freq).toBe(80);

      typeStep(input, "800");
      expect(useDspStore.getState().bands[0]!.freq).toBe(800);

      typeStep(input, "8000");
      expect(input.value).toBe("8000");
      expect(useDspStore.getState().bands[0]!.freq).toBe(8000);
      expect(seenFreqs).not.toContain(10);
    } finally {
      unsub();
    }
  });

  it("Erősítés: „-” (üres félkész érték), majd „-3” gépelésekor −3 lesz, közben nem kerül 0 a store-ba", () => {
    setupEqBand({ gain: 4 });
    const seenGains: number[] = [];
    const unsub = useDspStore.subscribe((s) => {
      const g = s.bands[0]?.gain;
      if (g !== undefined) seenGains.push(g);
    });

    try {
      const input = container.querySelector('[data-testid="input-band-gain"]') as HTMLInputElement;
      focusEl(input);

      // type="number" esetén a „-” beütésekor a böngésző (és a jsdom) e.target.value-ja üres szöveg
      typeStep(input, "-");
      expect(input.getAttribute("aria-invalid")).toBe("true");
      expect(input.className).toContain("!border-danger");
      expect(useDspStore.getState().bands[0]!.gain).toBe(4);

      typeStep(input, "-3");
      expect(input.value).toBe("-3");
      expect(input.getAttribute("aria-invalid")).toBeNull();
      expect(useDspStore.getState().bands[0]!.gain).toBe(-3);
      expect(seenGains).not.toContain(0);
    } finally {
      unsub();
    }
  });

  it("Q: „0”, „0.”, „0.7” gépelésekor 0,7 lesz, közben nem kerül 1 a store-ba", () => {
    setupEqBand({ q: 2 });
    const seenQs: number[] = [];
    const unsub = useDspStore.subscribe((s) => {
      const q = s.bands[0]?.q;
      if (q !== undefined) seenQs.push(q);
    });

    try {
      const input = container.querySelector('[data-testid="input-band-q"]') as HTMLInputElement;
      focusEl(input);

      typeStep(input, "0");
      expect(input.value).toBe("0");
      expect(input.getAttribute("aria-invalid")).toBe("true");
      expect(useDspStore.getState().bands[0]!.q).toBe(2);

      typeStep(input, "0.");
      expect(input.getAttribute("aria-invalid")).toBe("true");
      expect(useDspStore.getState().bands[0]!.q).toBe(2);

      typeStep(input, "0.7");
      expect(input.value).toBe("0.7");
      expect(input.getAttribute("aria-invalid")).toBeNull();
      expect(useDspStore.getState().bands[0]!.q).toBe(0.7);
      expect(seenQs).not.toContain(1);
    } finally {
      unsub();
    }
  });

  it("Szélesség: „0”, „0.”, „0.5” gépelésekor 0,5 lesz, közben nem kerül 4 a store-ba", () => {
    // Ladder-pass (type=10) esetén látszik a szélesség mező
    setupEqBand({ type: 10, width: 3 });
    const seenWidths: number[] = [];
    const unsub = useDspStore.subscribe((s) => {
      const w = s.bands[0]?.width;
      if (w !== undefined) seenWidths.push(w);
    });

    try {
      const input = container.querySelector("#ui5-band-width") as HTMLInputElement;
      expect(input).not.toBeNull();
      focusEl(input);

      typeStep(input, "0");
      expect(input.getAttribute("aria-invalid")).toBe("true");
      expect(useDspStore.getState().bands[0]!.width).toBe(3);

      typeStep(input, "0.");
      expect(useDspStore.getState().bands[0]!.width).toBe(3);

      typeStep(input, "0.5");
      expect(useDspStore.getState().bands[0]!.width).toBe(0.5);
      expect(seenWidths).not.toContain(4);
    } finally {
      unsub();
    }
  });

  it("Blur és Enter: „5” → 10-re vágódik; üres mezőnél a legutóbbi érvényes érték áll vissza (nem alapérték)", () => {
    setupEqBand({ freq: 1000 });
    const input = container.querySelector('[data-testid="input-band-freq"]') as HTMLInputElement;

    // 1. Tartomány alatti érték elhagyáskor (blur) -> 10-re vágva érvényesül és látszik
    focusEl(input);
    typeStep(input, "5");
    expect(useDspStore.getState().bands[0]!.freq).toBe(1000);
    blurEl(input);
    expect(useDspStore.getState().bands[0]!.freq).toBe(10);
    expect(input.value).toBe("10");
    expect(input.getAttribute("aria-invalid")).toBeNull();

    // 2. Üres mező blurre -> a legutóbbi érvényes érték (500) áll vissza, nem a régi 20-as alapérték
    focusEl(input);
    typeStep(input, "500");
    expect(useDspStore.getState().bands[0]!.freq).toBe(500);
    typeStep(input, "");
    expect(input.getAttribute("aria-invalid")).toBe("true");
    blurEl(input);
    expect(useDspStore.getState().bands[0]!.freq).toBe(500);
    expect(input.value).toBe("500");
    expect(input.getAttribute("aria-invalid")).toBeNull();

    // 3. Enterre felső határ fölötti érték -> 24000-re vágódik
    focusEl(input);
    typeStep(input, "30000");
    expect(useDspStore.getState().bands[0]!.freq).toBe(500);
    pressKey(input, "Enter");
    expect(useDspStore.getState().bands[0]!.freq).toBe(24000);
    expect(input.value).toBe("24000");
    expect(input.getAttribute("aria-invalid")).toBeNull();
  });

  it("Esc visszaállítja és alkalmazza a fókuszáláskori értéket", () => {
    setupEqBand({ freq: 1000 });
    const input = container.querySelector('[data-testid="input-band-freq"]') as HTMLInputElement;

    focusEl(input);
    typeStep(input, "500");
    expect(useDspStore.getState().bands[0]!.freq).toBe(500);

    pressKey(input, "Escape");
    expect(useDspStore.getState().bands[0]!.freq).toBe(1000);
    expect(input.value).toBe("1000");
    expect(input.getAttribute("aria-invalid")).toBeNull();
  });

  it("Külső változás fókusz nélkül azonnal megjelenik; fókuszban nem írja felül a piszkozatot; sávváltáskor frissül", () => {
    setupEqBand({ freq: 1000 });
    const input = container.querySelector('[data-testid="input-band-freq"]') as HTMLInputElement;
    expect(input.value).toBe("1000");

    // 1. Fókusz nélkül: külső változás megjelenik
    act(() => {
      useDspStore.setState({
        bands: useDspStore.getState().bands.map((b, i) => (i === 0 ? { ...b, freq: 2500 } : b)),
      });
    });
    expect(input.value).toBe("2500");

    // 2. Fókuszban: külső változás nem írja felül a gépelt szöveget
    focusEl(input);
    typeStep(input, "8");
    expect(input.value).toBe("8");
    act(() => {
      useDspStore.setState({
        bands: useDspStore.getState().bands.map((b, i) => (i === 0 ? { ...b, freq: 3200 } : b)),
      });
    });
    expect(input.value).toBe("8");

    // 3. Másik sáv kiválasztása: a mező az új sáv értékét (250 Hz) mutatja
    act(() => {
      useDspStore.getState().setSelectedBandIndex(1);
    });
    const nextInput = container.querySelector('[data-testid="input-band-freq"]') as HTMLInputElement;
    expect(nextInput.value).toBe("250");
  });

  it("OutputsPanel: keresztváltó-frekvencia, kimenet erősítése és késleltetése nem ugrik el", () => {
    const initialMo: MultiOutStatus = {
      enabled: true,
      mode: "crossover",
      slope: 24,
      crossovers: [120],
      outputs: [
        { sink: "a", band: 0, gain: 2, delay: 5, invert: false, enabled: true },
        { sink: "b", band: 1, gain: -1, delay: 3, invert: false, enabled: true },
      ],
    };
    useDspStore.setState({ multiout: initialMo });
    act(() => {
      root.render(<OutputsPanel />);
    });

    // Keresztváltó (20–20000 Hz): „8” nem ugrik 20-ra, „800” érvényesül, üres blurre visszaáll 800-ra
    const xover = container.querySelector('[data-testid="input-mo-xover-0"]') as HTMLInputElement;
    focusEl(xover);
    typeStep(xover, "8");
    expect(xover.value).toBe("8");
    expect(xover.getAttribute("aria-invalid")).toBe("true");
    expect(useDspStore.getState().multiout!.crossovers[0]).toBe(120);
    typeStep(xover, "800");
    expect(useDspStore.getState().multiout!.crossovers[0]).toBe(800);
    typeStep(xover, "");
    blurEl(xover);
    expect(useDspStore.getState().multiout!.crossovers[0]).toBe(800);
    expect(xover.value).toBe("800");

    // Kimenet erősítése (−24…6 dB): „-” nem ugrik 0-ra, „-4” érvényesül
    const card0Inputs = container.querySelectorAll('[data-testid="mo-card-0"] input[type="number"]');
    const gainInput = card0Inputs[0] as HTMLInputElement;
    const delayInput = card0Inputs[1] as HTMLInputElement;

    focusEl(gainInput);
    typeStep(gainInput, "-");
    expect(useDspStore.getState().multiout!.outputs[0]!.gain).toBe(2);
    typeStep(gainInput, "-4");
    expect(useDspStore.getState().multiout!.outputs[0]!.gain).toBe(-4);
    blurEl(gainInput);

    // Kimenet késleltetése (0–50 ms): törléskor nem ugrik 0-ra, blurre visszaáll 5-re
    focusEl(delayInput);
    typeStep(delayInput, "");
    expect(delayInput.getAttribute("aria-invalid")).toBe("true");
    expect(useDspStore.getState().multiout!.outputs[0]!.delay).toBe(5);
    blurEl(delayInput);
    expect(useDspStore.getState().multiout!.outputs[0]!.delay).toBe(5);
    expect(delayInput.value).toBe("5");
  });

  it("ParamSlider (min=10): gépelés, blur-vágás, üres visszaállítás, Esc és külső változás", () => {
    const history: number[] = [];
    let setExternal!: (v: number) => void;

    function Harness() {
      const [val, setVal] = useState(50);
      setExternal = setVal;
      return (
        <ParamSlider
          label="Teszt frekvencia"
          value={val}
          def={50}
          min={10}
          max={200}
          step={0.5}
          unit="Hz"
          testId="slider-num-test"
          onChange={(next) => {
            history.push(next);
            setVal(next);
          }}
        />
      );
    }

    act(() => {
      root.render(<Harness />);
    });

    const input = container.querySelector('[data-testid="slider-num-test"]') as HTMLInputElement;
    expect(input.value).toBe("50");

    // 1. Gépelés: „8” → „80” → „85” közben nem ugrik 10-re
    focusEl(input);
    typeStep(input, "8");
    expect(input.value).toBe("8");
    expect(input.getAttribute("aria-invalid")).toBe("true");
    expect(input.className).toContain("!border-danger");
    expect(history).not.toContain(10);

    typeStep(input, "80");
    typeStep(input, "85");
    expect(input.value).toBe("85");
    expect(history.at(-1)).toBe(85);
    expect(history).not.toContain(10);
    blurEl(input);

    // 2. Esc visszaállítja a fókuszáláskori értéket (85) és alkalmazza is
    focusEl(input);
    typeStep(input, "120");
    expect(history.at(-1)).toBe(120);
    pressKey(input, "Escape");
    expect(input.value).toBe("85");
    expect(history.at(-1)).toBe(85);
    blurEl(input);

    // 3. Blur: „5” → 10-re vágódik; üres mező → legutóbbi érvényes (10) áll vissza
    focusEl(input);
    typeStep(input, "5");
    blurEl(input);
    expect(input.value).toBe("10");
    expect(history.at(-1)).toBe(10);

    focusEl(input);
    typeStep(input, "");
    blurEl(input);
    expect(input.value).toBe("10");

    // 4. Külső változás fókusz nélkül: azonnal megjelenik a toFixed(dec) kerekítéssel
    act(() => {
      setExternal(123.44);
    });
    expect(input.value).toBe("123.4");
  });
});
