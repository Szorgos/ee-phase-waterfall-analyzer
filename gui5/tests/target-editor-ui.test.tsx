/**
 * Célgörbe-szerkesztő és saját célgörbe-tár a valódi import ablakban: import, mentés, megmaradás, szerkesztés,
 * visszavonás, sütés, export, tárműveletek, betelt tár, és a saját görbék az igazítás célgörbe-választójában.
 * Minden görbe kitalált (szintetikus); hálózati kérés nincs (a `fetch` helyettesítve van, és nem is hívódik).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import { FLAT_TARGET_ID } from "@/dsp/rigMap";
import {
  createTargetDoc,
  saveTargetLibrary,
  TARGET_LIBRARY_KEY,
  TARGET_LIBRARY_MAX_ITEMS,
  type TargetCurveDoc,
} from "@/dsp/targetLibrary";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const bump = (f: number, f0: number, g: number, w: number) => g * Math.exp(-Math.pow(Math.log2(f / f0) / w, 2));

/** Kitalált célgörbe AutoEq-CSV-ként (121 pont, 1 kHz-en nem 0 dB). */
function targetCsv(): string {
  const rows = ["frequency,raw"];
  for (let i = 0; i <= 120; i++) {
    const f = 20 * Math.pow(1000, i / 120);
    rows.push(`${f.toFixed(2)},${(3 + bump(f, 80, 4, 1) + bump(f, 3000, 6, 0.8)).toFixed(3)}`);
  }
  return rows.join("\n");
}
/** Kitalált mérés kétoszlopos szövegként. */
function measTxt(): string {
  const rows = ["* kitalalt meres"];
  for (let i = 0; i <= 120; i++) {
    const f = 20 * Math.pow(1000, i / 120);
    rows.push(`${f.toFixed(2)} ${(80 + bump(f, 120, 5, 1) - bump(f, 3000, 6, 0.6)).toFixed(3)}`);
  }
  return rows.join("\n");
}

function libDoc(name: string, rig: TargetCurveDoc["meta"]["rig"], tilt = 0): TargetCurveDoc {
  const freq = makeLogGrid(20, 20000, 3);
  return createTargetDoc(
    { name, rig, form: "over-ear" },
    { freq, db: freq.map((f) => bump(f, 3000, 5, 1)) },
    {
      tiltDbPerOct: tilt,
      tiltRefHz: 1000,
      bassShelf: { gainDb: 0, freqHz: 105, q: 0.7 },
      trebleShelf: { gainDb: 0, freqHz: 10000, q: 0.7 },
      peaks: [],
    }
  );
}

const file = (name: string, body: string) => new File([body], name, { type: "text/plain" });

let container: HTMLDivElement;
let root: Root;
let fetchMock: ReturnType<typeof vi.fn>;

const q = <T extends Element = HTMLElement>(id: string) => document.querySelector(`[data-testid="${id}"]`) as T | null;
const qa = (id: string) => Array.from(document.querySelectorAll(`[data-testid="${id}"]`));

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

async function pickFile(id: string, files: File[]): Promise<void> {
  const input = q<HTMLInputElement>(id)!;
  Object.defineProperty(input, "files", { value: files, configurable: true });
  await act(async () => {
    input.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

async function openDialog(): Promise<void> {
  await act(async () => {
    root.render(<ImportAutoEqDialog />);
  });
  await act(async () => {
    useSystemStore.setState({ activeModal: "importAutoEq" });
  });
}

async function openLibrary(): Promise<void> {
  await openDialog();
  await click(q("btn-target-library"));
  expect(q("tgt-editor")).not.toBeNull();
}

const text = (id: string) => q(id)?.textContent ?? "";
const handles = () => qa("tgt-handle");
const curvePath = () => q("tgt-chart")!.querySelector('[data-series="curve"]')!.getAttribute("d");
const storedNames = () =>
  ((JSON.parse(localStorage.getItem(TARGET_LIBRARY_KEY) ?? '{"items":[]}') as { items: TargetCurveDoc[] }).items).map((d) => d.meta.name);
const buttonByText = (scope: ParentNode, t: string) =>
  Array.from(scope.querySelectorAll("button")).find((b) => b.textContent?.trim() === t) ?? null;

describe("célgörbe-szerkesztő az import ablakban", { timeout: 90000 }, () => {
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
    useTargetLibrary.setState({ loaded: false, items: [], unreadable: [], readOnly: false, problem: null, chars: 0 });
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
    fetchMock = vi.fn(async () => ({ ok: false, status: 599, text: async () => "" }) as Response);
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

  it("import → mentés a tárba → újranyitás után is megvan", async () => {
    await openLibrary();
    expect(text("tgt-status")).toBe("Nincs a tárban");
    expect(text("tgt-usage")).toContain("0 görbe");

    await pickFile("tgt-import-input", [file("Kitalalt cel.csv", targetCsv())]);
    await waitFor(() => text("tgt-feedback").includes("Betöltve"), "import");
    expect(text("tgt-feedback")).toContain("Kitalalt cel (121 pont)");
    // 121 pont: nincs fogópont, a felirat ritkítást javasol.
    expect(handles()).toHaveLength(0);
    expect(text("tgt-point-hint")).toContain("121 pont: túl sok");
    // Szintillesztés 1 kHz-en (alapértelmezés).
    expect(q<HTMLSelectElement>("tgt-align")!.value).toBe("1k");
    expect(q<HTMLInputElement>("tgt-source")!.value).toBe("Kitalalt cel.csv");
    expect(q<HTMLInputElement>("tgt-license")!.value).toBe("");

    await click(q("tgt-save"));
    expect(text("tgt-feedback")).toBe("Mentve a tárba: Kitalalt cel");
    expect(text("tgt-status")).toBe("Mentve");
    expect(q<HTMLButtonElement>("tgt-save")!.getAttribute("aria-disabled")).toBe("true");
    expect(storedNames()).toEqual(["Kitalalt cel"]);

    // Újranyitás: a tár a localStorage-ból töltődik.
    await act(async () => {
      root.unmount();
    });
    root = createRoot(container);
    useTargetLibrary.setState({ items: [] });
    await openLibrary();
    const sel = q<HTMLSelectElement>("tgt-lib-select")!;
    expect(Array.from(sel.options).map((o) => o.textContent)).toEqual(["Kitalalt cel"]);
    expect(text("tgt-status")).toBe("Mentve");
  });

  it("hibás importfájlnál igaz hibaüzenet, és a szerkesztett görbe nem változik", async () => {
    await openLibrary();
    const before = curvePath();
    await pickFile("tgt-import-input", [file("rossz.txt", "20 1\n30 2\n40 x\n")]);
    await waitFor(() => q("tgt-feedback") !== null, "hiba");
    expect(q("tgt-feedback")!.getAttribute("role")).toBe("alert");
    expect(text("tgt-feedback")).toBe("rossz.txt: hibás érték. (3. sor)");
    expect(curvePath()).toBe(before);
  });

  it("csúcsszűrő, visszavonás/újra, ritkítás, billentyűs húzás, pont törlése és sütés", async () => {
    saveTargetLibrary([libDoc("Alap", "unknown", 0)]);
    await openLibrary();
    expect(text("tgt-status")).toBe("Mentve");
    const p0 = curvePath();

    await click(q("tgt-add-peak"));
    expect(qa("tgt-peak")).toHaveLength(1);
    await setValue(q<HTMLInputElement>("tgt-peak-gain-0"), "4");
    const p1 = curvePath();
    expect(p1).not.toBe(p0);
    expect(text("tgt-status")).toBe("Mentetlen módosítás");

    await click(q("tgt-undo"));
    expect(q<HTMLInputElement>("tgt-peak-gain-0")!.value).toBe("0");
    expect(curvePath()).toBe(p0);
    await click(q("tgt-undo"));
    expect(qa("tgt-peak")).toHaveLength(0);
    expect(text("tgt-status")).toBe("Mentve");
    await click(q("tgt-redo"));
    await click(q("tgt-redo"));
    expect(curvePath()).toBe(p1);

    // 31 pont: húzható fogópontok, billentyűvel.
    expect(handles()).toHaveLength(31);
    const h = handles()[10] as SVGCircleElement;
    await act(async () => {
      h.dispatchEvent(new FocusEvent("focusin", { bubbles: true }));
    });
    const db0 = Number(q<HTMLInputElement>("tgt-point-db")!.value);
    await act(async () => {
      h.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowUp", bubbles: true }));
    });
    expect(Number(q<HTMLInputElement>("tgt-point-db")!.value)).toBeCloseTo(db0 + 0.5, 5);
    await click(q("tgt-del-point"));
    expect(handles()).toHaveLength(30);
    await click(q("tgt-add-point"));
    expect(handles()).toHaveLength(31);

    // Sütés: egy pontsor (241 pont), az összetevők nullán, a görbe ugyanaz.
    const before = curvePath();
    await click(q("tgt-bake"));
    expect(qa("tgt-peak")).toHaveLength(0);
    expect(text("tgt-points")).toContain("241 pont");
    expect(curvePath()).toBe(before);
    expect(q<HTMLButtonElement>("tgt-bake")!.getAttribute("aria-disabled")).toBe("true");
    // A sütés is visszavonható.
    await click(q("tgt-undo"));
    expect(qa("tgt-peak")).toHaveLength(1);

    // Ritkítás a 241 pontra
    await click(q("tgt-bake"));
    await click(q("tgt-thin"));
    expect(handles().length).toBeGreaterThanOrEqual(30);
  });

  it("export mindhárom formátumban, a formátum a fájlnévből látszik", async () => {
    saveTargetLibrary([libDoc("Export cél", "gras", -0.5)]);
    const blobs: Blob[] = [];
    const names: string[] = [];
    vi.stubGlobal("URL", Object.assign(URL, { createObjectURL: vi.fn((b: Blob) => (blobs.push(b), "blob:x")), revokeObjectURL: vi.fn() }));
    vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(function (this: HTMLAnchorElement) {
      names.push(this.download);
    });
    await openLibrary();
    for (const k of ["json", "csv", "txt"]) await click(q(`tgt-export-${k}`));
    expect(names).toEqual(["Export cél.aqulify-target.json", "Export cél.autoeq.csv", "Export cél.house-curve.txt"]);
    const texts = await Promise.all(blobs.map((b) => b.text()));
    expect(JSON.parse(texts[0]!)).toMatchObject({ format: "aqulify-target", version: 1, meta: { name: "Export cél", rig: "gras" } });
    expect(texts[1]!.split("\n")[0]).toBe("frequency,raw");
    expect(texts[2]!.split("\n")[0]).toBe("* Export cél");
    expect(text("tgt-feedback")).toBe("Exportálva: Export cél.house-curve.txt");
    expect(text("tgt-export-csv")).toBe("AutoEq (.csv)");
  });

  it("átnevezés, másolás és törlés megerősítéssel", async () => {
    saveTargetLibrary([libDoc("Eredeti", "unknown")]);
    await openLibrary();

    await click(q("tgt-rename"));
    const promptDialog = () => document.querySelector('[role="dialog"] form')?.closest('[role="dialog"]') ?? null;
    await waitFor(() => promptDialog() !== null, "átnevező ablak");
    const input = promptDialog()!.querySelector<HTMLInputElement>('input[type="text"]')!;
    expect(input.value).toBe("Eredeti");
    await setValue(input, "Átnevezett");
    await click(promptDialog()!.querySelector('button[type="submit"]'));
    expect(storedNames()).toEqual(["Átnevezett"]);
    expect(text("tgt-feedback")).toBe("Átnevezve: Átnevezett");

    await click(q("tgt-copy"));
    expect(storedNames()).toEqual(["Átnevezett", "Átnevezett (másolat)"]);
    expect(q<HTMLSelectElement>("tgt-lib-select")!.selectedOptions[0]!.textContent).toBe("Átnevezett (másolat)");

    await click(q("tgt-delete"));
    await waitFor(() => document.querySelector('[role="alertdialog"]') !== null, "megerősítés");
    expect(document.querySelector('[role="alertdialog"]')!.textContent).toContain("„Átnevezett (másolat)” végleg törlődik");
    // Mégse: semmi nem törlődik.
    await click(buttonByText(document.querySelector('[role="alertdialog"]')!, "Mégse"));
    expect(storedNames()).toHaveLength(2);
    await click(q("tgt-delete"));
    await waitFor(() => document.querySelector('[role="alertdialog"]') !== null, "megerősítés 2");
    await click(buttonByText(document.querySelector('[role="alertdialog"]')!, "Törlés"));
    expect(storedNames()).toEqual(["Átnevezett"]);
    expect(text("tgt-feedback")).toBe("Törölve: Átnevezett (másolat)");
  });

  it("mentetlen módosításnál másik görbére váltás előtt rákérdez", async () => {
    saveTargetLibrary([libDoc("Egy", "unknown"), libDoc("Kettő", "unknown")]);
    await openLibrary();
    await setValue(q<HTMLInputElement>("tgt-tilt"), "1");
    await setValue(q<HTMLSelectElement>("tgt-lib-select"), useTargetLibrary.getState().items[1]!.id);
    await waitFor(() => document.querySelector('[role="alertdialog"]') !== null, "kérdés");
    await click(buttonByText(document.querySelector('[role="alertdialog"]')!, "Elvetés"));
    expect(q<HTMLSelectElement>("tgt-lib-select")!.selectedOptions[0]!.textContent).toBe("Kettő");
    expect(q<HTMLInputElement>("tgt-tilt")!.value).toBe("0");
  });

  it("betelt tár: igaz hibaüzenet, semmi nem íródik felül", async () => {
    const many = Array.from({ length: TARGET_LIBRARY_MAX_ITEMS }, (_, i) => createTargetDoc({ name: `g${i}` }));
    expect(saveTargetLibrary(many).ok).toBe(true);
    const before = localStorage.getItem(TARGET_LIBRARY_KEY);
    await openLibrary();
    await click(q("tgt-new"));
    await click(q("tgt-save"));
    expect(q("tgt-feedback")!.getAttribute("role")).toBe("alert");
    expect(text("tgt-feedback")).toBe("A tárban legfeljebb 200 célgörbe lehet. Semmi nem lett mentve.");
    expect(localStorage.getItem(TARGET_LIBRARY_KEY)).toBe(before);
  });
});

describe("saját célgörbék az igazítás célgörbe-választójában", { timeout: 120000 }, () => {
  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", sampleRate: null, outputRate: null });
    useSystemStore.setState({ activeModal: null, toasts: [], lastStatus: null });
    useDspStore.setState({ presetsDoc: { v: 1, active: null, presets: {} }, bands: [], bandsR: [], preamp: 0 });
    useTargetLibrary.setState({ loaded: false, items: [], unreadable: [], readOnly: false, problem: null, chars: 0 });
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
    fetchMock = vi.fn(async () => ({ ok: false, status: 599, text: async () => "" }) as Response);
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

  const targetSelect = () => q<HTMLSelectElement>("hpc-target-select")!;
  const targetValues = () => Array.from(targetSelect().options).map((o) => o.value);
  const computeCount = () => Number(q("hpc-result")?.getAttribute("data-compute-count") ?? 0);
  const idle = () => q("hpc-result") !== null && q("hpc-busy") === null;

  it("mérőfej szerint szűr, „minden” lehetőséggel; igazítás a saját görbével; szerkesztés az igazításból", async () => {
    const a = libDoc("Cél 5128", "5128");
    const b = libDoc("Cél GRAS", "gras");
    const c = libDoc("Cél bárhová", "unknown");
    saveTargetLibrary([a, b, c]);
    await openDialog();
    await click(q("btn-own-measurement"));
    await pickFile("hpc-file-L-input", [file("Fej L.txt", measTxt())]);
    await waitFor(() => (q("hpc-file-L-name")?.textContent ?? "").includes("Fej L.txt"), "mérés");

    // Ismeretlen mérőfej: minden saját görbe látszik.
    expect(targetValues()).toEqual(expect.arrayContaining([`lib:${a.id}`, `lib:${b.id}`, `lib:${c.id}`]));
    expect(q("hpc-target-lib-group")!.getAttribute("label")).toBe("Saját célgörbék");
    // GRAS: a GRAS-os és a mérőfejhez nem kötött; a „minden” jelölővel a többi is.
    await setValue(q<HTMLSelectElement>("hpc-rig-select"), "gras");
    expect(targetValues()).toContain(`lib:${b.id}`);
    expect(targetValues()).toContain(`lib:${c.id}`);
    expect(targetValues()).not.toContain(`lib:${a.id}`);
    await click(q("hpc-lib-all"));
    expect(targetValues()).toContain(`lib:${a.id}`);

    // Igazítás a saját görbével (hálózat nélkül). A mérőfejváltás az ajánlott letölthető célt választotta (ez a
    // meglévő viselkedés, a fetch itt hibát ad); a saját görbéhez már nem kell hálózat.
    fetchMock.mockClear();
    await setValue(targetSelect(), `lib:${b.id}`);
    await waitFor(() => computeCount() === 1 && idle(), "számítás");
    expect(text("hpc-src-target")).toBe("Célgörbe: Cél GRAS · saját tárból");
    expect(fetchMock).not.toHaveBeenCalled();

    // Szerkesztés az igazításból: az igazító panel rejtve, de csatolva marad.
    await click(q("hpc-open-editor"));
    expect(q("tgt-editor")).not.toBeNull();
    expect(q("hpc-panel")!.parentElement!.className).toContain("hidden");
    expect(q<HTMLSelectElement>("tgt-lib-select")!.selectedOptions[0]!.textContent).toBe("Cél GRAS");
    await setValue(q<HTMLInputElement>("tgt-tilt"), "-1");
    await click(q("tgt-save"));
    await click(q("tgt-back"));
    expect(q("tgt-editor")).toBeNull();
    expect(q("hpc-panel")!.parentElement!.className).not.toContain("hidden");
    expect(targetSelect().value).toBe(`lib:${b.id}`);
    // A módosított görbével újraszámol, a mérés megmaradt.
    await waitFor(() => computeCount() === 2 && idle(), "újraszámítás");
    expect(q("hpc-file-L-name")!.textContent).toContain("Fej L.txt");

    // Kiindulás a lapos célból: új saját görbe, mentés után ez lesz kiválasztva.
    await setValue(targetSelect(), FLAT_TARGET_ID);
    await waitFor(() => computeCount() === 3 && idle(), "lapos");
    await click(q("hpc-open-editor"));
    expect(text("tgt-status")).toBe("Nincs a tárban");
    expect(q<HTMLInputElement>("tgt-name")!.value).toBe("Lapos");
    expect(q<HTMLSelectElement>("tgt-rig")!.value).toBe("gras");
    await click(q("tgt-save"));
    await click(q("tgt-back"));
    const saved = useTargetLibrary.getState().items.find((d) => d.meta.name === "Lapos")!;
    expect(targetSelect().value).toBe(`lib:${saved.id}`);
  });

  it("a kiválasztott saját görbe törlése után nincs kiválasztott cél", async () => {
    const b = libDoc("Törlendő", "unknown");
    saveTargetLibrary([b]);
    await openDialog();
    await click(q("btn-own-measurement"));
    await setValue(targetSelect(), `lib:${b.id}`);
    expect(targetSelect().value).toBe(`lib:${b.id}`);
    await act(async () => {
      useTargetLibrary.getState().remove(b.id);
    });
    expect(targetSelect().value).toBe("");
  });
});
