import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { STREAMERS_TIMEOUT_MS, useSystemStore } from "@/store/systemStore";
import { streamerLabels } from "@/utils/streamers";
import { StreamerList } from "@/views/settings/StreamerList";
import type { ServerMessage, StreamerDevice, StreamerProtocol } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const proto = (...kinds: string[]) =>
  kinds.map((kind) => ({ kind, port: 0, controllable: false }) as StreamerProtocol);

const device: StreamerDevice = {
  id: "uuid:teszt",
  name: "Nappali",
  manufacturer: "Gyártó Kft.",
  model: "M1",
  addrs: ["192.168.1.20"],
  protocols: proto("upnp-renderer", "heos", "cast"),
};

const ingest = (msg: unknown) => useSystemStore.getState().ingestServerMessage(msg as ServerMessage);

describe("Streamer-címkék", () => {
  const ids = (...k: string[]) => streamerLabels(proto(...k)).map((l) => l.id);

  it("név szerint csak a nyílt szabvány jelenik meg", () => {
    expect(streamerLabels(proto("upnp-renderer", "openhome")).map((l) => l.text)).toEqual(["UPnP/DLNA", "OpenHome"]);
  });

  it("minden zárt és ismeretlen kind egyetlen általános címke", () => {
    const closed = ["heos", "sonos", "lms", "bluos", "raop", "airplay", "cast", "spotify", "tidal", "valami-uj"];
    for (const k of closed) {
      expect(streamerLabels(proto(k))).toEqual([{ id: "vendor", key: "ao.streamersVendor" }]);
    }
    expect(ids(...closed)).toEqual(["vendor"]);
    expect(ids("sonos", "upnp-renderer")).toEqual(["upnp", "vendor"]);
    expect(ids()).toEqual([]);
  });
});

describe("Hálózati lejátszók: store és lista", () => {
  let container: HTMLDivElement;
  let root: Root;
  let sendSpy: ReturnType<typeof vi.spyOn<typeof wsSession, "sendEngineMessage">>;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    vi.useFakeTimers();
    sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockReturnValue(true);
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu" });
    useSystemStore.setState({ streamers: { devices: [], loading: false, error: null, searched: false } });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  const status = () => container.querySelector('[data-testid="streamers-status"]')?.textContent;
  const button = () => container.querySelector<HTMLButtonElement>('[data-testid="btn-streamers-search"]')!;

  it("a gomb elküldi a kérést, a válaszból sor lesz zárt márkanév nélkül", () => {
    act(() => root.render(<StreamerList />));
    expect(status()).toBe("");
    act(() => button().click());
    expect(sendSpy).toHaveBeenCalledWith({ type: "discover_streamers" });
    expect(status()).toBe("Keresés folyamatban…");
    expect(button().disabled).toBe(true);

    act(() => ingest({ type: "streamers", devices: [device] }));
    expect(button().disabled).toBe(false);
    const row = container.querySelector('[data-testid="streamer-row"]')!;
    expect(row.textContent).toContain("Nappali");
    expect(row.textContent).toContain("Gyártó Kft. · M1");
    expect(row.textContent).toContain("192.168.1.20");
    expect([...row.querySelectorAll('[data-testid="streamer-label"]')].map((e) => e.textContent)).toEqual([
      "UPnP/DLNA",
      "Gyártói protokoll – csak felismerés",
    ]);
    expect(row.textContent).not.toMatch(/heos|cast/i);

    act(() => vi.advanceTimersByTime(STREAMERS_TIMEOUT_MS));
    expect(useSystemStore.getState().streamers.error).toBeNull();
  });

  it("üres válasz és hibaágak", () => {
    act(() => root.render(<StreamerList />));
    act(() => ingest({ type: "streamers", devices: [] }));
    expect(status()).toBe("Nem található hálózati lejátszó.");
    act(() => ingest({ type: "streamers", devices: [], error: "remote" }));
    expect(status()).toBe("A keresés csak a saját gépről érhető el.");
    act(() => ingest({ type: "streamers", devices: [], error: "failed" }));
    expect(status()).toBe("A keresés nem sikerült.");
  });

  it("ha nem megy ki a kérés, vagy nem jön válasz, hibát ír ki", () => {
    act(() => root.render(<StreamerList />));
    sendSpy.mockReturnValue(false);
    act(() => button().click());
    expect(status()).toBe("A keresés nem sikerült.");

    sendSpy.mockReturnValue(true);
    act(() => button().click());
    expect(useSystemStore.getState().streamers.loading).toBe(true);
    act(() => vi.advanceTimersByTime(STREAMERS_TIMEOUT_MS));
    expect(useSystemStore.getState().streamers).toMatchObject({ loading: false, error: "failed" });
  });
});
