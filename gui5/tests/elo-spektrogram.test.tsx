/**
 * Élő spektrogram (S1): a sávok helye, az időtengely, a puffer körbefordulása, a megállítás, a fül megmaradása, és hogy a
 * nézet mikor kér adatot. A nézet a valódi munkameneten (session → client → spectrumGate) át, hamis WebSocketen fut.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

import {
  LiveSpectrogram,
  SG_CAP,
  SG_COLS,
  SG_DELAY_COLS,
  SG_HOLD_MS,
  SG_NO_DATA,
  SG_ROWS,
  SG_STEP_MS,
  sgHz,
  sgPos,
  sgRowAt,
  sgRowHz,
} from "@/dsp/liveSpectrogram";
import { goToPlace, helpPlace } from "@/help/places";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { TEA_STOPS } from "@/theme/heatRamp";
import { buildSoundViewSlots } from "@/views/SoundView";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { SpectrogramStage } from "@/views/sound/spectrogram/SpectrogramStage";
import { colorPos, SG_COLOR_DB } from "@/views/sound/spectrogram/spectrogramTexture";
import { SPECTRUM_PAUSE_DELAY_MS } from "@/ws/spectrumGate";
import { startEngineSession, stopEngineSession } from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

/** A motor képlete (include/spectrum.hpp, bandOf): melyik sávba esik a frekvencia. */
const engineBand = (hz: number, bands: number) => Math.min(bands - 1, Math.floor((Math.log1p(hz / 10) / Math.log1p(24000 / 10)) * bands));
const tone = (hz: number, bands: number, level = 0.9) => {
  const v = new Array<number>(bands).fill(0);
  v[engineBand(hz, bands)] = level;
  return v;
};
const column = (m: LiveSpectrogram, col: number) => m.data.subarray(m.slot(col) * SG_ROWS, (m.slot(col) + 1) * SG_ROWS);
const loudestRow = (c: Float32Array) => c.indexOf(Math.max(...c));

describe("Az adat", () => {
  it.each([320, 160])("%i sávnál minden hang a saját hangmagasságára kerül", (bands) => {
    for (const hz of [30, 50, 100, 440, 1000, 3000, 8000, 15000]) {
      const m = new LiveSpectrogram();
      m.push(tone(hz, bands), 10, 1000);
      const f = sgRowHz(loudestRow(column(m, m.head)));
      const bandHz = ((hz + 10) * Math.log1p(2400)) / bands;
      expect(Math.abs(f - hz), `${hz} Hz → ${f.toFixed(1)} Hz`).toBeLessThanOrEqual(bandHz + hz * 0.02);
    }
  });

  it("320 sávnál egyetlen sáv sem marad ki a képből 20 Hz és 20 kHz között", () => {
    const m = new LiveSpectrogram();
    m.push(new Array(320).fill(0.5), 10, 1000);
    const used = new Set(m.map.band);
    for (let b = engineBand(20.5, 320); b <= engineBand(19_900, 320); b++) expect(used.has(b), `${b}. sáv`).toBe(true);
  });

  it("régi motornál (f0 nélkül) a 10 Hz-től induló logaritmikus sávtengely érvényes", () => {
    const m = new LiveSpectrogram();
    const v = new Array<number>(160).fill(0);
    v[Math.floor((Math.log(1000 / 10) / Math.log(2400)) * 160)] = 0.9;
    m.push(v, undefined, 1000);
    expect(sgRowHz(loudestRow(column(m, m.head)))).toBeGreaterThan(930);
    expect(sgRowHz(loudestRow(column(m, m.head)))).toBeLessThan(1070);
  });

  it("a hangmagasság helye logaritmikus: oktávonként egyforma, alul a mély", () => {
    expect(sgPos(20)).toBeCloseTo(0);
    expect(sgPos(20000)).toBeCloseTo(1);
    expect(sgPos(200) - sgPos(100)).toBeCloseTo(sgPos(8000) - sgPos(4000));
    expect(sgHz(sgPos(440))).toBeCloseTo(440);
  });

  it("időtengely: a két hang között eltelt idő annyi oszlop, amennyi az időből következik", () => {
    const m = new LiveSpectrogram();
    m.push(tone(1000, 320), 10, 10_000);
    for (let t = 10_020; t < 12_000; t += 20) m.push(new Array(320).fill(0), 10, t);
    m.push(tone(1000, 320, 0.5), 10, 12_000);
    const row = sgRowAt(sgPos(1000));
    const edge = m.head;
    expect(edge).toBe(12_000 / SG_STEP_MS);
    expect(m.dbAt(edge, 0, row)).toBeCloseTo(-45, 3);
    expect(m.dbAt(edge, 1000, row)).toBe(-90);
    expect(m.dbAt(edge, 2000, row)).toBeCloseTo(-9, 3);
    // a hang előtt nincs adat, nem „csend”
    expect(m.dbAt(edge, 2100, row)).toBeNull();
  });

  it("rövid kihagyásnál az utolsó kép tart ki, hosszabbnál a hely üres", () => {
    const m = new LiveSpectrogram();
    m.push(tone(1000, 320), 10, 10_000);
    m.push(tone(1000, 320), 10, 11_000);
    const row = sgRowAt(sgPos(1000));
    const at = (ms: number) => column(m, ms / SG_STEP_MS)[row]!;
    expect(at(10_000 + SG_HOLD_MS)).toBeCloseTo(at(10_000));
    expect(at(10_000 + SG_HOLD_MS + 40)).toBe(SG_NO_DATA);
    expect(at(10_980)).toBe(SG_NO_DATA);
    expect(at(11_000)).toBeGreaterThan(0.5);
  });

  it("egy oszlopba érkező két kép közül az erősebb marad", () => {
    const m = new LiveSpectrogram();
    m.push(tone(1000, 320, 0.8), 10, 10_000);
    m.push(tone(1000, 320, 0.3), 10, 10_010);
    expect(Math.max(...column(m, m.head))).toBeCloseTo(0.8);
  });

  it("a puffer körbefordul: a régi oszlop helyére az új kerül, a látható 15 másodpercben régi adat nem marad", () => {
    const m = new LiveSpectrogram();
    const row = sgRowAt(sgPos(1000));
    m.push(tone(1000, 320), 10, 0);
    const slot = m.slot(m.head);
    for (let t = 20; t <= SG_CAP * SG_STEP_MS; t += 20) m.push(tone(100, 320), 10, t);
    expect(m.slot(m.head)).toBe(slot);
    expect(column(m, m.head)[row]).toBe(0);
    expect(column(m, m.head)[sgRowAt(sgPos(100))]).toBeGreaterThan(0.5);
    // a kép bal széle is a pufferben van (a jobb szél késése ellenére), és nem a legújabb oszlopot mutatja
    expect(SG_CAP).toBeGreaterThanOrEqual(SG_COLS + SG_DELAY_COLS + 1);
    expect(m.dbAt(m.head, SG_CAP * SG_STEP_MS, row)).toBeNull();
  });

  it("hosszú szünet után az egész kép üres, és egy új hangnál csak az az oszlop szól", () => {
    const m = new LiveSpectrogram();
    m.push(tone(1000, 320), 10, 1000);
    expect(m.hasSound()).toBe(true);
    m.advance(3_600_000);
    expect(m.hasSound()).toBe(false);
    expect(m.data.every((v) => v === SG_NO_DATA)).toBe(true);
  });

  it("a színskála a két feliratozott szint között nő, azon kívül a szélső színt adja", () => {
    const level = (db: number) => 1 + db / 90;
    expect(colorPos(level(SG_COLOR_DB[0]))).toBeCloseTo(0);
    expect(colorPos(level(SG_COLOR_DB[1]))).toBeCloseTo(1);
    expect(colorPos(level(-90))).toBe(0);
    expect(colorPos(1)).toBe(1);
    expect(colorPos(level(-50))).toBeGreaterThan(colorPos(level(-60)));
  });
});

class FakeSocket {
  static all: FakeSocket[] = [];
  readyState = 0;
  sent: Array<Record<string, unknown>> = [];
  onopen: (() => void) | null = null;
  onmessage: ((ev: { data: string }) => void) | null = null;
  onclose: (() => void) | null = null;
  constructor() {
    FakeSocket.all.push(this);
  }
  send(data: string) {
    this.sent.push(JSON.parse(data));
  }
  close() {
    if (this.readyState === 3) return;
    this.readyState = 3;
    this.onclose?.();
  }
  receive(msg: unknown) {
    this.onmessage?.({ data: JSON.stringify(msg) });
  }
}

const calls = { draw: [] as number[][], put: [] as number[][], images: 0 };
let docHidden = false;
let reduced = false;
let container: HTMLDivElement;
let root: Root;
const q = <T extends HTMLElement = HTMLElement>(id: string) => document.querySelector<T>(`[data-testid="${id}"]`);
const socket = () => FakeSocket.all.at(-1)!;
const subs = () => socket().sent.filter((m) => m.type === "subscribe");
const fine = () => subs().filter((m) => m.bands === 320);
const wait = (ms: number) => act(() => vi.advanceTimersByTime(ms));
const hear = (levels = tone(1000, 320)) => act(() => socket().receive({ type: "spectrum", f0: 10, levels }));
const play = (ms: number) => {
  for (let t = 0; t < ms; t += 20) {
    hear();
    wait(20);
  }
};
const press = (key: string, shiftKey = false) =>
  act(() => {
    q("sgram-view")!.dispatchEvent(new KeyboardEvent("keydown", { key, shiftKey, bubbles: true, cancelable: true }));
  });
const click = (id: string) => act(() => q(id)!.click());
const show = (node: React.ReactNode) => act(() => root.render(node));

describe("A nézet", () => {
  beforeAll(loadI18nAndRo);
  beforeEach(() => {
    vi.useFakeTimers();
    vi.stubGlobal("WebSocket", FakeSocket);
    vi.stubGlobal("matchMedia", (query: string) => ({
      matches: reduced && query.includes("reduced-motion"),
      addEventListener() {},
      removeEventListener() {},
    }));
    Object.defineProperty(document, "hidden", { configurable: true, get: () => docHidden });
    Object.defineProperty(HTMLCanvasElement.prototype, "clientWidth", { configurable: true, get: () => 1000 });
    Object.defineProperty(HTMLCanvasElement.prototype, "clientHeight", { configurable: true, get: () => 500 });
    vi.spyOn(document, "hasFocus").mockReturnValue(true);
    vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation((() => ({
      createImageData: (w: number, h: number) => {
        calls.images++;
        return { data: new Uint8ClampedArray(w * h * 4) };
      },
      putImageData: (_: unknown, x: number) => calls.put.push([x]),
      drawImage: (_: unknown, ...a: number[]) => calls.draw.push(a),
    })) as never);
    document.documentElement.style.setProperty("--surface-0", "#0c0f13");
    docHidden = false;
    reduced = false;
    calls.draw = [];
    calls.put = [];
    calls.images = 0;
    localStorage.clear();
    FakeSocket.all = [];
    useAppStore.setState({ lang: "hu", occluded: false });
    useDspStore.setState({ stageMode: "curve", spectrogramTab: false });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    startEngineSession();
    act(() => {
      socket().readyState = 1;
      socket().onopen?.();
      socket().receive({ type: "status" });
    });
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    stopEngineSession();
    vi.restoreAllMocks();
    vi.unstubAllGlobals();
    vi.useRealTimers();
  });

  it("alapból nincs füle; a „…” menüben bekapcsolva megnyílik, kikapcsolva a görbe jön vissza", () => {
    show(<ProfileToolbar />);
    expect(q("btn-stage-spectrogram")).toBeNull();
    click("btn-preset-more");
    wait(50);
    expect(q("btn-spectrogram-tab")!.getAttribute("aria-pressed")).toBe("false");
    click("btn-spectrogram-tab");
    expect(useDspStore.getState().stageMode).toBe("spectrogram");
    expect(q("btn-stage-spectrogram")!.getAttribute("aria-pressed")).toBe("true");
    act(() => useDspStore.getState().setSpectrogramTab(false));
    expect(useDspStore.getState().stageMode).toBe("curve");
    expect(q("btn-stage-spectrogram")).toBeNull();
  });

  it("a választás a program újraindítása után is megmarad", async () => {
    for (const on of [true, false]) {
      act(() => useDspStore.getState().setSpectrogramTab(on));
      vi.resetModules();
      const fresh = await import("@/store/dspStore");
      expect(fresh.useDspStore.getState().spectrogramTab).toBe(on);
      expect(fresh.useDspStore.getState().stageMode).toBe("curve");
    }
  });

  it("a súgóból megnyitva látszik a füle, de a beállítás nem változik", () => {
    act(() => goToPlace(helpPlace("elo-spektrogram", { connected: true, caps: [], hasMultiout: false, hasQuality: false })!));
    show(<ProfileToolbar />);
    expect(q("btn-stage-spectrogram")!.getAttribute("aria-pressed")).toBe("true");
    expect(useDspStore.getState().spectrogramTab).toBe(false);
    expect(localStorage.getItem("aqulify_spectrogram_tab")).toBeNull();
  });

  it("a részletes színképet csak addig kéri, amíg a nézet látszik", () => {
    useDspStore.setState({ spectrogramTab: true });
    show(buildSoundViewSlots().stage);
    wait(2000);
    // bekapcsolt fül, de másik nézet van nyitva
    expect(subs()).toEqual([]);
    act(() => useDspStore.getState().setStageMode("spectrogram"));
    expect(subs()).toEqual([{ type: "subscribe", spectrum: 1, fps: 60, stereo: 0, bands: 320 }]);
    act(() => useDspStore.getState().setStageMode("curve"));
    expect(subs().at(-1)).toMatchObject({ spectrum: 1, bands: 160 });
    const n = subs().length;
    const puts = calls.put.length;
    play(200);
    expect(subs()).toHaveLength(n);
    expect(calls.put).toHaveLength(puts);
  });

  it("eltakart ablaknál lemond az adatról, visszatérve a kihagyott idő üres", () => {
    show(<SpectrogramStage />);
    play(400);
    docHidden = true;
    act(() => document.dispatchEvent(new Event("visibilitychange")));
    wait(SPECTRUM_PAUSE_DELAY_MS);
    expect(subs().at(-1)).toEqual({ type: "subscribe", spectrum: 0 });
    const drawn = calls.draw.length;
    wait(3000);
    expect(calls.draw).toHaveLength(drawn);
    docHidden = false;
    act(() => document.dispatchEvent(new Event("visibilitychange")));
    expect(subs().at(-1)).toMatchObject({ spectrum: 1, bands: 320 });
    play(100);
    press("End");
    for (let i = 0; i < 2; i++) press("ArrowLeft", true);
    expect(q("sgram-live")!.textContent).toContain("nincs adat");
  });

  it("megállítva a kép áll, nem kér adatot; folytatáskor újra kéri", () => {
    show(<SpectrogramStage />);
    expect(q("btn-sgram-freeze")!.getAttribute("aria-disabled")).toBe("true");
    play(1000);
    expect(q("sgram-empty")).toBeNull();
    click("btn-sgram-freeze");
    wait(50);
    const n = fine().length;
    expect(subs().at(-1)).toMatchObject({ bands: 160 });
    const frame = calls.draw.at(-1);
    const [draws, puts] = [calls.draw.length, calls.put.length];
    play(2000);
    expect(calls.draw).toHaveLength(draws);
    expect(calls.put).toHaveLength(puts);
    expect(q("sgram-edge")!.textContent).toBe("Megállítva");
    // az álló képen is leolvasható az érték
    press("End");
    press("ArrowLeft");
    expect(q("sgram-live")!.textContent).toBe("−0,1 mp · 1000 Hz · −9,0 dB");
    click("btn-sgram-freeze");
    expect(fine()).toHaveLength(n + 1);
    play(100);
    expect(calls.draw.length).toBeGreaterThan(draws);
    expect(calls.draw.at(-1)).not.toEqual(frame);
  });

  it("a kép folyamatosan halad: 15 másodperc látszik, és egy másodperc alatt 50 oszlopnyit lép", () => {
    show(<SpectrogramStage />);
    play(1000);
    const a = calls.draw.at(-1)!;
    play(1000);
    const b = calls.draw.at(-1)!;
    expect(a.slice(2, 4)).toEqual([SG_COLS, SG_ROWS]);
    expect(a.slice(4)).toEqual([0, 0, 1000, 500]);
    expect((((b[0]! - a[0]!) % SG_CAP) + SG_CAP) % SG_CAP).toBeCloseTo(50, 0);
  });

  it("képkockánként nem foglal: egyetlen oszloppuffer van, és csak az új oszlopok rajzolódnak", () => {
    show(<SpectrogramStage />);
    play(1000);
    const [images, puts] = [calls.images, calls.put.length];
    play(1000);
    expect(calls.images).toBe(images);
    // 50 új oszlop, mindegyik kétszer; a megkezdett oszlop újraírása legfeljebb megduplázza
    expect(calls.put.length - puts).toBeGreaterThanOrEqual(100);
    expect(calls.put.length - puts).toBeLessThanOrEqual(220);
  });

  it("csökkentett mozgásnál ritkán, fél másodpercenként frissül, de az adat nem vész el", () => {
    reduced = true;
    show(<SpectrogramStage />);
    play(1000);
    const [draws, puts] = [calls.draw.length, calls.put.length];
    play(4000);
    expect(calls.draw.length - draws).toBeGreaterThanOrEqual(7);
    expect(calls.draw.length - draws).toBeLessThanOrEqual(9);
    expect(calls.put.length - puts).toBeGreaterThanOrEqual(400);
  });

  it("csendben az üres kép szövege igaz, és a rajzolás leáll", () => {
    show(<SpectrogramStage />);
    expect(q("sgram-empty")!.textContent).toBe("Most nem szól semmi. Ha elindul a zene, itt látszik majd a képe.");
    play(500);
    expect(q("sgram-empty")).toBeNull();
    wait(16_000);
    expect(q("sgram-empty")).not.toBeNull();
    const draws = calls.draw.length;
    // a motor csendben is küldhet üres színképet
    for (let i = 0; i < 20; i++) {
      hear(new Array(320).fill(0));
      wait(20);
    }
    expect(calls.draw).toHaveLength(draws);
    expect(q("sgram-empty")).not.toBeNull();
    act(() => socket().close());
    expect(q("sgram-empty")!.textContent).toBe("Nincs kapcsolat a motorral, ezért nem érkezik kép.");
  });

  it("billentyűvel: a nyilak az időt és a hangmagasságot léptetik, Esc eltünteti; a kép haladására a felolvasó nem szól", () => {
    show(<SpectrogramStage />);
    play(3000);
    const live = () => q("sgram-live")!.textContent!;
    press("End");
    expect(live()).toMatch(/^0,0 mp · 1000 Hz/);
    press("ArrowLeft", true);
    expect(live()).toMatch(/^−1,0 mp/);
    press("ArrowUp", true);
    expect(live()).toContain("2000 Hz");
    press("ArrowDown", true);
    press("ArrowDown", true);
    expect(live()).toContain("500 Hz");
    const said = live();
    play(500);
    expect(live()).toBe(said);
    expect(q("sgram-bubble")!.hidden).toBe(false);
    press("Escape");
    expect(q("sgram-bubble")!.hidden).toBe(true);
    press("Home");
    expect(live()).toMatch(/^−15,0 mp/);
  });

  it("egérrel mutatva az értékdoboz a mutató helyének idejét, hangmagasságát és szintjét írja", () => {
    show(<SpectrogramStage />);
    play(4000);
    const view = q("sgram-view")!;
    view.getBoundingClientRect = () => ({ left: 100, top: 50, width: 1000, height: 500 }) as DOMRect;
    const move = (x: number, y: number) => {
      const e = new MouseEvent("pointermove", { clientX: x, clientY: y, bubbles: true });
      Object.defineProperty(e, "pointerType", { value: "mouse" });
      act(() => view.dispatchEvent(e));
    };
    move(100 + 800, 50 + 500 * (1 - sgPos(1000)));
    expect(q("sgram-bubble")!.textContent).toBe("−3,0 mp · 1000 Hz · −9,0 dB");
    move(100 + 800, 50 + 500 * (1 - sgPos(5000)));
    expect(q("sgram-bubble")!.textContent).toMatch(/≤ −90 dB$/);
    move(100, 50);
    expect(q("sgram-bubble")!.textContent).toMatch(/nincs adat$/);
  });

  it("teljes képernyőn ugyanaz a kép folytatódik, és nem kér újra adatot", () => {
    show(<SpectrogramStage />);
    play(1000);
    const [n, images] = [subs().length, calls.images];
    click("btn-sgram-fullscreen");
    expect(q("sgram-fullscreen")!.contains(q("sgram-canvas"))).toBe(true);
    expect(document.querySelectorAll('[data-testid="sgram-canvas"]')).toHaveLength(1);
    expect(q("sgram-empty")).toBeNull();
    expect(calls.images).toBe(images);
    play(200);
    click("btn-sgram-fs-exit");
    expect(q("sgram-fullscreen")).toBeNull();
    expect(subs()).toHaveLength(n);
  });

  it("a színskála a téma tea-skálája, feliratokkal; a „Mit változtat?” még nincs a nézetben", () => {
    show(<SpectrogramStage />);
    const scale = q("sgram-scale")!;
    expect(scale.textContent).toContain("Halk");
    expect(scale.textContent).toContain("Hangos");
    expect(scale.textContent).toContain(`−${-SG_COLOR_DB[0]} dB`);
    const probe = document.createElement("i");
    probe.style.background = `linear-gradient(to right, ${TEA_STOPS.dark.join(", ")})`;
    expect(scale.querySelector("i")!.style.background).toBe(probe.style.background);
    expect(container.textContent).not.toContain("Mit változtat");
  });
});
