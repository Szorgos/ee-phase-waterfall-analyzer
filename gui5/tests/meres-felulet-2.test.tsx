/**
 * Mérés-felület 2 (B2 leolvasás, B3 kéttengelyes nagyítás) a valódi `MeasureChart`-on és `RoomCurveCanvas`-on.
 * Ellenőrzi: az értékbuborék szövegét és színeit, a „+N” sort és a széli átfordulást; a kattintásos rögzítést a
 * vízszintes szálkereszttel és az Y-címkével; a rácslépéseket (10 dB felirat, 5 dB vonal, frekvencia-mellékvonalak)
 * és a Frekvenciamenet −30…+20 dB-es tartományát; a görgő és a csippentés kéttengelyes nagyítását, a húzásos
 * eltolást (a rögzítés nem vált), a 4 px alatti mozgást (rögzítés) és a csomagolt fázis csak-X nagyítását.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (_msg: ClientMessage) => true,
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import { freqMinorTicks, minorStep, yGrid, type ChartSeries } from "@/components/chart/chartModel";
import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { MeasureChart, PAD } from "@/components/chart/MeasureChart";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { useAppStore } from "@/store/appStore";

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

const W = 700;
const H = 300;
const PLOT = { l: PAD.l, t: PAD.t, w: W - PAD.l - PAD.r, h: H - PAD.t - PAD.b };
const q = <E extends Element = HTMLElement>(id: string) =>
  document.querySelector<E & HTMLElement>(`[data-testid="${id}"]`);
const canvasOf = (id: string) => q<HTMLCanvasElement>(id)!;
const texts = (canvas: HTMLCanvasElement) =>
  calls.filter((c) => c.op === "fillText" && c.canvas === canvas).map((c) => String(c.args[0]));

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
/** Két görbe: „a” = 0 dB, „b” = −12 dB mindenhol (a kurzorérték így egyértelmű). */
const TWO: ChartSeries[] = [
  { id: "a", label: "1. pont", colorIndex: 0, kind: "measured", x: FREQS, y: FREQS.map(() => 0) },
  { id: "b", label: "2. pont", colorIndex: 1, kind: "measured", x: FREQS, y: FREQS.map(() => -12) },
];

function readPair(id: string, key: "xDomain" | "yRange"): [number, number] {
  const raw = q(id)!.dataset[key]!.split(",").map(Number);
  return [raw[0]!, raw[1]!];
}

function wheel(opts: { deltaY: number; clientX?: number; clientY?: number; ctrlKey?: boolean; shiftKey?: boolean }, id = "c-wrap") {
  const ev = new WheelEvent("wheel", {
    deltaY: opts.deltaY,
    clientX: opts.clientX ?? W / 2,
    clientY: opts.clientY ?? H / 2,
    ctrlKey: opts.ctrlKey ?? false,
    shiftKey: opts.shiftKey ?? false,
    bubbles: true,
    cancelable: true,
  });
  act(() => {
    q(id)!.dispatchEvent(ev);
  });
  return ev;
}

function pointer(type: string, pointerId: number, clientX: number, clientY: number, pointerType = "mouse", id = "c-wrap") {
  const ev = new MouseEvent(type, { clientX, clientY, bubbles: true, cancelable: true, button: 0 });
  Object.defineProperty(ev, "pointerId", { value: pointerId });
  Object.defineProperty(ev, "pointerType", { value: pointerType });
  act(() => {
    q(id)!.dispatchEvent(ev);
  });
}

function click(clientX: number, clientY: number, id = "c-wrap") {
  const ev = new MouseEvent("click", { clientX, clientY, bubbles: true });
  Object.defineProperty(ev, "pointerType", { value: "mouse" });
  act(() => {
    q(id)!.dispatchEvent(ev);
  });
}

/** A frekvencia képpontja a teljes 20 Hz – 20 kHz tartományon. */
const pxOfFreq = (f: number) => PLOT.l + ((Math.log10(f) - Math.log10(20)) / 3) * PLOT.w;
/** A dB képpontja egy tartományon. */
const pxOfDb = (v: number, [lo, hi]: [number, number]) => PLOT.t + ((hi - v) / (hi - lo)) * PLOT.h;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  calls = [];
  localStorage.clear();
  // A sávcsík (Mély / Közép / Magas) kikapcsolva, hogy a rajzterület pontosan a PAD szerinti legyen.
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: { ...readCursorPrefs(), bandsOn: false } });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  vi.stubGlobal(
    "ResizeObserver",
    class {
      observe() {}
      disconnect() {}
    }
  );
  vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0,
    y: 0,
    left: 0,
    top: 0,
    right: W,
    bottom: H,
    width: W,
    height: H,
    toJSON: () => ({}),
  } as DOMRect);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(async () => {
  await act(async () => root.unmount());
  host.remove();
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

const renderChart = (props: Partial<Parameters<typeof MeasureChart>[0]> = {}) =>
  act(() => {
    root.render(
      <MeasureChart
        testId="c"
        label="Próba"
        xAxis={{ kind: "logFreq", title: "Frekvencia (Hz)", domain: [20, 20000] }}
        yAxis={{ title: "Szint (dB)", unit: "dB", range: [-30, 20], decimals: 1, signed: true }}
        series={TWO}
        wheelZoom="plain"
        {...props}
      />
    );
  });

describe("B2: értékbuborék és rögzített célkereszt", () => {
  it("a buborék a kurzornál a frekvenciát és minden görbe értékét mutatja, a görbe színével; csak vizuális", () => {
    renderChart();
    expect(q("c-bubble")).toBeNull(); // egér nélkül, rögzítés nélkül nincs buborék
    pointer("pointermove", 1, pxOfFreq(1000), 120);
    const b = q("c-bubble")!;
    expect(b).not.toBeNull();
    expect(b.getAttribute("aria-hidden")).toBe("true");
    expect(q("c-bubble-x")!.textContent).toBe("1,00 kHz");
    const a = q("c-bubble-a")!;
    const bb = q("c-bubble-b")!;
    expect(a.textContent).toBe("0,0 dB");
    expect(bb.textContent).toBe("−12,0 dB");
    expect(a.querySelector<HTMLElement>("span[style]")!.style.color).toBe("var(--series-1)");
    expect(bb.querySelector<HTMLElement>("span[style]")!.style.color).toBe("var(--series-2)");
    // A felolvasó továbbra is a meglévő státuszsort kapja (a buborék nem duplikál)
    expect(q("c-live")!.getAttribute("role")).toBe("status");
  });

  it("időgrafikonon ms-ot mutat; 6 görbénél 4 sor és „+2”; a jobb szélen a kurzor bal oldalára ugrik", () => {
    const six: ChartSeries[] = Array.from({ length: 6 }, (_, i) => ({
      id: `s${i}`,
      label: `${i + 1}. pont`,
      colorIndex: i,
      kind: "measured" as const,
      x: [0, 50, 100],
      y: [0, -10, -20],
    }));
    renderChart({ xAxis: { kind: "linTime", title: "Idő (ms)" }, series: six, yAxis: { title: "Szint (dB)", unit: "dB", range: [-80, 0], decimals: 1 } });
    const xAt = (ms: number) => PLOT.l + (ms / 100) * PLOT.w;
    pointer("pointermove", 1, xAt(25), 100);
    expect(q("c-bubble-x")!.textContent).toBe("25,0 ms");
    expect(q("c-bubble")!.querySelectorAll("[data-testid^='c-bubble-s']")).toHaveLength(4);
    expect(q("c-bubble-more")!.textContent).toBe("+2");
    expect(q("c-bubble")!.dataset.side).toBe("right");
    expect(q("c-bubble")!.style.left).not.toBe("");

    pointer("pointermove", 1, xAt(97), 100);
    expect(q("c-bubble")!.dataset.side).toBe("left");
    expect(q("c-bubble")!.style.right).not.toBe("");
    expect(q("c-bubble")!.style.left).toBe("");
  });

  it("kattintás rögzít: vízszintes szálkereszt a kattintáshoz legközelebbi görbén, Y-címkével; az egér már nem mozgatja", () => {
    renderChart();
    const x = pxOfFreq(1000);
    pointer("pointermove", 1, x, 100);
    calls = [];
    // A „b” görbe (−12 dB) közelébe kattintunk
    click(x, pxOfDb(-11, [-30, 20]));
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    const over = canvasOf("c-cursor");
    const yB = Math.round(pxOfDb(-12, [-30, 20])) + 0.5;
    const ops = calls.filter((c) => c.canvas === over);
    const hMove = ops.findIndex((c) => c.op === "moveTo" && c.args[0] === PLOT.l && c.args[1] === yB);
    expect(hMove).toBeGreaterThan(-1);
    expect(ops[hMove + 1]).toMatchObject({ op: "lineTo", args: [PLOT.l + PLOT.w, yB] });
    expect(texts(over)).toContain("−12,0");
    // Rögzítve a buborék is látszik, az egérmozgás nem viszi el a kurzort
    const locked = Number(q("c-wrap")!.dataset.cursor);
    pointer("pointermove", 1, pxOfFreq(100), 100);
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(locked, 6);
    expect(q("c-bubble-x")!.textContent).toBe("1,00 kHz");

    // Az „a” görbe (0 dB) közelében rögzítve a címke az „a” értéke
    click(x, 100); // feloldás
    expect(q("c-wrap")!.dataset.locked).toBe("false");
    calls = [];
    click(x, pxOfDb(1, [-30, 20]));
    expect(texts(canvasOf("c-cursor"))).toContain("0,0");
  });

  it("a kiemelt görbe nagyítás és húzás után is ugyanaz marad (élő próbán talált hiba)", () => {
    renderChart();
    const x = pxOfFreq(1000);
    click(x, pxOfDb(-9, [-30, 20])); // a „b” (−12 dB) görbe a legközelebbi: rögzít rajta
    expect(texts(canvasOf("c-cursor"))).toContain("−12,0");
    wheel({ deltaY: -120, clientX: x, clientY: pxOfDb(-12, [-30, 20]) });
    // Lefelé húzva a képpontok lejjebb kerülnek: a rögzítés eredeti magasságához most az „a” (0 dB) lenne közelebb
    calls = [];
    pointer("pointerdown", 5, 400, 150);
    pointer("pointermove", 5, 400, 190);
    pointer("pointerup", 5, 400, 190);
    click(400, 190);
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    expect(readPair("c-wrap", "yRange")[1]).toBeGreaterThan(15); // valóban eltolódott felfelé
    const tags = texts(canvasOf("c-cursor"));
    expect(tags.length).toBeGreaterThan(0);
    expect(tags.at(-1)).toBe("−12,0");
  });

  it("telefonon nincs buborék (ott a jelmagyarázat marad)", () => {
    vi.stubGlobal("matchMedia", (query: string) => ({ matches: query.includes("767"), media: query, addEventListener() {}, removeEventListener() {} }));
    renderChart();
    pointer("pointermove", 1, pxOfFreq(1000), 120);
    expect(q("c-bubble")).toBeNull();
  });
});

describe("B2: rács és tartomány (R20 1-2-5)", () => {
  it("a rácsfüggvények: 10 dB-es felirat, 5 dB-es vonal; nagyítva 5, 2, 1 dB; frekvencia-mellékvonalak", () => {
    const g = yGrid(-30, 20, PLOT.h);
    expect(g.step).toBe(10);
    expect(g.ticks).toEqual([-30, -20, -10, 0, 10, 20]);
    expect(g.minor).toEqual([-25, -15, -5, 5, 15]);
    expect(yGrid(-15, 5, PLOT.h).step).toBe(5);
    expect(yGrid(-10, 0, PLOT.h).step).toBe(2);
    expect(yGrid(-8, 0, PLOT.h).step).toBe(1);
    expect(yGrid(-4, 0, PLOT.h).step).toBe(0.5);
    expect([minorStep(10), minorStep(5), minorStep(2), minorStep(1)]).toEqual([5, 1, 1, 0.5]);
    const minor = freqMinorTicks(20, 20000, [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]);
    expect(minor).toEqual(expect.arrayContaining([30, 40, 60, 70, 80, 90, 300, 3000]));
    expect(minor).not.toContain(50);
    expect(minor).not.toContain(10);
  });

  it("a Frekvenciamenet alap tartománya −30…+20 dB, 10 dB-enként felirattal (a régi ±24 / 12 dB-es rács nincs)", () => {
    const res = {
      type: "measurement_result",
      channel: "left",
      freqs: FREQS,
      measured_dbs: FREQS.map((_, i) => (i === 0 ? -28 : 0)),
      target_dbs: FREQS.map(() => 0),
      bands: [],
      snr_db: 40,
      point_count: 1,
    } as unknown as MeasurementResultMessage;
    act(() => root.render(<RoomCurveCanvas result={res} eqMode="common" />));
    expect(readPair("room-curve-canvas-wrap", "yRange")).toEqual([-30, 20]);
    const labels = texts(canvasOf("room-curve-canvas"));
    for (const l of ["-30", "-20", "-10", "0", "10", "20"]) expect(labels).toContain(l);
    expect(labels).not.toContain("12");
    expect(labels).not.toContain("-24");
    // A −28 dB-es mély pont a kereten belül, nem a keret alján (nem „szakad be”)
    const y28 = pxOfDb(-28, [-30, 20]);
    expect(y28).toBeLessThan(PLOT.t + PLOT.h - 1);
  });
});

describe("B3: kéttengelyes nagyítás és húzás", () => {
  it("a sima görgő mindkét tengelyt nagyítja a kurzor körül, és elnyeli az oldalgörgetést", () => {
    renderChart();
    const mx = pxOfFreq(1000);
    const my = pxOfDb(0, [-30, 20]);
    const ev = wheel({ deltaY: -120, clientX: mx, clientY: my });
    expect(ev.defaultPrevented).toBe(true);
    const [x0, x1] = readPair("c-wrap", "xDomain");
    const [y0, y1] = readPair("c-wrap", "yRange");
    expect(x0).toBeGreaterThan(20);
    expect(x1).toBeLessThan(20000);
    expect(y0).toBeGreaterThan(-30);
    expect(y1).toBeLessThan(20);
    // 1,2× mindkét tengelyen
    expect(3 / (Math.log10(x1) - Math.log10(x0))).toBeCloseTo(1.2, 6);
    expect(50 / (y1 - y0)).toBeCloseTo(1.2, 6);
    // A kurzor alatti pont helyben marad: 1 kHz és 0 dB ugyanott van a nagyított nézetben is
    const fracX = (Math.log10(1000) - Math.log10(x0)) / (Math.log10(x1) - Math.log10(x0));
    expect(fracX).toBeCloseTo((mx - PLOT.l) / PLOT.w, 6);
    expect((y1 - 0) / (y1 - y0)).toBeCloseTo((my - PLOT.t) / PLOT.h, 6);
  });

  it("a Ctrl+görgő (érintőpados csippentés) mindkét módban mindkét tengelyt nagyítja, mint a sima görgő", () => {
    renderChart();
    const ctrlPlain = wheel({ deltaY: -120, ctrlKey: true });
    expect(ctrlPlain.defaultPrevented).toBe(true);
    const [px0, px1] = readPair("c-wrap", "xDomain");
    const [py0, py1] = readPair("c-wrap", "yRange");
    expect(3 / (Math.log10(px1) - Math.log10(px0))).toBeCloseTo(1.2, 6);
    expect(50 / (py1 - py0)).toBeCloseTo(1.2, 6);

    act(() => useChartPrefs.setState({ zoom: {} }));
    renderChart({ wheelZoom: "ctrl" });
    const plain = wheel({ deltaY: -120 });
    expect(plain.defaultPrevented).toBe(false);
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    const ev = wheel({ deltaY: -120, ctrlKey: true });
    expect(ev.defaultPrevented).toBe(true);
    expect(readPair("c-wrap", "xDomain")[0]).toBeGreaterThan(20);
    const [y0, y1] = readPair("c-wrap", "yRange");
    expect(y1 - y0).toBeLessThan(50);
  });

  it("nagyítva a húzás mindkét irányba tol, és nem vált rögzítést; a 4 px alatti mozgás kattintás (rögzít)", () => {
    renderChart();
    for (let i = 0; i < 3; i++) wheel({ deltaY: -120 });
    const [ax0, ax1] = readPair("c-wrap", "xDomain");
    const [ay0, ay1] = readPair("c-wrap", "yRange");
    expect(q("c-wrap")!.dataset.locked).toBe("false");

    // Húzás jobbra és lefelé: a kép a kézzel mozog, tehát kisebb frekvenciák és nagyobb dB-értékek látszanak
    pointer("pointerdown", 7, 300, 150);
    pointer("pointermove", 7, 302, 151); // a küszöb alatt még nem tol
    expect(readPair("c-wrap", "xDomain")).toEqual([ax0, ax1]);
    pointer("pointermove", 7, 380, 190);
    pointer("pointerup", 7, 380, 190);
    click(380, 190); // a böngésző a húzás végén kattintást küld
    const [bx0, bx1] = readPair("c-wrap", "xDomain");
    const [by0, by1] = readPair("c-wrap", "yRange");
    expect(q("c-wrap")!.dataset.locked).toBe("false");
    expect(bx0).toBeLessThan(ax0);
    expect(by0).toBeGreaterThan(ay0);
    // A sáv szélessége nem változik, az eltolás a húzás arányában
    expect(Math.log10(bx1) - Math.log10(bx0)).toBeCloseTo(Math.log10(ax1) - Math.log10(ax0), 6);
    expect(by1 - by0).toBeCloseTo(ay1 - ay0, 6);
    expect((Math.log10(ax0) - Math.log10(bx0)) / (Math.log10(ax1) - Math.log10(ax0))).toBeCloseTo(80 / PLOT.w, 6);
    expect((by0 - ay0) / (ay1 - ay0)).toBeCloseTo(40 / PLOT.h, 6);

    // 3 px-es mozgás: kattintás, rögzít, a nézet nem mozdul
    pointer("pointerdown", 8, 300, 150);
    pointer("pointermove", 8, 302, 152);
    pointer("pointerup", 8, 302, 152);
    click(302, 152);
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    expect(readPair("c-wrap", "xDomain")).toEqual([bx0, bx1]);

    // Dupla kattintás: teljes nézet mindkét tengelyen
    act(() => {
      q("c-wrap")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true }));
    });
    expect(readPair("c-wrap", "xDomain")).toEqual([20, 20000]);
    expect(readPair("c-wrap", "yRange")).toEqual([-30, 20]);
  });

  it("nagyítatlanul a húzás nem tol (a kattintás rögzít), és húzás közben nincs buborék", () => {
    renderChart();
    pointer("pointerdown", 3, 300, 150);
    pointer("pointermove", 3, 400, 150);
    pointer("pointerup", 3, 400, 150);
    click(400, 150);
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(q("c-wrap")!.dataset.locked).toBe("true");

    wheel({ deltaY: -120 });
    expect(q("c-bubble")).toBeNull(); // görgős nagyítás után rejtve
    pointer("pointerdown", 4, 300, 150);
    pointer("pointermove", 4, 360, 150);
    expect(q("c-bubble")).toBeNull(); // húzás közben rejtve
    pointer("pointerup", 4, 360, 150);
    pointer("pointermove", 5, 365, 150);
    expect(q("c-bubble")).not.toBeNull();
  });

  it("a kétujjas csippentés mindkét tengelyt nagyítja", () => {
    renderChart({ wheelZoom: "ctrl" });
    pointer("pointerdown", 1, 310, 150, "touch");
    pointer("pointerdown", 2, 390, 150, "touch");
    pointer("pointermove", 1, 250, 150, "touch");
    pointer("pointermove", 2, 450, 150, "touch");
    pointer("pointerup", 1, 250, 150, "touch");
    pointer("pointerup", 2, 450, 150, "touch");
    const [x0, x1] = readPair("c-wrap", "xDomain");
    const [y0, y1] = readPair("c-wrap", "yRange");
    expect(3 / (Math.log10(x1) - Math.log10(x0))).toBeCloseTo(2.5, 6);
    expect(50 / (y1 - y0)).toBeCloseTo(2.5, 6);
  });

  it("csomagolt (±180°) fázison csak X nagyít: görgő, Ctrl+Shift, csippentés és húzás sem mozdítja az Y-t", () => {
    const phase: ChartSeries[] = [
      { id: "p", label: "1. pont · fázis", colorIndex: 0, kind: "measured", x: FREQS, y: FREQS.map((_, i) => (i * 40) % 360 - 180), wrap: true },
    ];
    renderChart({
      series: phase,
      yAxis: { title: "Fázis (°)", unit: "°", range: [-180, 180], ticks: [-180, -90, 0, 90, 180], decimals: 1, signed: true },
    });
    const ev = wheel({ deltaY: -120 });
    expect(ev.defaultPrevented).toBe(true);
    expect(readPair("c-wrap", "xDomain")[0]).toBeGreaterThan(20);
    expect(readPair("c-wrap", "yRange")).toEqual([-180, 180]);
    wheel({ deltaY: -120, ctrlKey: true, shiftKey: true });
    expect(readPair("c-wrap", "yRange")).toEqual([-180, 180]);
    const xBeforeCtrl = readPair("c-wrap", "xDomain");
    wheel({ deltaY: -120, ctrlKey: true }); // érintőpados csippentés: itt is csak X
    expect(readPair("c-wrap", "yRange")).toEqual([-180, 180]);
    expect(readPair("c-wrap", "xDomain")[0]).toBeGreaterThan(xBeforeCtrl[0]);
    pointer("pointerdown", 9, 300, 150);
    pointer("pointermove", 9, 340, 200);
    pointer("pointerup", 9, 340, 200);
    expect(readPair("c-wrap", "yRange")).toEqual([-180, 180]);
    pointer("pointerdown", 1, 310, 100, "touch");
    pointer("pointerdown", 2, 390, 200, "touch");
    pointer("pointermove", 1, 250, 50, "touch");
    pointer("pointermove", 2, 450, 250, "touch");
    pointer("pointerup", 1, 250, 50, "touch");
    pointer("pointerup", 2, 450, 250, "touch");
    expect(readPair("c-wrap", "yRange")).toEqual([-180, 180]);
    // A rögzített 90°-os rács marad
    expect(texts(canvasOf("c"))).toContain("90");
  });
});
