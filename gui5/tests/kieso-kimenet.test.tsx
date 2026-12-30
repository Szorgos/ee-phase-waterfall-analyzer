/** Kiesett ASIO / kizárólagos mód: a felület megmondja, miért szünetel a zene; az állapotok a Windows-motor mezőivel. */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { PlayerTab } from "@/views/settings/PlayerTab";

vi.mock("@/ws/session", async (importOriginal) => ({
  ...(await importOriginal<typeof import("@/ws/session")>()),
  sendEngineMessage: vi.fn(),
}));

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const INITIAL = useSystemStore.getState();
let container: HTMLDivElement;
let root: Root;

const EXCL_OFF = { want: false, active: false, fallback: "", hr: "0x00000000", format: "", exact: true };
const EXCL_BUSY = { ...EXCL_OFF, want: true, fallback: "busy", hr: "0x8889000A" };
const EXCL_ON = { ...EXCL_OFF, want: true, active: true, format: "PCM 24" };
const asioOut = (error: string) => ({ want: true, active: false, driver: "DAC ASIO", error, detail: "" });
const ASIO_ON = { want: true, active: true, driver: "DAC ASIO", error: "", detail: "", format: "Int32LSB" };

/** Állapotüzenet; `enginePath`: a jelút (nincs betöltött szám vagy elengedett kimenet: hiányzik) */
async function status(enginePath: object | undefined, playing: boolean, more: object = {}) {
  await act(async () =>
    useSystemStore.getState().ingestServerMessage({
      type: "status",
      platform: "windows",
      source: "WASAPI loopback",
      media: { available: true, app: "Aqulify", title: "x", playing },
      ...(enginePath ? { path: enginePath } : {}),
      ...more,
    } as never),
  );
}

const toasts = () => useSystemStore.getState().toasts.map((t) => t.text);
const row = (id: string) => container.querySelector(`[data-testid="${id}"]`)?.textContent ?? null;

const ASIO_TEXT =
  "Az ASIO nem indult el (a DAC eltűnt (kihúzták vagy kikapcsolták)); a lejátszás szünetel. A Lejátszás gomb újrapróbálja.";
const EXCL_TEXT =
  "A kizárólagos mód nem indult el (az eszközt egy másik program használja); a lejátszás szünetel, mert megosztott módban hangosabb lehetne.";

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(async () => {
  vi.useFakeTimers();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeTargetId: "local" });
  useSystemStore.setState(
    {
      ...INITIAL,
      audioCaps: { player: true, exclusive: true, asio: true, asioDrivers: [{ id: "d1", name: "DAC ASIO" }] },
      audioOpts: { ...INITIAL.audioOpts, exclusive: true, asio: true, exclHwVolume: false },
      lastStatus: null,
      toasts: [],
    },
    true,
  );
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  await act(async () => root.render(<PlayerTab readOnly={false} isRemote={false} />));
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  vi.useRealTimers();
});

describe("kiesett kimenet", () => {
  it("ASIO: az ok a beállításnál és egyszeri értesítésben; sikeres újraindulás után mindkettő eltűnik", async () => {
    await status({ exclusive: EXCL_OFF, asio: ASIO_ON, digitalVolume: true }, true);
    expect(toasts()).toEqual([]);

    const held = { exclusive: EXCL_OFF, asio: asioOut("device_lost"), digitalVolume: true };
    await status(held, false);
    expect(row("ao-asio-held")).toBe(ASIO_TEXT);
    expect(toasts()).toEqual([ASIO_TEXT]);

    // az értesítés lejár, és a további állapotüzenetek nem hozzák vissza; a beállításnál ott marad
    await act(async () => vi.advanceTimersByTime(9500));
    await status(held, false);
    await status(held, false);
    expect(toasts()).toEqual([]);
    expect(row("ao-asio-held")).toBe(ASIO_TEXT);

    // újra szól, majd megint kiesik: ez új esemény; a siker az értesítést is leveszi
    await status({ exclusive: EXCL_OFF, asio: ASIO_ON, digitalVolume: true }, true);
    expect(row("ao-asio-held")).toBeNull();
    await status(held, false);
    expect(toasts()).toEqual([ASIO_TEXT]);
    await status({ exclusive: EXCL_OFF, asio: ASIO_ON, digitalVolume: true }, true);
    expect(toasts()).toEqual([]);
  });

  it("ASIO: a meghajtó újraindítás-kérésénél nem állítja, hogy a lejátszó újranyitotta", async () => {
    await status({ exclusive: EXCL_OFF, asio: asioOut("reset"), digitalVolume: true }, false);
    expect(row("ao-asio-held")).toContain("(a meghajtó újraindítást kért)");
  });

  it("ASIO: nincs üzenet szóló zenénél (újranyitás közben), a még meg nem nyitott meghajtónál és kikapcsolás után", async () => {
    await status({ exclusive: EXCL_OFF, asio: asioOut("reset") }, true);
    await status({ exclusive: EXCL_OFF, asio: asioOut("not_open") }, false);
    expect(row("ao-asio-held")).toBeNull();
    expect(toasts()).toEqual([]);

    await status({ exclusive: EXCL_OFF, asio: asioOut("no_driver"), digitalVolume: true }, false);
    expect(toasts()).toHaveLength(1);
    await status({ exclusive: EXCL_OFF, digitalVolume: true }, false);
    expect(row("ao-asio-held")).toBeNull();
    expect(toasts()).toEqual([]);
  });

  it("más program zenéje közben is látszik, hogy az Aqulify száma szünetel", async () => {
    await status({ exclusive: EXCL_OFF, asio: asioOut("device_lost") }, true, { media: { available: true, app: "Böngésző", playing: true } });
    expect(row("ao-asio-held")).toBe(ASIO_TEXT);
  });

  it("kizárólagos mód: a védelem miatt szünetel, sikeres újraindulás után eltűnik", async () => {
    await status({ exclusive: EXCL_BUSY, digitalVolume: true }, false);
    await status({ exclusive: EXCL_BUSY, digitalVolume: true }, false);
    expect(row("ao-excl-held")).toBe(EXCL_TEXT);
    expect(toasts()).toEqual([EXCL_TEXT]);

    await status({ exclusive: EXCL_ON, digitalVolume: true }, true);
    expect(row("ao-excl-held")).toBeNull();
    expect(toasts()).toEqual([]);
  });

  it("kizárólagos mód: ha megosztottan szól, a mai szöveg marad; a felhasználó szünete nem kiesés", async () => {
    await status({ exclusive: EXCL_BUSY, digitalVolume: false }, true);
    expect(row("ao-excl-held")).toBe(
      "A kizárólagos mód nem indult el (az eszközt egy másik program használja), megosztott módban szól",
    );
    await status({ exclusive: EXCL_BUSY, digitalVolume: false }, false);
    expect(row("ao-excl-held")).toBeNull();
    expect(toasts()).toEqual([]);
  });

  it("kizárólagos mód hardveres hangerővel: a láncot a megosztott út nem adná, ezért szünetel", async () => {
    await act(async () => useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, exclHwVolume: true } })));
    const p = { exclusive: EXCL_BUSY, digitalVolume: false, dspTransparent: false };
    await status(p, false, { source: "EQ APO plugin" });
    expect(row("ao-excl-held")).toBeNull();
    await status(p, false);
    expect(row("ao-excl-held")).toBe(EXCL_TEXT);
  });

  it("Linuxon és macOS-en nem jelenik meg", async () => {
    await status({ exclusive: EXCL_BUSY, digitalVolume: true }, false, { platform: "linux" });
    expect(row("ao-excl-held")).toBeNull();
    expect(toasts()).toEqual([]);
  });
});
