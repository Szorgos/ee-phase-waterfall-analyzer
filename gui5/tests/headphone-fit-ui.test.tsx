/**
 * A fejhallgató-korrekció felülete a valódi import ablakkal, store-okkal, illesztővel és alkalmazási úttal.
 * A mérés és a célgörbe itt kitalált (szintetikus) adat, a modellek nevei is; a `fetch` helyettesítve van, hálózati
 * kérés nem történik. A jsdom nem ad `Worker`-t, így az illesztés a futtató fő szálas útján fut (a Worker-út és a
 * visszaesés külön teszt hamis `Worker`-rel).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { parseAutoEqCsv } from "@/dsp/headphoneTarget";
import { HpFitRunner } from "@/dsp/hpFitRunner";
import { computeHeadphoneCorrection, type HeadphoneCorrectionInput } from "@/dsp/peqFit";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const OVER = { name: "Teszt Fej", path: "oratory1990/over-ear/Teszt%20Fej", source: "oratory1990" };
const CRIN = { name: "Teszt IEM", path: "crinacle/711%20in-ear/Teszt%20IEM", source: "crinacle on 711" };
const UNKNOWN = { name: "Teszt Ismeretlen", path: "Kazi/in-ear/Teszt%20Ismeretlen", source: "Kazi" };
const TARGET_NAME = "Harman over-ear 2018";

/** Szintetikus görbe AutoEq-CSV formában. */
function csv(db: (f: number) => number): string {
  const rows = ["frequency,raw"];
  for (let i = 0; i <= 120; i++) {
    const f = 20 * Math.pow(1000, i / 120);
    rows.push(`${f.toFixed(2)},${db(f).toFixed(3)}`);
  }
  return rows.join("\n");
}
const bump = (f: number, f0: number, g: number, w: number) => g * Math.exp(-Math.pow(Math.log2(f / f0) / w, 2));
const MEAS_CSV = csv((f) => bump(f, 120, 5, 1) - bump(f, 3000, 6, 0.6) + bump(f, 7000, 3, 0.4));
const TARGET_CSV = csv((f) => bump(f, 60, 3, 1.2) + bump(f, 3000, 4, 0.9));

function okFetch() {
  return vi.fn(async (url: string) => {
    const body = url.includes("/targets/") ? TARGET_CSV : MEAS_CSV;
    return { ok: true, status: 200, text: async () => body } as Response;
  });
}

let container: HTMLDivElement;
let root: Root;
let sent: Array<Record<string, unknown>>;

const q = <T extends Element = HTMLElement>(testId: string) => document.querySelector<T & Element>(`[data-testid="${testId}"]`) as T | null;
const qa = (testId: string) => Array.from(document.querySelectorAll<HTMLElement>(`[data-testid="${testId}"]`));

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

const computeCount = () => Number(q("hpc-result")?.getAttribute("data-compute-count") ?? 0);
const idle = () => q("hpc-result") !== null && q("hpc-busy") === null;

async function openDialog(): Promise<void> {
  await act(async () => {
    root.render(<ImportAutoEqDialog />);
  });
  await act(async () => {
    useSystemStore.setState({ activeModal: "importAutoEq" });
  });
  await waitFor(() => qa("autoeq-row").length === 3, "találatlista");
}

function rowOf(name: string): HTMLElement {
  const row = qa("autoeq-row").find((r) => r.textContent?.includes(name));
  expect(row).toBeTruthy();
  return row!;
}

async function openFit(name: string): Promise<void> {
  await click(rowOf(name).querySelector('[data-testid="btn-autoeq-fit"]'));
}

function expectedInput(bassDb: number): HeadphoneCorrectionInput {
  return {
    measurement: { L: parseAutoEqCsv(MEAS_CSV) },
    baseTarget: parseAutoEqCsv(TARGET_CSV),
    composite: {
      tiltDbPerOct: 0,
      bassShelf: { gainDb: bassDb, freqHz: 105, q: 0.7 },
      trebleShelf: { gainDb: 0, freqHz: 10000, q: 0.7 },
    },
    sampleRate: 48000,
    form: "over-ear",
    channelMode: "average",
  };
}

describe("fejhallgató-korrekció felülete", { timeout: 60000 }, () => {
  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
    window.AqulifyImport = {} as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = [OVER, CRIN, UNKNOWN];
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

  it("crinacle-elemnél tiltott az igazítás, jelvény és magyarázat látszik; a kész EQ betöltése marad", async () => {
    const fetchMock = okFetch();
    vi.stubGlobal("fetch", fetchMock);
    await openDialog();

    const crin = rowOf(CRIN.name);
    const crinFitBtn = crin.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-fit"]');
    expect(crinFitBtn).not.toBeNull();
    expect(crinFitBtn!.disabled).toBe(true);
    expect(crinFitBtn!.getAttribute("title")).toContain("nincs nyers adat");
    expect(crin.querySelector('[data-testid="autoeq-eqonly-badge"]')?.textContent).toBe("csak kész EQ");
    expect(crin.querySelector('[data-testid="autoeq-noraw-note"]')?.textContent).toContain("nincs nyers adat");
    expect(crin.querySelector('[data-testid="btn-autoeq-load"]')).not.toBeNull();

    const over = rowOf(OVER.name);
    const overFitBtn = over.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-fit"]');
    expect(overFitBtn).not.toBeNull();
    expect(overFitBtn!.disabled).toBe(false);
    expect(over.querySelector('[data-testid="autoeq-eqonly-badge"]')).toBeNull();
    expect(over.querySelector('[data-testid="autoeq-noraw-note"]')).toBeNull();
    // A lista megnyitása önmagában nem tölt le semmit.
    expect(fetchMock).not.toHaveBeenCalled();
  });

  it("csúszkára új számítás indul, és más sávok jönnek ki", async () => {
    vi.stubGlobal("fetch", okFetch());
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "első számítás");
    expect(q<HTMLSelectElement>("hpc-target-select")!.value).toBe(TARGET_NAME);
    const before = q("hpc-chart")!.querySelector('[data-series="target"]')!.getAttribute("d");
    expect(q("hpc-rate")!.textContent).toContain("48 kHz-re");

    await setValue(q<HTMLInputElement>("hpc-bass"), "4");
    await waitFor(() => computeCount() === 2 && idle(), "második számítás");
    const after = q("hpc-chart")!.querySelector('[data-series="target"]')!.getAttribute("d");
    expect(after).not.toBe(before);

    await click(q("hpc-reset"));
    await waitFor(() => computeCount() === 3 && idle(), "visszaállítás utáni számítás");
    expect(q<HTMLInputElement>("hpc-bass")!.value).toBe("0");
    expect(q("hpc-chart")!.querySelector('[data-series="target"]')!.getAttribute("d")).toBe(before);

    // Egycsatornás mérésnél a figyelmeztetés nem nevez meg csatornát.
    await setValue(q<HTMLInputElement>("hpc-bass"), "12");
    await waitFor(() => computeCount() === 4 && idle(), "számítás erős mélyemeléssel");
    const warnings = Array.from(q("hpc-warnings")!.querySelectorAll("li")).map((li) => li.textContent ?? "");
    expect(warnings.length).toBeGreaterThan(0);
    for (const w of warnings) expect(w.startsWith("Bal:")).toBe(false);
    expect(q("hpc-result")!.getAttribute("data-via")).toBe("main");
  });

  it("az alkalmazás a valódi illesztés sávjait küldi set_eq-ben, és elmenti a profilt", async () => {
    vi.stubGlobal("fetch", okFetch());
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "első számítás");
    await setValue(q<HTMLInputElement>("hpc-bass"), "3");
    await waitFor(() => computeCount() === 2 && idle(), "második számítás");

    sent.length = 0;
    await click(q("hpc-apply"));
    await waitFor(() => q("hpc-feedback") !== null, "visszajelzés");

    const expected = computeHeadphoneCorrection(expectedInput(3));
    const pre = expected.preamp.peakDb > 0.05 ? expected.preamp.recommendedPreamp : 0;
    const setEq = sent.find((m) => m.type === "set_eq")!;
    expect(setEq.bands).toEqual(expected.bands);
    expect(setEq.preamp).toBe(pre);
    expect(setEq.split).toBe(0);
    expect(sent.some((m) => m.type === "set_limiter")).toBe(true);

    const name = `${OVER.name} (${OVER.source}) · ${TARGET_NAME} · hangolt`;
    const save = sent.find((m) => m.type === "save_presets")!;
    const doc = JSON.parse(save.data as string) as { active: string; presets: Record<string, { bands: unknown; kind: string }> };
    expect(doc.active).toBe(name);
    expect(doc.presets[name]!.kind).toBe("autoeq");
    expect(doc.presets[name]!.bands).toEqual(expected.bands);
    expect(q("hpc-feedback")!.getAttribute("role")).toBe("status");
    expect(q("hpc-feedback")!.textContent).toContain(name);
  });

  it("azonos nevű, eltérő profilt nem ír felül: sorszámos nevet kap", async () => {
    vi.stubGlobal("fetch", okFetch());
    const name = `${OVER.name} (${OVER.source}) · ${TARGET_NAME}`;
    const mine = { kind: "autoeq" as const, bands: [], preamp: -1, eqMode: 0 };
    useDspStore.setState({ presetsDoc: { v: 1, active: null, presets: { [name]: mine } } });
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "számítás");
    await click(q("hpc-apply"));
    await waitFor(() => q("hpc-feedback") !== null, "visszajelzés");

    const presets = useDspStore.getState().presetsDoc.presets;
    expect(presets[name]).toEqual(mine);
    expect(presets[`${name} (2)`]).toBeDefined();
  });

  it("motorkapcsolat nélkül nem küld semmit, és az alkalmazás gomb tiltott", async () => {
    vi.stubGlobal("fetch", okFetch());
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "számítás");
    await act(async () => {
      useAppStore.setState({ connectionPhase: "disconnected" });
    });
    sent.length = 0;
    expect(q<HTMLButtonElement>("hpc-apply")!.disabled).toBe(true);
    expect(sent).toHaveLength(0);
  });

  it("hálózati hibánál igaz hibaüzenet jelenik meg, és az Újrapróbálás újra letölt", async () => {
    let down = true;
    const good = okFetch();
    const fetchMock = vi.fn(async (url: string) => {
      if (down) throw new TypeError("Failed to fetch");
      return good(url);
    });
    vi.stubGlobal("fetch", fetchMock);
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => q("hpc-error-meas") !== null && q("hpc-error-target") !== null, "hibaüzenet");
    expect(q("hpc-error-meas")!.getAttribute("role")).toBe("alert");
    expect(q("hpc-error-meas")!.textContent).toContain("Nem sikerült letölteni");
    expect(q("hpc-result")).toBeNull();
    expect(q<HTMLButtonElement>("hpc-apply")!.disabled).toBe(true);
    // Sikertelen letöltés után semmi nem állíthatja, hogy számolás vagy betöltés folyik.
    expect(q("hpc-panel")!.textContent).not.toContain("Számolás");
    expect(q("hpc-busy")).toBeNull();

    down = false;
    await click(q("hpc-error-meas")!.querySelector("button"));
    await click(q("hpc-error-target")!.querySelector("button"));
    await waitFor(() => idle(), "számítás az újrapróbálás után");
    expect(q("hpc-error-meas")).toBeNull();
    expect(q("hpc-error-target")).toBeNull();
  });

  it("HTTP-hibánál a státuszkód is látszik", async () => {
    vi.stubGlobal("fetch", vi.fn(async () => ({ ok: false, status: 503, text: async () => "" }) as Response));
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => q("hpc-error-meas") !== null, "hibaüzenet");
    expect(q("hpc-error-meas")!.textContent).toContain("503");
  });

  it("másodszorra a helyi másolatból megy, hálózat nélkül, és ezt ki is írja", async () => {
    const first = okFetch();
    vi.stubGlobal("fetch", first);
    await openDialog();
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "első számítás");
    expect(first).toHaveBeenCalledTimes(2);
    expect(q("hpc-src-meas")!.textContent).toContain("most letöltve");

    await click(q("hpc-back"));
    const offline = vi.fn(async () => {
      throw new TypeError("Failed to fetch");
    });
    vi.stubGlobal("fetch", offline);
    await openFit(OVER.name);
    await waitFor(() => computeCount() === 1 && idle(), "számítás a másolatból");
    expect(offline).not.toHaveBeenCalled();
    expect(q("hpc-src-meas")!.textContent).toContain("helyi másolat");
    expect(q("hpc-src-target")!.textContent).toContain("helyi másolat");
    expect(q("hpc-error-meas")).toBeNull();
  });

  it("ismeretlen mérőfejnél a felhasználó választ célgörbét; addig nincs számítás", async () => {
    const fetchMock = okFetch();
    vi.stubGlobal("fetch", fetchMock);
    await openDialog();
    await openFit(UNKNOWN.name);
    const select = () => q<HTMLSelectElement>("hpc-target-select")!;
    await waitFor(() => q("hpc-src-meas")!.textContent!.includes("most letöltve"), "mérés letöltve");
    expect(select().value).toBe("");
    expect(q("hpc-result")).toBeNull();
    expect(fetchMock).toHaveBeenCalledTimes(1);

    await setValue(select(), "flat");
    await waitFor(() => computeCount() === 1 && idle(), "számítás lapos céllal");
    expect(fetchMock).toHaveBeenCalledTimes(1);
  });
});

describe("HpFitRunner: Worker és visszaesés", { timeout: 60000 }, () => {
  afterEach(() => {
    vi.unstubAllGlobals();
  });

  const input: HeadphoneCorrectionInput = { ...expectedInput(0), constraints: { maxPeaks: 1 }, pointsPerOctave: 6 };

  it("működő Workernél a Worker eredményét adja", async () => {
    class FakeWorker {
      onmessage: ((ev: { data: unknown }) => void) | null = null;
      onerror: (() => void) | null = null;
      onmessageerror: (() => void) | null = null;
      postMessage(msg: { id: number; input: HeadphoneCorrectionInput }) {
        setTimeout(() => this.onmessage?.({ data: { id: msg.id, ok: true, result: computeHeadphoneCorrection(msg.input) } }), 0);
      }
      terminate() {}
    }
    vi.stubGlobal("Worker", FakeWorker);
    const o = await new HpFitRunner().run(input);
    expect(o.ok && o.via).toBe("worker");
  });

  it("ha a Worker hibát jelez (pl. file:// alatt nem indul), a fő szálon számol", async () => {
    class BrokenWorker {
      onmessage: unknown = null;
      onerror: (() => void) | null = null;
      onmessageerror: (() => void) | null = null;
      postMessage() {
        setTimeout(() => this.onerror?.(), 0);
      }
      terminate() {}
    }
    vi.stubGlobal("Worker", BrokenWorker);
    const runner = new HpFitRunner();
    const o = await runner.run(input);
    expect(o.ok && o.via).toBe("main");
    expect(runner.mode).toBe("main");
    if (o.ok) expect(o.result.bands).toEqual(computeHeadphoneCorrection(input).bands);
  });
});
