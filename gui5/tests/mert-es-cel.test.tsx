/**
 * Mért és célgörbe betöltéskor (a tulajdonos kérése, 2026-12-28): az AutoEq-listából egy kattintásra az EQ, a nyers mérés
 * és a célgörbe is megjön. A valódi importablak, tár és grafikon fut; csak a hálózat és a motor felé menő üzenet kitalált.
 */
import fs from "node:fs";
import path from "node:path";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { sameTargetShape } from "@/dsp/autoEqCurves";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import type { PresetEntry } from "@/dsp/presets";
import { readProfileMeasurement, readProfileTarget } from "@/dsp/profileTarget";
import { useAppStore } from "@/store/appStore";
import { flushPendingPresetEdits, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { CurveSwitches } from "@/views/sound/CurveSwitches";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import { EqTargetPopover } from "@/views/sound/EqTargetPopover";
import { TargetDownloadNotice } from "@/views/sound/TargetDownloadNotice";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const OVER = { name: "Minta Egy", path: "oratory1990/over-ear/Minta%20Egy", source: "oratory1990" };
const IEM = { name: "Minta Bud", path: "oratory1990/in-ear/Minta%20Bud", source: "oratory1990" };
const CRIN = { name: "Minta Nyers", path: "crinacle/711%20in-ear/Minta%20Nyers", source: "crinacle on 711" };
const ODD = { name: "Minta Furcsa", path: "Filk/over-ear/Minta%20Furcsa", source: "Filk" };
const HARMAN_OE = "autoeq:Harman over-ear 2018";

const PEQ = "Preamp: -6.2 dB\nFilter 1: ON PK Fc 200 Hz Gain -4.0 dB Q 1.00\nFilter 2: ON PK Fc 3000 Hz Gain 5.0 dB Q 1.40\n";
const grid = makeLogGrid(20, 20000, 24);
const HARMAN = (f: number) => 6 * Math.exp(-((Math.log2(f / 3000) / 1.2) ** 2));
const FILE_TARGET = (f: number) => HARMAN(f) + (f < 105 ? 6 : 0);
const RAW = (f: number) => HARMAN(f) + 4 * Math.exp(-((Math.log2(f / 200) / 0.8) ** 2));
const csv = (raw: (f: number) => number, target?: (f: number) => number) =>
  [`frequency,raw${target ? ",target" : ""}`, ...grid.map((f) => `${f},${raw(f)}${target ? `,${target(f)}` : ""}`)].join("\n");

/** A cím egy részlete és a hozzá tartozó válasz; ami nincs benne, 404. */
let net: Array<[string, string | Error | Promise<string>]> = [];
let fetched: string[] = [];
let host: HTMLDivElement;
let root: Root;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (el: Element | null) => act(() => (el as HTMLElement).click());
const render = (n: ReactNode) => act(() => root.render(n));
const dsp = () => useDspStore.getState();
const ov = () => useTargetOverlayStore.getState();
const active = () => dsp().presetsDoc.presets[dsp().presetsDoc.active!]!;
/** Mit rajzol ki a vászon. */
const curves = () => q("eq-spectrum-canvas")!.getAttribute("data-curves");
const settle = async (ok: () => boolean) => {
  for (let i = 0; i < 200 && !ok(); i++) {
    await act(async () => {
      await new Promise((r) => setTimeout(r, 5));
    });
  }
  expect(ok()).toBe(true);
};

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
  await settle(() => document.querySelectorAll('[data-testid="autoeq-row"]').length === 4);
  const row = [...document.querySelectorAll('[data-testid="autoeq-row"]')].find((r) => r.textContent!.includes(item.name))!;
  await act(async () => row.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-load"]')!.click());
  await settle(() => dsp().presetsDoc.active === `${item.name} (${item.source})`);
}
const status = () => q("autoeq-curves-status")?.textContent ?? "";
const curvesDone = () => settle(() => status() !== "" && !status().endsWith("…"));

beforeAll(() => {
  loadI18nAndRo();
  const parser = fs.readFileSync(path.resolve(process.cwd(), "../import_parser.js"), "utf8");
  new Function("window", parser)(window);
  (window as unknown as { AUTOEQ_GLOBAL_INDEX: unknown }).AUTOEQ_GLOBAL_INDEX = [OVER, IEM, CRIN, ODD];
});

beforeEach(() => {
  localStorage.clear();
  localStorage.setItem("aqulify_profile_target_v1", "1");
  net = [["ParametricEQ.txt", PEQ]];
  fetched = [];
  vi.stubGlobal("fetch", async (url: string) => {
    fetched.push(url);
    const hit = net.find(([part]) => url.includes(part));
    if (hit?.[1] instanceof Error) throw hit[1];
    return hit
      ? { ok: true, status: 200, text: async () => await hit[1] }
      : { ok: false, status: 404, text: async () => "" };
  });
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  useTargetLibrary.setState({ loaded: true, items: [] });
  act(() => ov().resetForTests());
  act(() => {
    useToolsStore.setState({ room: { ...useToolsStore.getState().room, result: null } });
    useDspStore.setState({
      hasEngineState: true,
      editZone: 0,
      showEqCurve: true,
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

describe("betöltés az AutoEq-listából", () => {
  it("minden megjön: a mért, a cél és a várható látszik, a cél a mérésfájlból azonosított; a kapcsolók hatnak", async () => {
    net.push(["Minta%20Egy.csv", csv(RAW, HARMAN)], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    await loadFromList(OVER);
    await curvesDone();
    expect(status()).toBe("A mért és a célgörbe a(z) Hangzás lap grafikonján látszik.");
    expect(readProfileTarget(active())).toEqual({ id: HARMAN_OE, kind: "headphone" });
    expect(readProfileMeasurement(active())).toEqual({ ...OVER, target: HARMAN_OE });
    expect(curves()).toBe("measured target expected");
    expect(q("curve-source")!.textContent).toBe("Mérés: oratory1990 · AutoEq");
    expect(q("curve-note")!.textContent).toContain("nem visszamért");
    expect(q("curve-note")!.textContent).not.toContain("ajánlott");
    // A vásznon nem ismétlődik a felirat
    expect(q("eq-target-expected-badge")).toBeNull();

    click(q("switch-curve-measured"));
    expect(curves()).toBe("target expected");
    click(q("switch-curve-eq"));
    click(q("switch-curve-target"));
    expect(curves()).toBe("expected eq");
  });

  it("ha a mérésfájl célja egyik célfájllal sem egyezik, az látszik, nem a mérőfejhez ajánlott", async () => {
    net.push(["Minta%20Bud.csv", csv(RAW, FILE_TARGET)], ["Harman%20in-ear%202019.csv", csv(HARMAN)]);
    await loadFromList(IEM);
    await curvesDone();
    expect(readProfileTarget(active())).toEqual({ id: `autoeq:file/${IEM.path}`, kind: "iem" });
    expect(document.querySelector(".aq-curve-pick b")!.textContent).toBe("AutoEq · ehhez készült az EQ");
    expect(curves()).toBe("measured target expected");
  });

  it("nincs nyers mérés: csak a cél látszik, az okkal, és kimondja, hogy ajánlott", async () => {
    net.push(["Harman%20in-ear%202019.csv", csv(HARMAN)]);
    await loadFromList(CRIN);
    await curvesDone();
    expect(fetched.some((u) => u.endsWith("Minta%20Nyers.csv"))).toBe(false);
    expect(curves()).toBe("target eq");
    expect(q("switch-curve-measured")).toBeNull();
    expect(q("curve-note")!.textContent).toContain("(crinacle on 711) az AutoEq adatbázisában nincs nyers adat");
    expect(q("curve-note")!.textContent).toContain("a mérőfejhez ajánlott célgörbe");
  });

  it("hiba: az EQ betöltődik és marad, a sor újrapróbálást kínál, és az pótolja a görbéket", async () => {
    net.push([".csv", new Error("nincs hálózat")]);
    await loadFromList(OVER);
    await curvesDone();
    expect(active().bands).toHaveLength(2);
    expect(status()).toContain("Az EQ betöltődött, de");
    expect(q("target-download-notice")!.textContent).toContain("A mérés (Minta Egy) letöltése nem sikerült");

    net = [["Minta%20Egy.csv", csv(RAW, FILE_TARGET)], ["Harman%20over-ear%202018.csv", csv(HARMAN)]];
    click(q("btn-target-download"));
    await settle(() => curves() === "measured target expected");
    // A pontos cél leváltja a hiba idején beállított ajánlottat
    await settle(() => readProfileTarget(active())!.id === `autoeq:file/${OVER.path}`);
    expect(q("target-download-notice")).toBeNull();
  });

  it("ismeretlen mérőfej, azonosíthatatlan cél: nem választ magától, a Cél választó kiemelve áll elöl", async () => {
    net.push(["Minta%20Furcsa.csv", csv(RAW)], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    await loadFromList(ODD);
    await curvesDone();
    expect(readProfileTarget(active())).toBeNull();
    const sel = q<HTMLSelectElement>("select-curve-target")!;
    expect(sel.closest("[data-attn]")).not.toBeNull();
    expect(q("curve-note")!.textContent).toContain("te választod a célgörbét");
    expect(curves()).toBe("measured expected");
    await act(async () => {
      Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(sel, HARMAN_OE);
      sel.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(readProfileTarget(active())!.id).toBe(HARMAN_OE);
    expect(curves()).toBe("measured target expected");
  });

  it("az EQ nem vár a görbékre; a közben átváltott profil képe nem változik", async () => {
    let release: (v: string) => void = () => {};
    net.push(["Minta%20Egy.csv", new Promise<string>((r) => (release = r))], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    await loadFromList(OVER);
    expect(status()).toContain("letöltése…");
    act(() => dsp().selectPreset("Kézi"));
    release(csv(RAW, HARMAN));
    await curvesDone();
    expect(curves()).toBe("eq");
    expect(dsp().presetsDoc.active).toBe("Kézi");
    expect(active().measurement).toBeUndefined();
    act(() => dsp().selectPreset("Minta Egy (oratory1990)"));
    expect(curves()).toBe("measured target expected");
  });
});

describe("profilváltás", () => {
  it("a mért és a célgörbe a profillal vált, letöltés nélkül; a módosított másolat is viszi", async () => {
    net.push(["Minta%20Egy.csv", csv(RAW, HARMAN)], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    net.push(["Minta%20Bud.csv", csv(HARMAN, FILE_TARGET)], ["Harman%20in-ear%202019.csv", csv(HARMAN)]);
    await loadFromList(OVER);
    await curvesDone();
    await loadFromList(IEM);
    await curvesDone();
    const n = fetched.length;
    const iemCurve = ov().ownHpCurve;
    act(() => dsp().selectPreset("Minta Egy (oratory1990)"));
    expect(ov().ownHeadphone!.path).toBe(OVER.path);
    expect(ov().ownHpCurve).not.toEqual(iemCurve);
    expect(ov().slots[0]).toBe(HARMAN_OE);
    act(() => dsp().selectPreset("Kézi"));
    expect(curves()).toBe("eq");
    expect(fetched).toHaveLength(n);

    act(() => dsp().selectPreset("Minta Egy (oratory1990)"));
    act(() => dsp().addEqBand(1000, 2));
    act(() => flushPendingPresetEdits());
    expect(dsp().presetsDoc.active).not.toBe("Minta Egy (oratory1990)");
    expect(readProfileMeasurement(active())!.path).toBe(OVER.path);
    expect(curves()).toBe("measured target expected");
  });

  it("a hanglánc és a mérés megfér egy profilban: egyik mentése sem viszi el a másikat", async () => {
    let release: (v: string) => void = () => {};
    net.push(["Minta%20Egy.csv", new Promise<string>((r) => (release = r))], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    await loadFromList(OVER);
    const chain = { v: 1, modules: { harmonics: 1, compressor: 1, mono: 1 }, monoBass: { subsonicHz: 25 }, jovo: 1 };
    const name = dsp().presetsDoc.active!;
    act(() => {
      const doc = dsp().presetsDoc;
      const presets = { ...doc.presets, [name]: { ...doc.presets[name]!, chain } };
      useDspStore.setState({ caps: ["profile_chain"], presetsDoc: { ...doc, presets } });
    });
    release(csv(RAW, HARMAN));
    await curvesDone();
    expect(active().chain).toEqual(chain);
    expect(readProfileMeasurement(active())!.target).toBe(HARMAN_OE);

    act(() => dsp().setHarmonics({ amount: 60 }));
    act(() => dsp().setCompressor({ amount: 40 }));
    act(() => flushPendingPresetEdits());
    expect(active().chain).toMatchObject({ ...chain, harmonics: { amount: 60 }, compressor: { amount: 40 } });
    expect(readProfileMeasurement(active())!.target).toBe(HARMAN_OE);
    expect(curves()).toBe("measured target expected");
    act(() => useDspStore.setState({ caps: [] }));
  });

  it("mérés nélküli profil: az ok kiírva; a „Cél” menüből a legutóbbi fejhallgató mérése felvehető", async () => {
    net.push(["Minta%20Egy.csv", csv(RAW, HARMAN)], ["Harman%20over-ear%202018.csv", csv(HARMAN)]);
    await loadFromList(OVER);
    await curvesDone();
    act(() => dsp().selectPreset("Kézi"));
    act(() => ov().setSlotTarget(0, "builtin:hp_neutral"));
    expect(q("curve-note")!.textContent).toContain("ehhez a profilhoz nem tartozik nyers mérés");
    render(
      <>
        <EqTargetPopover />
        <Stage />
      </>
    );
    click(q("btn-eq-target"));
    await act(async () => q("btn-eq-target-load-hp")!.click());
    expect(readProfileMeasurement(active())!.path).toBe(OVER.path);
    expect(curves()).toBe("measured target expected");
  });

  it("a gépről hiányzó mérést nem tölti le magától, a gomb kínálja", () => {
    const entry: PresetEntry = {
      kind: "autoeq",
      bands: [],
      measurement: OVER,
      target: { id: "builtin:hp_neutral", kind: "headphone" },
    };
    act(() => useDspStore.setState({ presetsDoc: { version: 1, active: "M", presets: { M: entry } } }));
    render(<Stage />);
    expect(fetched).toEqual([]);
    expect(q("target-download-notice")!.textContent).toContain("nincs letöltve erre a gépre");
  });
});

describe("a mérés mezője és a cél azonosítása", () => {
  it("hibás útvonalat nem fogad el; a valódi index minden eleme érvényes", () => {
    const read = (measurement: unknown) => readProfileMeasurement({ bands: [], measurement } as PresetEntry);
    for (const p of ["../x", "a/%2e%2e/b", "/a", "https://x/y", "a\\b", "a?b", "a/..", ""]) {
      expect(read({ ...OVER, path: p }), p).toBeNull();
    }
    expect(read("x")).toBeNull();
    const txt = fs.readFileSync(path.resolve(process.cwd(), "../autoeq_index.js"), "utf8");
    const index = JSON.parse(txt.slice(txt.indexOf("["), txt.lastIndexOf("]") + 1)) as Array<typeof OVER>;
    expect(index.length).toBeGreaterThan(8000);
    expect(index.filter((it) => read({ ...it, target: `autoeq:file/${it.path}` })?.target === undefined)).toEqual([]);
  });

  it("a szinteltolás nem számít, a 0,3 dB fölötti alakeltérés igen", () => {
    const c = (fn: (f: number) => number) => ({ freq: grid, db: grid.map(fn) });
    expect(sameTargetShape(c(HARMAN), c((f) => HARMAN(f) + 70))).toBe(true);
    expect(sameTargetShape(c(HARMAN), c((f) => HARMAN(f) + (f > 9000 ? 1.4 : 0)))).toBe(false);
  });
});
