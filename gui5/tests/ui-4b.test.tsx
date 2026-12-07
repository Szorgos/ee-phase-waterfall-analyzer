import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { ToastHost } from "@/components/ToastHost";
import { TopRightControls } from "@/components/TopRightControls";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { DeviceTab } from "@/views/settings/DeviceTab";
import { PlayerTab } from "@/views/settings/PlayerTab";
import { DspChainInspector } from "@/views/sound/DspChainInspector";
import { EqInspectorPanel } from "@/views/sound/EqInspectorPanel";
import { AqulifyWsClient, RECONNECT_CYCLE_MS } from "@/ws/client";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("4b UI-javítások egységtesztjei (#1, #3, #4, #5, #9, #11, #14)", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const i18nJsPath = path.resolve(process.cwd(), "../gui_i18n.js");
    const code = fs.readFileSync(i18nJsPath, "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({
      connectionPhase: "connecting",
      activeTargetId: "local",
      targets: [],
      lang: "hu",
      engineVersion: null,
    });
    useDspStore.setState({
      hasEngineState: false,
      bands: [],
      bandsR: [],
      selectedBandIndex: -1,
      preamp: 0,
      modules: {
        eq: false,
        convolver: false,
        loudness: false,
        magic: false,
        crossfeed: false,
        stereo: false,
        bass: false,
        mono: false,
        autogain: false,
        limiter: false,
        outstage: false,
      },
    });
    useSystemStore.setState({ toasts: [] });
  });

  afterEach(() => {
    vi.useRealTimers();
    act(() => {
      root.unmount();
    });
    container.remove();
  });

  it("#3: az offline banner 1,5 s alatt nem villog, 1,5 s után megjelenik Újrapróbálás gombbal, connected-re eltűnik", () => {
    vi.useFakeTimers();
    useAppStore.setState({ connectionPhase: "disconnected" });

    act(() => {
      root.render(<GlobalBanners />);
    });

    // Rövid szakadásnál (1 s) még nem villan fel
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(container.querySelector('[data-testid="banner-engine-offline"]')).toBeNull();

    // 1,5 s elteltével (< 3 s) megjelenik role="alert"-tel és Újrapróbálás gombbal
    act(() => {
      vi.advanceTimersByTime(600);
    });
    const banner = container.querySelector('[data-testid="banner-engine-offline"]');
    expect(banner).not.toBeNull();
    expect(banner?.getAttribute("role")).toBe("alert");
    expect(container.querySelector('[data-testid="btn-engine-retry"]')).not.toBeNull();

    // Csatlakozáskor azonnal eltűnik
    act(() => {
      useAppStore.setState({ connectionPhase: "connected" });
    });
    expect(container.querySelector('[data-testid="banner-engine-offline"]')).toBeNull();
  });

  it("#3: AqulifyWsClient.reconnectNow() azonnal újrakezdi a 0. portról és ciklus végén vár", () => {
    vi.useFakeTimers();
    const urls: string[] = [];
    const sockets: Array<{ close: () => void; onclose: (() => void) | null }> = [];
    const client = new AqulifyWsClient({
      ports: [47899],
      webSocketFactory: (url) => {
        urls.push(url);
        const s = {
          readyState: 0,
          onopen: null,
          onmessage: null,
          onerror: null,
          onclose: null as (() => void) | null,
          send: () => {},
          close() {
            this.readyState = 3;
            this.onclose?.();
          },
        };
        sockets.push(s);
        return s as unknown as WebSocket;
      },
    });

    client.start();
    expect(urls).toHaveLength(1);
    sockets[0]!.close();

    // 1 port körbeért → RECONNECT_CYCLE_MS (1500 ms) várakozás van, nem spammel 150 ms-onként
    vi.advanceTimersByTime(500);
    expect(urls).toHaveLength(1);

    // Kézi Újrapróbálás azonnal indít új kísérletet
    client.reconnectNow();
    expect(urls).toHaveLength(2);

    // Ciklus kivárása is újrapróbál
    sockets[1]!.close();
    vi.advanceTimersByTime(RECONNECT_CYCLE_MS);
    expect(urls).toHaveLength(3);

    client.stop();
  });

  it("#4: az első state üzenet előtt nem üres állapotot mutat (nem '0 aktív' és nem 'Nincs EQ sáv')", () => {
    act(() => {
      root.render(
        <div>
          <DspChainInspector />
          <EqInspectorPanel />
        </div>
      );
    });

    const chainStatus = container.querySelector('[data-testid="dsp-chain-status"]');
    expect(chainStatus?.textContent).toContain("Kapcsolódás");
    expect(chainStatus?.textContent).not.toContain("0 aktív");
    expect(container.querySelector('[data-testid="eq-state-loading"]')).not.toBeNull();
    expect(container.textContent).not.toContain("Nincs EQ sáv");

    // Offline állapotban „A motor nem elérhető”
    act(() => {
      useAppStore.setState({ connectionPhase: "disconnected" });
    });
    expect(container.querySelector('[data-testid="eq-state-unavailable"]')).not.toBeNull();

    // Első state üzenet után áttér normál üres állapotra
    act(() => {
      useAppStore.setState({ connectionPhase: "connected" });
      useDspStore.getState().ingestServerMessage({ type: "state", bands: [], modules: { eq: false } });
    });
    expect(container.querySelector('[data-testid="dsp-chain-status"]')?.textContent).toContain("0 aktív");
    expect(container.textContent).toContain("Nincs EQ sáv");
  });

  it("#5: kikapcsolt EQ-nál eltűnik a klippelési figyelmeztető ikon, az Auto Preamp értéke változatlan", () => {
    useAppStore.setState({ connectionPhase: "connected" });
    useDspStore.setState({
      hasEngineState: true,
      bands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 6, q: 1, width: 4 }],
      selectedBandIndex: 0,
      preamp: 0,
      modules: { ...useDspStore.getState().modules, eq: false },
    });

    act(() => {
      root.render(<EqInspectorPanel />);
    });

    const autoBtnOff = container.querySelector('[data-testid="btn-auto-preamp"]');
    expect(autoBtnOff?.textContent).toContain("-6.5");
    expect(container.querySelector('[data-testid="auto-preamp-clip-warn"]')).toBeNull();

    // EQ bekapcsolásával a figyelmeztetés megjelenik, a számolt érték ugyanaz
    act(() => {
      useDspStore.setState({
        modules: { ...useDspStore.getState().modules, eq: true },
      });
    });
    const autoBtnOn = container.querySelector('[data-testid="btn-auto-preamp"]');
    expect(autoBtnOn?.textContent).toBe(autoBtnOff?.textContent);
    expect(container.querySelector('[data-testid="auto-preamp-clip-warn"]')).not.toBeNull();
  });

  it("#9: sáv törlése visszavonható toastot ad (#1 · 55 Hz törölve + Visszavonás), ami visszaállítja a sávot", () => {
    useAppStore.setState({ connectionPhase: "connected" });
    useDspStore.setState({
      hasEngineState: true,
      bands: [
        { type: 1, mode: 0, slope: 0, freq: 55, gain: 3, q: 1.2, width: 4 },
        { type: 1, mode: 0, slope: 0, freq: 1000, gain: -2, q: 1.0, width: 4 },
      ],
      selectedBandIndex: 0,
      modules: { ...useDspStore.getState().modules, eq: true },
    });

    act(() => {
      root.render(
        <div>
          <EqInspectorPanel />
          <ToastHost />
        </div>
      );
    });

    const delBtn = container.querySelector('[data-testid="btn-delete-band"]') as HTMLButtonElement;
    act(() => {
      delBtn.click();
    });

    expect(useDspStore.getState().bands).toHaveLength(1);
    const toast = container.querySelector('[data-testid="toast-item-info"]');
    expect(toast?.textContent).toContain("#1 · 55 Hz törölve");
    const undoBtn = container.querySelector('[data-testid="toast-action-btn"]') as HTMLButtonElement;
    expect(undoBtn).not.toBeNull();

    act(() => {
      undoBtn.click();
    });
    expect(useDspStore.getState().bands).toHaveLength(2);
    expect(useDspStore.getState().bands[0]!.freq).toBe(55);
  });

  it("#11 és #1: a célpontválasztó csak gépeket tartalmaz, mellette külön '+' gomb és '…' menü van", () => {
    useAppStore.setState({ connectionPhase: "connected" });
    act(() => {
      root.render(<TopRightControls />);
    });

    const select = container.querySelector('[data-testid="select-target-machine"]') as HTMLSelectElement;
    const optionValues = Array.from(select.options).map((o) => o.value);
    expect(optionValues).toEqual(["local"]);
    expect(container.querySelector('[data-testid="btn-add-target"]')).not.toBeNull();
    expect(container.querySelector('[data-testid="btn-top-more"]')).not.toBeNull();
  });

  it("#14: a 'Zenei mappák' gomb a Lejátszó fülön van, az Eszköz fülön nincs", () => {
    useAppStore.setState({ connectionPhase: "connected" });
    act(() => {
      root.render(<DeviceTab />);
    });
    expect(container.textContent).not.toContain("Zenei mappák");

    act(() => {
      root.render(<PlayerTab readOnly={false} isRemote={false} />);
    });
    expect(container.querySelector('[data-testid="btn-player-library-roots"]')).not.toBeNull();
  });
});
