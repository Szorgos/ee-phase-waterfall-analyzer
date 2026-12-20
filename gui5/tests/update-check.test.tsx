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
import {
  UPD_API,
  UPD_NOTES_MAX_BYTES,
  UPD_PAGE,
  UPD_RAW_BASE,
  UPD_REPO,
  buildReleaseNoteGroups,
  fetchReleaseNotes,
  isNewer,
  releaseNotesUrl,
  useUpdateStore,
  validTagName,
} from "@/utils/updateCheck";
import { GeneralTab } from "@/views/settings/GeneralTab";
import type { EngineStatusMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

const releaseJson = (ver: string, url = `https://github.com/${UPD_REPO}/releases/tag/v${ver}`) => ({
  tag_name: `v${ver}`,
  html_url: url,
});

const notesUrl = (tag: string) => `${UPD_RAW_BASE}/${encodeURIComponent(tag)}/whatsnew.json`;

const makeTextResponse = (text: string, status = 200, headers: Record<string, string> = {}) => ({
  ok: status >= 200 && status < 300,
  status,
  headers: new Headers(headers),
  text: async () => text,
  json: async () => JSON.parse(text),
});

describe("Frissítés-keresés", () => {
  let container: HTMLDivElement;
  let root: Root;
  let fetchMock: ReturnType<typeof vi.fn>;
  let openUrl: ReturnType<typeof vi.fn>;
  let send: ReturnType<typeof vi.fn>;
  let release: unknown;
  let notesResponse: () => Promise<unknown>;

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(repoFile("gui_i18n.js"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    release = releaseJson("5.0.3");
    notesResponse = async () => makeTextResponse("", 404);
    // Csak a saját tároló címe ad választ, minden más 404 (mint a GitHub)
    fetchMock = vi.fn(async (url: string) => {
      if (url === "https://api.github.com/repos/Szorgos/ee-phase-waterfall-analyzer/releases/latest" && release) {
        return { ok: true, status: 200, json: async () => release };
      }
      if (url.startsWith(`${UPD_RAW_BASE}/`) && url.endsWith("/whatsnew.json")) {
        return notesResponse();
      }
      return { ok: false, status: 404, headers: new Headers(), text: async () => "", json: async () => ({}) };
    });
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
    useUpdateStore.setState({ latest: null, popupPending: false, notes: null, notesTag: null });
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

  const apiCalls = () => fetchMock.mock.calls.filter((c) => c[0] === UPD_API);
  const notesCalls = () =>
    fetchMock.mock.calls.filter((c) => String(c[0]).startsWith(`${UPD_RAW_BASE}/`));

  it("indulás után keres, újabb verziónál ablakot mutat, 24 órán belül nem kérdez újra", async () => {
    await startAndWait();
    expect(apiCalls()).toHaveLength(1);
    expect(notesCalls()).toHaveLength(1);
    expect(q("dialog-update")?.textContent).toContain("Új: 5.0.3");

    remount();
    render(false);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
    expect(apiCalls()).toHaveLength(1);

    vi.setSystemTime(Date.now() + 25 * 3600 * 1000);
    remount();
    render(false);
    await act(async () => {
      await vi.advanceTimersByTimeAsync(4000);
    });
    expect(apiCalls()).toHaveLength(2);
    // Ugyanarra a címkére munkamenetenként legfeljebb egyszer tölti le az újdonságokat
    expect(notesCalls()).toHaveLength(1);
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
    expect(apiCalls()).toHaveLength(1);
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
    expect(apiCalls()).toHaveLength(2);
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

  // ---- Újdonságok a frissítési ablakban (L12, A változat) ----

  const flushMicrotasks = async () => {
    await act(async () => {
      for (let i = 0; i < 6; i++) await Promise.resolve();
    });
  };

  it("új verziónál a pontok a legújabb elöl, a választott nyelven (majd en, végül hu) jelennek meg", async () => {
    release = releaseJson("5.0.5");
    const sample = {
      versions: [
        { version: "5.0.2", notes: { hu: ["Régi 5.0.2 pont"], en: ["Old 5.0.2 note"] } },
        { version: "5.0.3", notes: { hu: ["Csak magyar 5.0.3 pont"] } },
        { version: "5.0.4", notes: { hu: ["Magyar 5.0.4 pont"], en: ["English 5.0.4 note"] } },
        {
          version: "5.0.5",
          notes: {
            hu: ["Magyar 5.0.5 pont"],
            en: ["English 5.0.5 note"],
            de: ["Deutscher 5.0.5 Punkt"],
          },
        },
        { version: "5.0.6", notes: { hu: ["Jövőbeli 5.0.6 pont"] } },
      ],
    };
    notesResponse = async () => makeTextResponse(JSON.stringify(sample));

    useAppStore.setState({ lang: "de", engineVersion: "5.0.2", activeTargetId: "local" });
    await startAndWait();

    expect(notesCalls()[0]![0]).toBe(notesUrl("v5.0.5"));
    const list = q("update-notes");
    expect(list).not.toBeNull();
    expect(q("dialog-update")?.textContent).not.toContain("A változások a kiadás oldalán olvashatók.");

    const text = list!.textContent ?? "";
    expect(text).toContain("Deutscher 5.0.5 Punkt");
    expect(text).toContain("English 5.0.4 note");
    expect(text).toContain("Csak magyar 5.0.3 pont");
    expect(text).not.toContain("Old 5.0.2 note");
    expect(text).not.toContain("Jövőbeli 5.0.6 pont");

    // Legújabb verzió elöl
    expect(text.indexOf("5.0.5")).toBeLessThan(text.indexOf("5.0.4"));
    expect(text.indexOf("5.0.4")).toBeLessThan(text.indexOf("5.0.3"));
  });

  it("üres tömbnél is működik a nyelvi tartalék és a csoportosítás", () => {
    const groups = buildReleaseNoteGroups(
      [
        { version: "5.0.3", notes: { de: ["   "], en: ["EN fallback"], hu: ["HU fallback"] } },
        { version: "5.0.4", notes: { hu: ["HU only"] } },
      ],
      "5.0.2",
      "5.0.4",
      "de"
    );
    expect(groups.map((g) => [g.version, g.notes])).toEqual([
      ["5.0.4", ["HU only"]],
      ["5.0.3", ["EN fallback"]],
    ]);
  });

  it("10 pont fölött verziónként csak az első pont látszik, a többi helyén az upd.more sor", async () => {
    release = releaseJson("5.0.6");
    const sample = {
      versions: [
        { version: "5.0.6", notes: { hu: ["6A", "6B", "6C"] } },
        { version: "5.0.5", notes: { hu: ["5A", "5B", "5C"] } },
        { version: "5.0.4", notes: { hu: ["4A", "4B", "4C"] } },
        { version: "5.0.3", notes: { hu: ["3A", "3B", "3C"] } },
      ],
    };
    notesResponse = async () => makeTextResponse(JSON.stringify(sample));

    await startAndWait();
    const list = q("update-notes");
    expect(list).not.toBeNull();
    const text = list!.textContent ?? "";
    expect(text).toContain("6A");
    expect(text).toContain("5A");
    expect(text).toContain("4A");
    expect(text).toContain("3A");
    expect(text).not.toContain("6B");
    expect(text).not.toContain("5C");
    expect(text).not.toContain("4B");
    expect(text).not.toContain("3C");
    expect(q("update-notes-more")?.textContent).toBe("…és még 8 további változás (a kiadás oldalán olvasható).");
  });

  it("egyetlen verziónál is rövidít 10 pont fölött", () => {
    const many = Array.from({ length: 12 }, (_, i) => `Pont ${i + 1}`);
    const groups = buildReleaseNoteGroups(
      [{ version: "5.0.3", notes: { hu: many } }],
      "5.0.2",
      "5.0.3",
      "hu"
    );
    expect(groups).toEqual([{ version: "5.0.3", notes: ["Pont 1"], hidden: 11 }]);
  });

  it("pontosan 10 pontnál még nem rövidít", () => {
    const groups = buildReleaseNoteGroups(
      [
        { version: "5.0.4", notes: { hu: ["1", "2", "3", "4", "5"] } },
        { version: "5.0.3", notes: { hu: ["6", "7", "8", "9", "10"] } },
      ],
      "5.0.2",
      "5.0.4",
      "hu"
    );
    expect(groups.reduce((s, g) => s + g.notes.length, 0)).toBe(10);
    expect(groups.reduce((s, g) => s + g.hidden, 0)).toBe(0);
  });

  it.each([
    ["404", async () => makeTextResponse("", 404)],
    ["hálózati hiba", async () => Promise.reject(new Error("offline"))],
    ["hibás JSON", async () => makeTextResponse("{rossz json")],
    ["hiányzó versions tömb", async () => makeTextResponse(JSON.stringify({ ok: true }))],
    [
      "túl nagy Content-Length fejléc",
      async () =>
        makeTextResponse(JSON.stringify({ versions: [] }), 200, {
          "content-length": String(UPD_NOTES_MAX_BYTES + 1),
        }),
    ],
    [
      "túl nagy tényleges választest",
      async () => makeTextResponse("x".repeat(UPD_NOTES_MAX_BYTES + 16), 200),
    ],
  ])("sikertelen letöltés (%s) esetén az upd.noNotes marad, hibaüzenet nélkül", async (_label, handler) => {
    notesResponse = handler;
    await startAndWait();
    expect(q("update-notes")).toBeNull();
    expect(q("update-error")).toBeNull();
    expect(q("dialog-update")?.textContent).toContain("A változások a kiadás oldalán olvashatók.");
  });

  it("érvénytelen címkénél nem indul kérés és az upd.noNotes marad", async () => {
    const badTags = ["../master/whatsnew", "v5.0.3/evil", "main", "v5.0.3?x=1", "vv5.0.3", "12345.0.0", ""];
    for (const tag of badTags) {
      expect(validTagName(tag), tag).toBe(false);
      expect(releaseNotesUrl(tag), tag).toBeNull();
      expect(await fetchReleaseNotes(tag), tag).toBeNull();
    }
    expect(fetchMock).not.toHaveBeenCalled();

    release = { tag_name: "v5.0.3/evil", html_url: `https://github.com/${UPD_REPO}/releases/tag/v5.0.3` };
    await startAndWait();
    expect(notesCalls()).toHaveLength(0);
    expect(q("dialog-update")).toBeNull();
  });

  it("távoli gépnél nincs letöltés és nem látszik a helyi lista sem", async () => {
    useUpdateStore.setState({
      latest: { ver: "5.0.3", tag: "v5.0.3", url: UPD_PAGE },
      notesTag: "v5.0.3",
      notes: [{ version: "5.0.3", notes: { hu: ["Helyi újdonság"] } }],
    });
    useAppStore.setState({ activeTargetId: "pi" });
    status({ update_available: { ver: "5.0.3" } } as Partial<EngineStatusMessage>);

    expect(await fetchReleaseNotes("v5.0.4")).toBeNull();
    expect(notesCalls()).toHaveLength(0);

    render(false);
    act(() => useSystemStore.getState().openModal("update"));
    expect(q("update-notes")).toBeNull();
    expect(q("dialog-update")?.textContent).toContain("A változások a kiadás oldalán olvashatók.");
  });

  it("kézi keresés: új verziónál csak egyszer tölti le az újdonságokat, friss verziónál egyszer sem", async () => {
    release = releaseJson("5.0.2");
    render();
    await click(q("btn-update-check"));
    expect(notesCalls()).toHaveLength(0);

    release = releaseJson("5.0.3");
    notesResponse = async () =>
      makeTextResponse(
        JSON.stringify({ versions: [{ version: "5.0.3", notes: { hu: ["Új kézi pont"] } }] })
      );
    await click(q("btn-update-check"));
    await flushMicrotasks();
    expect(notesCalls()).toHaveLength(1);
    expect(q("update-notes")?.textContent).toContain("Új kézi pont");

    await click(q("btn-update-check"));
    await flushMicrotasks();
    expect(notesCalls()).toHaveLength(1);
  });

  it("streaming túl nagy válasz olvasásakor leállítja a streamet és null-t ad", async () => {
    const cancelSpy = vi.fn(async () => {});
    const half = new Uint8Array(Math.floor(UPD_NOTES_MAX_BYTES / 2) + 10);
    let sent = 0;
    const stream = new ReadableStream<Uint8Array>({
      pull(controller) {
        if (sent < 10) {
          sent++;
          controller.enqueue(half);
        } else {
          controller.close();
        }
      },
      cancel: cancelSpy,
    });
    notesResponse = async () => ({
      ok: true,
      status: 200,
      headers: new Headers(),
      body: stream,
      text: async () => "",
    });
    expect(await fetchReleaseNotes("v5.0.3")).toBeNull();
    expect(cancelSpy).toHaveBeenCalledTimes(1);
    expect(sent).toBeLessThan(10);
  });
});
