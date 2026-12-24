/**
 * P14: a borító felskálázása hiba után sem ragad be. Az első WebGL-hiba után 2D tartalék látszik, és amíg ugyanaz a
 * borító van, a nézet újrapróbálja. A kép betöltését, a WebGL-t és a vásznat a teszt utánozza (jsdom-ban egyik sincs).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({ sendEngineMessage: vi.fn(), getWsSession: vi.fn().mockReturnValue(null) }));

import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { UPSCALE_RETRY_MS, upscaleCover, upscaleStepwise } from "@/utils/coverUpscale";
import { CoverCard } from "@/views/nowplaying/CoverCard";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const h = { gl: true, glTries: 0, loads: true, steps: [] as string[] };
/** Minden hívásra sikeres WebGL: a nagybetűs nevek a saját nevük, a többi függvény. */
const fakeGl = () =>
  new Proxy({} as Record<string, unknown>, {
    get: (_t, k) => {
      const name = String(k);
      if (/^[A-Z]/.test(name)) return name;
      if (name === "getParameter") return () => 8192;
      if (name === "checkFramebufferStatus") return () => "FRAMEBUFFER_COMPLETE";
      if (name === "getError") return () => "NO_ERROR";
      if (name === "isContextLost") return () => false;
      if (name === "getExtension") return () => ({ loseContext: () => {} });
      return () => ({});
    },
  });

class FakeImage {
  naturalWidth = 256;
  naturalHeight = 230; // közel négyzetes: az oldalsáv-felismerés nem fut
  crossOrigin = "";
  onload: (() => void) | null = null;
  onerror: (() => void) | null = null;
  set src(_v: string) {
    queueMicrotask(() => (h.loads ? this.onload?.() : this.onerror?.()));
  }
}

const kind = new WeakMap<HTMLCanvasElement, string>();
beforeEach(() => {
  Object.assign(h, { gl: true, glTries: 0, loads: true, steps: [] });
  vi.useFakeTimers();
  vi.stubGlobal("Image", FakeImage);
  vi.stubGlobal("HTMLImageElement", FakeImage);
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement, type: string) {
    if (type.startsWith("webgl")) {
      h.glTries++;
      if (!h.gl) return null;
      kind.set(this, "gl");
      return fakeGl() as never;
    }
    kind.set(this, "2d");
    return { drawImage: (_i: unknown, _x: number, _y: number, w: number, hh: number) => h.steps.push(`${w}x${hh}`) } as never;
  } as never);
  vi.spyOn(HTMLCanvasElement.prototype, "toDataURL").mockImplementation(function (this: HTMLCanvasElement) {
    return `data:image/jpeg;base64,${kind.get(this)}`;
  });
});
afterEach(() => {
  vi.useRealTimers();
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

const GL = "data:image/jpeg;base64,gl";
const SOFT = "data:image/jpeg;base64,2d";

describe("upscaleCover: hiba és gyorsítótár", () => {
  it("a sikeres eredmény gyorsítótárból jön, a hibás nem ragad be", async () => {
    h.gl = false;
    expect(await upscaleCover("data:a")).toEqual({ url: SOFT, retry: true });
    h.gl = true;
    expect(await upscaleCover("data:a")).toEqual({ url: GL, retry: false });
    expect(await upscaleCover("data:a")).toEqual({ url: GL, retry: false });
    expect(h.glTries).toBe(2);
  });

  it("tartós WebGL-hiánynál a 2D nagyítás egyszer fut, az újrapróbálás csak a WebGL-t ismétli", async () => {
    h.gl = false;
    await upscaleCover("data:b");
    const n = h.steps.length;
    expect(n).toBeGreaterThan(0);
    expect(await upscaleCover("data:b")).toEqual({ url: SOFT, retry: true });
    expect(h.steps.length).toBe(n);
  });

  it("a kép betöltési hibája is átmeneti", async () => {
    h.loads = false;
    expect(await upscaleCover("data:c")).toEqual({ url: null, retry: true });
    h.loads = true;
    expect(await upscaleCover("data:c")).toEqual({ url: GL, retry: false });
  });

  it("a tartalék legfeljebb kétszeres lépésekben ér a célméretre", () => {
    const img = document.createElement("canvas");
    img.width = 256;
    img.height = 144;
    expect(upscaleStepwise(img, { outW: 1820, outH: 1024 })).toBe(SOFT);
    expect(h.steps).toEqual(["512x288", "1024x576", "1820x1024"]);
  });
});

describe("CoverCard: újrapróbálás, amíg ugyanaz a borító látszik", () => {
  let host: HTMLDivElement;
  let root: Root;
  const cover = () => host.querySelector<HTMLImageElement>("[data-testid='cover-artwork'] img")!;
  const wait = (ms: number) => act(async () => void (await vi.advanceTimersByTimeAsync(ms)));
  const show = async (art: string) => {
    useAppStore.setState({ lang: "hu", gfxMode: "low" });
    usePlayerStore.setState((s) => ({ media: { ...s.media, available: true, title: "Cím", artId: art }, mediaArtUrl: `data:${art}`, artCache: {} }));
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    act(() => root.render(<CoverCard />));
    await wait(0);
  };
  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });

  it("átmeneti hiba: előbb a tartalék, aztán magától a teljes felskálázás", async () => {
    h.gl = false;
    await show("k1");
    expect(cover().dataset.upscaled).toBe("2d");
    h.gl = true;
    await wait(UPSCALE_RETRY_MS[0]!);
    expect(cover().dataset.upscaled).toBe("1");
    const n = h.glTries;
    await wait(200_000);
    expect(h.glTries).toBe(n);
  });

  it("tartós hiba: véges számú próba, a tartalék marad; a nézet elhagyása után nincs több", async () => {
    h.gl = false;
    await show("k2");
    await wait(200_000);
    expect(h.glTries).toBe(1 + UPSCALE_RETRY_MS.length);
    expect(cover().dataset.upscaled).toBe("2d");
    act(() => root.render(<></>));
    await wait(200_000);
    expect(h.glTries).toBe(1 + UPSCALE_RETRY_MS.length);
  });
});
