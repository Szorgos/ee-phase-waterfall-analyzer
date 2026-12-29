/**
 * EQ-import követő javítások:
 * - a mappás (kötegelt) import a kihagyott sorokat darabszámmal és okkal jelzi (valódi ablak, valódi import_parser.js);
 * - az APO-export a 24/48 dB/okt-os (BWC) felül-/aluláteresztőt kaszkádolt HPQ/LPQ-sorokkal írja ki, ugyanúgy,
 *   mint a közös parser, és a visszaimport ugyanazt a választ adja;
 * - ami nem írható ki pontosan, azt az export megnevezi.
 * A fájlok kitaláltak; hálózati kérés nincs.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { createRequire } from "node:module";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { parseImportText } from "@/dsp/importApply";
import { apoBandLines, buildApoExport } from "@/dsp/presets";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { AqulifyImportApi } from "@/utils/sharedScripts";
import * as sharedScripts from "@/utils/sharedScripts";
import type { EqBandPayload } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const require = createRequire(import.meta.url);
type ParserExtra = AqulifyImportApi & {
  apoBandLines: (b: Record<string, unknown>) => { lines: string[]; exact: boolean };
  exportApoConfigDetailed: (c: Record<string, unknown>) => { text: string; inexact: unknown[] };
  EqBand: new (...a: number[]) => { evalGainDb: (f: number) => number };
};
const parser = require("../../import_parser.js") as ParserExtra;

const band = (p: Partial<EqBandPayload>): EqBandPayload => ({
  type: 1, mode: 6, slope: 0, freq: 1000, gain: 0, q: 0.7071, width: 4, ...p,
});

describe("APO-export: meredekség megőrzése", () => {
  it("a gui5 és a közös parser ugyanazokat a sorokat írja (APO, BWC 24/36/48, nem pontos módok)", () => {
    const cases: EqBandPayload[] = [
      band({ type: 2, mode: 6, freq: 30, q: 0.7071 }),
      band({ type: 2, mode: 2, slope: 1, freq: 80, q: 0 }),
      band({ type: 2, mode: 2, slope: 2, freq: 80, q: 0 }),
      band({ type: 4, mode: 2, slope: 3, freq: 12000, q: 0 }),
      band({ type: 2, mode: 0, slope: 1, freq: 80, q: 0.5 }),
      band({ type: 1, mode: 6, freq: 1000, gain: -3, q: 1.4 }),
    ];
    for (const b of cases) {
      expect(apoBandLines(b)).toEqual(parser.apoBandLines(b as unknown as Record<string, unknown>));
    }
    const hp24 = apoBandLines(cases[1]!);
    expect(hp24).toEqual({ lines: ["ON HPQ Fc 80.0 Hz Q 0.541196", "ON HPQ Fc 80.0 Hz Q 1.306563"], exact: true });
    expect(apoBandLines(cases[3]!).lines).toHaveLength(4);
    expect(apoBandLines(cases[4]!).exact).toBe(false);
  });

  it("oda-vissza: a 24, 36 és 48 dB-es sáv visszaimportálva egyetlen, azonos sáv; a fájl kaszkádja ugyanaz a görbe", () => {
    for (const slope of [1, 2, 3]) {
      for (const type of [2, 4]) {
        const orig = band({ type, mode: 2, slope, freq: type === 2 ? 80 : 6000, q: 0 });
        const res = buildApoExport({ preamp: -3, bands: [orig] });
        expect(res.inexact).toEqual([]);
        const back = parseImportText(res.text, parser);
        expect(back.skipped).toEqual([]);
        // A Butterworth-sorozat egy sávvá egyesül (egy sávhely)
        expect(back.bandsL).toHaveLength(1);
        expect(back.bandsL[0]).toMatchObject({ type, mode: 2, slope, q: 0 });
        expect(back.bandsL[0]!.freq).toBeCloseTo(orig.freq, 1);
        // A fájl sorai külön-külön (egyesítés nélkül, ahogy egy APO-lánc szólna): N/2 APO-sáv, és az összegük görbéje
        // ugyanaz, mint az eredeti BWC-sávé (a parser görbéje a motor rendjét követi)
        const lines = res.text.split("\n").filter((l) => /^Filter \d+: ON (HPQ|LPQ) /.test(l));
        expect(lines).toHaveLength(slope + 1);
        const cascade = lines.flatMap((l) => parseImportText(l, parser).bandsL);
        expect(cascade.every((b) => b.type === type && b.mode === 6)).toBe(true);
        const O = new parser.EqBand(orig.type, orig.freq, 0, orig.q, orig.slope, orig.mode);
        const parts = cascade.map((b) => new parser.EqBand(b.type, b.freq, 0, b.q, b.slope, b.mode));
        let maxDiff = 0;
        for (let i = 0; i <= 60; i++) {
          const f = 10 * Math.pow(2000, i / 60);
          const ref = O.evalGainDb(f);
          if (ref < -100) continue; // a parser görbéje −120 dB-nél le van vágva
          const sum = parts.reduce((s, p) => s + p.evalGainDb(f), 0);
          maxDiff = Math.max(maxDiff, Math.abs(sum - ref));
        }
        expect(maxDiff).toBeLessThan(0.01);
      }
    }
  });

  it("a pontosan nem kiírható felüláteresztőt (RLC mód) megnevezi; a csatornánkénti EQ-nál is", () => {
    const res = buildApoExport({
      preamp: 0,
      bands: [band({ type: 1, gain: 2 }), band({ type: 2, mode: 0, slope: 1, freq: 40, q: 0.5 })],
      bandsR: [band({ type: 2, mode: 2, slope: 1, freq: 40, q: 0 })],
      eqSplit: true,
    });
    expect(res.inexact).toEqual([{ channel: "L", index: 2, type: 2, freq: 40 }]);
    expect(res.text).toContain("Channel: R\nFilter 3: ON HPQ Fc 40.0 Hz Q 0.541196\nFilter 4: ON HPQ Fc 40.0 Hz Q 1.306563\n");
  });
});

describe("mappás import: a kihagyott sorok jelzése", { timeout: 60000 }, () => {
  let container: HTMLDivElement;
  let root: Root;
  const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
  const qa = (id: string) => Array.from(document.querySelectorAll(`[data-testid="${id}"]`)) as HTMLElement[];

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

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
    window.AqulifyImport = parser as unknown as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = [];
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
    useDspStore.setState({ presetsDoc: { version: 1, active: null, presets: {} }, bands: [], bandsR: [], preamp: 0 });
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  });

  afterEach(async () => {
    await act(async () => {
      root.unmount();
    });
    container.remove();
    document.body.innerHTML = "";
    vi.restoreAllMocks();
  });

  async function openManualWithFolder(files: File[]): Promise<void> {
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await act(async () => {
      q("import-tab-manual")!.click();
    });
    const input = q("manual-folder-input") as HTMLInputElement;
    expect(input).toBeTruthy();
    Object.defineProperty(input, "files", { value: files, configurable: true });
    await act(async () => {
      input.dispatchEvent(new Event("change", { bubbles: true }));
    });
  }

  const f = (name: string, body: string) => new File([body], name, { type: "text/plain" });

  it("a listában fájlonként, az import után összesítve: darabszám és az első ok (hu)", async () => {
    await openManualWithFolder([
      f("Elso.txt", "Preamp: -4 dB\nFilter 1: ON PK Fc 100 Hz Gain 3 dB Q 1\nFilter 2: ON LS 6dB Fc 80 Hz Gain 4 dB\n"),
      f("Masodik.txt", "Filter 1: ON PK Fc 2000 Hz Gain -2 dB Q 2\nFilter 2: ON HP 18 dB Fc 30 Hz\nFilter 3: ON HS 6dB Fc 9000 Hz Gain 2 dB\n"),
      f("Harmadik.txt", "Filter 1: ON PK Fc 300 Hz Gain 1 dB Q 1\n"),
    ]);
    await waitFor(() => qa("batch-item-skipped").length === 2, "kötegelt lista");
    const marks = qa("batch-item-skipped");
    expect(marks.map((m) => m.textContent)).toEqual([" · 1 sor kihagyva", " · 2 sor kihagyva"]);
    expect(marks[0]!.getAttribute("title")).toBe(
      "elsőfokú (6 dB/okt) polc nem támogatott: a motor csak másodfokú (12 dB/okt) polcot tud"
    );

    await act(async () => {
      q("btn-batch-import")!.click();
    });
    await waitFor(() => q("manual-feedback") !== null, "visszajelzés");
    const text = q("manual-feedback")!.textContent ?? "";
    expect(text).toContain("Importálva: 3 EQ-profil.");
    expect(text).toContain(
      " – 3 sor kihagyva (elsőfokú (6 dB/okt) polc nem támogatott: a motor csak másodfokú (12 dB/okt) polcot tud)"
    );
    const toasts = useSystemStore.getState().toasts;
    const last = toasts[toasts.length - 1];
    expect(last?.kind).toBe("warn");
    expect(last?.text).toBe(text);
  });

  it("ha egy fájl semmit nem ad, a „nincs importálható” üzenet is megmondja, mi maradt ki (en)", async () => {
    useAppStore.setState({ lang: "en" });
    await openManualWithFolder([
      f("CsakPolc.txt", "Filter 1: ON LS 6dB Fc 80 Hz Gain 4 dB\n"),
      f("CsakHP.txt", "Filter 1: ON HP 18 dB Fc 30 Hz\n"),
    ]);
    await waitFor(() => q("manual-feedback") !== null, "visszajelzés");
    const text = q("manual-feedback")!.textContent ?? "";
    expect(text).toContain(
      " – lines skipped: 2 (first-order (6 dB/oct) shelf is not supported: the engine only has second-order (12 dB/oct) shelves)"
    );
  });

  it("kézi profil létrehozása: betöltött import_parser.js mellett aktív, hiányzó fájlnál tiltott és okot ad", async () => {
    const sampleEq = "Preamp: -3 dB\nFilter 1: ON PK Fc 100 Hz Gain 3 dB Q 1\n";
    const setTextarea = async (el: HTMLTextAreaElement, val: string) => {
      const setter = Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, "value")!.set!;
      await act(async () => {
        setter.call(el, val);
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
    };

    // 1. Betöltött import_parser.js: a gomb aktív, és létrehozza a profilt
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await act(async () => {
      q("import-tab-manual")!.click();
    });
    const ta = q("manual-eq-textarea") as HTMLTextAreaElement;
    await setTextarea(ta, sampleEq);
    await waitFor(() => q("btn-manual-apply")?.getAttribute("aria-disabled") === null, "aktív gomb");
    await act(async () => {
      q("btn-manual-apply")!.click();
    });
    await waitFor(() => q("manual-feedback") !== null, "sikeres profil létrehozás");
    expect(q("manual-feedback")!.textContent).toContain("Preamp");

    // 2. Hiányzó import_parser.js: a gomb tiltott (ReasonButton), megmondja az okát, kattintásra nem tesz semmit
    await act(async () => {
      useSystemStore.setState({ activeModal: null });
    });
    const prevImport = window.AqulifyImport;
    delete (window as unknown as { AqulifyImport?: unknown }).AqulifyImport;
    vi.spyOn(sharedScripts, "ensureImportParserLoaded").mockResolvedValue(null);
    try {
      await act(async () => {
        useSystemStore.setState({ activeModal: "importAutoEq" });
      });
      await act(async () => {
        q("import-tab-manual")!.click();
      });
      const ta2 = q("manual-eq-textarea") as HTMLTextAreaElement;
      await setTextarea(ta2, sampleEq);
      await waitFor(
        () => q("btn-manual-apply")?.getAttribute("title") === "A profilfeldolgozó fájl (import_parser.js) nem töltődött be.",
        "hiányzó parser oka"
      );
      const btn = q("btn-manual-apply")!;
      expect(btn.getAttribute("aria-disabled")).toBe("true");
      const descId = btn.getAttribute("aria-describedby");
      expect(descId).toBeTruthy();
      expect(document.getElementById(descId!)?.textContent).toBe(
        "A profilfeldolgozó fájl (import_parser.js) nem töltődött be."
      );
      await act(async () => {
        btn.click();
      });
      expect(q("manual-feedback")).toBeNull();
    } finally {
      window.AqulifyImport = prevImport;
    }
  });
});
