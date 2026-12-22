import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { WhatsNewDialog } from "@/components/dialogs/WhatsNewDialog";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import type { ServerMessage } from "@/ws/protocol";
import { resetClassicUiRetiredNoticeForTest } from "@/utils/classicUiRetired";
import { WHATSNEW_DEFERRED, WHATSNEW_KEY } from "@/utils/whatsNew";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/** Verzióváltás utáni egyszeri újdonságlista: a valódi ablak, a valódi tárolt kulccsal. */
const entry = (version: string, ...hu: string[]) => ({ version, notes: { hu, en: hu.map((s) => `en ${s}`) } });
const LIST = [entry("9.4.0", "ALFA"), entry("9.3.0", "BETA"), entry("9.2.0", "GAMMA"), entry("9.1.0", "DELTA"), entry("9.0.0", "OMEGA")];

describe("Újdonságlista frissítés után", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    delete window.__aqHadState;
    resetClassicUiRetiredNoticeForTest();
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useSystemStore.setState({ activeModal: null, engineStateSeen: false, restoreState: { ...useSystemStore.getState().restoreState, pending: false } });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    useSystemStore.setState({ activeModal: null });
  });

  /** A motor üzenetei a valódi táron át: a `restore` mindig az első `state` előtt jön (ws_bridge.hpp). */
  const engine = (msg: Record<string, unknown>) =>
    act(() => useSystemStore.getState().ingestServerMessage(msg as unknown as ServerMessage));
  const restore = (pending: boolean) => engine({ type: "restore", pending, mode: pending ? "ask" : "always" });
  const state = () => engine({ type: "state" });
  const clickOk = () =>
    act(() => [...document.querySelectorAll("button")].find((b) => b.textContent === "Rendben")!.click());

  function start(version = "9.4.0", versions = LIST, connect = true) {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    act(() => root.render(<WhatsNewDialog version={version} versions={versions} />));
    if (connect) state();
  }
  const dialog = () => document.querySelector('[data-testid="dialog-whatsnew"]');

  it("friss telepítésnél nem jelenik meg, de a verziót megjegyzi", () => {
    start();
    expect(dialog()).toBeNull();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.4.0");
  });

  it("frissítés után egyszer megjelenik, a kihagyottak közül legfeljebb három verzióval", () => {
    localStorage.setItem(WHATSNEW_KEY, "9.0.0");
    window.__aqHadState = true;
    start();
    const text = dialog()!.textContent!;
    for (const s of ["ALFA", "BETA", "GAMMA"]) expect(text).toContain(s);
    expect(text).not.toContain("DELTA");
    expect(text).toContain("még 1 további");
    clickOk();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.4.0");

    act(() => root.unmount());
    container.remove();
    useSystemStore.setState({ activeModal: null });
    start();
    expect(dialog()).toBeNull();
  });

  it("aki még nem látta, de már használta a programot, csak a futó verziót kapja", () => {
    window.__aqHadState = true;
    start();
    expect(dialog()!.textContent).toContain("ALFA");
    expect(dialog()!.textContent).not.toContain("BETA");
  });

  it("a futó verzió hiányzó bejegyzésénél nem jelenik meg, és a tárolt verzió marad", () => {
    localStorage.setItem(WHATSNEW_KEY, "9.4.0");
    start("9.5.0");
    expect(dialog()).toBeNull();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.4.0");
  });

  it("visszalépésnél nem jelenik meg, és a tárolt verzió nem csökken", () => {
    localStorage.setItem(WHATSNEW_KEY, "9.4.0");
    start("9.3.0");
    expect(dialog()).toBeNull();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.4.0");
  });

  it("a régi felület megszűnéséről szóló tájékoztatóval nem egyszerre: a következő indításra marad", () => {
    localStorage.setItem("aqulify_ui_version", "4");
    window.__aqHadState = true;
    start();
    expect(dialog()).toBeNull();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe(WHATSNEW_DEFERRED);

    act(() => root.unmount());
    container.remove();
    resetClassicUiRetiredNoticeForTest();
    start();
    expect(dialog()!.textContent).toContain("ALFA");
  });

  it("nyitott ablak fölé nem ugrik fel; megvárja, amíg bezárul", () => {
    localStorage.setItem(WHATSNEW_KEY, "9.3.0");
    useSystemStore.setState({ activeModal: "remote" });
    start();
    expect(dialog()).toBeNull();
    expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.3.0");
    act(() => useSystemStore.getState().closeModal());
    expect(dialog()).not.toBeNull();
  });

  describe("a visszaállítási kérdés és a motorkapcsolat", () => {
    beforeEach(() => {
      localStorage.setItem(WHATSNEW_KEY, "9.3.0");
      window.__aqHadState = true;
    });

    it("(a) visszaállítási kérdésnél a válasz után jelenik meg", () => {
      start("9.4.0", LIST, false);
      restore(true);
      state();
      expect(useSystemStore.getState().activeModal).toBe("restore");
      expect(dialog()).toBeNull();
      act(() => useSystemStore.getState().sendRestoreChoice("default", { chain: true, multi: true, audio: true }, false));
      expect(dialog()).not.toBeNull();
      expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.3.0");
    });

    it("(b) kérdés nélkül az első állapot után azonnal megjelenik", () => {
      start("9.4.0", LIST, false);
      expect(dialog()).toBeNull();
      restore(false);
      state();
      expect(dialog()).not.toBeNull();
    });

    it("(c) elnyomás után visszajön, és a verziót csak a bezárás jegyzi meg", () => {
      start();
      act(() => useSystemStore.getState().openModal("pairRequest"));
      expect(dialog()).toBeNull();
      expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.3.0");
      act(() => useSystemStore.getState().closeModal());
      expect(dialog()).not.toBeNull();
      expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.3.0");
      clickOk();
      expect(dialog()).toBeNull();
      expect(useSystemStore.getState().activeModal).toBeNull();
      expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.4.0");
    });

    it("(d) motorkapcsolat nélkül nem nyílik meg, és nem jegyzi látottnak", () => {
      useAppStore.setState({ connectionPhase: "disconnected" });
      start("9.4.0", LIST, false);
      expect(dialog()).toBeNull();
      expect(localStorage.getItem(WHATSNEW_KEY)).toBe("9.3.0");
    });
  });

  it("a csomagolt adat a whatsnew.json legutóbbi verzióit tartalmazza, magyar és angol szöveggel", () => {
    expect(__AQULIFY_WHATSNEW__.length).toBeGreaterThan(0);
    expect(__AQULIFY_WHATSNEW__.length).toBeLessThanOrEqual(6);
    expect(Object.keys(__AQULIFY_WHATSNEW__[0]!.notes!)).toEqual(expect.arrayContaining(["hu", "en"]));
  });

  it("az index.html boot szkriptje az első írás előtt jelzi, volt-e korábbi beállítás", () => {
    const html = fs.readFileSync(path.resolve(process.cwd(), "index.html"), "utf8");
    const guard = /<script>([\s\S]*?)<\/script>/.exec(html)![1]!;
    const run = () => {
      new Function(guard)();
      return window.__aqHadState;
    };
    vi.useFakeTimers();
    expect(run()).toBe(false);
    localStorage.setItem("aether_lang", "hu");
    expect(run()).toBe(true);
    vi.useRealTimers();
    container = document.createElement("div");
    root = createRoot(container);
  });
});
