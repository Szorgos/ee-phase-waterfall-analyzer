import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: () => true,
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const DB_URL = "https://raw.githubusercontent.com/opra-project/OPRA/main/dist/database_v1.jsonl";
const LOGO_URL = "https://raw.githubusercontent.com/opra-project/OPRA/main/images/opra_logo.png";

/*
 * Három változatlan sor az OPRA `dist/database_v1.jsonl` fájljából (2026-12-13).
 * Forrás: https://github.com/opra-project/OPRA – az adatok licence CC BY-SA 4.0. Szerző: AutoEQ.
 */
const JSONL = [
  `{"type":"vendor","id":"kiiboom","data":{"name":"KiiBOOM"}}`,
  `{"type":"eq","id":"kiiboom:evoke::autoeq_hi_end_portable","data":{"author":"AutoEQ","details":"Measured by Hi End Portable","type":"parametric_eq","parameters":{"gain_db":-4,"bands":[{"type":"low_shelf","frequency":105,"gain_db":-1.4,"q":0.7},{"type":"peak_dip","frequency":170,"gain_db":-1.9,"q":1.47},{"type":"peak_dip","frequency":7619,"gain_db":3.3,"q":4.48},{"type":"peak_dip","frequency":5275,"gain_db":3.1,"q":3.96},{"type":"peak_dip","frequency":1400,"gain_db":-1.3,"q":2.18},{"type":"high_shelf","frequency":10000,"gain_db":2.2,"q":0.7},{"type":"peak_dip","frequency":666,"gain_db":0.4,"q":1.44},{"type":"peak_dip","frequency":67,"gain_db":0.6,"q":1.76},{"type":"peak_dip","frequency":27,"gain_db":-0.5,"q":2.55},{"type":"peak_dip","frequency":116,"gain_db":-0.4,"q":2.83}]},"product_id":"kiiboom::evoke"}}`,
  `{"type":"product","id":"kiiboom::evoke","data":{"name":"Evoke","type":"headphones","subtype":"in_ear","vendor_id":"kiiboom","line_art_svg":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.svg","line_art_96x64_png":"assets/35/bb/35bb6ea54a565f6d7f672c9b9a68db361863d5cef43ebbd70d9a4d333d192103.v1.96x64.png"}}`,
].join("\n");

/** Fejlécében érvényes PNG (aláírás + IHDR). */
function fakePng(): ArrayBuffer {
  const b = new Uint8Array(45);
  b.set([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 13, 0x49, 0x48, 0x44, 0x52], 0);
  const dv = new DataView(b.buffer);
  dv.setUint32(16, 1590);
  dv.setUint32(20, 628);
  return b.buffer;
}

describe("OPRA-logó a feltüntetésben (valódi OpraBrowser, kattintásra indított letöltés)", () => {
  let container: HTMLDivElement;
  let root: Root;
  let logoResponse: () => Response;
  const requested: string[] = [];

  beforeEach(() => {
    vi.resetModules(); // friss modulállapot (a munkameneti példány tesztenként üres)
    requested.length = 0;
    vi.stubGlobal(
      "fetch",
      vi.fn(async (url: string) => {
        requested.push(url);
        if (url === DB_URL) return new Response(JSONL, { status: 200 });
        if (url === LOGO_URL) return logoResponse();
        return new Response("", { status: 404 });
      })
    );
    URL.createObjectURL = vi.fn(() => "blob:opra-logo");
    URL.revokeObjectURL = vi.fn();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.unstubAllGlobals();
  });

  const settle = async () => {
    for (let i = 0; i < 10; i++) {
      await act(async () => {
        await new Promise((r) => setTimeout(r, 0));
      });
    }
  };

  async function renderAndDownload() {
    const { OpraBrowser } = await import("@/components/dialogs/OpraBrowser");
    act(() => root.render(<OpraBrowser t={(k) => k} lang="hu" />));
    await settle(); // a helyi másolat keresése (jsdom: nincs IndexedDB)
    expect(requested).toEqual([]); // megnyitáskor nincs hálózati kérés
    // A logó kattintás előtt sem látszik: csak a szöveges hivatkozás
    expect(container.querySelector('[data-testid="opra-logo"]')).toBeNull();
    const btn = container.querySelector('[data-testid="btn-opra-download"]') as HTMLButtonElement;
    expect(btn.disabled).toBe(false);
    await act(async () => btn.click());
    await settle();
    expect(container.querySelector('[data-testid="opra-stats"]')).not.toBeNull();
    expect([...requested].sort()).toEqual([DB_URL, LOGO_URL].sort());
  }

  it("sikeres letöltés: a logó a leírás és a linkek előtt jelenik meg, a szöveges link is megmarad", async () => {
    logoResponse = () => new Response(fakePng(), { status: 200, headers: { "Content-Type": "image/png" } });
    await renderAndDownload();
    const img = container.querySelector('[data-testid="opra-logo"]') as HTMLImageElement;
    expect(img).not.toBeNull();
    expect(img.getAttribute("src")).toBe("blob:opra-logo");
    expect(img.getAttribute("alt")).toBe("OPRA");
    const blob = (URL.createObjectURL as unknown as ReturnType<typeof vi.fn>).mock.calls[0]![0] as Blob;
    expect(blob.type).toBe("image/png");
    expect(blob.size).toBe(45);
    const attrib = container.querySelector('[data-testid="opra-attribution"]')!;
    expect(attrib.firstElementChild?.getAttribute("data-testid")).toBe("opra-logo-link");
    expect(attrib.textContent).toContain("opra.about");
    expect(container.querySelector('[data-testid="opra-link-repo"]')).not.toBeNull();
    expect(container.querySelector('[data-testid="opra-link-license"]')).not.toBeNull();

    // Ha a kép mégsem rajzolható ki, eltűnik (üres keret nem marad), a szöveges hivatkozás marad
    await act(async () => {
      img.dispatchEvent(new Event("error"));
    });
    expect(container.querySelector('[data-testid="opra-logo"]')).toBeNull();
    expect(container.querySelector('[data-testid="opra-link-repo"]')).not.toBeNull();
  });

  it("sikertelen logóletöltés (404): nincs kép, a szöveges hivatkozás marad, az adatbázis betölt", async () => {
    logoResponse = () => new Response("404: Not Found", { status: 404 });
    await renderAndDownload();
    expect(container.querySelector('[data-testid="opra-logo"]')).toBeNull();
    expect(container.querySelector('[data-testid="opra-logo-link"]')).toBeNull();
    expect(container.querySelector('[data-testid="opra-link-repo"]')).not.toBeNull();
    expect(container.querySelector('[data-testid="opra-error"]')).toBeNull();
    expect(URL.createObjectURL).not.toHaveBeenCalled();
  });

  it("nem PNG válasz (pl. HTML-oldal 200-zal): nincs kép", async () => {
    logoResponse = () => new Response("<html>captive portal</html>", { status: 200 });
    await renderAndDownload();
    expect(container.querySelector('[data-testid="opra-logo"]')).toBeNull();
    expect(URL.createObjectURL).not.toHaveBeenCalled();
  });
});
