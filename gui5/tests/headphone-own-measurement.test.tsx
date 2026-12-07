/**
 * Saját mérés betöltése a valódi import ablakban: fájlkezelés, mérőfej-választás, saját célgörbe és alkalmazás.
 * Minden görbe és név itt kitalált (szintetikus) adat; hálózati kérés nem történik (a `fetch` helyettesítve van).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { parseFrequencyResponse } from "@/dsp/headphoneTarget";
import { assignChannelFiles, splitChannelSuffix } from "@/dsp/ownMeasurement";
import { computeHeadphoneCorrection } from "@/dsp/peqFit";
import { FLAT_TARGET_ID, targetsForRig } from "@/dsp/rigMap";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const bump = (f: number, f0: number, g: number, w: number) => g * Math.exp(-Math.pow(Math.log2(f / f0) / w, 2));

/** Szintetikus görbe kétoszlopos `Hz dB` szövegként. */
function txt(db: (f: number) => number): string {
  const rows = ["* kitalalt meres", "Freq(Hz) SPL(dB)"];
  for (let i = 0; i <= 120; i++) {
    const f = 20 * Math.pow(1000, i / 120);
    rows.push(`${f.toFixed(2)}\t${db(f).toFixed(3)}`);
  }
  return rows.join("\n");
}
const LEFT = txt((f) => 80 + bump(f, 120, 5, 1) - bump(f, 3000, 6, 0.6));
const RIGHT = txt((f) => 80 + bump(f, 200, -4, 1) + bump(f, 5000, 5, 0.5));
const TARGET = txt((f) => bump(f, 60, 4, 1.2) + bump(f, 2800, 6, 0.9));

const file = (name: string, body: string) => new File([body], name, { type: "text/plain" });

let container: HTMLDivElement;
let root: Root;
let sent: Array<Record<string, unknown>>;
let fetchMock: ReturnType<typeof vi.fn>;

const q = <T extends Element = HTMLElement>(id: string) => document.querySelector(`[data-testid="${id}"]`) as T | null;

async function waitFor(check: () => boolean, what: string, timeoutMs = 20000): Promise<void> {
  const start = Date.now();
  for (;;) {
    if (check()) return;
    if (Date.now() - start > timeoutMs) throw new Error(`Időtúllépés: ${what}`);
    await act(async () => {
      await new Promise((r) => setTimeout(r, 30));
    });
  }
}

async function click(el: Element | null | undefined): Promise<void> {
  expect(el).toBeTruthy();
  await act(async () => {
    (el as HTMLElement).click();
  });
}

async function setValue(el: HTMLInputElement | HTMLSelectElement | null, value: string): Promise<void> {
  expect(el).toBeTruthy();
  const proto = el instanceof HTMLSelectElement ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
  const setter = Object.getOwnPropertyDescriptor(proto, "value")!.set!;
  await act(async () => {
    setter.call(el, value);
    el!.dispatchEvent(new Event(el instanceof HTMLSelectElement ? "change" : "input", { bubbles: true }));
  });
}

async function drop(id: string, files: File[]): Promise<void> {
  const el = q(id);
  expect(el).toBeTruthy();
  const ev = new Event("drop", { bubbles: true, cancelable: true });
  Object.defineProperty(ev, "dataTransfer", { value: { files } });
  await act(async () => {
    el!.dispatchEvent(ev);
  });
  expect(ev.defaultPrevented).toBe(true);
}

async function pick(slot: string, files: File[]): Promise<void> {
  const input = q<HTMLInputElement>(`${slot}-input`)!;
  Object.defineProperty(input, "files", { value: files, configurable: true });
  await act(async () => {
    input.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

const fileName = (ch: "L" | "R" | "target") => q(`hpc-file-${ch}-name`)!.textContent ?? "";
const computeCount = () => Number(q("hpc-result")?.getAttribute("data-compute-count") ?? 0);
const idle = () => q("hpc-result") !== null && q("hpc-busy") === null;
const targetSelect = () => q<HTMLSelectElement>("hpc-target-select")!;
const targetValues = () => Array.from(targetSelect().options).map((o) => o.value);

async function openOwn(): Promise<void> {
  await act(async () => {
    root.render(<ImportAutoEqDialog />);
  });
  await act(async () => {
    useSystemStore.setState({ activeModal: "importAutoEq" });
  });
  await click(q("btn-own-measurement"));
  expect(q("hpc-own")).not.toBeNull();
}

describe("saját mérés: csatornák felismerése", () => {
  it("az „… L” / „… R” pár sorrendtől függetlenül a helyére kerül", () => {
    const l = file("Kitalalt Fej L.txt", LEFT);
    const r = file("Kitalalt Fej R.txt", RIGHT);
    expect(splitChannelSuffix(l.name)).toEqual({ stem: "Kitalalt Fej", channel: "L" });
    expect(assignChannelFiles([r, l])).toEqual({ ok: true, files: { L: l, R: r } });
    expect(assignChannelFiles([r])).toEqual({ ok: true, files: { R: r } });
    // A mezőre ejtett egyetlen fájl a mezőé, a nevétől függetlenül.
    expect(assignChannelFiles([r], "L")).toEqual({ ok: true, files: { L: r } });
  });

  it("nem találgat: eltérő törzsnév, azonos csatorna vagy három fájl elutasítva", () => {
    const f = (n: string) => file(n, LEFT);
    expect(assignChannelFiles([f("A L.txt"), f("B R.txt")])).toEqual({ ok: false, reason: "no_pair" });
    expect(assignChannelFiles([f("A L.txt"), f("A L.csv")])).toEqual({ ok: false, reason: "no_pair" });
    expect(assignChannelFiles([f("egy.txt"), f("ketto.txt")])).toEqual({ ok: false, reason: "no_pair" });
    expect(assignChannelFiles([f("A L.txt"), f("A R.txt"), f("C.txt")])).toEqual({ ok: false, reason: "too_many" });
    // A szó végi „l” / „r” betű nem csatornajelölés.
    expect(splitChannelSuffix("Bal.txt").channel).toBeNull();
  });
});

describe("saját mérés az import ablakban", { timeout: 60000 }, () => {
  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
    window.AqulifyImport = {} as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = [{ name: "Teszt Fej", path: "oratory1990/over-ear/Teszt%20Fej", source: "oratory1990" }];
    if (!Blob.prototype.text) {
      Blob.prototype.text = function (this: Blob) {
        return new Promise<string>((resolve, reject) => {
          const r = new FileReader();
          r.onload = () => resolve(String(r.result));
          r.onerror = () => reject(r.error);
          r.readAsText(this);
        });
      };
    }
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", sampleRate: null, outputRate: null });
    useSystemStore.setState({ activeModal: null, toasts: [], lastStatus: null });
    useDspStore.setState({ presetsDoc: { v: 1, active: null, presets: {} }, bands: [], bandsR: [], preamp: 0 });
    sent = [];
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
      sent.push(m as unknown as Record<string, unknown>);
      return true;
    });
    // A letöltött célgörbe helyett itt is szintetikus CSV jön.
    fetchMock = vi.fn(async () => ({ ok: true, status: 200, text: async () => TARGET }) as Response);
    vi.stubGlobal("fetch", fetchMock);
  });

  afterEach(async () => {
    await act(async () => {
      root.unmount();
    });
    container.remove();
    document.body.innerHTML = "";
    vi.restoreAllMocks();
    vi.unstubAllGlobals();
  });

  it("két behúzott fájlból felismeri a párt, kitölti a modellnevet, és megjelenik a csatornaválasztó", async () => {
    await openOwn();
    expect(q("hpc-panel")!.textContent).toContain("Tölts be legalább a bal csatorna mérését.");
    await drop("hpc-file-L", [file("Kitalalt Fej R.txt", RIGHT), file("Kitalalt Fej L.txt", LEFT)]);
    await waitFor(() => fileName("R").includes("Kitalalt Fej R.txt"), "fájlok beolvasva");
    expect(fileName("L")).toContain("Kitalalt Fej L.txt");
    expect(q<HTMLInputElement>("hpc-model-name")!.value).toBe("Kitalalt Fej");
    // A közös korrekció az alapértelmezett; a csatornánkénti választható, „ajánlott” felirat nélkül.
    expect(q("hpc-mode-common")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("hpc-mode-split")!.textContent).toBe("Csatornánként");
    // Ismeretlen mérőfej: nincs előre választott cél, és semmi nem töltődik le.
    expect(targetSelect().value).toBe("");
    expect(fetchMock).not.toHaveBeenCalled();

    await setValue(targetSelect(), FLAT_TARGET_ID);
    await waitFor(() => computeCount() === 1 && idle(), "számítás");
    // A közös módban az eltérő csatornákra figyelmeztet.
    await waitFor(() => idle() && q("hpc-warnings")?.querySelector('[data-code="lr_mismatch"]') != null, "eltérés");
    expect(q("hpc-warnings")!.querySelector('[data-code="lr_mismatch"]')!.textContent).toContain("erősen eltér");

    await click(q("hpc-file-R-clear"));
    expect(q("hpc-mode-split")).toBeNull();
  });

  it("a hangosabb csatornát és a különbséget írja ki, mindkét módban", async () => {
    await openOwn();
    await pick("hpc-file-L", [file("m L.txt", LEFT), file("m R.txt", txt((f) => 83 + bump(f, 120, 5, 1) - bump(f, 3000, 6, 0.6)))]);
    await waitFor(() => q("hpc-lr-diff") !== null, "szintkülönbség");
    expect(q("hpc-lr-diff")!.textContent).toContain("A jobb csatorna mérése 3.0 dB-lel hangosabb");
    await click(q("hpc-mode-split"));
    expect(q("hpc-lr-diff")).not.toBeNull();
    await pick("hpc-file-R", [file("halk.txt", txt((f) => 78 + bump(f, 120, 5, 1) - bump(f, 3000, 6, 0.6)))]);
    await waitFor(() => q("hpc-lr-diff")!.textContent!.includes("bal csatorna"), "bal hangosabb");
    expect(q("hpc-lr-diff")!.textContent).toContain("2.0 dB");
  });

  it("nem párosítható két fájlnál hibaüzenet jön, és semmi nem töltődik be", async () => {
    await openOwn();
    await drop("hpc-panel", [file("egyik.txt", LEFT), file("masik.txt", RIGHT)]);
    expect(q("hpc-error-pair")!.getAttribute("role")).toBe("alert");
    expect(fileName("L")).not.toContain("egyik");
  });

  it("hibás fájlnál a hiba sorszámmal jelenik meg, és a korábbi görbe sem marad használatban", async () => {
    await openOwn();
    await pick("hpc-file-L", [file("jo.txt", LEFT)]);
    await waitFor(() => fileName("L").includes("jo.txt"), "jó fájl");

    const bad = LEFT.split("\n");
    bad[6] = "ez nem adat";
    await pick("hpc-file-L", [file("rossz.txt", bad.join("\n"))]);
    await waitFor(() => q("hpc-error-file-L") !== null, "hibaüzenet");
    expect(q("hpc-error-file-L")!.textContent).toBe("rossz.txt: hibás érték. (7. sor)");
    expect(fileName("L")).not.toContain("jo.txt");
    expect(q<HTMLButtonElement>("hpc-apply")!.disabled).toBe(true);

    await pick("hpc-file-L", [file("ures.txt", "Filter 1: ON PK Fc 100 Hz")]);
    await waitFor(() => q("hpc-error-file-L")!.textContent!.startsWith("ures.txt"), "üres");
    expect(q("hpc-error-file-L")!.textContent).toContain("nincs benne „Hz dB” adatsor");

    await pick("hpc-file-L", [file("rovid.txt", "20 1\n30 2")]);
    await waitFor(() => q("hpc-error-file-L")!.textContent!.startsWith("rovid.txt"), "rövid");
    expect(q("hpc-error-file-L")!.textContent).toContain("legalább 10");
  });

  it("a mérőfej és a forma megváltoztatja a célgörbe-listát, az ajánlott az alapértelmezett", async () => {
    await openOwn();
    const rig = () => q<HTMLSelectElement>("hpc-rig-select");
    const form = () => q<HTMLSelectElement>("hpc-form-select");
    const withOwn = (a: string[]) => [...a, "own-file"];

    expect(targetValues()).toEqual(["", ...withOwn(targetsForRig("unknown", "over-ear"))]);
    await setValue(rig(), "5128");
    expect(targetValues()).toEqual(withOwn(targetsForRig("5128", "over-ear")));
    expect(targetSelect().value).toBe("Diffuse field 5128");
    await setValue(rig(), "gras");
    await setValue(form(), "in-ear");
    expect(targetValues()).toEqual(withOwn(targetsForRig("gras", "in-ear")));
    expect(targetSelect().value).toBe("Harman in-ear 2019");
    await setValue(rig(), "unknown");
    expect(targetSelect().value).toBe("");
  });

  it("saját célgörbével, külön módban a set_eq split: 1-et és bandsR-t küld; a meglévő profil megmarad", async () => {
    const name = "Kitalalt Fej · saját mérés · saját cél: Kitalalt cel";
    const mine = { kind: "manual" as const, bands: [], preamp: -1, eqMode: 0 };
    useDspStore.setState({ presetsDoc: { v: 1, active: null, presets: { [name]: mine } } });
    await openOwn();
    await pick("hpc-file-L", [file("Kitalalt Fej L.txt", LEFT), file("Kitalalt Fej R.txt", RIGHT)]);
    await waitFor(() => fileName("R").includes("Kitalalt Fej R.txt"), "fájlok");
    await setValue(q<HTMLSelectElement>("hpc-rig-select"), "711");
    await setValue(q<HTMLSelectElement>("hpc-form-select"), "in-ear");
    await setValue(targetSelect(), "own-file");
    expect(q("hpc-panel")!.textContent).toContain("Válaszd ki a célgörbe fájlját.");

    await pick("hpc-file-target", [file("Kitalalt cel.txt", TARGET)]);
    await waitFor(() => fileName("target").includes("Kitalalt cel.txt") && idle(), "számítás saját céllal");
    await click(q("hpc-mode-split"));
    const expected = computeHeadphoneCorrection({
      measurement: { L: parseFrequencyResponse(LEFT), R: parseFrequencyResponse(RIGHT) },
      baseTarget: parseFrequencyResponse(TARGET),
      composite: {
        tiltDbPerOct: 0,
        bassShelf: { gainDb: 0, freqHz: 105, q: 0.7 },
        trebleShelf: { gainDb: 0, freqHz: 10000, q: 0.7 },
      },
      sampleRate: 48000,
      form: "in-ear",
      channelMode: "separate",
    });
    await waitFor(
      () => idle() && Number(q("hpc-result")!.getAttribute("data-bands")) === expected.bands.length + expected.bandsR.length,
      "külön csatornás számítás"
    );

    sent.length = 0;
    await click(q("hpc-apply"));
    await waitFor(() => q("hpc-feedback") !== null, "visszajelzés");

    const setEq = sent.find((m) => m.type === "set_eq")!;
    expect(setEq.split).toBe(1);
    expect(setEq.bands).toEqual(expected.bands);
    expect(setEq.bandsR).toEqual(expected.bandsR);
    expect(expected.bandsR).not.toEqual(expected.bands);

    const presets = useDspStore.getState().presetsDoc.presets;
    expect(presets[name]).toEqual(mine);
    expect(presets[`${name} (2)`]).toMatchObject({ kind: "import", eqSplit: true, bandsR: expected.bandsR });
    // A saját célgörbéhez nem kell hálózat (a mérőfej-választás ajánlott célja viszont letöltődött).
    expect(fetchMock.mock.calls.every(([u]) => String(u).includes("/targets/"))).toBe(true);
  });

  it("modellnév nélkül nem alkalmazható; hibás célgörbe-fájlnál hibaüzenet jön", async () => {
    await openOwn();
    await pick("hpc-file-L", [file("meres.txt", LEFT)]);
    await waitFor(() => fileName("L").includes("meres.txt"), "fájl");
    await setValue(targetSelect(), FLAT_TARGET_ID);
    await waitFor(() => computeCount() === 1 && idle(), "számítás");
    await setValue(q<HTMLInputElement>("hpc-model-name"), "   ");
    expect(q<HTMLButtonElement>("hpc-apply")!.disabled).toBe(true);
    expect(q("hpc-panel")!.textContent).toContain("add meg a modell nevét");

    await setValue(targetSelect(), "own-file");
    await pick("hpc-file-target", [file("cel.txt", "semmi")]);
    await waitFor(() => q("hpc-error-file-target") !== null, "hibaüzenet");
    await waitFor(() => q("hpc-result") === null, "nincs elavult eredmény");
    expect(fetchMock).not.toHaveBeenCalled();
  });

  it("a saját célgörbe-fájl AutoEq-mérésnél is választható", async () => {
    fetchMock.mockImplementation(async () => ({ ok: true, status: 200, text: async () => csvOf(LEFT) }) as Response);
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await waitFor(() => q("btn-autoeq-fit") !== null, "találatlista");
    await click(q("btn-autoeq-fit"));
    await setValue(targetSelect(), "own-file");
    await pick("hpc-file-target", [file("cel.txt", TARGET)]);
    await waitFor(() => idle() && q("hpc-src-target")!.textContent!.includes("fájlból"), "számítás");
  });
});

/** A `Hz dB` szöveg AutoEq-CSV alakban. */
function csvOf(body: string): string {
  return ["frequency,raw", ...body.split("\n").slice(2).map((l) => l.replace("\t", ","))].join("\n");
}
