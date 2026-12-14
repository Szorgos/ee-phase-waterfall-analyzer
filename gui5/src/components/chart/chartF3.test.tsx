/**
 * N1 + N2: hangjegy a kurzornál, sávnevek csíkja, a grafikon mentése képként és a mentés útja. A valódi
 * `MeasureChart` fut jsdom-ban; a vászon helyén naplózó álkontextus van (a rajzhívásokat vizsgáljuk).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import en from "../../../../i18n/gui/en.json";
import hu from "../../../../i18n/gui/hu.json";
import { bandsInRange } from "@/components/chart/bandStrip";
import { dbDecadePlotHeight, wrapText } from "@/components/chart/chartImage";
import type { ChartSeries } from "@/components/chart/chartModel";
import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { MeasureChart, PAD } from "@/components/chart/MeasureChart";
import { formatNote, noteAt } from "@/dsp/musicNote";
import { triggerTextDownload } from "@/dsp/presets";
import { useAppStore } from "@/store/appStore";
import { saveBlob } from "@/utils/saveFile";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

interface Call {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
}
let calls: Call[] = [];

function fakeContext(canvas: HTMLCanvasElement) {
  const state: Record<string, unknown> = {};
  return new Proxy(state, {
    get(target, prop: string) {
      if (prop in target) return target[prop];
      return (...args: unknown[]) => {
        calls.push({ canvas, op: prop, args });
        return prop === "measureText" ? { width: String(args[0]).length * 6 } : undefined;
      };
    },
  });
}

const texts = (canvas?: HTMLCanvasElement) =>
  calls.filter((c) => c.op === "fillText" && (!canvas || c.canvas === canvas)).map((c) => String(c.args[0]));

const SERIES: ChartSeries[] = [
  { id: "a", label: "#1 · mért", colorIndex: 0, kind: "measured", x: [20, 200, 2000, 20000], y: [0, 3, -3, 0] },
  { id: "b", label: "#2 · cél", colorIndex: 1, kind: "target", x: [20, 20000], y: [0, 0] },
];

let host: HTMLDivElement;
let root: Root;
let savedBlobs: Blob[] = [];
let imageCanvas: HTMLCanvasElement | null = null;

const q = <E extends Element = HTMLElement>(id: string) => document.querySelector<E & HTMLElement>(`[data-testid="${id}"]`);
const click = async (id: string) => {
  const el = q(id);
  if (!el) throw new Error(`nincs elem: ${id}`);
  await act(async () => el.click());
};
const flush = () => act(async () => new Promise((r) => setTimeout(r, 20)));

async function render(props: Partial<Parameters<typeof MeasureChart>[0]> = {}) {
  await act(async () => {
    root.render(
      <MeasureChart
        testId="c"
        label="Próba"
        xAxis={{ kind: "logFreq", title: "Hz", domain: [20, 20000] }}
        yAxis={{ title: "dB", unit: "dB", range: [-24, 24], decimals: 1 }}
        series={SERIES}
        exportName="aq_proba"
        {...props}
      />
    );
  });
}

beforeEach(() => {
  calls = [];
  savedBlobs = [];
  imageCanvas = null;
  localStorage.clear();
  useChartPrefs.setState({ hidden: {}, table: {}, cursor: readCursorPrefs() });
  useAppStore.setState({ lang: "hu" });
  window.AQ_I18N = { hu, en } as unknown as typeof window.AQ_I18N;
  vi.stubGlobal(
    "ResizeObserver",
    class {
      observe() {}
      disconnect() {}
    }
  );
  vi.stubGlobal("matchMedia", (query: string) => ({
    matches: false,
    media: query,
    addEventListener() {},
    removeEventListener() {},
    addListener() {},
    removeListener() {},
  }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  HTMLCanvasElement.prototype.toBlob = function (cb: BlobCallback, type?: string) {
    imageCanvas = this;
    cb(new Blob(["png"], { type: type ?? "image/png" }));
  };
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0, y: 0, left: 0, top: 0, right: 700, bottom: 300, width: 700, height: 300, toJSON: () => ({}),
  } as DOMRect);
  URL.createObjectURL = (b: Blob | MediaSource) => {
    savedBlobs.push(b as Blob);
    return "blob:proba";
  };
  URL.revokeObjectURL = () => {};
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {});
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(async () => {
  await act(async () => root.unmount());
  host.remove();
  delete window.aetherSaveFile;
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

describe("hangjegy", () => {
  it("a hang, az oktáv és a cent-eltérés", () => {
    expect(noteAt(440, 440, "b")).toEqual({ name: "A", octave: 4, cents: 0 });
    const c4 = noteAt(261.63, 440, "b")!;
    expect([c4.name, c4.octave]).toEqual(["C", 4]);
    expect(Math.abs(c4.cents)).toBeLessThanOrEqual(1);
    expect(noteAt(432, 432, "b")).toEqual({ name: "A", octave: 4, cents: 0 });
    expect(formatNote(110, 440, "h")).toBe("A2 (0 cent)");
    expect(formatNote(1000, 440, "h")).toBe("H5 (+21 cent)");
    expect(formatNote(1000, 440, "b")).toBe("B5 (+21 cent)");
    expect(formatNote(0, 440, "b")).toBe("");
  });

  it("a kurzorsorban látszik; magyarul H, angolul B; kapcsolóval átváltható, kikapcsolható, megmarad", async () => {
    await render();
    expect(q("c-cursor-x")!.textContent).toBe("Kurzor 1,00 kHz · H5 (+21 cent)");
    await act(async () => useAppStore.setState({ lang: "en" }));
    expect(q("c-cursor-x")!.textContent).toBe("Cursor 1.00 kHz · B5 (+21 cent)");
    await click("c-cursor-toggle");
    await click("c-notation-h");
    expect(q("c-cursor-x")!.textContent).toContain("H5");
    expect(readCursorPrefs().notation).toBe("h");
    await click("c-note-on");
    expect(q("c-cursor-x")!.textContent).toBe("Cursor 1.00 kHz");
    expect(readCursorPrefs().noteOn).toBe(false);
  });

  it("időtengelyen nincs hangjegy, sávcsík és beállítás", async () => {
    await render({
      xAxis: { kind: "linTime", title: "ms" },
      series: [{ id: "a", label: "ETC", colorIndex: 0, kind: "measured", x: [0, 10], y: [0, -10] }],
    });
    expect(q("c-cursor-x")!.textContent).toBe("Kurzor 5,0 ms");
    expect(q("c-cursor-toggle")).toBeNull();
    expect(texts()).not.toContain("közép");
  });
});

describe("sávnevek csíkja", () => {
  it("a határok a megadott frekvenciákon", () => {
    expect(bandsInRange(20, 20000).map((b) => [b.id, b.lo, b.hi])).toEqual([
      ["deepBass", 20, 63],
      ["bass", 63, 250],
      ["lowMid", 250, 500],
      ["mid", 500, 2000],
      ["highMid", 2000, 4000],
      ["presence", 4000, 6300],
      ["treble", 6300, 20000],
    ]);
    expect(bandsInRange(10, 40000).map((b) => b.id)).toContain("infra");
    expect(bandsInRange(10, 40000).map((b) => b.id)).toContain("ultra");
  });

  it("alapból látszik, kikapcsolható; keskeny sávnak nincs felirata", async () => {
    await render();
    expect(texts()).toContain("mély basszus");
    calls = [];
    await click("c-cursor-toggle");
    await click("c-bands-on");
    expect(texts()).not.toContain("mély basszus");
    expect(readCursorPrefs().bandsOn).toBe(false);
    // 700 px széles rajzon a „felső közép” (2–4 kHz, kb. 64 px) 11 betűs felirata (66 px) nem fér ki
    await click("c-bands-on");
    expect(texts()).not.toContain("felső közép");
  });

  it("telefonon alapból ki van kapcsolva", async () => {
    vi.stubGlobal("matchMedia", (query: string) => ({ matches: true, media: query, addEventListener() {}, removeEventListener() {} }));
    await render();
    expect(texts()).not.toContain("mély basszus");
  });
});

describe("kép", () => {
  const openDialog = async () => {
    await render();
    await click("c-image");
  };
  const save = async () => {
    await click("c-image-save");
    await flush();
  };

  it("a gomb csak exportnévvel látszik", async () => {
    await render({ exportName: undefined });
    expect(q("c-image")).toBeNull();
  });

  it("a kért méretű PNG, a címmel, a megjegyzéssel (sima szövegként), jelmagyarázattal és vízjellel", async () => {
    await openDialog();
    const area = q<HTMLTextAreaElement>("c-image-comment")!;
    await act(async () => {
      Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, "value")!.set!.call(area, "<script>x</script>");
      area.dispatchEvent(new Event("input", { bubbles: true }));
    });
    await save();
    expect([imageCanvas!.width, imageCanvas!.height]).toEqual([1600, 900]);
    const drawn = texts(imageCanvas!);
    expect(drawn).toEqual(expect.arrayContaining(["Próba", "<script>x</script>", "#1 · mért", "#2 · cél", "Aqulify"]));
    expect(document.querySelector("script")).toBeNull();
    expect(savedBlobs.at(-1)!.type).toBe("image/png");
    expect(q("c-image-status")!.textContent).toBe("A letöltés elindult.");
    await click("c-image-classic");
    await click("c-image-watermark");
    calls = [];
    await save();
    expect([imageCanvas!.width, imageCanvas!.height]).toEqual([1200, 900]);
    expect(texts(imageCanvas!)).not.toContain("Aqulify");
  });

  it("a rejtett görbe nincs a képen", async () => {
    await render();
    await click("c-toggle-b");
    await click("c-image");
    await save();
    expect(texts(imageCanvas!)).toContain("#1 · mért");
    expect(texts(imageCanvas!)).not.toContain("#2 · cél");
  });

  it("25 dB/dekád: egy dekád és 25 dB ugyanannyi képpont", async () => {
    await openDialog();
    await click("c-image-dbdec");
    calls = [];
    await save();
    const plotW = 800 - PAD.l - PAD.r;
    const perDecade = plotW / 3;
    expect(dbDecadePlotHeight([20, 20000], [-24, 24])).toBeCloseTo((48 / 25) * perDecade, 6);
    // A rajzban a rács 0 és −20 dB vonala: a távolságuk 20/25 dekád
    const rect = calls.find((c) => c.canvas === imageCanvas && c.op === "rect")!;
    const [, , w, h] = rect.args as number[];
    expect(w).toBe(plotW);
    expect(Math.abs(h! / 48 - w! / 3 / 25)).toBeLessThan(1 / 48);
  });

  it("sok görbénél 12 név és egy „Még N görbe” sor kerül a képre; saját rajzolónál nincs jelmagyarázat", async () => {
    const many: ChartSeries[] = Array.from({ length: 15 }, (_, i) => ({ ...SERIES[0]!, id: `s${i}`, label: `görbe-${i}` }));
    await render({ series: many });
    await click("c-image");
    await save();
    expect(texts(imageCanvas!).filter((x) => x.startsWith("görbe-"))).toHaveLength(12);
    expect(texts(imageCanvas!)).toContain("Még 3 görbe");
    await render({
      series: many,
      painter: () => ({ plot: { l: 0, t: 0, w: 1, h: 1 }, xOf: () => 0, invX: () => 100, point: () => null }),
    });
    calls = [];
    await save();
    expect(texts(imageCanvas!).filter((x) => x.startsWith("görbe-"))).toHaveLength(0);
  });

  it("a sortörés megtartja a bekezdést és darabolja a túl hosszú szót", () => {
    const measure = (s: string) => s.length;
    expect(wrapText("egy kettő\nhárom", 5, measure)).toEqual(["egy", "kettő", "három"]);
    expect(wrapText("abcdefgh", 3, measure)).toEqual(["abc", "def", "gh"]);
  });
});

describe("mentés a natív hídon (macOS)", () => {
  const decode = (b64: string) => new TextDecoder().decode(Uint8Array.from(atob(b64), (c) => c.charCodeAt(0)));

  it("a híd kapja a nevet és a tartalmat; az eredmény a válaszából jön; letöltés nem indul", async () => {
    const bridge = vi.fn(async () => "saved");
    window.aetherSaveFile = bridge;
    expect(await saveBlob("a.txt", new Blob(["árvíz\t1\n"]))).toBe("saved");
    expect(bridge).toHaveBeenCalledWith("a.txt", expect.any(String));
    expect(decode((bridge.mock.calls[0] as unknown as [string, string])[1])).toBe("árvíz\t1\n");
    window.aetherSaveFile = async () => "cancelled";
    expect(await saveBlob("a.txt", new Blob(["x"]))).toBe("cancelled");
    window.aetherSaveFile = async () => "error";
    expect(await saveBlob("a.txt", new Blob(["x"]))).toBe("error");
    expect(savedBlobs).toHaveLength(0);
  });

  it("a meglévő szövegexport is a hídon megy", async () => {
    const bridge = vi.fn(async () => "saved");
    window.aetherSaveFile = bridge;
    triggerTextDownload("t.txt", "szöveg");
    await vi.waitFor(() => expect(bridge).toHaveBeenCalledTimes(1));
    expect(savedBlobs).toHaveLength(0);
  });
});
