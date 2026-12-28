// @vitest-environment jsdom
// „Csomag a videóhoz”: a lap csak ott jelenik meg, ahol a natív rész kínál csomagot; jó, rossz, csonka és megszakított
// választás. A natív rész itt utánzat, a tároló, a burkoló és az ablak a valódi.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { READY_WAIT_MS, useVideoStore, whenVideoReady } from "@/store/videoStore";
import { VideoPackageDialog, VideoPackageNeed } from "@/views/nowplaying/VideoPackage";
import { installVideoPackage, videoPackageInfo } from "@/ws/videoPackage";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

// szándékosan nem a mostani valódi adat: a felület semmit nem éget be
const INFO = {
  state: "missing", file: "libproba-v9.8.7-x64.zip", version: "9.8.7", bytes: 41_300_000, source: "pelda.hu/proba", license: "GPLv3",
  pageUrl: "https://pelda.hu/proba/v9.8.7", helpUrl: "https://pelda.hu/segitseg/",
};
const INITIAL = useVideoPackageStore.getState();
let container: HTMLDivElement;
let root: Root;
let opened: string[];
let resumed: number;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = async (id: string) => {
  expect(q(id), id).not.toBeNull();
  await act(async () => q(id)!.click());
};
const text = () => q("dialog-video-package")?.textContent ?? "";
const native = (pick: unknown, install: unknown = null, info: unknown = INFO) => {
  window.aqVideoPackageInfo = vi.fn(async () => info);
  window.aqVideoPackagePick = vi.fn(async () => pick);
  window.aqVideoPackageInstall = vi.fn(async () => install);
};
const render = () =>
  act(async () => root.render(<><VideoPackageNeed fallback="régi szöveg" resume={() => { resumed++; }} /><VideoPackageDialog /></>));

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  opened = [];
  resumed = 0;
  useVideoPackageStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu" });
  window.aetherOpenUrl = (u: string) => void opened.push(u);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  for (const k of ["aqVideoPackageInfo", "aqVideoPackagePick", "aqVideoPackageInstall", "aetherOpenUrl"] as const) delete window[k];
});

describe("mikor jelenik meg", () => {
  it.each<[string, () => void]>([
    ["nincs natív hívás (videó nélküli build, más rendszer)", () => {}],
    ["üres lista", () => native(null, null, null)],
    ["hiányos adat", () => native(null, null, { state: "missing", version: "1" })],
    ["a hívás hibát dob", () => { window.aqVideoPackageInfo = () => { throw new Error("x"); }; }],
  ])("%s: marad a régi szöveg, gomb és ablak nélkül", async (_n, prep) => {
    prep();
    await render();
    expect(container.textContent).toBe("régi szöveg");
    act(() => useVideoPackageStore.getState().show());
    expect(useVideoPackageStore.getState().open).toBe(false);
    expect(q("dialog-video-package")).toBeNull();
  });

  it("minden adat a natív részből jön, és a két cím a rendszer böngészőjében nyílik", async () => {
    native(null);
    await render();
    expect(container.textContent).toContain("A videóhoz egy külső lejátszócsomag kell.");
    await click("btn-vpk-get");
    for (const s of ["Ezt a csomagot nem az Aqulify készíti.", INFO.file, "9.8.7", "41 MB", "GPLv3", "pelda.hu/proba", "pelda.hu/segitseg"]) expect(text()).toContain(s);
    await click("btn-vpk-page");
    await click("btn-vpk-help");
    expect(opened).toEqual([INFO.pageUrl, INFO.helpUrl]);
  });

  it("a fájlnév másolható; ha a vágólap nem megy, nem állítja, hogy sikerült", async () => {
    native(null);
    const writeText = vi.fn(async (_s: string) => {});
    vi.stubGlobal("navigator", { ...navigator, userAgent: "x", clipboard: { writeText } });
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-copy");
    expect(writeText).toHaveBeenCalledWith(INFO.file);
    expect(q("btn-vpk-copy")!.textContent).toBe("Másolva");
    writeText.mockRejectedValueOnce(new Error("tiltva"));
    await click("btn-vpk-copy");
    expect(q("btn-vpk-copy")!.textContent).toBe("Másolás");
    vi.unstubAllGlobals();
  });
});

describe("a választás", () => {
  it("jó fájl: megegyezik, és a film folytatható", async () => {
    native({ name: INFO.file }, { result: "ok" });
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(q("vpk-result")!.dataset.result).toBe("ok");
    expect(text()).toContain("A fájl megegyezik a kiadó által közzétett változattal (9.8.7).");
    expect(window.aqVideoPackageInfo).toHaveBeenCalledTimes(2);
    await click("btn-vpk-resume");
    expect(resumed).toBe(1);
    expect(useVideoPackageStore.getState().open).toBe(false);
  });

  it("rossz fájl: megmondja, mit kapott és mit vár, folytatás nincs; utána jó fájllal sikerül", async () => {
    native({ name: "masik.zip" }, { result: "wrong" });
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(q("vpk-result")!.getAttribute("role")).toBe("alert");
    for (const s of ["Ez nem az a fájl, amit várunk. Nem használtuk.", "masik.zip", INFO.file]) expect(text()).toContain(s);
    expect(q("btn-vpk-resume")).toBeNull();
    native({ name: INFO.file }, { result: "ok" });
    await click("btn-vpk-other");
    expect(q("vpk-result")!.dataset.result).toBe("ok");
  });

  it("csonka fájl: félbeszakadt letöltésnek mondja, nem rossz fájlnak", async () => {
    native({ name: INFO.file }, { result: "truncated" });
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(text()).toContain("A letöltés félbeszakadt");
    expect(text()).not.toContain("Ez nem az a fájl");
    expect(q("btn-vpk-resume")).toBeNull();
  });

  it.each([
    ["unreadable", "A fájlt nem sikerült megnyitni."],
    ["write_failed", "A csomagot nem sikerült elmenteni."],
    ["load_failed", "ezen a gépen nem sikerült betölteni"],
  ])("%s", async (result, expected) => {
    native({ name: INFO.file }, { result });
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(text()).toContain(expected);
    expect(q("btn-vpk-resume")).toBeNull();
  });

  it("megszakított választás: ellenőrzés nem indul, és minden marad, ahogy volt", async () => {
    native(null);
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(window.aqVideoPackageInstall).not.toHaveBeenCalled();
    expect(q("vpk-result")).toBeNull();
    expect((q("btn-vpk-pick") as HTMLButtonElement).disabled).toBe(false);
    // hiba után megszakítva: a hiba látszik tovább
    native({ name: "masik.zip" }, { result: "wrong" });
    await click("btn-vpk-pick");
    native(null);
    await click("btn-vpk-other");
    expect(q("vpk-result")!.dataset.result).toBe("wrong");
    expect(text()).toContain("masik.zip");
  });

  it("ellenőrzés közben bezárva: nem indul második, és az eredmény az újra megnyitott lapon látszik", async () => {
    let done!: (v: unknown) => void;
    native({ name: INFO.file });
    window.aqVideoPackageInstall = vi.fn(() => new Promise((r) => { done = r; }));
    await render();
    await click("btn-vpk-get");
    await click("btn-vpk-pick");
    expect(q("btn-vpk-pick")!.textContent).toBe("Ellenőrzés…");
    expect(q("btn-vpk-pick")!.querySelector(".animate-spin")).not.toBeNull();
    expect(q("vpk-step2-hint")!.textContent).toBe("Kibontjuk és kipróbáljuk. Ez akár 10 másodperc is lehet.");
    await act(async () => useVideoPackageStore.getState().pick());
    expect(window.aqVideoPackageInstall).toHaveBeenCalledTimes(1);
    act(() => useVideoPackageStore.getState().close());
    await act(async () => useVideoPackageStore.getState().show());
    expect((q("btn-vpk-pick") as HTMLButtonElement).disabled).toBe(true);
    await act(async () => done({ result: "ok" }));
    expect(q("vpk-result")!.dataset.result).toBe("ok");
  });

  it("ismeretlen vagy hiányzó válasz nem számít sikernek", async () => {
    for (const r of [null, {}, { result: "kesz" }, "ok"]) {
      native(null, r);
      expect(await installVideoPackage()).toBe("unreadable");
    }
  });
});

describe("a film folytatása", () => {
  const engine = (ready: boolean) => useVideoStore.setState({ engine: { type: "video_state", host: true, ready, token: 5, status: "error" } });
  beforeEach(() => void vi.useFakeTimers());
  afterEach(() => {
    vi.useRealTimers();
    useVideoStore.setState({ engine: null });
  });

  it("csak a motor kész jelzése után indul, és pontosan egyszer", () => {
    const ask = vi.fn();
    engine(false);
    whenVideoReady(ask);
    engine(false);
    expect(ask).not.toHaveBeenCalled();
    engine(true);
    engine(true);
    vi.advanceTimersByTime(READY_WAIT_MS * 2);
    expect(ask).toHaveBeenCalledTimes(1);
    whenVideoReady(ask);
    expect(ask).toHaveBeenCalledTimes(2);
  });

  it("ha a jelzés nem jön, a kérés a várakozás végén megy el, hogy a hiba látszódjon", () => {
    const ask = vi.fn();
    engine(false);
    whenVideoReady(ask);
    vi.advanceTimersByTime(READY_WAIT_MS - 1);
    expect(ask).not.toHaveBeenCalled();
    vi.advanceTimersByTime(1);
    engine(true);
    expect(ask).toHaveBeenCalledTimes(1);
  });
});

describe("a meglévő csomag", () => {
  it("sérült: ezt kimondja; kész: rögtön a jó eredményt mutatja", async () => {
    native(null, null, { ...INFO, state: "damaged" });
    await render();
    await click("btn-vpk-get");
    expect(q("vpk-damaged")!.textContent).toContain("megsérült");
    act(() => useVideoPackageStore.getState().close());
    native(null, null, { ...INFO, state: "ready" });
    await act(async () => useVideoPackageStore.getState().refresh());
    await click("btn-vpk-get");
    expect(q("vpk-result")!.dataset.result).toBe("ok");
    expect((await videoPackageInfo())!.state).toBe("ready");
  });
});
