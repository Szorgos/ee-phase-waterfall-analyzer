/**
 * 540c próba, P10 és P11 (a tulajdonos: „a feldolgozott/eredeti kétszer látszik, de a célgörbét nem látom és a mért
 * eredményt sem vetíti rá”). A valódi komponenseken és tárakon át:
 * - P10: a Convolver paneljén a „Hallod” váltó nem jelenik meg, ha a színpad fölötti pontosan a szűrőre hat; ha az
 *   Equalizer is szól, megmarad (akkor a fenti mindkettőre hat). Az üzenet és az azonosítók változatlanok.
 * - P11: a Convolver színpadának fő eleme a frekvenciagörbe (az Equalizer rajzolója, szerkesztés nélkül), jelmagyarázattal;
 *   mérés vagy cél nélkül mondat vezet tovább; „Eredeti” állásnál és kikapcsolt szűrőnél a jelzés kimondja, hogy a szűrő
 *   nem szól; az impulzusválasz a váltóval érhető el, a tüske környékére nagyítva.
 * A vászon rajzát a jsdom nem adja vissza: a görbék képpontjait a leadás képe mutatja, itt az állapot és a feliratok állnak.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
}));

import { makeLogGrid } from "@/dsp/headphoneTarget";
import { irPreview, type DecodedIr } from "@/dsp/irBinary";
import { useAppStore } from "@/store/appStore";
import { holdIrForProfile, useDspStore } from "@/store/dspStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { ConvolverStage } from "@/views/sound/ConvolverStage";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import { listenSwitchCoversOnly, ListenSwitch } from "@/views/sound/ListenSwitch";
import { irPreviewWindow } from "@/views/sound/ModuleStageCanvas";
import { ConvolverPanel } from "@/views/sound/modules/ConvolverPanel";

const INITIAL_DSP = useDspStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();
const SR = 48000;

/** Hosszú szűrő: csend, egy tüske a közepe előtt (a nagyságmenete minden frekvencián −6 dB). */
function decoded(name = "szoba.wav"): DecodedIr {
  const a = new Float32Array(32768);
  a[12000] = 0.5;
  return { name, sr: SR, channels: [a, a], frames: a.length };
}
/** Kitalált előnézet az ablakszámítás próbájához: csend, a tüske a 900. pontnál, utána rövid lecsengés. */
function preview(n = 2048, peak = 900): number[] {
  const p = new Array<number>(n).fill(0);
  p[peak] = 1;
  for (let i = 1; i < 40; i++) p[peak + i] = 0.5 * Math.exp(-i / 8);
  return p;
}
const meta = (i: DecodedIr, extra: Record<string, unknown> = {}) =>
  ({ name: i.name, sr: i.sr, channels: i.channels.length, frames: i.frames, ...extra }) as never;

function roomResult(): MeasurementResultMessage {
  const freqs = makeLogGrid(20, 20000, 12);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -8,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 38,
    point_count: 1,
    points: [],
    freqs,
    measured_dbs: freqs.map((f) => 75 + (f < 100 ? 6 : 0)),
    target_dbs: freqs.map(() => 0),
    bands: [],
  };
}

let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const click = (el: HTMLElement | null) => {
  expect(el).not.toBeNull();
  act(() => {
    el!.dispatchEvent(new MouseEvent("click", { bubbles: true }));
  });
};
const modules = (eq: boolean, convolver: boolean) =>
  act(() => useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq, convolver } }));
const compares = () => sent.filter((m) => m.type === "set_conv_compare" || m.type === "set_eq_compare");

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  (window as unknown as { AQ_I18N: unknown }).AQ_I18N = sandbox.window.AQ_I18N;
  class RO {
    observe() {}
    disconnect() {}
    unobserve() {}
  }
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = RO;
});

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  act(() => useTargetOverlayStore.getState().resetForTests());
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "sound" });
  useDspStore.setState({ hasEngineState: true });
  holdIrForProfile(null);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  holdIrForProfile(null);
});

describe("P10: a „Hallod” váltó egyszer látszik", () => {
  it("a szabály: a színpad fölötti váltó akkor fedi a modul sajátját, ha a kettő közül csak az a modul szól", () => {
    expect(listenSwitchCoversOnly("conv", false, true)).toBe(true);
    expect(listenSwitchCoversOnly("conv", true, true)).toBe(false);
    expect(listenSwitchCoversOnly("conv", false, false)).toBe(false);
    expect(listenSwitchCoversOnly("eq", true, false)).toBe(true);
    expect(listenSwitchCoversOnly("eq", true, true)).toBe(false);
  });

  it("Convolver be, Equalizer ki (a tulajdonos képe): a panelen nincs második váltó; a fenti a szűrőre hat", () => {
    modules(false, true);
    act(() =>
      root.render(
        <>
          <ListenSwitch place="toolbar" />
          <ConvolverPanel />
        </>
      )
    );
    expect(q("listen-switch")).not.toBeNull();
    expect(q("conv-ab-original")).toBeNull();
    expect(q("conv-ab-processed")).toBeNull();
    // a „Hallod:” felirat egyszer szerepel
    expect(container.textContent!.split("Hallod:").length - 1).toBe(1);

    click(q("btn-eq-ab-original"));
    expect(compares()).toEqual([{ type: "set_conv_compare", compare: 1 }]);
    expect(useDspStore.getState().ab.conv).toBe(true);
  });

  it("ha az Equalizer is szól, a fenti váltó mindkettőre hat: a panel csak a szűrőre ható váltója megmarad", () => {
    modules(true, true);
    act(() =>
      root.render(
        <>
          <ListenSwitch place="toolbar" />
          <ConvolverPanel />
        </>
      )
    );
    expect(q("conv-ab-original")).not.toBeNull();
    click(q("conv-ab-original"));
    expect(compares()).toEqual([{ type: "set_conv_compare", compare: 1 }]);

    sent.length = 0;
    click(q("btn-eq-ab-processed"));
    click(q("btn-eq-ab-original"));
    expect(compares().map((m) => m.type).sort()).toEqual(["set_conv_compare", "set_eq_compare"].sort());
  });

  it("kikapcsolt Convolvernél a panel váltója a régi (letiltott) állapotában megmarad", () => {
    modules(true, false);
    act(() => root.render(<ConvolverPanel />));
    expect(q("conv-ab-original")!.getAttribute("aria-disabled")).toBe("true");
  });
});

describe("P17: „Hallod” váltó a Most szól kinyitott DSP-sávjában", () => {
  const renderCard = async (open: boolean) => {
    const { DspCard } = await import("@/views/nowplaying/DspCard");
    localStorage.setItem("aqulify_np_dsp_open", open ? "1" : "0");
    await act(async () => {
      root.render(<DspCard />);
    });
  };

  it("csukva nincs; nyitva ugyanaz a művelet és állapot, saját azonosítókkal", async () => {
    modules(true, true);
    await renderCard(false);
    expect(q("np-listen-switch")).toBeNull();
    act(() => root.unmount());
    root = createRoot(container);

    await renderCard(true);
    expect(q("np-listen-switch")).not.toBeNull();
    // a Hangzás oldal azonosítói itt nem szerepelnek (a leltárban a két hely külön sor)
    expect(q("listen-switch")).toBeNull();
    expect(q("btn-eq-ab-original")).toBeNull();
    expect(q("np-listen-switch")!.textContent).toContain("Hallod:");
    expect(q("signal-path-ab-original")).toBeNull();

    click(q("btn-np-ab-original"));
    expect(compares()).toEqual([
      { type: "set_eq_compare", compare: 1 },
      { type: "set_conv_compare", compare: 1 },
    ]);
    expect(useDspStore.getState().ab).toMatchObject({ eq: true, conv: true });
    expect(q("btn-np-ab-original")!.getAttribute("aria-pressed") ?? q("btn-np-ab-original")!.getAttribute("aria-checked")).toBe("true");
    // a jelút „DSP” doboza kimondja, hogy most a feldolgozás nélküli hang szól
    expect(q("signal-path-ab-original")!.textContent).toBe("Eredeti szól: Equalizer és Convolver nélkül");

    sent.length = 0;
    click(q("btn-np-ab-processed"));
    expect(compares().map((m) => (m as { compare: number }).compare)).toEqual([0, 0]);
    expect(q("signal-path-ab-original")).toBeNull();
  });

  it("ha sem az Equalizer, sem a Convolver nem szól, a váltó le van tiltva, a meglévő magyarázattal", async () => {
    modules(false, false);
    await renderCard(true);
    expect(q("btn-np-ab-original")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("np-listen-switch")!.getAttribute("title")).toBe("Az összehasonlításhoz kapcsold be az Equalizert vagy a Convolvert");
    expect(q("signal-path-ab-original")).toBeNull();
  });

  it("kapcsolat nélkül is le van tiltva (mint a Hangzás oldalon)", async () => {
    modules(true, false);
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    await renderCard(true);
    expect(q("btn-np-ab-original")!.getAttribute("aria-disabled")).toBe("true");
  });
});

describe("P16: az élő vízesés tengelye mindig 0 Hz – 24 kHz", () => {
  // A tulajdonos döntése: „A vízesés mindig legyen 0-24Khz között, ne a másik nézet beállításaival változzon”.
  it("a Görbe nézet tartományának váltása nem mozdítja a vízesés tengelyét, és a vízesés menüjében nincs tartományválasztó", async () => {
    const { WaterfallCanvas, WF_FREQ_RANGE } = await import("@/views/sound/WaterfallCanvas");
    const { makeFreqAxis, FREQ_RANGE_OPTIONS } = await import("@/dsp/freqAxis");
    expect(WF_FREQ_RANGE).toBe("0-24k");
    const axis = makeFreqAxis(WF_FREQ_RANGE);
    expect(axis.toF(0)).toBeCloseTo(0, 6);
    expect(axis.toF(1)).toBeCloseTo(24000, 3);
    // 44,1 kHz-es forrás: a 22,05 kHz a tengely vége előtt áll, a fölötte lévő rész nem nyúlik szét
    expect(axis.toU(22050)).toBeLessThan(1);
    expect(axis.toU(22050)).toBeGreaterThan(0.95);

    act(() => {
      useDspStore.getState().setEqFreqRange("20-20k");
      useDspStore.setState({ stageMode: "waterfall", wfOn: true } as never);
    });
    await act(async () => {
      root.render(<WaterfallCanvas />);
    });
    for (const id of FREQ_RANGE_OPTIONS) {
      act(() => useDspStore.getState().setEqFreqRange(id));
      expect(useDspStore.getState().eqFreqRange).toBe(id);
      expect(q("waterfall-stage")!.getAttribute("data-freq-min"), id).toBe("0");
      expect(q("waterfall-stage")!.getAttribute("data-freq-max"), id).toBe("24000");
    }
    expect(q("select-wf-freq-range")).toBeNull();
  });

  it("a vízesés forrása sehol nem olvassa a görbe tartományát (tengelyfelirat, kurzor, sávok, EQ-vetület)", () => {
    const src = fs.readFileSync(path.resolve(process.cwd(), "src/views/sound/WaterfallCanvas.tsx"), "utf8");
    const code = src.replace(/\/\*[\s\S]*?\*\/|\/\/[^\n]*/g, "");
    expect(code).not.toContain("eqFreqRange");
    const axes = code.match(/makeFreqAxis\(([^)]*)\)/g) ?? [];
    expect(axes.length).toBeGreaterThan(2);
    for (const m of axes) expect(["makeFreqAxis(WF_FREQ_RANGE)", "makeFreqAxis(range)"]).toContain(m);
    const calls = (code.match(/buildWfRemapTable\(\w+/g) ?? []).filter((m) => m !== "buildWfRemapTable(range");
    expect(calls.length).toBeGreaterThan(0);
    for (const m of calls) expect(m).toBe("buildWfRemapTable(WF_FREQ_RANGE");
  });
});

describe("P12: az állapotsor nem vágódhat le a kártya alján", () => {
  // A tényleges elrendezést a keret-őr méri böngészőben (kigyujto.mjs, „állapotsor” sorok, 1440 és 1920 px); a jsdom
  // nem számol elrendezést, ezért itt a szabály megléte és a buborékszöveg áll.
  const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8");
  const rule = (sel: string) => {
    const i = css.indexOf(`\n${sel} {`);
    expect(i, sel).toBeGreaterThan(-1);
    return css.slice(i, css.indexOf("}", i));
  };

  it("a kártyában az állapotsor nem zsugorodik (a levágó kártya így a grafikonból vesz el, nem a sorból)", () => {
    expect(rule(".aq-sound-stage-card > .aq-sound-status")).toMatch(/flex:\s*none;/);
    expect(rule(".aq-sound-stage-card")).toMatch(/overflow:\s*hidden;/);
    expect(rule(".aq-conv-stage")).toMatch(/min-height:\s*0;/);
  });

  it("a rövidíthető részek teljes szövege a buborékban (title) is olvasható", async () => {
    const { SoundStatusRow } = await import("@/views/sound/SoundStatusRow");
    const mine = decoded("Szobakorrekcio-reszletes-nagyon-hosszu-nevu-szuro.wav");
    act(() =>
      useDspStore.setState({
        modules: { ...useDspStore.getState().modules, eq: false, convolver: true },
        ir: meta(mine),
      })
    );
    act(() => root.render(<SoundStatusRow />));
    const now = q("sound-status-now")!.querySelector(".aq-sound-status-val")!;
    expect(now.getAttribute("title")).toBe(q("sound-status-conv")!.textContent);
    expect(now.getAttribute("title")).toContain("Szobakorrekcio-reszletes-nagyon-hosszu-nevu-szuro.wav");
    expect(q("ab-scope-note")!.getAttribute("title")).toBe(q("ab-scope-note")!.textContent);
  });
});

describe("P11: a Convolver színpada", () => {
  const setFilter = (on = true) => {
    const mine = decoded();
    holdIrForProfile(mine);
    act(() =>
      useDspStore.setState({
        modules: { ...useDspStore.getState().modules, eq: false, convolver: on },
        // az előnézet a motoré lenne: ugyanazzal a kóddal készül a szűrőből, így a felület a sajátjának ismeri fel
        ir: meta(mine, { preview: irPreview(mine, 400) }),
      })
    );
  };
  const withMeasurementAndTarget = () =>
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(roomResult());
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_flat");
    });
  const legend = () => [...q("conv-stage-legend")!.querySelectorAll("li")].map((li) => li.getAttribute("data-series"));

  it("alapból a Görbe látszik, az Equalizer rajzolójával, sávpöttyök és szerkesztés nélkül", () => {
    setFilter();
    act(() =>
      useDspStore.setState({
        bands: [{ ...useDspStore.getState().bands[0]!, type: 1, freq: 1000, gain: 3, q: 1 }],
        selectedBandIndex: 0,
      })
    );
    act(() => root.render(<ConvolverStage />));
    expect(q("convolver-stage")!.getAttribute("data-tab")).toBe("curve");
    expect(q("btn-conv-stage-curve")!.getAttribute("aria-pressed")).toBe("true");
    const canvas = q("conv-curve-canvas")!;
    expect(canvas).not.toBeNull();
    expect(q("eq-spectrum-canvas")).toBeNull();
    expect(q("convolver-ir-canvas")).toBeNull();
    expect(canvas.getAttribute("aria-label")).toBe("A betöltött szűrő frekvenciagörbéje");
    // a célsáv választója ugyanaz a gomb, mint az Equalizernél
    expect(q("btn-eq-target")).not.toBeNull();

    // a görbe nem szerkeszthető: a kijelölt EQ-sávot a Delete itt nem törli
    const before = useDspStore.getState().bands;
    act(() => {
      canvas.dispatchEvent(new KeyboardEvent("keydown", { key: "Delete", bubbles: true }));
    });
    expect(useDspStore.getState().bands).toBe(before);
    expect(sent.filter((m) => m.type === "set_eq_bands")).toEqual([]);
  });

  it("ellenpróba: az Equalizer nézetben ugyanaz a billentyű törli a kijelölt sávot", () => {
    act(() =>
      useDspStore.setState({
        bands: [{ ...useDspStore.getState().bands[0]!, type: 1, freq: 1000, gain: 3, q: 1 }],
        selectedBandIndex: 0,
      })
    );
    act(() => root.render(<EqSpectrumCanvas />));
    const before = useDspStore.getState().bands;
    act(() => {
      q("eq-spectrum-canvas")!.dispatchEvent(new KeyboardEvent("keydown", { key: "Delete", bubbles: true }));
    });
    expect(useDspStore.getState().bands).not.toBe(before);
  });

  it("méréssel és céllal: a jelmagyarázatban szűrő, cél, mért és várható (Számított) áll", () => {
    setFilter();
    withMeasurementAndTarget();
    act(() => root.render(<ConvolverStage />));
    expect(legend()).toEqual(["filter", "target", "measured", "expected"]);
    expect(q("conv-legend-expected")!.textContent).toBe("Várható: mért + szűrő (Számított)");
    expect(q("eq-target-expected-text")!.textContent).toBe("Várható: mért + szűrő (számított, nem visszamért)");
    expect(q("conv-stage-hint")).toBeNull();
    expect(q("conv-curve-dim-badge")).toBeNull();
    expect(q("conv-curve-canvas")!.getAttribute("data-dimmed")).toBe("false");
  });

  it("„Eredeti” állásnál a szűrő és a várható görbe halvány, és a jelzés kimondja, hogy a szűrő most nem hat", () => {
    setFilter();
    withMeasurementAndTarget();
    act(() => root.render(<ConvolverStage />));
    act(() => useDspStore.getState().setModuleCompare("conv", true));
    expect(q("conv-curve-canvas")!.getAttribute("data-dimmed")).toBe("true");
    expect(q("conv-curve-dim-badge")!.textContent).toBe("Eredeti szól: a szűrő most nem hat");
    expect(q("conv-legend-filter")!.getAttribute("data-dim")).toBe("true");
    expect(q("conv-legend-expected")!.getAttribute("data-dim")).toBe("true");
    expect(q("conv-legend-measured")!.getAttribute("data-dim")).toBeNull();

    act(() => useDspStore.getState().setModuleCompare("conv", false));
    expect(q("conv-curve-dim-badge")).toBeNull();
    expect(q("conv-legend-filter")!.getAttribute("data-dim")).toBeNull();
  });

  it("kikapcsolt Convolvernél a betöltött szűrő görbéje halványan megmarad, a várható görbe a szűrő nélküli", () => {
    setFilter(false);
    withMeasurementAndTarget();
    act(() => root.render(<ConvolverStage />));
    expect(q("conv-curve-dim-badge")!.textContent).toBe("Convolver kikapcsolva: a szűrő nem szól");
    expect(legend()).toContain("filter");
    expect(q("conv-legend-expected")!.textContent).toBe("Várható a szűrő nélkül (Számított)");
  });

  it("cél nélkül mondat vezet a „Cél” gombhoz; céllal, de mérés nélkül a Mérés gombja nyílik", () => {
    setFilter();
    act(() => root.render(<ConvolverStage />));
    expect(q("conv-stage-hint")!.getAttribute("data-hint")).toBe("cv.stage.noTarget");
    expect(q("conv-stage-hint")!.textContent).toContain("„Cél” gombbal");
    expect(q("btn-conv-stage-measure")).toBeNull();
    expect(legend()).toEqual(["filter"]);

    act(() => useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_flat"));
    expect(q("conv-stage-hint")!.getAttribute("data-hint")).toBe("cv.stage.noMeasRoom");
    expect(legend()).toEqual(["filter", "target"]);
    click(q("btn-conv-stage-measure"));
    expect(useAppStore.getState().activeView).toBe("tools");
    expect(useAppStore.getState().toolsPage).toBe("measure");
  });

  it("szűrő nélkül a színpad kimondja, hogy nincs betöltött impulzusválasz, és nincs szűrő a jelmagyarázatban", () => {
    act(() => root.render(<ConvolverStage />));
    expect(q("conv-stage-no-ir")!.textContent).toContain("Nincs betöltött impulzusválasz");
    expect(legend()).toEqual([]);
  });

  it("az Impulzus a váltóval érhető el; a kép a tüske környékére nagyítva indul, és teljes hosszra váltható", () => {
    setFilter();
    act(() => root.render(<ConvolverStage />));
    click(q("btn-conv-stage-impulse"));
    expect(q("convolver-stage")!.getAttribute("data-tab")).toBe("impulse");
    expect(q("convolver-ir-canvas")).not.toBeNull();
    expect(q("conv-curve-canvas")).toBeNull();
    expect(q("btn-conv-impulse-peak")!.getAttribute("aria-pressed")).toBe("true");
    const zoomed = q("conv-impulse-range")!.textContent;
    click(q("btn-conv-impulse-full"));
    expect(q("btn-conv-impulse-full")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("conv-impulse-range")!.textContent).not.toBe(zoomed);
    expect(q("conv-impulse-range")!.textContent!.startsWith("0.0–")).toBe(true);

    click(q("btn-conv-stage-curve"));
    expect(q("conv-curve-canvas")).not.toBeNull();
  });

  it("a nagyított szakasz a tüskét tartalmazza: előtte rövid, utána hosszabb rész; a teljes nézet az egész", () => {
    const p = preview(2048, 900);
    const w = irPreviewWindow(p, false);
    expect(w.from).toBeLessThan(900);
    expect(w.to).toBeGreaterThan(900);
    expect(w.to - w.from).toBe(123);
    expect(900 - w.from).toBeLessThan(w.to - 900);
    expect(irPreviewWindow(p, true)).toEqual({ from: 0, to: 2047 });
    // a szélen lévő tüske és a rövid előnézet sem lép ki a tartományból
    expect(irPreviewWindow(preview(2048, 0), false)).toEqual({ from: 0, to: 123 });
    const short = irPreviewWindow([0, 1, 0, 0], false);
    expect(short).toEqual({ from: 0, to: 3 });
    expect(irPreviewWindow(null, false)).toEqual({ from: 0, to: 0 });
  });
});
