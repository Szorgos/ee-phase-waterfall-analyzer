// @vitest-environment jsdom
// „Audiofil úri huncutság” (`quietPlayback`): a sor csak új motornál látszik, az állapotsor a motor visszaigazolását írja,
// a grafikonok a valódi munkameneten át mondják le a spektrumot, és a „Mutasd most” visszahozza.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { HelpDialog } from "@/help/HelpDialog";
import { QuietResults } from "@/help/quietResults";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { quietPausedNow, useQuietStore } from "@/store/quietStore";
import { buildAudioOptsPayload, useSystemStore } from "@/store/systemStore";
import { preloadStatusText } from "@/utils/preloadStatus";
import { quietStatusText } from "@/utils/quietStatus";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { buildSoundViewSlots } from "@/views/SoundView";
import { openHelp, useHelpStore } from "@/help/helpStore";
import type { QuietStatus } from "@/ws/protocol";
import { startEngineSession, stopEngineSession } from "@/ws/session";
import { SPECTRUM_PAUSE_DELAY_MS } from "@/ws/spectrumGate";
import { loadI18nAndRo } from "./measureHarness";

class FakeSocket {
  static all: FakeSocket[] = [];
  readyState = 0;
  sent: Array<Record<string, unknown>> = [];
  onopen: (() => void) | null = null;
  onmessage: ((ev: { data: string }) => void) | null = null;
  onerror: (() => void) | null = null;
  onclose: (() => void) | null = null;
  constructor() {
    FakeSocket.all.push(this);
  }
  send(data: string) {
    this.sent.push(JSON.parse(data));
  }
  close() {
    if (this.readyState === 3) return;
    this.readyState = 3;
    this.onclose?.();
  }
  receive(msg: unknown) {
    this.onmessage?.({ data: JSON.stringify(msg) });
  }
}

const INITIAL_SYS = useSystemStore.getState();
const INITIAL_DSP = useDspStore.getState();
const INITIAL_QUIET = useQuietStore.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (id: string) => {
  const el = q(id);
  expect(el, id).not.toBeNull();
  act(() => el!.click());
};
const ACTIVE: QuietStatus = { active: true, reason: "", memory: "full", lockBy: "mlock", lockedMb: 212, wantMb: 212, rt: "realtime", underruns: 0 };
const quiet = (st: QuietStatus | undefined, preload?: { state: string; mb?: number; pct?: number }) =>
  act(() => useSystemStore.setState({ lastStatus: { type: "status", quiet: st, preload } }));

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  useSystemStore.setState(INITIAL_SYS, true);
  useDspStore.setState(INITIAL_DSP, true);
  useQuietStore.setState(INITIAL_QUIET, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "settings", activeTargetId: "local", occluded: false });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("a kapcsoló", () => {
  const renderPlayer = (caps: Record<string, unknown>) => {
    localStorage.setItem("aqDevPane", "player");
    act(() => useSystemStore.setState({ audioCaps: { player: true, ...caps } }));
    act(() => root.render(<>{buildSettingsViewSlots().stage}</>));
  };

  it("régi motornál nincs sor, és a mező sem megy ki", () => {
    renderPlayer({});
    expect(q("ao-preload")).not.toBeNull();
    expect(q("row-quiet")).toBeNull();
    expect(q("settings-more")!.textContent).toContain("(3)");
    expect(buildAudioOptsPayload({ quietPlayback: true }, { player: true })).not.toHaveProperty("quietPlayback");
  });

  it("új motornál a lap utolsó sora, és a teljes beállítással együtt megy ki", () => {
    renderPlayer({ quietPlayback: true, exclusive: true, dop: true });
    expect(q("settings-more")!.textContent).toContain("(5)");
    const rows = [...container.querySelectorAll(".aq-set-more-body > .aq-set-row")];
    expect(rows.at(-1)).toBe(q("row-quiet"));
    const label = q("row-quiet")!.querySelector("label")!;
    expect(label.textContent).toBe("Audiofil úri huncutság");
    expect(label.htmlFor).toBe(q("ao-quiet")!.id);
    expect(q("quiet-status")).toBeNull();
    click("ao-quiet");
    expect(useSystemStore.getState().audioOpts.quietPlayback).toBe(true);
    expect(buildAudioOptsPayload({ quietPlayback: true }, { player: true, quietPlayback: true }).quietPlayback).toBe(true);
    quiet(ACTIVE, { state: "memory", mb: 212 });
    expect(q("quiet-status")!.textContent).toBe("RAM-ban: 212 MB · rögzítve (mlock) · hangszál: valós idejű");
  });

  it("a kérdőjel kis ablakot nyit, onnan a cikk a Súgóban", async () => {
    renderPlayer({ quietPlayback: true });
    await act(async () => q("btn-quiet-help")!.click());
    const pop = q("quiet-help")!;
    expect(pop.textContent).toContain("A hangmintákhoz nem nyúl.");
    // a háttérmunka a kapcsoló nélkül is vár: a kapcsoló szövege nem ígérheti a magáénak
    expect(pop.textContent).toContain("a grafikonok és a kivezérlésmérők állnak");
    expect(pop.textContent! + q("row-quiet")!.textContent!).not.toMatch(/háttérmunka|zenetár|frissítés/);
    expect(pop.textContent).toContain("6,86 ms");
    expect(pop.textContent).toContain("Igazolt különbséget nem mértünk");
    // a kérdőjel nem kapcsol
    expect(useSystemStore.getState().audioOpts.quietPlayback ?? false).toBe(false);
    await act(async () => q("btn-quiet-article")!.click());
    expect(useSystemStore.getState().activeModal).toBe("help");
    expect(useHelpStore.getState().articleId).toBe("audiofil-huncutsag");
  });
});

describe("a név csak ott jön elő, ahol a kapcsoló is", () => {
  const type = (id: string, text: string) => {
    const input = q(id) as HTMLInputElement;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, text);
      input.dispatchEvent(new Event("input", { bubbles: true }));
    });
  };

  it.each([false, true])("Súgó: lista, kereső, közvetlen megnyitás (caps.quietPlayback: %s)", (can) => {
    act(() => useSystemStore.setState({ audioCaps: { player: true, quietPlayback: can } }));
    act(() => root.render(<HelpDialog />));
    act(() => openHelp());
    expect(q("help-item-limiter")).not.toBeNull();
    expect(q("help-item-audiofil-huncutsag") !== null).toBe(can);
    type("help-search", "audiofil úri huncutság");
    expect(q("help-item-audiofil-huncutsag") !== null).toBe(can);
    act(() => openHelp("audiofil-huncutsag"));
    expect(q("help-article") !== null).toBe(can);
    expect(q("help-welcome") !== null).toBe(!can);
    expect(q("dialog-help")!.textContent!.includes("huncutság")).toBe(can);
    act(() => useSystemStore.getState().closeModal());
  });

  it.each([false, true])("a Beállítások keresője (caps.quietPlayback: %s)", (can) => {
    act(() => useSystemStore.setState({ audioCaps: { player: true, quietPlayback: can } }));
    act(() => root.render(<>{buildSettingsViewSlots().stage}</>));
    type("settings-search", "huncutság");
    expect(q("settings-search-hit-0") !== null).toBe(can);
    expect(q("settings-search-none") !== null).toBe(!can);
  });
});

describe("az állapotsor csak azt írja, ami igaz", () => {
  const text = (over: Partial<QuietStatus>, preload?: { state: string; mb?: number; pct?: number }) =>
    quietStatusText("hu", { ...ACTIVE, ...over }, preload);

  it.each<[Partial<QuietStatus>, { state: string; mb?: number; pct?: number } | undefined, string | null]>([
    [{ memory: "partial", lockedMb: 8, wantMb: 212, rt: "normal" }, { state: "memory", mb: 212 }, "RAM-ban: 212 MB · rögzítve: 8 / 212 MB, a rendszer nem enged többet · hangszál: normál elsőbbség"],
    [{ memory: "failed" }, { state: "loading", pct: 41.6 }, "Betöltés a RAM-ba: 42% · nincs rögzítve, a rendszer nem engedte · hangszál: valós idejű"],
    [{ lockBy: "noswap", rt: "unknown" }, { state: "skipped" }, "A szám az eredeti helyéről szól · lapozás tiltva"],
    [{ lockBy: "virtuallock", rt: undefined }, undefined, "Rögzítve (VirtualLock)"],
    [{ lockBy: "valami" as never, rt: undefined }, undefined, "Rögzítve"],
    [{ memory: "off", rt: undefined }, undefined, "Most hat."],
    [{ memory: "off", rtBy: "sched_fifo", rtPrio: 70 }, undefined, "Hangszál: valós idejű (SCHED_FIFO, 70)"],
    [{ memory: "off", rtBy: "mmcss", rtPrio: 5 }, undefined, "Hangszál: valós idejű (MMCSS)"],
    [{ memory: "off", rt: "normal", rtBy: "sched_fifo", rtPrio: 70 }, undefined, "Hangszál: normál elsőbbség"],
    [{ active: false, reason: "live" }, { state: "memory", mb: 5 }, "Most nem hat: élő adás szól."],
    [{ active: false, reason: "measuring" }, undefined, "Most nem hat: szobamérés fut."],
    [{ active: false, reason: "ismeretlen" }, undefined, "Most nem hat."],
    [{ active: false, reason: "off" }, undefined, null],
  ])("%j + %j", (over, preload, expected) => expect(text(over, preload)).toBe(expected));

  it("régi motornál nincs állapot; az előtöltés új állapotai is olvashatók", () => {
    expect(quietStatusText("hu", undefined, undefined)).toBeNull();
    expect(preloadStatusText("hu", { state: "memory", mb: 5.25 })).toBe("RAM-ban: 5,3 MB");
    expect(preloadStatusText("hu", { state: "loading", pct: 7 })).toBe("Betöltés a RAM-ba: 7%");
    expect(preloadStatusText("hu", { state: "copied", mb: 12 })).toBe("Ez a szám átmásolva: 12 MB.");
    expect(preloadStatusText("hu", { state: "skipped", reason: "direct" })).toBe("Ez a szám az eredeti helyéről szól.");
    expect(preloadStatusText("hu", { state: "skipped", reason: "too_big", mb: 2600 })).toBe(
      "Ez a szám az eredeti helyéről szól: a fájl (2600 MB) nem fér a zenének szánt memóriába."
    );
  });
});

describe("a mérési eredmény", () => {
  it("mérés nélkül a helyek üresek, és ezt ki is írja", () => {
    act(() => root.render(<QuietResults result={null} />));
    expect(container.textContent).toContain("____ ms");
    expect(container.textContent).toContain("A mérés még nem készült el.");
  });
  it("a valódi számok kerekítés nélkül, a „igazolt különbséget nem mértünk” mondattal; javulást semmi nem állít", () => {
    act(() => root.render(<QuietResults />));
    expect([...container.querySelectorAll("td")].slice(1).map((e) => e.textContent)).toEqual(["6,86 ms", "7,35 ms", "0", "0", "11,1 %", "2,8 %"]);
    const text = container.textContent!.replace(/\u00a0/g, " ");
    for (const part of ["Igazolt különbséget nem mértünk", "Részben azért kisebb", "12 mérési pár", "0,38 ms volt kikapcsolva és 1,00 ms bekapcsolva", "sem javulást, sem romlást nem állítunk", "Bekapcsolva néha egy-egy hangadag kicsit többet késett. Ez lehet véletlen. Hangkihagyás nem volt", "processzoridő 12,7 → 3,7 %", "legfeljebb ennyit késett", "Windowson, macOS-en és Raspberry Pi-n nem mértük"]) expect(text).toContain(part);
    expect(text).not.toMatch(/simább|pontosabb|jobb hang|nem ront|nincs hatás|1,37|\{|____/);
  });
  const base = { where: "Próbagép", lateMs: [0.21, 0.2], dropouts: [0, 0], cpuPct: [10.4, 3.6] } as const;
  it("ha nem mértünk különbséget, azt írja", () => {
    act(() => root.render(<QuietResults result={{ ...base, difference: false }} />));
    expect(container.textContent).toContain("10,4 %");
    expect(container.textContent).toContain("Igazolt különbséget nem mértünk");
    act(() => root.render(<QuietResults result={{ ...base, difference: true }} />));
    expect(container.textContent).not.toContain("Igazolt különbséget nem mértünk");
    expect(container.textContent).not.toContain("____");
  });
});

describe("a szünetelő grafikon", () => {
  const renderSound = () => act(() => root.render(<>{buildSoundViewSlots().stage}</>));

  it("a görbe marad, fölötte a jelzés; a „Mutasd most” eltünteti, és a hatás végén lejár", () => {
    renderSound();
    expect(q("quiet-notice")).toBeNull();
    quiet(ACTIVE);
    expect(container.querySelector(".aq-eq-frame canvas")).not.toBeNull();
    expect(q("quiet-notice")!.textContent).toContain("A grafikon szünetel (Audiofil úri huncutság)");
    click("btn-quiet-show");
    expect(q("quiet-notice")).toBeNull();
    expect(quietPausedNow()).toBe(false);
  });

  it.each(["waterfall", "analog", "visual", "spectrogram"] as const)("%s: szünetben a mozgó nézet el sem készül", (mode) => {
    act(() => useDspStore.setState({ stageMode: mode }));
    quiet(ACTIVE);
    renderSound();
    expect(q("quiet-notice")!.dataset.place).toBe("stage");
    expect(container.querySelector("canvas")).toBeNull();
  });

  it("a Felharmonikusoknál a jelzés a kép alatti sorban áll, nem a tengelyfeliratokon", () => {
    act(() => useDspStore.setState({ caps: ["harmonics"], selectedModule: "harmonics", stageMode: "curve" }));
    quiet(ACTIVE);
    renderSound();
    expect(q("quiet-notice")!.dataset.place).toBe("row");
    expect(q("quiet-notice")!.closest(".aq-harm-view")).toBeNull();
  });

  it("a Csöves modell szünetben nem kér zeneindítást; a „Mutasd most” után, jel nélkül igen", () => {
    act(() => useDspStore.setState((s) => ({ caps: ["harmonics"], selectedModule: "harmonics", stageMode: "curve", harmonics: { ...s.harmonics, mode: 1 } })));
    quiet(ACTIVE);
    renderSound();
    expect(q("harm-bars-note")!.textContent!.trim()).toBe("");
    click("btn-quiet-show");
    expect(q("harm-bars-note")!.textContent).toBe("Az élő értékekhez indíts el egy zenét.");
  });

  it("kapcsolat nélkül és nyitott teljes képernyős grafikonnál nem szünetel", () => {
    quiet(ACTIVE);
    expect(quietPausedNow()).toBe(true);
    const release = useQuietStore.getState().hold();
    expect(quietPausedNow()).toBe(false);
    release();
    release();
    expect(useQuietStore.getState().holds).toBe(0);
    expect(quietPausedNow()).toBe(true);
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    expect(quietPausedNow()).toBe(false);
  });
});

describe("a valódi munkamenet", () => {
  const OFF = { type: "subscribe", spectrum: 0 };
  const ON = { type: "subscribe", spectrum: 1, fps: 60 };
  const socket = () => FakeSocket.all.at(-1)!;
  const subs = () => socket().sent.filter((m) => m.type === "subscribe");

  beforeEach(() => {
    vi.useFakeTimers();
    vi.stubGlobal("WebSocket", FakeSocket);
    FakeSocket.all = [];
    startEngineSession();
    socket().readyState = 1;
    socket().onopen?.();
    socket().receive({ type: "status" });
  });
  afterEach(() => {
    stopEngineSession();
    vi.unstubAllGlobals();
    vi.useRealTimers();
  });

  it("a motor jelzésére lemondja a spektrumot, a „Mutasd most” visszakéri, új hatásnál újra lemondja", () => {
    socket().receive({ type: "status", quiet: ACTIVE });
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    expect(subs()).toEqual([OFF]);
    useQuietStore.getState().show();
    expect(subs()).toEqual([OFF, ON]);
    socket().receive({ type: "status", quiet: ACTIVE });
    vi.advanceTimersByTime(5000);
    expect(subs()).toEqual([OFF, ON]);
    socket().receive({ type: "status", quiet: { active: false, reason: "idle" } });
    expect(useQuietStore.getState().showNow).toBe(false);
    socket().receive({ type: "status", quiet: ACTIVE });
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    expect(subs()).toEqual([OFF, ON, OFF]);
  });

  it("a hatás végén magától visszajön; régi motornál semmi nem megy ki", () => {
    socket().receive({ type: "status" });
    vi.advanceTimersByTime(5000);
    expect(subs()).toEqual([]);
    socket().receive({ type: "status", quiet: ACTIVE });
    vi.advanceTimersByTime(SPECTRUM_PAUSE_DELAY_MS);
    socket().receive({ type: "status", quiet: { active: false, reason: "idle" } });
    expect(subs()).toEqual([OFF, ON]);
  });
});
