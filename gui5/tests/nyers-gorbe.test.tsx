/**
 * Nyers mérés a célgörbéhez képest (a tulajdonos kérése, 2026-12-31): Eltérés (vonal vagy sáv), Simított kapcsoló,
 * leolvasó, és OPRA-beállításhoz az azonos nevű fejhallgató AutoEq-mérése. A valódi tár, grafikon és ablakok futnak;
 * csak a hálózat és a motor felé menő üzenet kitalált.
 */
import fs from "node:fs";
import path from "node:path";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { OpraBrowser } from "@/components/dialogs/OpraBrowser";
import { findSameNameMeasurement } from "@/dsp/autoEqCurves";
import { computeEqTargetOverlay, computeOverlayExtent, type ComputeEqTargetOverlayInput } from "@/dsp/eqTargetOverlay";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import { setOpraMemory, type OpraDb } from "@/dsp/opraDb";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { shownEqRange, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { EQ_TARGETS_STORAGE_KEY, useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { CurveSwitches } from "@/views/sound/CurveSwitches";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import { TargetDownloadNotice } from "@/views/sound/TargetDownloadNotice";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const OVER = { name: "Minta Egy", path: "oratory1990/over-ear/Minta%20Egy", source: "oratory1990" };
const OTHER = { name: "Minta Kettő", path: "oratory1990/over-ear/Minta%20Ketto", source: "oratory1990" };
const HARMAN_OE = "autoeq:Harman over-ear 2018";

const PEQ = "Preamp: -6.2 dB\nFilter 1: ON PK Fc 200 Hz Gain -4.0 dB Q 1.00\n";
const grid = makeLogGrid(20, 20000, 24);
const HARMAN = (f: number) => 6 * Math.exp(-((Math.log2(f / 3000) / 1.2) ** 2));
const RAW = (f: number) => HARMAN(f) + 4 * Math.exp(-((Math.log2(f / 200) / 0.8) ** 2));
const csv = (raw: (f: number) => number, target?: (f: number) => number) =>
  [`frequency,raw${target ? ",target" : ""}`, ...grid.map((f) => `${f},${raw(f)}${target ? `,${target(f)}` : ""}`)].join("\n");

const OPRA: OpraDb = {
  vendors: [{ id: "v", name: "MINTA" }],
  products: [
    { id: "a", vendorId: "v", name: "E-gy", subtype: "" },
    { id: "b", vendorId: "v", name: "Egy Pro", subtype: "" },
  ],
  eqs: ["a", "b"].map((id) => ({
    id: `eq-${id}`,
    productId: id,
    author: "AutoEQ",
    details: "Measured by oratory1990",
    link: "",
    gainDb: -3,
    bands: [{ type: "peak_dip", frequency: 1000, gainDb: 3, q: 1 }],
  })),
  badLines: 0,
  orphans: 0,
};

/** A cím egy részlete és a hozzá tartozó válasz; ami nincs benne, 404. */
let net: Array<[string, string]> = [];
let host: HTMLDivElement;
let root: Root;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (el: Element | null) => act(() => (el as HTMLElement).click());
const render = (n: ReactNode) => act(() => root.render(n));
const dsp = () => useDspStore.getState();
const ov = () => useTargetOverlayStore.getState();
const active = () => dsp().presetsDoc.presets[dsp().presetsDoc.active!]!;
const curves = () => q("eq-spectrum-canvas")!.getAttribute("data-curves");
const settle = async (ok: () => boolean) => {
  for (let i = 0; i < 200 && !ok(); i++) {
    await act(async () => {
      await new Promise((r) => setTimeout(r, 5));
    });
  }
  expect(ok()).toBe(true);
};
const choose = (id: string, value: string) =>
  act(() => {
    const sel = q<HTMLSelectElement>(id)!;
    Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(sel, value);
    sel.dispatchEvent(new Event("change", { bubbles: true }));
  });

const Stage = () => (
  <>
    <CurveSwitches />
    <EqSpectrumCanvas notesBelow />
    <TargetDownloadNotice />
  </>
);

async function loadFromList(item: typeof OVER) {
  render(
    <>
      <ImportAutoEqDialog />
      <Stage />
    </>
  );
  act(() => useSystemStore.setState({ activeModal: "importAutoEq" }));
  await settle(() => document.querySelectorAll('[data-testid="autoeq-row"]').length === 2);
  const row = [...document.querySelectorAll('[data-testid="autoeq-row"]')].find((r) => r.textContent!.includes(item.name))!;
  await act(async () => row.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-load"]')!.click());
  await settle(() => dsp().presetsDoc.active === `${item.name} (${item.source})`);
  await settle(() => {
    const s = q("autoeq-curves-status")?.textContent ?? "";
    return s !== "" && !s.endsWith("…");
  });
}

/** Egy OPRA-termék beállításának betöltése a valódi böngészőből. */
async function loadFromOpra(product: string, result: string) {
  const Opra = () => <OpraBrowser key={product} lang="hu" t={(k, v) => translate("hu", k, v)} />;
  render(
    <>
      <Opra />
      <Stage />
    </>
  );
  click(q("opra-vendor-row"));
  const row = [...document.querySelectorAll('[data-testid="opra-product-row"]')].find(
    (r) => r.querySelector(":scope > div > div")!.textContent === product
  )!;
  click(row);
  await act(async () => q("btn-opra-load")!.click());
  await settle(() => q("opra-measurement")?.textContent === result);
}

beforeAll(() => {
  loadI18nAndRo();
  const parser = fs.readFileSync(path.resolve(process.cwd(), "../import_parser.js"), "utf8");
  new Function("window", parser)(window);
  (window as unknown as { AUTOEQ_GLOBAL_INDEX: unknown }).AUTOEQ_GLOBAL_INDEX = [OVER, OTHER];
});

beforeEach(() => {
  localStorage.clear();
  localStorage.setItem("aqulify_profile_target_v1", "1");
  net = [
    ["ParametricEQ.txt", PEQ],
    ["Minta%20Egy.csv", csv(RAW, HARMAN)],
    ["Harman%20over-ear%202018.csv", csv(HARMAN)],
  ];
  vi.stubGlobal("fetch", async (url: string) => {
    const hit = net.find(([part]) => url.includes(part));
    return hit
      ? { ok: true, status: 200, text: async () => hit[1] }
      : { ok: false, status: 404, text: async () => "" };
  });
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  setOpraMemory(OPRA, "2026-12-31T00:00:00Z", true);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  useTargetLibrary.setState({ loaded: true, items: [] });
  act(() => ov().resetForTests());
  act(() => {
    useToolsStore.setState({ room: { ...useToolsStore.getState().room, result: null } });
    useDspStore.setState({
      hasEngineState: true,
      editZone: 0,
      showEqCurve: true,
      eqFreqRange: "1-24k",
      eqFreqRangePicked: false,
      eqHeldAxis: null,
      eqZoomX: 1,
      modules: { ...dsp().modules, eq: true, convolver: false },
      presetsDoc: { version: 1, active: "Kézi", presets: { Kézi: { kind: "manual", bands: [], preamp: 0 } } },
    });
  });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  act(() => useSystemStore.getState().closeModal());
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

describe("mentett beállítás", () => {
  it("a régi mentés hibátlanul olvasódik: Eltérés ki, vonal, simított", () => {
    localStorage.setItem(
      EQ_TARGETS_STORAGE_KEY,
      JSON.stringify({ v: 1, slots: [HARMAN_OE, null, null], visibility: { measured: false, target: true, expected: true } })
    );
    act(() => ov().hydrateFromStorage());
    expect(ov().visibility).toEqual({ measured: false, target: true, expected: true, diff: false });
    expect([ov().diffStyle, ov().smoothed, ov().slots[0]]).toEqual(["line", true, HARMAN_OE]);
  });

  it("a Sáv és a Simított állása megmarad", () => {
    act(() => {
      ov().setDiffStyle("band");
      ov().setSmoothed(false);
      ov().setVisibility({ diff: true });
    });
    act(() => ov().hydrateFromStorage());
    expect([ov().diffStyle, ov().smoothed, ov().visibility.diff]).toEqual(["band", false, true]);
  });
});

describe("Eltérés számítása", () => {
  const BUMP = (f: number) => (f > 5000 && f < 5200 ? 8 : 0);
  const input: ComputeEqTargetOverlayInput = {
    slots: ["lib:x", null, null],
    activeSlot: 0,
    tolerance: "normal",
    norm: "1k",
    tiltDbPerOct: 0,
    libraryItems: [],
    remoteCurves: { "Harman over-ear 2018": { freq: grid, db: grid.map(HARMAN) } },
    room: null,
    ownHpCurve: { freq: makeLogGrid(20, 20000, 96), db: makeLogGrid(20, 20000, 96).map((f) => HARMAN(f) + BUMP(f) + 70) },
    activeEqBands: [],
    eqSplit: false,
    eqActiveChannel: "L",
    eqEnabled: true,
    sampleRate: 48000,
    soloMeasurement: true,
  };
  const peak = (o: ReturnType<typeof computeEqTargetOverlay>) => Math.max(...o.expected!.diffDb!);

  it("mért mínusz cél, a szinteltolás nélkül; részletesen a keskeny csúcs megmarad, simítva ellapul", () => {
    const slots = [HARMAN_OE, null, null];
    const raw = computeEqTargetOverlay({ ...input, slots, smoothed: false });
    const smooth = computeEqTargetOverlay({ ...input, slots });
    raw.expected!.diffDb!.forEach((d, i) => expect(d).toBeCloseTo(raw.expected!.measuredNormDb[i]! - raw.activeBand!.center[i]!, 9));
    expect(peak(raw)).toBeGreaterThan(7);
    expect(peak(smooth)).toBeLessThan(peak(raw) - 2);
    expect(Math.abs(raw.expected!.diffDb![0]!)).toBeLessThan(0.1);
  });

  it("cél nélkül nincs eltérés", () => {
    expect(computeEqTargetOverlay({ ...input, slots: [null, null, null] }).expected!.diffDb).toBeNull();
  });
});

describe("a grafikon tengelye és skálája", () => {
  const axis = () => shownEqRange(dsp());

  it("mérés mellett 20 Hz-től; 20 Hz alatti sáv, saját választás vagy mérés nélkül a mai tengely", async () => {
    render(<Stage />);
    expect(axis()).toBe("1-24k");
    await loadFromList(OVER);
    expect(axis()).toBe("20-20k");
    act(() => dsp().addEqBand(12, 1));
    expect(axis()).toBe("1-24k");
    act(() => dsp().deleteSelectedBand());
    expect(axis()).toBe("20-20k");
    act(() => dsp().setEqFreqRange("1-24k"));
    expect(axis()).toBe("1-24k");
  });

  it("a nagyítás és a pöttyhúzás alatt a tengely nem vált", async () => {
    await loadFromList(OVER);
    act(() => dsp().setEqGraphOption({ eqZoomX: 2, eqAutoFit: false }));
    act(() => dsp().addEqBand(12, 1));
    expect(axis()).toBe("20-20k");
    act(() => dsp().setEqGraphOption({ eqZoomX: 1 }));
    expect(axis()).toBe("1-24k");
    act(() => dsp().setEqDraggingBand(true));
    act(() => dsp().deleteSelectedBand());
    expect(axis()).toBe("1-24k");
    act(() => dsp().setEqDraggingBand(false));
    expect(axis()).toBe("20-20k");
  });

  it("a sávpötty a 20 Hz-es tengelyen húzható, a kurzor alá kerül", async () => {
    await loadFromList(OVER);
    act(() => ov().setShowEqWithMeasurement(true));
    act(() => dsp().updateActiveBands((b) => b.map((x) => ({ ...x, freq: 200, gain: 0 }))));
    const canvas = q("eq-spectrum-canvas")!;
    vi.spyOn(canvas, "getBoundingClientRect").mockReturnValue({ left: 0, top: 0, width: 690, height: 336 } as DOMRect);
    const { eqDbRange, eqDbCenter } = dsp();
    const x = (f: number) => 44 + (600 * Math.log10(f / 20)) / 3;
    const y = 14 + 150 + (eqDbCenter / eqDbRange) * 135;
    const fire = (type: string, clientX: number) =>
      act(() => {
        canvas.dispatchEvent(new MouseEvent(type, { bubbles: true, clientX, clientY: y }));
      });
    fire("pointerdown", x(200));
    fire("pointermove", x(2000));
    fire("pointerup", x(2000));
    expect(dsp().bands[0]!.freq).toBeGreaterThan(1950);
    expect(dsp().bands[0]!.freq).toBeLessThan(2050);
  });

  it("a 15 kHz fölötti zuhanás nem számít a skálába", () => {
    const freq = makeLogGrid(20, 20000, 24);
    const o = {
      mode: "expected",
      measurementSource: "headphone",
      bands: [],
      activeBand: null,
      expected: { freq, measuredNormDb: freq.map((f) => (f > 15000 ? -40 : 3)), expectedDb: freq.map(() => 0), diffDb: null },
    } as unknown as ReturnType<typeof computeEqTargetOverlay>;
    expect(computeOverlayExtent(o, 1, 24000, 24000, { measured: true, target: true, expected: true })).toEqual({ lo: 0, hi: 3 });
  });
});

describe("a grafikon", () => {
  it("betöltés után mért és cél; az Eltérés alapból ki, vonalként vagy sávként kapcsolható; a leolvasó mutatja", async () => {
    await loadFromList(OVER);
    expect(curves()).toBe("measured target expected");
    expect(q("switch-curve-measured")!.textContent).toBe("Mért (nyers)");
    expect(q("switch-curve-expected")!.textContent).toBe("EQ után");
    expect(q("switch-curve-eq")!.textContent).toBe("EQ görbe");
    expect(q("switch-curve-smoothed")!.getAttribute("aria-pressed")).toBe("true");
    click(q("switch-curve-diff"));
    expect(curves()).toBe("measured target diff-line expected");
    choose("select-curve-diff", "band");
    expect(curves()).toBe("measured target diff-band expected");
    click(q("switch-curve-smoothed"));
    expect(ov().smoothed).toBe(false);

    act(() => {
      q("eq-spectrum-canvas")!.dispatchEvent(new MouseEvent("pointermove", { bubbles: true, clientX: 49, clientY: 20 }));
    });
    const box = q("eq-hp-readout")!;
    expect(box.querySelector("b")!.textContent).toMatch(/Hz$/);
    for (const id of ["measured", "target", "diff", "after"]) {
      expect(q(`eq-hp-readout-${id}`)!.textContent, id).toMatch(/(^|[^.])\d,\d dB$/);
    }
  });

  it("ha az új fejhallgató mérése nem jön meg, az EQ betöltődik, a régi mérés nem marad ott", async () => {
    await loadFromList(OVER);
    expect(ov().ownHpCurve).not.toBeNull();
    await loadFromList(OTHER);
    expect(active().bands).toHaveLength(1);
    expect(q("autoeq-curves-status")!.textContent).toContain("Az EQ betöltődött, de");
    expect(ov().ownHpCurve).toBeNull();
    expect(curves()).not.toContain("measured");
  });
});

describe("OPRA-beállítás", () => {
  it("csak pontos gyártó és név számít; nyers mérés nélküli sor nem", () => {
    const idx = [{ name: "Minta DT-770 Pro", path: "a/over-ear/x", source: "a" }];
    expect(findSameNameMeasurement(idx, "MINTA", "dt770pro")).toBe(idx[0]);
    expect(findSameNameMeasurement(idx, "Minta", "DT 770")).toBeNull();
    expect(findSameNameMeasurement(idx, "Másik", "DT 770 Pro")).toBeNull();
    expect(findSameNameMeasurement([{ ...idx[0]!, path: "crinacle/711%20in-ear/x" }], "Minta", "DT 770 Pro")).toBeNull();
  });

  it("több azonos nevű sorból az OPRA-ban megnevezett mérőé; ismeretlen mérőnél az első", () => {
    const row = (owner: string) => ({ name: "Minta Egy", path: `${owner}/over-ear/x`, source: owner });
    const idx = [row("oratory1990"), row("Super%20Review"), row("Rtings")];
    const pick = (d: string) => findSameNameMeasurement(idx, "Minta", "Egy", d);
    expect(pick("Measured by Super Review • Harman target")).toBe(idx[1]);
    expect(pick("Measured by Rtings")).toBe(idx[2]);
    expect(pick("Measured by Valaki Más")).toBe(idx[0]);
    expect(pick("")).toBe(idx[0]);
  });

  it("azonos nevű: az AutoEq mérése jön, a forrás kiírva; pár nélkül a régi mérés eltűnik", async () => {
    await loadFromOpra("E-gy", "Mérés: oratory1990 · AutoEq, azonos nevű fejhallgató");
    expect(readProfileMeasurement(active())).toMatchObject({ path: OVER.path, byName: true });
    expect(q("curve-source")!.textContent).toBe("Mérés: oratory1990 · AutoEq, azonos nevű fejhallgató");
    expect(curves()).toBe("measured target expected");

    await loadFromOpra("Egy Pro", "Ehhez a beállításhoz nincs mért görbe.");
    expect(readProfileMeasurement(active())).toBeNull();
    expect(ov().ownHpCurve).toBeNull();
    expect(q("switch-curve-measured")).toBeNull();
    expect(q("curve-note")!.textContent).toContain("Ehhez a beállításhoz nincs mért görbe.");
  });

  it("ha a mérés letöltése nem sikerül, az EQ akkor is betöltődik, és a felület megmondja", async () => {
    net = [];
    await loadFromOpra("E-gy", "Az EQ betöltődött, de a mérés most nem jött meg.");
    expect(active().bands).toHaveLength(1);
    expect(ov().ownHpCurve).toBeNull();
  });
});
