/**
 * Jobb kézi import (A változat) tesztjei:
 * - REW-fejléc adatvédelme: a `*`, `#`, `//`, `;` sorokból semmi nem jut ki (elemző, DOM, localStorage, hibaüzenet);
 * - többoszlopos L/R fájl (tabulátoros, pontosvesszős tizedesvesszővel, fázisoszlop kihagyása);
 * - CSV oszlopfelismerés fejléc alapján és formátumfelismerés (csak tájékoztatásul, a mérőfej marad unknown);
 * - .xlsx fájl elutasítása „Mentsd CSV-be” üzenettel (mérés, célgörbe, szerkesztő);
 * - összecsukható útmutató (hu + en), új külső URL nélkül;
 * - `… Target.txt` import és `room` fajta tiltása a fejhallgatós úton.
 * Minden tesztadat saját készítésű (szintetikus); harmadik féltől származó fájl nincs benne.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { libraryTargetsForRig } from "@/components/dialogs/HeadphoneFitPanel";
import { FrParseError, parseFrequencyResponseDetailed } from "@/dsp/headphoneTarget";
import { readCurveFile, readMeasurementFile } from "@/dsp/ownMeasurement";
import {
  createTargetDoc,
  exportTarget,
  importTargetText,
  readTargetFile,
  TARGET_LIBRARY_KEY,
} from "@/dsp/targetLibrary";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const SECRET_PATH = "C:\\Users\\Valaki\\Documents\\SajatMeres\\titkos.mdat";
const SECRET_EMAIL = "valaki@example.invalid";
const SECRET_TOKEN = "TITKOS_FEJLEC_JELZO_9876";

const bump = (f: number, f0: number, g: number, w: number) => g * Math.exp(-Math.pow(Math.log2(f / f0) / w, 2));

function freqs(n = 20): number[] {
  return Array.from({ length: n }, (_, i) => Number((20 * Math.pow(1000, i / (n - 1))).toFixed(2)));
}

/** Szintetikus REW-export fejléccel, titkos útvonallal, e-mail-címmel és fázisoszloppal. */
function rewSample(): string {
  const header = [
    "* Measurement data measured by REW V5.30 (synthetic test)",
    `* File: ${SECRET_PATH}`,
    `* Contact: ${SECRET_EMAIL}`,
    `# Comment: ${SECRET_TOKEN}`,
    `// Note: ${SECRET_EMAIL}`,
    `; Semicolon comment: ${SECRET_PATH}`,
    "Freq(Hz) SPL(dB) Phase(degrees)",
  ];
  const rows = freqs(24).map((f, i) => `${f.toFixed(2)} ${(80 + Math.sin(i / 3) * 4).toFixed(2)} ${(-i * 7.5).toFixed(1)}`);
  return [...header, ...rows].join("\n");
}

/** Szintetikus squig-szerű tabulátoros L/R egy fájlban (szándékosan eltérő L és R). */
function tabLrSample(): string {
  const rows = ["Frequency\tLeft\tRight"];
  for (const f of freqs(20)) {
    const l = 75 + bump(f, 100, 6, 0.8);
    const r = 82 - bump(f, 3000, 7, 0.6);
    rows.push(`${f.toFixed(2)}\t${l.toFixed(3)}\t${r.toFixed(3)}`);
  }
  return rows.join("\n");
}

/** Szintetikus tabulátoros L/R + fázisoszlopok (a fázisnak ki kell maradnia). */
function tabLrPhaseSample(): string {
  const rows = ["Freq (Hz)\tLeft SPL (dB)\tLeft Phase (deg)\tRight SPL (dB)\tRight Phase (deg)"];
  for (const [i, f] of freqs(16).entries()) {
    const l = 70 + i * 0.5;
    const r = 90 - i * 0.5;
    const lp = -170 + i * 10;
    const rp = 175 - i * 12;
    rows.push(`${f.toFixed(2)}\t${l.toFixed(2)}\t${lp.toFixed(1)}\t${r.toFixed(2)}\t${rp.toFixed(1)}`);
  }
  return rows.join("\n");
}

/** Szintetikus pontosvesszős L/R tizedesvesszővel. */
function semicolonDecimalCommaLrSample(): string {
  const rows = ["Frekvencia;Bal;Jobb"];
  for (const [i, f] of freqs(15).entries()) {
    const l = (78.25 + i * 0.5).toFixed(2).replace(".", ",");
    const r = (65.75 - i * 0.25).toFixed(2).replace(".", ",");
    rows.push(`${f.toFixed(2).replace(".", ",")};${l};${r}`);
  }
  return rows.join("\n");
}

/** Szintetikus vesszős CSV, ahol a frekvencia és dB nem az első két oszlopban van. */
function csvReorderedSample(): string {
  const rows = ["index,Freq (Hz),Phase (deg),SPL (dB),note"];
  for (const [i, f] of freqs(14).entries()) {
    rows.push(`${i},${f.toFixed(2)},${(-i * 15).toFixed(1)},${(84 + i * 0.5).toFixed(2)},x`);
  }
  return rows.join("\n");
}

/** Szintetikus squig-szerű `… Target.txt` fájl. */
function targetTxtSample(): string {
  const rows = ["* synthetic target curve", "Freq(Hz)\tSPL(dB)"];
  for (const f of freqs(24)) {
    rows.push(`${f.toFixed(2)}\t${(bump(f, 80, 5, 1.1) + bump(f, 3000, 6, 0.8)).toFixed(3)}`);
  }
  return rows.join("\n");
}

const mkFile = (name: string, body: string, type = "text/plain") => new File([body], name, { type });

const q = <T extends Element = HTMLElement>(id: string) => document.querySelector(`[data-testid="${id}"]`) as T | null;

async function waitFor(check: () => boolean, what: string, timeoutMs = 15000): Promise<void> {
  const start = Date.now();
  for (;;) {
    if (check()) return;
    if (Date.now() - start > timeoutMs) throw new Error(`Időtúllépés: ${what}`);
    await act(async () => {
      await new Promise((r) => setTimeout(r, 25));
    });
  }
}

async function click(el: Element | null | undefined): Promise<void> {
  expect(el).toBeTruthy();
  await act(async () => {
    (el as HTMLElement).click();
  });
}

async function pick(inputTestId: string, files: File[]): Promise<void> {
  const input = q<HTMLInputElement>(inputTestId)!;
  expect(input).not.toBeNull();
  Object.defineProperty(input, "files", { value: files, configurable: true });
  await act(async () => {
    input.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

describe("kézi import A: elemző és adatvédelem", () => {
  it("REW-fejléc: formátum felismerve, de semmilyen útvonal/e-mail/komment nem jut ki", () => {
    const parsed = parseFrequencyResponseDetailed(rewSample());
    expect(parsed.format).toBe("rew_text");
    expect(parsed.right).toBeUndefined();
    expect(parsed.left.freq).toHaveLength(24);
    expect(parsed.left.db[0]).toBeCloseTo(80, 6);

    const serialized = JSON.stringify(parsed);
    expect(serialized).not.toContain(SECRET_PATH);
    expect(serialized).not.toContain("Valaki");
    expect(serialized).not.toContain(SECRET_EMAIL);
    expect(serialized).not.toContain("example.invalid");
    expect(serialized).not.toContain(SECRET_TOKEN);

    // Hibás sor esetében a hibaüzenetben sem jelenhet meg a fejléc vagy a hibás sor szövege
    const bad = rewSample() + `\n${SECRET_EMAIL} ${SECRET_PATH}\n`;
    try {
      parseFrequencyResponseDetailed(bad);
      throw new Error("hibát kellett volna dobnia");
    } catch (e) {
      expect(e).toBeInstanceOf(FrParseError);
      expect((e as Error).message).not.toContain(SECRET_EMAIL);
      expect((e as Error).message).not.toContain(SECRET_PATH);
    }
  });

  it("tabulátoros L/R egy fájlban: külön tölti be a bal és jobb csatornát (nincs csere)", () => {
    const parsed = parseFrequencyResponseDetailed(tabLrSample());
    expect(parsed.format).toBe("generic_text");
    expect(parsed.left.freq).toHaveLength(20);
    expect(parsed.right).toBeDefined();
    expect(parsed.right!.freq).toHaveLength(20);
    // 100 Hz körül L > 78 dB, 3 kHz körül R < 76 dB
    const i100 = parsed.left.freq.findIndex((f) => f >= 100);
    const i3k = parsed.left.freq.findIndex((f) => f >= 3000);
    expect(parsed.left.db[i100]!).toBeGreaterThan(79);
    expect(parsed.right!.db[i100]!).toBeGreaterThan(80);
    expect(parsed.left.db[i3k]!).toBeCloseTo(75, 0);
    expect(parsed.right!.db[i3k]!).toBeLessThan(77);
    expect(parsed.left.db[0]!).toBeLessThan(78);
    expect(parsed.right!.db[0]!).toBeGreaterThan(80);
  });

  it("fázisoszlopok kimaradnak L/R fájlnál is", () => {
    const parsed = parseFrequencyResponseDetailed(tabLrPhaseSample());
    expect(parsed.right).toBeDefined();
    expect(parsed.left.db[0]).toBeCloseTo(70, 6);
    expect(parsed.right!.db[0]).toBeCloseTo(90, 6);
    expect(parsed.left.db[15]).toBeCloseTo(77.5, 6);
    expect(parsed.right!.db[15]).toBeCloseTo(82.5, 6);
    // Egyetlen dB érték sem eshet a fázistartományba (±170)
    expect(parsed.left.db.every((v) => v >= 60 && v <= 95)).toBe(true);
    expect(parsed.right!.db.every((v) => v >= 60 && v <= 95)).toBe(true);
  });

  it("pontosvesszős L/R fájl tizedesvesszővel", () => {
    const parsed = parseFrequencyResponseDetailed(semicolonDecimalCommaLrSample());
    expect(parsed.format).toBe("csv");
    expect(parsed.right).toBeDefined();
    expect(parsed.left.freq[0]).toBeCloseTo(20, 2);
    expect(parsed.left.db[0]).toBeCloseTo(78.25, 6);
    expect(parsed.right!.db[0]).toBeCloseTo(65.75, 6);
    expect(parsed.left.db[1]).toBeCloseTo(78.75, 6);
    expect(parsed.right!.db[1]).toBeCloseTo(65.5, 6);
  });

  it("vesszős CSV: frekvencia és dB oszlop felismerése fejléc alapján, fázis kihagyva", () => {
    const parsed = parseFrequencyResponseDetailed(csvReorderedSample());
    expect(parsed.format).toBe("csv");
    expect(parsed.right).toBeUndefined();
    expect(parsed.left.freq).toHaveLength(14);
    expect(parsed.left.freq[0]).toBeCloseTo(20, 2);
    expect(parsed.left.db[0]).toBeCloseTo(84, 6);
    expect(parsed.left.db[1]).toBeCloseTo(84.5, 6);
  });

  it("AutoEq CSV formátumfelismerése", () => {
    const csv = ["frequency,raw,target", ...freqs(12).map((f, i) => `${f},${i * 0.5},0`)].join("\n");
    const parsed = parseFrequencyResponseDetailed(csv);
    expect(parsed.format).toBe("autoeq_csv");
    expect(parsed.right).toBeUndefined();
    expect(parsed.left.db[2]).toBeCloseTo(1, 6);
  });

  it(".xlsx fájl elutasítása olvasható hibakóddal (mérés, görbe, célgörbe)", async () => {
    const xlsx = mkFile("meres.xlsx", "PK\x03\x04fake", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
    expect(await readMeasurementFile(xlsx)).toEqual({
      ok: false,
      error: { fileName: "meres.xlsx", code: "xlsx_unsupported" },
    });
    expect(await readCurveFile(xlsx)).toEqual({
      ok: false,
      error: { fileName: "meres.xlsx", code: "xlsx_unsupported" },
    });
    expect(await readTargetFile(xlsx, "1k")).toEqual({
      ok: false,
      error: { fileName: "meres.xlsx", code: "xlsx_unsupported" },
    });
  });

  it("libraryTargetsForRig mindig kiszűri a room típusú célgörbéket", () => {
    const hp = createTargetDoc({ name: "HP cél", kind: "headphone", rig: "unknown", form: "over-ear" });
    const iem = createTargetDoc({ name: "IEM cél", kind: "iem", rig: "711", form: "in-ear" });
    const room = createTargetDoc({ name: "Szobacél", kind: "room", rig: "unknown", form: "unknown" });

    expect(libraryTargetsForRig([hp, iem, room], "unknown", true).map((d) => d.meta.name)).toEqual(["HP cél", "IEM cél"]);
    expect(libraryTargetsForRig([hp, iem, room], "711", false).map((d) => d.meta.name)).toEqual(["HP cél", "IEM cél"]);
    expect(libraryTargetsForRig([hp, iem, room], "gras", false).map((d) => d.meta.name)).toEqual(["HP cél"]);
  });

  it("… Target.txt beolvasható a meglévő saját-cél import úton", () => {
    const res = importTargetText(targetTxtSample(), "Sajat IEM Target.txt", "1k");
    expect(res.ok).toBe(true);
    if (!res.ok) return;
    expect(res.doc.meta.name).toBe("Sajat IEM Target");
    expect(res.doc.base?.freq).toHaveLength(24);
  });
});

describe("kézi import A: valódi felületi ellenőrzések", { timeout: 60000 }, () => {
  let container: HTMLDivElement;
  let root: Root;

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
    vi.stubGlobal("fetch", vi.fn(async () => ({ ok: false, status: 599, text: async () => "" }) as Response));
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

  it("REW-fejléc nem kerül se a DOM-ba, se a localStorage-ba; a mérőfej unknown marad", async () => {
    await openOwn();
    await pick("hpc-file-L-input", [mkFile("rew_minta.txt", rewSample())]);
    await waitFor(() => (q("hpc-detected-format")?.textContent ?? "").includes("REW-export"), "REW formátum");

    expect(q<HTMLSelectElement>("hpc-rig-select")!.value).toBe("unknown");
    const domText = document.body.textContent ?? "";
    const storageDump = JSON.stringify(localStorage);
    expect(domText).not.toContain(SECRET_PATH);
    expect(domText).not.toContain("Valaki");
    expect(domText).not.toContain(SECRET_EMAIL);
    expect(domText).not.toContain(SECRET_TOKEN);
    expect(storageDump).not.toContain(SECRET_PATH);
    expect(storageDump).not.toContain(SECRET_EMAIL);
    expect(storageDump).not.toContain(SECRET_TOKEN);
  });

  it("egyetlen L/R tabulátoros fájl mindkét csatornát betölti", async () => {
    await openOwn();
    await pick("hpc-file-L-input", [mkFile("ket_csatorna.txt", tabLrSample())]);
    await waitFor(() => q("hpc-loaded-lr-single") !== null, "L/R betöltve");
    expect(q("hpc-file-L-name")!.textContent).toContain("ket_csatorna.txt");
    expect(q("hpc-file-R-name")!.textContent).toContain("ket_csatorna.txt");
    expect(q("hpc-mode-split")).not.toBeNull();
  });

  it(".xlsx választásnál a felület „Mentsd CSV-be” üzenetet ad", async () => {
    await openOwn();
    await pick("hpc-file-L-input", [mkFile("adat.xlsx", "PK\x03\x04fake")]);
    await waitFor(() => q("hpc-error-file-L") !== null, "xlsx hiba");
    expect(q("hpc-error-file-L")!.textContent).toContain("Mentsd CSV-be, és azt töltsd be.");
  });

  it("összecsukható útmutató magyarul és angolul, új külső link nélkül", async () => {
    await openOwn();
    const guide = q("hpc-own-guide")!;
    expect(guide).not.toBeNull();
    const details = guide.querySelector("details")!;
    expect(details.open).toBe(false);
    expect(guide.querySelector("a")).toBeNull();
    expect(guide.textContent).toContain("Útmutató: saját mérési fájl mentése");
    expect(guide.textContent).toContain("További mérések a forrás oldalán");

    await act(async () => {
      useAppStore.setState({ lang: "en" });
    });
    expect(guide.textContent).toContain("Guide: saving a measurement file");
    expect(guide.textContent).toContain("More measurements on the source site");
  });

  it("célgörbe-szerkesztő: új görbénél nincs `room`; room JSON import → mentés → kind marad `room`, fejhallgatós listában nincs", async () => {
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await click(q("btn-target-library"));

    // Új célgörbénél a fajtaválasztóban nincs `room` opció.
    const kindSelect = q<HTMLSelectElement>("tgt-kind")!;
    expect(kindSelect).not.toBeNull();
    const values = Array.from(kindSelect.options).map((o) => o.value);
    expect(values).toEqual(["headphone", "iem"]);
    expect(values).not.toContain("room");

    // Valódi room típusú JSON exportálása és beimportálása a szerkesztőbe.
    const roomDoc = createTargetDoc({ name: "Saját import szobacél", kind: "room", form: "unknown" });
    const exported = exportTarget(roomDoc, "json");
    await pick("tgt-import-input", [mkFile(exported.fileName, exported.text, "application/json")]);
    await waitFor(() => q("tgt-room-warning") !== null, "szobacél felirat");

    // A fajtaválasztó helyett írásvédett felirat jelenik meg (`(room)` belső szó nélkül), hu és en nyelven.
    expect(q("tgt-kind")).toBeNull();
    expect(q("tgt-room-warning")!.textContent).toBe(
      "Szobacél – csak a szobamérésnél és az EQ célgörbe-választójában jelenik meg."
    );
    expect(q("tgt-room-warning")!.textContent).not.toContain("(room)");

    await act(async () => {
      useAppStore.setState({ lang: "en" });
    });
    expect(q("tgt-room-warning")!.textContent).toBe(
      "Room target – shown only in room measurement and in the EQ target selector."
    );
    expect(q("tgt-room-warning")!.textContent).not.toContain("(room)");

    await act(async () => {
      useAppStore.setState({ lang: "hu" });
    });

    // A mentés gomb engedélyezett, és a dokumentum `room` fajtával kerül a tárba.
    const saveBtn = q<HTMLButtonElement>("tgt-save")!;
    expect(saveBtn.disabled).toBe(false);
    await click(saveBtn);
    await waitFor(() => (q("tgt-feedback")?.textContent ?? "").includes("Mentve a tárba"), "szobacél mentve");

    const stored = JSON.parse(localStorage.getItem(TARGET_LIBRARY_KEY) ?? '{"items":[]}') as {
      items: Array<{ id: string; meta: { name: string; kind?: string } }>;
    };
    const savedRoom = stored.items.find((d) => d.meta.name === "Saját import szobacél");
    expect(savedRoom).toBeDefined();
    expect(savedRoom!.meta.kind).toBe("room");

    // A fejhallgatós célgörbe-választóban nem jelenik meg (sem a segédfüggvényben, sem a DOM selectben).
    await click(q("tgt-back"));
    await click(q("btn-own-measurement"));
    const targetOpts = Array.from(q<HTMLSelectElement>("hpc-target-select")!.options).map((o) => o.value);
    expect(targetOpts).not.toContain(`lib:${savedRoom!.id}`);
    expect(libraryTargetsForRig(useTargetLibrary.getState().items, "unknown", true)).toEqual([]);
  });
});
