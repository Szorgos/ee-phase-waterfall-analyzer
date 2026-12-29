// @vitest-environment jsdom
// „Csomag a videóhoz” Macen, az első indítás sávja, a Beállítások sora, a „Kísérleti” jelölés és a keresztváltó üzenete.
// A natív rész itt utánzat; a tároló, a burkoló és a felület a valódi.
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { QueuePanel } from "@/components/QueuePanel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { DEFAULT_AUDIO_OPTS, useSystemStore } from "@/store/systemStore";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { VideoPackageDialog } from "@/views/nowplaying/VideoPackage";
import { DetailsCard } from "@/views/nowplaying/VideoPanels";
import { VideoStage } from "@/views/nowplaying/VideoStage";
import { PlayerTab } from "@/views/settings/PlayerTab";
import { translate } from "@/i18n";
import type { VideoStateMessage } from "@/ws/protocol";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

// szándékosan nem a valódi adat: a felület semmit nem éget be
const INFO = {
  system: "mac", state: "missing", file: "proba", version: "", bytes: 0, source: "Csomagkezelo", license: "GPL-9", pageUrl: "https://pelda.hu/proba/", helpUrl: "",
  cpu: "arm64", osMajor: 26, manager: true, managerUrl: "https://pelda.hu/", command: "kezelo install proba", canInstall: true, other: { source: "Masik", pageUrl: "https://masik.hu/proba/" },
};
const READY = { ...INFO, state: "ready", version: "9.8.7", dir: "/proba/lib" };
const INITIAL = useVideoPackageStore.getState();
const APP = useAppStore.getState();
const SYS = useSystemStore.getState();
const VID = useVideoStore.getState();
let container: HTMLDivElement;
let root: Root;
let opened: string[];
let info: unknown;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = async (id: string) => {
  expect(q(id), id).not.toBeNull();
  await act(async () => q(id)!.click());
};
const text = () => q("dialog-video-package")?.textContent ?? "";
const render = (x: ReactNode) => act(async () => root.render(<>{x}<VideoPackageDialog /></>));
const open = async (over: object = {}, resume?: () => void) => {
  info = { ...INFO, ...over };
  await render(null);
  await act(async () => useVideoPackageStore.getState().show(resume));
};

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  opened = [];
  info = INFO;
  useVideoPackageStore.setState({ ...INITIAL, later: false }, true);
  useAppStore.setState({ ...APP, lang: "hu", connectionPhase: "connected", activeTargetId: "local", audioOpts: {} as never }, true);
  useSystemStore.setState({ ...SYS, audioOpts: { ...DEFAULT_AUDIO_OPTS, errorReportsAsked: true } }, true);
  useVideoStore.setState(VID, true);
  window.aetherOpenUrl = (u: string) => void opened.push(u);
  window.aqVideoPackageInfo = vi.fn(async () => info);
  window.aqVideoPackageDownload = vi.fn(async () => null);
  window.aqVideoPackageCancel = vi.fn();
  window.aqVideoPackageSearch = vi.fn(async () => null);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
  for (const k of ["aqVideoPackageInfo", "aqVideoPackageDownload", "aqVideoPackageCancel", "aqVideoPackageSearch", "aetherOpenUrl"] as const) delete window[k];
});

describe("az első indítás sávja", () => {
  it("hiányzó csomagnál jelenik meg, és a gombja az ablakot nyitja", async () => {
    await render(<GlobalBanners />);
    expect(q("banner-video-package")!.textContent).toContain("A zene nélküle is szól.");
    await click("btn-video-package-get");
    expect(text()).toContain("Csomag a videóhoz");
  });

  it("a „Később” végleges: a következő indításkor sem jön vissza", async () => {
    await render(<GlobalBanners />);
    await click("btn-video-package-later");
    expect(q("banner-video-package")).toBeNull();
    vi.resetModules();
    const again = await import("@/store/videoPackageStore");
    expect(again.useVideoPackageStore.getState().later).toBe(true);
  });

  it.each<[string, () => void]>([
    ["megvan a csomag", () => { info = READY; }],
    ["windowsos ablak", () => { info = { ...INFO, system: undefined }; }],
    ["nincs natív ablak", () => { delete window.aqVideoPackageInfo; }],
    ["másik gépet vezérel", () => useAppStore.setState({ activeTargetId: "masik" })],
    ["előbb a hibajelentés kérdése jön", () => useSystemStore.setState({ audioOpts: { ...DEFAULT_AUDIO_OPTS, errorReportsAsked: false } })],
  ])("nincs sáv: %s", async (_n, prep) => {
    prep();
    await render(<GlobalBanners />);
    expect(q("banner-video-package")).toBeNull();
  });
});

describe("az ablak", () => {
  it("minden adat a natív részből jön; „Telepítés most” csak a canInstall szerint", async () => {
    await open();
    for (const s of ["Csomagkezelo", "GPL-9", "pelda.hu/proba", "kezelo install proba", "Macen a videó még kísérleti. Ha valami nem működik jól, írj nekünk."]) expect(text()).toContain(s);
    expect(q("vpk-experimental")!.textContent).toBe("Kísérleti");
    expect(q("btn-vpk-download")!.textContent).toBe("Telepítés most");
    expect(q("btn-vpk-manager")).toBeNull();
    expect(q("btn-vpk-pick")).toBeNull();
    await click("btn-vpk-alt");
    expect(opened).toEqual(["https://masik.hu/proba/"]);
  });

  it("a méret kerekítve, „kb.” szóval, a felület nyelvén", async () => {
    await open({ bytes: 489_000_000 });
    expect(q("vpk-install")!.textContent).toContain("(kb. 490 MB)");
    await act(async () => useAppStore.setState({ lang: "en" }));
    expect(q("vpk-install")!.textContent).toContain("(about 490 MB)");
  });
  it("ha az ablak nem tudja a méretet, nem írunk ki semmit", async () => {
    await open();
    expect(q("vpk-install")!.textContent).not.toContain("MB");
  });
  it("canInstall nélkül kézi út; ha a csomagkezelő sincs meg, az az első lépés", async () => {
    await open({ canInstall: false, manager: false });
    expect(q("vpk-install")).toBeNull();
    expect(q("vpk-why")).toBeNull();
    await click("btn-vpk-manager");
    expect(opened).toEqual([INFO.managerUrl]);
    expect(q("btn-vpk-search")).not.toBeNull();
  });

  it.each([
    ["Intel", { cpu: "x86_64", osMajor: 26 }, "Intel processzoros Machez"],
    ["régebbi macOS", { osMajor: 14 }, "Ehhez a macOS-hez a Homebrew nem ad kész csomagot. A telepítés sokáig tarthat."],
  ])("%s: megmondja, miért nincs egygombos telepítés", async (_n, over, expected) => {
    await open({ canInstall: false, ...over });
    expect(q("vpk-why")!.textContent).toContain(expected);
    expect(q("btn-vpk-download")).toBeNull();
    expect(q("btn-vpk-copy")).not.toBeNull();
  });

  it("telepítés: a csomag neve és az eltelt idő látszik, megszakítható, a végén a film folytatható", async () => {
    vi.useFakeTimers();
    const unbind = bindNativeVideo();
    try {
      let finish!: (r: unknown) => void;
      window.aqVideoPackageDownload = vi.fn(() => new Promise((r) => { finish = r; }));
      const resume = vi.fn();
      await open({}, resume);
      await click("btn-vpk-download");
      await act(async () => window.aqVideoEvent!({ event: "package", item: "ffmpeg" }));
      expect(q("vpk-install")!.textContent).toContain("most: ffmpeg");
      expect(q("btn-vpk-search")!.closest("ol")!.hidden).toBe(true);
      act(() => vi.advanceTimersByTime(125_000));
      expect(q("vpk-install")!.textContent).toContain("2 perce tart · most: ffmpeg");
      expect(document.querySelector('[role="progressbar"]')!.hasAttribute("aria-valuenow")).toBe(false);
      await click("btn-vpk-stop");
      expect(window.aqVideoPackageCancel).toHaveBeenCalledTimes(1);
      await act(async () => window.aqVideoEvent!({ event: "package", checking: true }));
      expect(q("vpk-install")!.textContent).toBe("Ellenőrzés…");
      info = READY;
      await act(async () => finish({ result: "ok" }));
      expect(q("vpk-result")!.textContent).toContain("Megtaláltuk: /proba/lib, 9.8.7 változat.");
      await click("btn-vpk-resume");
      expect(resume).toHaveBeenCalledTimes(1);
    } finally {
      unbind();
      vi.useRealTimers();
    }
  });

  it("ismeretlen válasz nem siker: a telepítésé hiba, a keresésé „nem találtuk”", async () => {
    await open();
    await click("btn-vpk-download");
    expect(q("vpk-problem")!.textContent).toContain("A telepítés nem sikerült. Futtasd a parancsot a Terminálban");
    await click("btn-vpk-search");
    expect(q("vpk-result")!.dataset.result).toBe("not_found");
    expect(q("btn-vpk-resume")).toBeNull();
  });

  it.each([
    ["unsafe", "Találtunk csomagot, de biztonsági okból nem használjuk."],
    ["load_failed", "Találtunk csomagot, de nem tölthető be."],
  ])("%s: kimondja, a Keresés és a kézi lépések maradnak; újranyitáskor is", async (reason, expected) => {
    await open();
    info = { ...INFO, state: "damaged", reason };
    window.aqVideoPackageSearch = vi.fn(async () => ({ result: reason }));
    await click("btn-vpk-search");
    expect(q("vpk-problem")!.textContent).toBe(expected);
    act(() => useVideoPackageStore.getState().close());
    await act(async () => useVideoPackageStore.getState().show());
    expect(q("vpk-problem")!.textContent).toBe(expected);
    expect(q("btn-vpk-search")).not.toBeNull();
    expect(q("btn-vpk-copy")).not.toBeNull();
  });
});

describe("Beállítások → Lejátszó", () => {
  it("hiányzik: gomb; megvan: a helye és a változata; másik gépnél és Windowson nincs sor", async () => {
    await render(<PlayerTab readOnly={false} isRemote={false} />);
    expect(q("row-video-package")!.textContent).toContain("Még hiányzik.");
    await click("btn-player-video-package");
    expect(q("dialog-video-package")).not.toBeNull();
    info = READY;
    await act(async () => useVideoPackageStore.getState().refresh());
    expect(q("row-video-package")!.textContent).toContain("/proba/lib, 9.8.7");
    expect(q("btn-player-video-package")).toBeNull();
    await render(<PlayerTab readOnly={false} isRemote />);
    expect(q("row-video-package")).toBeNull();
    info = { ...INFO, system: undefined };
    await act(async () => useVideoPackageStore.getState().refresh());
    await render(<PlayerTab readOnly={false} isRemote={false} />);
    expect(q("row-video-package")).toBeNull();
  });
});

describe("film", () => {
  const engine = (over: Partial<VideoStateMessage>) => useVideoStore.setState({ engine: { type: "video_state", host: true, ready: true, token: 5, status: "playing", title: "Proba", ...over } as VideoStateMessage });
  const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);

  it("a „Kísérleti” jelölés csak Macen van a Részletek között", async () => {
    engine({});
    for (const [platform, on] of [["macos", true], ["linux", false], ["windows", false]] as const) {
      useSystemStore.setState({ lastStatus: { type: "status", platform } as never });
      await render(<DetailsCard t={t} onClose={() => {}} />);
      expect(q("video-experimental") !== null, platform).toBe(on);
      expect(q("video-details")!.textContent!.includes("még kísérleti"), platform).toBe(on);
    }
  });

  it.each(["error", "idle"] as const)("szobamérés közben (%s): a film helyén az ok olvasható", async (status) => {
    engine({ status, error: "measuring" });
    await render(<VideoStage />);
    expect(q("video-message")!.textContent).toContain("Szobamérés közben film nem játszható. A mérés után újra indítható.");
  });

  it.each([
    ["error", "A film most nem indul el"],
    ["idle", "A film leállt"],
  ] as const)("keresztváltó (%s): az ok, a biztonságos sorrend, és nincs egygombos indítás", async (status, title) => {
    engine({ status, error: "crossover" });
    await render(<VideoStage />);
    const box = q("video-crossover")!;
    expect(box.querySelector("h3")!.textContent).toContain(title);
    expect(box.textContent).toContain("válaszd ki a rendszer kimeneteként is, és csak utána kapcsold ki a keresztváltót");
    expect(box.querySelectorAll("button")).toHaveLength(1);
    await click("btn-video-crossover");
    expect(useAppStore.getState().activeView).toBe("sound");
    expect(useDspStore.getState().selectedModule).toBe("outputs");
  });

  it("elutasított megnyitás a Zenetárból: a Most szól lapra visz, és az ok ott van", async () => {
    useAppStore.setState({ activeView: "library" });
    act(() => useVideoStore.getState().ingestServerMessage({ type: "queue_result", ok: false, error: "crossover" } as never));
    expect(useAppStore.getState().activeView).toBe("cover");
    await render(<QueuePanel />);
    expect(q("video-open-error")!.textContent).toContain("A film most nem indul el");
    act(() => engine({ status: "error", error: "crossover" }));
    await render(<QueuePanel />);
    expect(q("video-open-error")).toBeNull();
  });
});
