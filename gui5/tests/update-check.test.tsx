/**
 * Frissítés-keresés: a valódi Általános fül és Frissítés ablak, utánzott hálózattal és natív hídakkal.
 * A tároló nevét, a natív engedélylistákat és a motor fázisait a forrásfájlokból olvassa ki.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { UpdateDialog } from "@/components/dialogs/UpdateDialog";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { UPD_API, UPD_PAGE, UPD_REPO, isNewer, useUpdateStore } from "@/utils/updateCheck";
import { GeneralTab } from "@/views/settings/GeneralTab";
import type { EngineStatusMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

const releaseJson = (ver: string, url = `https://github.com/${UPD_REPO}/releases/tag/v${ver}`) => ({
  tag_name: `v${ver}`,
  html_url: url,
});

describe("Frissítés-keresés", () => {
  let container: HTMLDivElement;
  let root: Root;
  let fetchMock: ReturnType<typeof vi.fn>;
  let openUrl: ReturnType<typeof vi.fn>;
  let send: ReturnType<typeof vi.fn>;
  let release: unknown;

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(repoFile("gui_i18n.js"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    release = releaseJson("5.0.3");
    // Csak a saját tároló címe ad választ, minden más 404 (mint a GitHub)
    fetchMock = vi.fn(async (url: string) =>
      url === "https://api.github.com/repos/Szorgos/ee-phase-waterfall-analyzer/releases/latest" && release
        ? { ok: true, status: 200, json: async () => release }
        : { ok: false, status: 404, json: async () => ({}) }
    );
    vi.stubGlobal("fetch", fetchMock);
    openUrl = vi.fn();
    (window as unknown as { aetherOpenUrl: unknown }).aetherOpenUrl = openUrl;
    send = vi.fn();
    vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(send as typeof wsSession.sendEngineMessage);
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", engineVersion: "5.0.2", activeTargetId: "local" });
    useSystemStore.setState({ activeModal: null, lastStatus: null, updateResultError: null, toasts: [] });
    useUpdateStore.setState({ latest: null, popupPending: false });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    delete (window as unknown as { aetherOpenUrl?: unknown }).aetherOpenUrl;
    vi.useRealTimers();
    vi.unstubAllGlobals();
    vi.restoreAllMocks();
  });

  const status = (s: Partial<EngineStatusMessage>) =>
    act(() => useSystemStore.setState({ lastStatus: { type: "status", ...s } as EngineStatusMessage }));

  const render = (tab = true) =>
    act(() =>
      root.render(
        <>
          {tab && <GeneralTab readOnly={false} isRemote={false} />}
          <UpdateDialog />
        </>
      )
    );

  const q = (id: string) => document.querySelector<HTMLButtonElement>(`[data-testid="${id}"]`);
  const click = async (el: Element | null | undefined) => {
    expect(el).toBeTruthy();
    await act(async () => {
      (el as HTMLElement).click();
    });
  };
  const button = (text: string, scope: ParentNode = document) =>
    Array.from(scope.querySelectorAll("button")).find((b) => b.textContent?.trim() === text);
  const toasts = () => useSystemStore.getState().toasts.map((x) => x.text);

  it("a tároló neve egyezik a motoréval és a régi felületével", () => {
    expect(repoFile("include/update_logic.hpp")).toContain(`kRepo = "${UPD_REPO}"`);
    expect(repoFile("gui_integrated_system.html")).toContain(`const UPD_REPO = "${UPD_REPO}"`);
    expect(UPD_API).toBe(`https://api.github.com/repos/${UPD_REPO}/releases/latest`);
  });

  it("csak a szigorúan újabb X.Y.Z számít", () => {
    expect(isNewer("5.0.10", "5.0.9")).toBe(true);
    expect(isNewer("5.1.0", "5.0.9")).toBe(true);
    expect(isNewer("5.0.2", "5.0.2")).toBe(false);
    expect(isNewer("5.0.2", "5.0.3")).toBe(false);
    expect(isNewer("5.0", "4.0.0")).toBe(false);
    expect(isNewer("5.0.3", "")).toBe(false);
  });

  it("kézi keresés: ha a motor még nem tud az új kiadásról, az ablak és a telepítés akkor is a talált verzióval dolgozik", async () => {
    status({ platform: "windows" });
    render();
    await click(q("btn-update-check"));

    expect(fetchMock.mock.calls[0]![0]).toBe(UPD_API);
    expect(toasts()).toContain("Új verzió érhető el: 5.0.3");
    expect(q("dialog-update")?.textContent).toContain("Jelenlegi: 5.0.2 · Új: 5.0.3");

    await click(q("btn-update-install"));
    await click(button("Frissítés", document.querySelector('[role="alertdialog"]')!));
    expect(send).toHaveBeenCalledWith({ type: "update_install", version: "5.0.3" });
  });

  it.each(["5.0.2", "5.0.1"])("kézi keresés: a %s kiadás nem újabb az 5.0.2-nél", async (ver) => {
    release = releaseJson(ver);
    render();
    await click(q("btn-update-check"));
    expect(toasts()).toEqual(["A legfrissebb verzió fut (5.0.2)."]);
    expect(q("dialog-update")).toBeNull();
  });

  it("kézi keresés: hálózati hibánál nem állítja, hogy friss", async () => {
    release = null;
    render();
    await click(q("btn-update-check"));
    expect(toasts()).toEqual(["A keresés nem sikerült (nincs hálózat?)."]);
  });

  it("Linuxon a „Frissítés” a saját kiadási oldalt nyitja, amit mindhárom natív ablak átenged", async () => {
    // A motor update_available mezőjében nincs url
    status({ platform: "linux", install: "deb", update_available: { ver: "5.0.3" } } as Partial<EngineStatusMessage>);
    render(false);
    act(() => useSystemStore.getState().openModal("update"));
    await click(q("btn-update-page"));

    const url = openUrl.mock.calls[0]![0] as string;
    expect(url).toBe(UPD_PAGE);
    const header = repoFile("include/external_url_allow.hpp");
    const block = header.match(/kAllowedExternalUrlPrefixes\s*=\s*\{([\s\S]*?)\};/)![1]!;
    const allowed = [...block.matchAll(/^[ \t]*"([^"]+)"/gm)].map((m) => m[1]!);
    expect(allowed.length).toBeGreaterThan(0);
    expect(allowed.some((prefix) => url.startsWith(prefix))).toBe(true);
    for (const file of ["src/aether_gui_linux.cpp", "windows/gui/aether_gui.cpp", "macos/app/main.mm"]) {
      const src = repoFile(file);
      expect(src, file).toContain('#include "external_url_allow.hpp"');
      expect(src, file).toContain("aqulify::isAllowedExternalUrl(");
    }
  });

  it("idegen címet nem nyit meg a kiadás helyett", async () => {
    release = releaseJson("5.0.3", "https://example.com/hamis");
    status({ platform: "linux", install: "deb" } as Partial<EngineStatusMessage>);
    render();
    await click(q("btn-update-check"));
    await click(q("btn-update-page"));
    expect(openUrl).toHaveBeenCalledWith(UPD_PAGE);
  });

  it("a motor minden fázisa lefordított feliratot kap, és közben a gomb nem nyomható", async () => {
    const sources = repoFile("windows/engine/updater.hpp") + repoFile("macos/app/mac_updater.hpp");
    const phases = new Set(
      [...sources.matchAll(/(?:set\(|phase_ = (?:err\.empty\(\) \? )?)"(\w+)"/g)].map((m) => m[1]!)
    );
    expect([...phases].sort()).toEqual(["download", "installing", "launch", "open", "opened", "verify"]);

    status({ platform: "windows", update_available: { ver: "5.0.3" } } as Partial<EngineStatusMessage>);
    render(false);
    act(() => useSystemStore.getState().openModal("update"));
    for (const phase of phases) {
      status({
        platform: "windows",
        update_available: { ver: "5.0.3" },
        update: { version: "5.0.3", phase, got: 0, total: 0, error: "" },
      } as Partial<EngineStatusMessage>);
      const text = q("update-status")?.textContent ?? "";
      expect(text, phase).not.toBe("");
      expect(text, phase).not.toBe(phase);
      expect(text.startsWith("upd."), phase).toBe(false);
      expect(q("btn-update-install")?.disabled, phase).toBe(true);
    }
    status({
      platform: "windows",
      update_available: { ver: "5.0.3" },
      update: { version: "5.0.3", phase: "download", got: 25, total: 100, error: "" },
    } as Partial<EngineStatusMessage>);
    expect(q("update-status")?.textContent).toBe("Letöltés: 25%");
    expect(q("update-error")).toBeNull();
  });

  it("sikertelen telepítés után érthető hiba, és a gomb a kiadás oldalát nyitja meg", async () => {
    status({
      platform: "windows",
      update_available: { ver: "5.0.3" },
      update: { version: "5.0.3", phase: "error", error: "checksum" },
    } as Partial<EngineStatusMessage>);
    render(false);
    act(() => useSystemStore.getState().openModal("update"));
    expect(q("update-error")?.textContent).toContain("A letöltött fájl ellenőrzése nem sikerült");
    expect(q("update-error")?.textContent).toContain("a kiadás oldaláról kézzel is letöltheted");
    expect(q("update-status")).toBeNull();
    expect(q("btn-update-install")).toBeNull();
    await click(q("btn-update-page"));
    expect(openUrl).toHaveBeenCalledWith(UPD_PAGE);
  });

  it("a „már folyamatban van” válasz nem cseréli le a telepítés gombot", () => {
    status({ platform: "windows", update_available: { ver: "5.0.3" } } as Partial<EngineStatusMessage>);
    useSystemStore.setState({ updateResultError: "busy" });
    render(false);
    act(() => useSystemStore.getState().openModal("update"));
    expect(q("update-error")?.textContent?.trim()).toBe("Már folyamatban van egy frissítés.");
    expect(q("btn-update-install")).not.toBeNull();
  });

  // ---- Napi automatikus keresés ----

  const startAndWait = async (tab = false) => {
    vi.useFakeTimers();
    render(tab);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
  };
  const remount = () => {
    act(() => root.unmount());
    root = createRoot(container);
    useSystemStore.setState({ activeModal: null });
  };

  it("indulás után keres, újabb verziónál ablakot mutat, 24 órán belül nem kérdez újra", async () => {
    await startAndWait();
    expect(fetchMock).toHaveBeenCalledTimes(1);
    expect(q("dialog-update")?.textContent).toContain("Új: 5.0.3");

    remount();
    render(false);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
    expect(fetchMock).toHaveBeenCalledTimes(1);

    vi.setSystemTime(Date.now() + 25 * 3600 * 1000);
    remount();
    render(false);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
    expect(fetchMock).toHaveBeenCalledTimes(2);
  });

  it.each(["aqulify_upd_auto", "aq_upd_auto"])("kikapcsolva (%s = 0) nem keres", async (key) => {
    localStorage.setItem(key, "0");
    await startAndWait(true);
    expect(fetchMock).not.toHaveBeenCalled();
    expect((q("settings-update-auto") as unknown as HTMLInputElement).checked).toBe(false);

    // Bekapcsoláskor rögtön keres, és a közös kulcsba ír
    await click(q("settings-update-auto"));
    expect(localStorage.getItem("aqulify_upd_auto")).toBe("1");
    expect(localStorage.getItem("aq_upd_auto")).toBeNull();
    expect(fetchMock).toHaveBeenCalledTimes(1);
    expect(q("dialog-update")).not.toBeNull();
  });

  it("a „Kihagyom ezt a verziót” után nem ugrik fel, a kézi keresés viszont megmutatja", async () => {
    await startAndWait();
    await click(button("Kihagyom ezt a verziót"));
    expect(localStorage.getItem("aqulify_upd_skip")).toBe("5.0.3");

    localStorage.removeItem("aqulify_upd_last");
    remount();
    render(true);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
    expect(fetchMock).toHaveBeenCalledTimes(2);
    expect(q("dialog-update")).toBeNull();

    await click(q("btn-update-check"));
    expect(q("dialog-update")).not.toBeNull();
  });

  it("más nyitott ablak fölé nem ugrik, a bezárása után jelenik meg", async () => {
    useSystemStore.setState({ activeModal: "support" });
    await startAndWait();
    expect(useSystemStore.getState().activeModal).toBe("support");
    act(() => useSystemStore.getState().closeModal());
    expect(useSystemStore.getState().activeModal).toBe("update");
  });

  it("távoli gép vezérlése közben nem keres", async () => {
    useAppStore.setState({ activeTargetId: "pi" });
    await startAndWait();
    expect(fetchMock).not.toHaveBeenCalled();
  });
});
