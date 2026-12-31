/**
 * Melyik célhoz készült a kész fejhallgató-EQ (a tulajdonos kérése, 2026-12-31): az OPRA `details` és `author` mezője,
 * a számos ellenőrzés, a grafikon alatti egy sor, a gomb útja az illesztőig, és a régi profil. A valódi tár, grafikon
 * és ablakok futnak; csak a hálózat és a motor felé menő üzenet kitalált. A sorok az OPRA-adatbázis alakját követik.
 */
import fs from "node:fs";
import path from "node:path";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { OpraBrowser } from "@/components/dialogs/OpraBrowser";
import { eqVsTarget, harmanTargetName, opraDetailsLabel, parseOpraDetails, readEqFor } from "@/dsp/eqFor";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import { setOpraMemory, type OpraDb, type OpraEq } from "@/dsp/opraDb";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useEqFitRequest } from "@/store/eqFitRequest";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { CurveSwitches } from "@/views/sound/CurveSwitches";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";
import { TargetDownloadNotice } from "@/views/sound/TargetDownloadNotice";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const item = (owner: string, name = "Minta Egy") => ({
  name,
  path: `${owner}/over-ear/${encodeURIComponent(name)}`,
  source: owner,
});
const ORA = item("oratory1990");
const REVIEW = item("Super%20Review");
const HARMAN_ID = "autoeq:Harman over-ear 2018";

const grid = makeLogGrid(20, 20000, 24);
const HARMAN = (f: number) => 6 * Math.exp(-((Math.log2(f / 3000) / 1.2) ** 2));
const RAW = (f: number) => HARMAN(f) + 4 * Math.exp(-((Math.log2(f / 200) / 0.8) ** 2));
/** Ugyanaz, de 80 Hz alatt elhalkul: az EQ a legalját nem hozza vissza. */
const RAW_NO_BASS = (f: number) => RAW(f) - 10 * Math.min(1, Math.max(0, Math.log2(80 / f)));
const csv = (raw: (f: number) => number) =>
  ["frequency,raw,target", ...grid.map((f) => `${f},${raw(f)},${HARMAN(f)}`)].join("\n");

/** A mérést kiegyenlítő és egy azt elrontó EQ. */
const GOOD = [{ type: "peak_dip", frequency: 200, gainDb: -4, q: 1.1 }];
const BAD = [{ type: "peak_dip", frequency: 900, gainDb: 7, q: 0.7 }];

const eq = (id: string, author: string, details: string, bands = GOOD): OpraEq => ({
  id,
  productId: "a",
  author,
  details,
  link: "",
  gainDb: -3,
  bands,
});

let net: Array<[string, string]> = [];
let host: HTMLDivElement;
let root: Root;

const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const render = (n: ReactNode) => act(() => root.render(n));
const dsp = () => useDspStore.getState();
const ov = () => useTargetOverlayStore.getState();
const active = () => dsp().presetsDoc.presets[dsp().presetsDoc.active!]!;
const slot = () => ov().slots[ov().activeSlot];
const note = () => q("eqfor-note")?.textContent ?? "";
const curves = () => q("eq-spectrum-canvas")!.getAttribute("data-curves");
const pick = () => q("select-curve-target")!.parentElement!.querySelector("b")!.textContent;
const t = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const settle = async (ok: () => boolean) => {
  for (let i = 0; i < 200 && !ok(); i++) {
    await act(async () => {
      await new Promise((r) => setTimeout(r, 5));
    });
  }
  expect(ok()).toBe(true);
};
const choose = (value: string) =>
  act(() => {
    const sel = q<HTMLSelectElement>("select-curve-target")!;
    Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!.call(sel, value);
    sel.dispatchEvent(new Event("change", { bubbles: true }));
  });

const Stage = () => (
  <>
    <CurveSwitches />
    <EqSpectrumCanvas notesBelow />
    <TargetDownloadNotice />
    <ImportAutoEqDialog />
  </>
);

/** Az OPRA-böngészőből betölti a termék egyetlen beállítását, és megvárja a mérést. */
async function load(one: OpraEq) {
  const db: OpraDb = {
    vendors: [{ id: "v", name: "Minta" }],
    products: [{ id: "a", vendorId: "v", name: "Egy", subtype: "" }],
    eqs: [one],
    badLines: 0,
    orphans: 0,
  };
  setOpraMemory(db, "2026-12-31T00:00:00Z", true);
  render(
    <>
      <OpraBrowser key={one.id} lang="hu" t={t} />
      <Stage />
    </>
  );
  act(() => (q("opra-vendor-row") as HTMLElement).click());
  act(() => (q("opra-product-row") as HTMLElement).click());
  await act(async () => q("btn-opra-load")!.click());
  await settle(() => Boolean(q("opra-measurement")) && !q("opra-measurement")!.textContent!.endsWith("…"));
}

beforeAll(() => {
  loadI18nAndRo();
  const parser = fs.readFileSync(path.resolve(process.cwd(), "../import_parser.js"), "utf8");
  new Function("window", parser)(window);
  (window as unknown as { AUTOEQ_GLOBAL_INDEX: unknown }).AUTOEQ_GLOBAL_INDEX = [REVIEW, ORA];
});

beforeEach(() => {
  localStorage.clear();
  localStorage.setItem("aqulify_profile_target_v1", "1");
  net = [
    [ORA.path, csv(RAW)],
    [REVIEW.path, csv(RAW)],
    ["Harman%20over-ear%202018.csv", csv(HARMAN).replace("frequency,raw,target", "frequency,raw,x")],
  ];
  vi.stubGlobal("fetch", async (url: string) => {
    const hit = net.find(([part]) => url.includes(part));
    return hit ? { ok: true, status: 200, text: async () => hit[1] } : { ok: false, status: 404, text: async () => "" };
  });
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  useTargetLibrary.setState({ loaded: true, items: [] });
  useEqFitRequest.getState().clear();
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

describe("az OPRA details mezője", () => {
  it("a célt olvasható néven mutatja, a többi rész megmarad, az ismeretlen szöveg változatlan", () => {
    const label = (author: string, details: string) => opraDetailsLabel(t, author, details);
    expect(label("oratory1990", "Harman Target • leather earpads")).toBe("Cél: Harman · leather earpads");
    expect(label("oratory1990", "USound Target")).toBe("Cél: USound");
    expect(label("oratory1990", "oratory1990 Target")).toBe("Cél: oratory1990");
    expect(label("Rtings/AutoEQ", "Target_SoundGuys_Studio • Consolidated")).toBe("Cél: SoundGuys (stúdió) · Consolidated");
    expect(label("Rtings/AutoEQ", "HRTF_5128_Diffuse_Field")).toBe("Cél: 5128 diffúz mező");
    expect(label("Rtings/AutoEQ", "Target_Harman_IEM")).toBe("Cél: Harman (fülbe dugható)");
    expect(label("AutoEQ", "Measured by Super Review")).toBe("Mérte: Super Review");
    expect(label("AutoEQ", "Measured by crinacle (ANC on)")).toBe("Mérte: crinacle · ANC on");
    expect(label("oratory1990", "Foam Eartips) (USound Target")).toBe("Foam Eartips) (USound Target");
  });

  it("más kivitelnek csak a fülpárna, az ANC és a hasonló számít", () => {
    const variant = (d: string) => parseOpraDetails("oratory1990", d).variant;
    expect(variant("Harman Target • velours earpads")).toEqual(["velours earpads"]);
    expect(variant("Harman Target • ANC on")).toEqual(["ANC on"]);
    expect(variant("Harman Target • preliminary")).toEqual([]);
    expect(variant("Harman Target • 10 Band Graphic EQ")).toEqual([]);
    expect(parseOpraDetails("Rtings/AutoEQ", "Target_Rtings_com • Consolidated").variant).toEqual([]);
    expect(parseOpraDetails("valaki", "").claim).toBe("none");
  });

  it("a Harman-cél a forma és a mérőfej szerint; ahol nincs ilyen görbe, null", () => {
    expect(harmanTargetName(ORA)).toBe("Harman over-ear 2018");
    expect(harmanTargetName({ name: "x", path: "oratory1990/in-ear/x", source: "oratory1990" })).toBe("Harman in-ear 2019");
    expect(harmanTargetName({ name: "x", path: "a/5128%20over-ear/x", source: "a on 5128" })).toBeNull();
  });
});

describe("számos ellenőrzés", () => {
  const curve = (f: (x: number) => number) => ({ freq: grid, db: grid.map(f) });
  const bands = [{ type: 1, mode: 6, slope: 0, freq: 1000, gain: 0, q: 1 }];

  it("100 Hz–3,5 kHz között szint szerint igazított RMS; 100 Hz alatt a legnagyobb elmaradás", () => {
    const flat = eqVsTarget(curve(() => 80), curve(() => 0), bands, 48000);
    expect(flat.rmsDb).toBeCloseTo(0, 6);
    expect(flat.lowShortDb).toBeCloseTo(0, 6);
    // Fele sávban +a, fele sávban −a (log-frekvencia szerint): az RMS maga az a
    const step = (a: number) => eqVsTarget(curve((f) => (f < Math.sqrt(100 * 3500) ? a : -a)), curve(() => 0), bands, 48000);
    expect(step(1.4).rmsDb).toBeLessThan(1.5);
    expect(step(1.7).rmsDb).toBeGreaterThan(1.5);
    expect(eqVsTarget(curve((f) => (f < 60 ? -7 : 0)), curve(() => 0), bands, 48000).lowShortDb).toBeCloseTo(7, 1);
  });
});

describe("OPRA-beállítás a grafikonon", () => {
  it("a) Harman, az oratory1990 mérésével: az a cél látszik, megjelölve, magyarázó sor nélkül", async () => {
    await load(eq("a", "oratory1990", "Harman Target"));
    expect(active().measurement).toMatchObject({ path: ORA.path });
    expect(readEqFor(active())).toEqual({ claim: "harman", name: "harman", state: "ok", id: HARMAN_ID });
    expect(slot()).toBe(HARMAN_ID);
    expect(pick()).toBe("Harman over-ear 2018 · ehhez készült az EQ");
    expect(q("eqfor-row")).not.toBeNull();
    expect(note()).toBe("");
    expect(q("btn-eqfor-make")).toBeNull();
  });

  it("b) a célnak nincs görbéje: nem kerül másik a helyére; választott célnál is ez a sor, gombbal", async () => {
    await load(eq("b", "Rtings/AutoEQ", "Target_SoundGuys_Studio • Consolidated"));
    expect(slot()).toBeNull();
    expect(curves()).toBe("measured expected");
    const text = "Ez az EQ a(z) SoundGuys (stúdió) célhoz készült, ennek a görbéje itt nem érhető el.";
    expect(note()).toBe(text);
    expect(q("btn-eqfor-make")).toBeNull();
    choose(HARMAN_ID);
    await settle(() => curves() === "measured target expected");
    expect(note()).toBe(text);
    expect(q("btn-eqfor-make")).not.toBeNull();
  });

  it("c) ha az EQ nem a megnevezett célra visz, vagy nincs megnevezve: cél nélkül, ezt kimondva", async () => {
    await load(eq("c1", "oratory1990", "Harman Target", BAD));
    expect(readEqFor(active())).toMatchObject({ claim: "harman", state: "unsure" });
    expect(slot()).toBeNull();
    expect(note()).toBe("Nem tudjuk, melyik célhoz készült ez az EQ.");
    await load(eq("c2", "AutoEQ", "Measured by Super Review", BAD));
    expect(slot()).toBeNull();
    expect(note()).toBe("Nem tudjuk, melyik célhoz készült ez az EQ.");
  });

  it("AutoEQ szerzőnél a megnevezett mérő mérése és célja, ellenőrizve", async () => {
    await load(eq("f", "AutoEQ", "Measured by Super Review"));
    expect(active().measurement).toMatchObject({ path: REVIEW.path });
    expect(readEqFor(active())).toEqual({ claim: "file", state: "ok", id: HARMAN_ID });
    expect(pick()).toBe("Harman over-ear 2018 · ehhez készült az EQ");
  });

  it("d) másik célnál szól, és a gomb az illesztőt nyitja ezzel a méréssel és céllal; az EQ nem változik", async () => {
    await load(eq("d", "oratory1990", "Harman Target"));
    const before = active().bands;
    choose("builtin:hp_neutral");
    expect(note()).toBe("Ez az EQ a(z) Harman célhoz készült, ezért ettől eltérhet.");
    expect(q("btn-eqfor-make")!.textContent).toBe("EQ készítése ehhez a célhoz");
    act(() => q("btn-eqfor-make")!.click());
    expect(useSystemStore.getState().activeModal).toBe("importAutoEq");
    await settle(() => Boolean(q("hpc-target-select")));
    const sel = q<HTMLSelectElement>("hpc-target-select")!;
    expect(sel.value).toBe("given");
    expect(sel.selectedOptions[0]!.textContent).toBe(t("eqTarget.builtin.hpNeutral"));
    expect(document.querySelector('[data-testid="hpc-panel"]')!.textContent).toContain("Minta Egy");
    expect(active().bands).toBe(before);
  });

  it("e) más fülpárnára szóló beállítás: ez a sor az első, a cél helyessége mellett is", async () => {
    await load(eq("e", "oratory1990", "Harman Target • velours earpads"));
    expect(note()).toBe("Ez az EQ más kivitelhez készült (velours earpads); a mérés az alapváltozaté.");
    expect(slot()).toBe(HARMAN_ID);
    choose("builtin:hp_neutral");
    expect(note()).toContain("más kivitelhez");
    expect(q("btn-eqfor-make")).not.toBeNull();
  });

  it("f) ha a legalja marad el a céltól, ezt megmondja; más célnál a d) sor jön", async () => {
    net[0] = [ORA.path, csv(RAW_NO_BASS)];
    await load(eq("low", "oratory1990", "Harman Target"));
    expect(note()).toBe("A legmélyebb hangokat az EQ szándékosan nem emeli tovább, ezért ott a görbe a cél alatt marad.");
    expect(q("btn-eqfor-make")).toBeNull();
    choose("builtin:hp_neutral");
    expect(note()).toContain("ezért ettől eltérhet");
  });

  it("a változat soraiban a cél olvashatóan áll, a profil neve a régi", async () => {
    await load(eq("n", "oratory1990", "Harman Target • velours earpads"));
    expect(q("opra-eq-details")!.textContent).toBe("Cél: Harman · velours earpads");
    expect(dsp().presetsDoc.active).toBe("Minta Egy (oratory1990, Harman Target • velours earpads)");
  });
});

describe("AutoEq-keresőből és régi profilból", () => {
  it("az AutoEq-listából betöltött EQ célja a mérésfájlé", async () => {
    net.unshift(["ParametricEQ.txt", "Preamp: -3 dB\nFilter 1: ON PK Fc 200 Hz Gain -4.0 dB Q 1.10\n"]);
    render(<Stage />);
    act(() => useSystemStore.setState({ activeModal: "importAutoEq" }));
    await settle(() => document.querySelectorAll('[data-testid="btn-autoeq-load"]').length === 2);
    await act(async () => q("btn-autoeq-load")!.click());
    await settle(() => readEqFor(active())?.state === "ok");
    await settle(() => slot() === HARMAN_ID);
    expect(pick()).toContain("ehhez készült az EQ");
    choose("builtin:hp_neutral");
    expect(note()).toBe("Ez az EQ a(z) Harman over-ear 2018 célhoz készült, ezért ettől eltérhet.");
  });

  /** A tárolt EQ-cél előtti mentés alakja. */
  async function loadOld(bands: typeof GOOD) {
    await load(eq("old", "oratory1990", "Harman Target", bands));
    act(() => {
      const doc = dsp().presetsDoc;
      const { eqFor: _gone, ...old } = active();
      useDspStore.setState({ presetsDoc: { ...doc, presets: { ...doc.presets, [doc.active!]: { ...old, measurement: { ...ORA, target: HARMAN_ID } } } } });
    });
  }

  it("régi mentés: ha az EQ számmal is a mérés AutoEq-céljára visz, megjelöli", async () => {
    await loadOld(GOOD);
    act(() => ov().setSlotTarget(0, "builtin:hp_neutral"));
    expect(readEqFor(active())).toBeNull();
    expect(note()).toBe("Ez az EQ a(z) Harman over-ear 2018 célhoz készült, ezért ettől eltérhet.");
  });

  it("régi mentés: ha nem egyezik, semmit nem állít", async () => {
    await loadOld(BAD);
    act(() => ov().setSlotTarget(0, HARMAN_ID));
    expect(q("eqfor-row")).toBeNull();
    expect(pick()).toBe("Harman over-ear 2018");
  });

  it("a hibás mező nem számít", () => {
    expect(readEqFor({ bands: [], eqFor: { claim: "harman", state: "ok" } })).toEqual({ claim: "harman" });
    expect(readEqFor({ bands: [], eqFor: { claim: "?" } })).toBeNull();
    expect(readEqFor({ bands: [], eqFor: "x" })).toBeNull();
  });
});
