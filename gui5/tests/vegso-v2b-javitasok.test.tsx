/**
 * A végső teszt V2b leleteinek javításai (L9, L10, L11, L13 és a nyers szövegek), a valódi komponenseken.
 * A motor üzeneteit a motor forrásában ellenőrzött mezőnevekkel adjuk (`upsample.srcRate` / `targetRate` /
 * `actualDacRate` / `reason`, `liveUpsample.converter`, `path.playerRate`, `media.fmt.dsd`).
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ActionMenu } from "@/components/ActionMenu";
import { OutputPicker } from "@/components/OutputPicker";
import { formatMediaFmt } from "@/components/PlayerBar";
import { SignalPathCard } from "@/components/SignalPathCard";
import { LibraryRootsDialog } from "@/components/dialogs/LibraryRootsDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { parseQualityState, useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { formatDsdName } from "@/utils/dsdName";
import { libraryErrorText } from "@/utils/libraryErrors";
import { computeSignalBadge, detectSignalConversion } from "@/utils/signalPathBadge";
import {
  decrampFactor,
  liveConverterLabel,
  liveUsesLinearFilter,
  upsampleChainLines,
  upsampleStatusLines,
} from "@/utils/upsampleStatus";
import { DspCard } from "@/views/nowplaying/DspCard";
import { OutputTab } from "@/views/settings/OutputTab";
import { RateTab } from "@/views/settings/RateTab";
import type { EngineStatusMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const srcFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), rel), "utf8");
const hu = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const status = (s: Record<string, unknown>) => s as unknown as EngineStatusMessage;

type Fmt = { rate?: number; bits?: number; dsd?: number } | null;

let host: HTMLDivElement;
let root: Root;

const q = (testId: string) => document.querySelector(`[data-testid="${testId}"]`);
const click = async (el: Element | null) => {
  expect(el).not.toBeNull();
  await act(async () => {
    (el as HTMLElement).click();
  });
};

function setPlaying(fmt: Fmt, lastStatus: Record<string, unknown>) {
  usePlayerStore.setState((s) => ({
    media: { ...s.media, available: true, playing: true, app: "Aqulify", title: "Teszt szám", fmt },
  }));
  useSystemStore.setState({ lastStatus: status(lastStatus) });
}

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(srcFile("../gui_i18n.js"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  if (typeof globalThis.ResizeObserver === "undefined") {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
  }
});

beforeEach(() => {
  localStorage.clear();
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((() => true) as never);
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeTargetId: "local",
    targets: [],
    sampleRate: 48000,
    outputRate: 48000,
    masterBypass: false,
  });
  useDspStore.setState((s) => ({
    modules: Object.fromEntries(Object.keys(s.modules).map((k) => [k, false])) as typeof s.modules,
    decramp: 0,
    currentSink: "default",
    outputSinks: [],
  }));
  useStreamerStore.setState({ target: null });
  useSystemStore.setState({ lastStatus: null, upnpState: null, activeModal: null, toasts: [] });
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

describe("L9 – a lebegő elemek a tartalom fölött nyílnak", () => {
  it("a ⋯ menü pozicionálója a felugró rétegben van, és a menüpont megkapja a kattintást", async () => {
    const onSelect = vi.fn();
    act(() =>
      root.render(
        <ActionMenu
          ariaLabel="Műveletek"
          testId="sor-menu"
          entries={[{ id: "play", label: "Lejátszás", testId: "sor-menu-play", onSelect }]}
        />
      )
    );
    await click(q("sor-menu"));

    const item = q("sor-menu-play")!;
    expect(item).not.toBeNull();
    const popup = item.closest(".aq-menu-popup")!;
    expect(popup).not.toBeNull();
    // A réteget a pozicionáló adja: a felugró z-indexe helyzet (position) nélkül nem hatna
    expect(popup.parentElement!.classList.contains("aq-popover-positioner")).toBe(true);

    await click(item);
    expect(onSelect).toHaveBeenCalledTimes(1);
  });

  it("a kimenetválasztó felugrója is a felugró rétegben van", async () => {
    // A motor közölte a célt (helyi lejátszás: üres azonosító), a keresés már lefutott
    useStreamerStore.setState({ target: { id: "", name: "" } as never });
    useSystemStore.setState({ streamers: { devices: [], loading: false, error: null, searched: true } });
    act(() => root.render(<OutputPicker />));
    await click(q("btn-output-picker"));
    const panel = q("output-picker")!;
    expect(panel).not.toBeNull();
    expect(panel.closest(".aq-popover-positioner")).not.toBeNull();
  });

  it("a rétegrend: a pozicionáló osztályai a --z-popover szinten vannak, a törzs és a ragadós sávok fölött", () => {
    const tokens = srcFile("src/styles/tokens.css");
    const z = (name: string) => Number(new RegExp(`--z-${name}:\\s*(\\d+)`).exec(tokens)?.[1]);
    expect(z("popover")).toBeGreaterThan(z("base"));
    expect(z("popover")).toBeGreaterThan(z("sticky"));
    expect(z("popover")).toBeGreaterThan(z("drawer"));
    expect(z("popover")).toBeLessThan(z("modal"));

    const rule = (css: string, selector: string) =>
      new RegExp(`${selector.replace(".", "\\.")}\\s*\\{([^}]*)\\}`).exec(css)?.[1] ?? "";
    const shell = srcFile("src/shell/inspektor/shell.css");
    expect(rule(srcFile("src/styles/app.css"), ".aq-popover-positioner")).toMatch(/z-index:\s*var\(--z-popover\)/);
    expect(rule(shell, ".e2-dock-positioner")).toMatch(/z-index:\s*var\(--z-popover\)/);
    // A törzs saját rétegrendet nyit (ez takarta el a menüt): a szintje a skála alja
    expect(rule(shell, ".e2-body")).toMatch(/z-index:\s*var\(--z-base\)/);
  });

  it("a forrásban minden pozicionáló (Menu, Popover, …) rétegosztályt kap", () => {
    const files: string[] = [];
    const walk = (dir: string) => {
      for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, e.name);
        if (e.isDirectory()) walk(p);
        else if (e.name.endsWith(".tsx")) files.push(p);
      }
    };
    walk(path.resolve(process.cwd(), "src"));
    const tags = files.flatMap((f) =>
      (fs.readFileSync(f, "utf8").match(/<[A-Za-z]+\.Positioner\b[^>]*>/g) ?? []).map((tag) => ({ f, tag }))
    );
    // ha ez a szám csökken, a keresés romlott el, nem a kód javult
    expect(tags.length).toBeGreaterThanOrEqual(9);
    const unlayered = tags.filter(({ tag }) => !/className="[^"]*\b(aq-popover-positioner|e2-dock-positioner)\b/.test(tag));
    expect(unlayered.map(({ f, tag }) => `${path.basename(f)}: ${tag}`)).toEqual([]);
  });
});

describe("L10 – „Bitpontos” csak átalakítás nélkül", () => {
  const pcm = { rate: 96000, bits: 24, dsd: 0 };
  const untouched = {
    path: { transparent: true, playerRate: 96000, dop: { want: false, active: false } },
    volume: { level: 1, muted: false },
    upsample: { active: false, srcRate: 96000, targetRate: 96000, actualDacRate: 96000, resampleWarning: false, reason: "off" },
  };

  it("az átalakítás felismerése a motor mezőiből", () => {
    expect(detectSignalConversion(status(untouched), pcm)).toBeNull();
    // DSD → PCM: a forrás DSD, és nincs DoP / natív DSD
    expect(
      detectSignalConversion(
        status({
          path: { transparent: true, playerRate: 352800, dop: { want: false, active: false } },
          upsample: { active: false, reason: "dsd", actualDacRate: 48000 },
        }),
        { rate: 2822400, bits: 0, dsd: 2822400 }
      )
    ).toBe("dsd");
    // DoP / natív DSD: a DSD-jel átalakítás nélkül megy ki
    expect(
      detectSignalConversion(
        status({ path: { transparent: true, playerRate: 176400, dop: { want: true, active: true, native: false } } }),
        { rate: 2822400, dsd: 2822400 }
      )
    ).toBeNull();
    // Felmintavételezés a lejátszóban
    expect(
      detectSignalConversion(
        status({
          path: { transparent: true, playerRate: 88200 },
          upsample: { active: true, srcRate: 44100, targetRate: 88200, actualDacRate: 88200, reason: "" },
        }),
        { rate: 44100, bits: 16, dsd: 0 }
      )
    ).toBe("upsample");
    // A rendszer visszaalakít, vagy a DAC más rátán fut, mint a lejátszó kimenete
    expect(
      detectSignalConversion(status({ path: { playerRate: 96000 }, upsample: { resampleWarning: true } }), pcm)
    ).toBe("resample");
    expect(
      detectSignalConversion(
        status({ path: { transparent: true, playerRate: 44100 }, upsample: { active: false, actualDacRate: 48000 } }),
        { rate: 44100, bits: 16, dsd: 0 }
      )
    ).toBe("resample");
    // Rendszerhang (a lejátszó nem szól): a saját motor átalakít; az 1:1 átengedés nem átalakítás
    const live = (converter: string) =>
      status({
        path: { transparent: true, playerRate: 0 },
        liveUpsample: { active: true, ownEngine: true, srcRate: 44100, targetRate: 88200, converter },
      });
    expect(detectSignalConversion(live("fftdd"), null)).toBe("upsample");
    expect(detectSignalConversion(live("none"), null)).toBeNull();
    // Ha a motor nem küld adatot, a felület nem talál ki átalakítást
    expect(detectSignalConversion(null, null)).toBeNull();
  });

  it("a jelvény átalakítás mellett nem bitpontos, hiába érintetlen a lánc", () => {
    expect(computeSignalBadge(true, false, true).kind).toBe("bitperfect");
    expect(computeSignalBadge(true, false, true, null).kind).toBe("bitperfect");
    for (const c of ["dsd", "upsample", "resample"] as const) {
      const b = computeSignalBadge(true, false, true, c);
      expect(b.kind).toBe("live");
      expect(b.isBitperfect).toBe(false);
    }
    expect(computeSignalBadge(false, false, true, null).kind).toBe("offline");
  });

  const renderCards = () =>
    act(() =>
      root.render(
        <>
          <DspCard />
          <SignalPathCard />
        </>
      )
    );
  const badges = () => ({
    card: q("np-dsp-state-badge")!,
    path: q("signal-path-badge")!,
  });

  it("érintetlen lánc, azonos ráta: mindkét jelvény „Bitpontos”", () => {
    setPlaying(pcm, untouched);
    renderCards();
    const b = badges();
    expect(b.card.textContent).toBe("Bitpontos");
    expect(b.path.textContent).toBe("Bitpontos");
    expect(b.card.getAttribute("data-signal-kind")).toBe("bitperfect");
  });

  it("DSD → PCM átalakítás közben egyik jelvény sem mond bitpontosat (a lelet esete: a kimenet 48 kHz)", () => {
    setPlaying(
      { rate: 2822400, bits: 0, dsd: 2822400 },
      {
        path: { transparent: true, playerRate: 352800, dop: { want: false, active: false } },
        upsample: { active: false, srcRate: 352800, targetRate: 352800, actualDacRate: 48000, reason: "dsd" },
      }
    );
    renderCards();
    const b = badges();
    expect(b.card.textContent).toBe("Élő");
    expect(b.path.textContent).toBe("Élő");
    expect(b.path.getAttribute("data-signal-kind")).toBe("live");
    expect(host.textContent).not.toContain("Bitpontos");
    // A DSP sora a tényt mondja: a lánc érintetlen, de bitpontosságot nem állít
    expect(host.textContent).toContain(hu("sig.noActiveDsp"));
  });

  it("44,1 → 88,2 kHz felmintavételezés közben sem mond bitpontosat", () => {
    setPlaying(
      { rate: 44100, bits: 16, dsd: 0 },
      {
        path: { transparent: true, playerRate: 88200 },
        upsample: { active: true, srcRate: 44100, targetRate: 88200, actualDacRate: 88200, reason: "" },
      }
    );
    renderCards();
    const b = badges();
    expect(b.card.textContent).toBe("Élő");
    expect(b.path.textContent).toBe("Élő");
    expect(host.textContent).not.toContain("Bitpontos");
  });
});

describe("L11 – a Mintavételezés fül állapotsora a motor mezőiből", () => {
  const renderTab = () => act(() => root.render(<RateTab readOnly={false} />));
  const text = (testId: string) => q(testId)?.textContent ?? null;

  it("aktív felmintavételezésnél a tényleges átalakítást írja, nem azt, hogy ki van kapcsolva", () => {
    useSystemStore.setState({
      lastStatus: status({
        path: { transparent: true, playerRate: 88200 },
        upsample: {
          active: true,
          srcRate: 44100,
          targetRate: 88200,
          actualDacRate: 88200,
          resampleWarning: false,
          reason: "",
          clippedSamples: 0,
        },
        loadAdvisor: { threads: 4, coreApplied: 2 },
      }),
    });
    renderTab();
    expect(text("ups-status-active")).toContain(
      hu("ups.statusActive", { src: "44.1 kHz", dst: "88.2 kHz", actual: "88.2 kHz" })
    );
    expect(q("ups-status-off")).toBeNull();
    expect(text("ups-status")).not.toContain(hu("ups.statusOff"));
    expect(text("ups-status-threads")).toBe(hu("ups.statusThreads", { n: 4 }));
    expect(text("ups-status-core")).toBe(hu("ups.statusCore", { n: 3 }));
    // A hang útja: forrás → DSP → DAC, szinkron ×2
    const chain = text("ups-chain-player")!;
    expect(chain).toContain("Lejátszó: forrás 44.1 kHz → DSP 88.2 kHz → DAC 88.2 kHz");
    expect(chain).toContain(hu("ups.chainSync", { k: "2" }));
    expect(q("ups-chain-idle")).toBeNull();
  });

  it("kikapcsolt felmintavételezésnél ezt írja, és a hang útja átalakítás nélküli", () => {
    useSystemStore.setState({
      lastStatus: status({
        path: { playerRate: 96000 },
        upsample: { active: false, srcRate: 96000, targetRate: 96000, actualDacRate: 96000, reason: "off" },
      }),
    });
    renderTab();
    expect(text("ups-status-off")).toBe(hu("ups.statusOff"));
    expect(text("ups-chain-player")).toContain(hu("ups.chainSame"));
  });

  it("a motor okai saját sort kapnak (DSD forrás, a DAC nem tudja, visszaalakítás, túlvezérlés)", () => {
    const lines = (upsample: Record<string, unknown>) =>
      upsampleStatusLines(status({ upsample })).map((l) => `${l.id}:${l.tone}`);
    expect(lines({ active: false, reason: "dsd" })).toEqual(["dsd:plain"]);
    expect(lines({ active: false, reason: "source_rate" })).toEqual(["highRate:plain"]);
    expect(lines({ active: false, reason: "bypass" })).toEqual(["bypass:plain"]);
    expect(lines({ active: false, reason: "dac_unsupported", srcRate: 44100 })).toEqual(["unsupported:warn"]);
    expect(lines({ active: true, reason: "filter_only", srcRate: 48000 })).toEqual(["filterOnly:ok"]);
    expect(
      lines({ active: true, srcRate: 44100, targetRate: 88200, actualDacRate: 48000, resampleWarning: true, clippedSamples: 7 })
    ).toEqual(["warnResample:warn", "clipped:warn"]);
    // Ha a motor nem küld `upsample` mezőt, a felület nem állít semmit
    expect(upsampleStatusLines(status({}))).toEqual([]);
    expect(upsampleStatusLines(null)).toEqual([]);
  });

  it("a rendszerhang saját motorja (FFT-DD) és a hang útja megjelenik", () => {
    useSystemStore.setState({
      lastStatus: status({
        path: { playerRate: 0 },
        upsample: { active: false, srcRate: 0, targetRate: 0, actualDacRate: 96000, reason: "off" },
        liveUpsample: {
          active: true,
          ownEngine: true,
          srcRate: 44100,
          targetRate: 96000,
          actualDacRate: 96000,
          latencyMs: 41.6,
          reason: "",
          converter: "fftdd",
        },
      }),
    });
    renderTab();
    expect(text("ups-status-liveOwn")).toContain(
      hu("ups.liveOwnActive", { src: "44.1 kHz", dst: "96 kHz", engine: "Aqulify FFT-DD", ms: 42 })
    );
    // az élő út aktív: a „kikapcsolva” sor nem jelenhet meg
    expect(q("ups-status-off")).toBeNull();
    const chain = text("ups-chain-live")!;
    expect(chain).toContain("Minden hang: forrás 44.1 kHz → DSP 96 kHz → DAC 96 kHz");
    expect(chain).toContain(hu("ups.chainAsync", { k: "2,18" }));
    expect(q("ups-chain-player")).toBeNull();
  });

  it("Legjobb fokozat: a rendszerhang sora kiírja, hogy ott a Lineáris szűrő fut; másnál nem állít ilyet", () => {
    const live = (converter: string) =>
      status({
        upsample: { active: false, reason: "off" },
        liveUpsample: { active: true, ownEngine: true, srcRate: 44100, targetRate: 176400, latencyMs: 110, reason: "", converter },
      });
    const reference = { upsampleSystemAudio: true, upsamplePreset: 4, upsamplePrecision: 32, upsamplePassbandEnd: 0.997 };
    const quality = (notImplemented: string[]) =>
      parseQualityState({ tier: "best", live: {}, player: {}, notImplemented });

    // a motor válasza: a rendszerhang korlátja megvan (a lista nem tartalmazza), és a beállított szűrő a Referencia
    useDspStore.setState({ quality: quality(["player_own_chain"]) });
    useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, ...reference }, lastStatus: live("libsoxr") }));
    renderTab();
    expect(text("ups-status-liveLinear")).toBe(hu("ups.liveBestLinear"));

    const shown = (opts: Record<string, unknown>, q: ReturnType<typeof quality>, converter = "libsoxr") =>
      upsampleStatusLines(live(converter), liveUsesLinearFilter({ ...reference, ...opts }, q)).some((l) => l.id === "liveLinear");
    expect(shown({}, quality([]))).toBe(true);
    expect(shown({}, quality(["live_upsample_cap"]))).toBe(false); // kézi Referencia, Mindig hosszú vagy régebbi motor
    expect(shown({}, null)).toBe(false); // a motor nem küld `quality` mezőt
    expect(shown({ upsamplePrecision: 28, upsamplePassbandEnd: 0.95 }, quality([]))).toBe(false); // más szűrő van beállítva
    expect(shown({ upsampleSystemAudio: false }, quality([]))).toBe(false);
    expect(shown({}, quality([]), "none")).toBe(false); // 1:1 átengedés: szűrő nem fut
  });

  it("közvetlen módban (a saját motor nem tud átalakítani) ezt figyelmeztetésként írja ki", () => {
    useSystemStore.setState({
      lastStatus: status({
        upsample: { active: false, reason: "off" },
        liveUpsample: { active: false, reason: "rate_mismatch" },
      }),
    });
    renderTab();
    const el = q("ups-status-liveDirect")!;
    expect(el.textContent).toContain(hu("ups.liveRateMismatch"));
    expect(el.textContent).toContain("közvetlen mód");
    expect(el.getAttribute("data-tone")).toBe("warn");
    expect(text("ups-status-off")).toBe(hu("ups.statusOff"));
  });

  it("a rendszerhang többi állapota és a motornevek", () => {
    const ids = (liveUpsample: Record<string, unknown>) =>
      upsampleStatusLines(status({ upsample: { active: false, reason: "off" }, liveUpsample }))
        .map((l) => l.id)
        .filter((id) => id !== "off");
    expect(ids({ active: true, ownEngine: false, srcRate: 44100, targetRate: 96000 })).toEqual(["livePw"]);
    expect(ids({ active: false, reason: "dac_unsupported", srcRate: 44100 })).toEqual(["liveUnsupported"]);
    expect(ids({ active: false, reason: "rate_mode" })).toEqual(["liveFixed"]);
    expect(ids({ active: false, reason: "no_virtual_device" })).toEqual(["liveNoVirtual"]);
    expect(ids({ active: false, reason: "no_output_device" })).toEqual(["liveNoOutput"]);
    expect(ids({ active: false, reason: "device_busy" })).toEqual(["liveBusy"]);
    expect(ids({ active: false, reason: "off" })).toEqual([]);
    // Windows: honnan jön a hang
    expect(
      ids({ active: true, ownEngine: true, srcRate: 44100, targetRate: 88200, converter: "libsoxr", captureMode: "exclusive", captureDevice: "CABLE" })
    ).toEqual(["liveOwn", "liveSrc"]);

    expect(liveConverterLabel("fftdd")).toBe("Aqulify FFT-DD");
    expect(liveConverterLabel("fft64")).toBe("Aqulify FFT64");
    expect(liveConverterLabel("libsoxr")).toBe("libsoxr");
    expect(liveConverterLabel("none")).toBe("1:1");
  });

  it("a hang útja: szűrő a DAC rátáján, EQ-szorzó, eltérő DAC-ráta; csend esetén a magyarázat", () => {
    const filterOnly = upsampleChainLines(
      status({
        path: { playerRate: 48000 },
        upsample: { active: true, reason: "filter_only", srcRate: 48000, targetRate: 48000, actualDacRate: 48000 },
      }),
      1
    );
    expect(filterOnly).toEqual([
      { kind: "player", src: 48000, mid: 96000, out: 48000, dac: 48000, eqFactor: 2, relation: "none" },
    ]);
    // Az EQ Decramp szorzója ugyanaz, mint a motorban (src/test_dsp.cpp ellenőrzött értékei)
    expect([decrampFactor(0, 48000), decrampFactor(1, 48000), decrampFactor(3, 48000)]).toEqual([1, 2, 4]);
    expect([decrampFactor(4, 48000), decrampFactor(5, 48000), decrampFactor(3, 96000)]).toEqual([6, 8, 2]);
    expect([decrampFactor(2, 44100), decrampFactor(5, 192000)]).toEqual([3, 2]);

    useSystemStore.setState({ lastStatus: status({ path: { playerRate: 0 }, upsample: { active: false, reason: "off" } }) });
    renderTab();
    expect(text("ups-chain-idle")).toBe(hu("ups.chainIdle"));
  });
});

describe("L13 – a DSD-fokozat neve", () => {
  it("a DSD-mintavételből fokozatnév lesz (44,1 és 48 kHz-es család)", () => {
    expect(formatDsdName(2822400)).toBe("DSD64");
    expect(formatDsdName(5644800)).toBe("DSD128");
    expect(formatDsdName(11289600)).toBe("DSD256");
    expect(formatDsdName(22579200)).toBe("DSD512");
    expect(formatDsdName(3072000)).toBe("DSD64");
    expect(formatDsdName(0)).toBeNull();
    expect(formatDsdName(undefined)).toBeNull();
    expect(formatDsdName(Number.NaN)).toBeNull();
  });

  it("a lejátszósáv és a jelút ugyanazt a nevet írja, a nyers mintavétel nem jelenik meg", () => {
    expect(formatMediaFmt({ rate: 2822400, bits: 0, dsd: 2822400 })).toBe("DSD64");
    expect(formatMediaFmt({ rate: 96000, bits: 24, dsd: 0 })).toBe("24 bit / 96 kHz");

    setPlaying(
      { rate: 2822400, bits: 0, dsd: 2822400 },
      { path: { transparent: true, playerRate: 352800 }, upsample: { active: false, reason: "dsd" } }
    );
    act(() => root.render(<SignalPathCard />));
    expect(host.textContent).toContain("DSD64");
    expect(host.textContent).not.toContain("DSD2822400");
  });
});

describe("Nyers szövegek helyett a felület nyelve", () => {
  it("a hiányzó zenei mappa hibája fordított szöveg, nem a motor kódja", () => {
    usePlayerStore.setState((s) => ({
      libraryInfo: {
        ...s.libraryInfo,
        roots: ["/zene/nincs", "/zene/tiltott"],
        errors: [
          { path: "/zene/nincs", error: "not_found" },
          { path: "/zene/tiltott", error: "permission_denied" },
          { path: "/zene/egyeb", error: "error" },
        ],
        errorCount: 3,
      },
    }));
    useSystemStore.setState({ activeModal: "libraryRoots" });
    act(() => root.render(<LibraryRootsDialog />));

    expect(q("library-root-error-0")!.textContent).toBe("/zene/nincs— A mappa nem található.");
    expect(q("library-root-error-1")!.textContent).toContain(hu("library.errDenied"));
    // ismeretlen kódnál az általános sor a kódot is megmutatja
    expect(q("library-root-error-2")!.textContent).toContain(hu("library.errGeneric", { err: "error" }));
    const all = [0, 1, 2].map((i) => q(`library-root-error-${i}`)!.textContent).join(" ");
    expect(all).not.toContain("not_found");
    expect(all).not.toContain("permission_denied");
  });

  it("a hibakódok a meglévő kulcsokra képződnek le", () => {
    expect(libraryErrorText("notfound", hu)).toBe(hu("library.errNotFound"));
    expect(libraryErrorText("denied", hu)).toBe(hu("library.errDenied"));
    expect(libraryErrorText("not_directory", hu)).toBe(hu("library.errNotDir"));
    expect(libraryErrorText("timeout", hu)).toBe(hu("library.errTimeout"));
    expect(libraryErrorText(null, hu)).toBe(hu("library.errGeneric", { err: "unknown" }));
  });

  const renderOutput = (upnpState: Record<string, unknown>) => {
    useSystemStore.setState((s) => ({
      audioCaps: { ...s.audioCaps, upnp: true },
      upnpState: upnpState as never,
    }));
    act(() => root.render(<OutputTab readOnly={false} />));
  };

  it("kikapcsolt UPnP alatt fordított állapot áll, nem „off”", () => {
    renderOutput({ state: "off" });
    const el = q("ao-upnp-state")!;
    expect(el.textContent).toBe("Kikapcsolva: a vezérlők most nem látják az Aqulify-t.");
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("ao-upnp-state")!.textContent).toBe("Off: controllers cannot see Aqulify right now.");
    // a többi nyelven a saját szövege áll (nem a kulcs neve)
    expect(translate("de", "ao.upnpOff")).toBe("Aus: Steuerungs-Apps können Aqulify derzeit nicht sehen.");
  });

  it("ismeretlen UPnP-állapotkód nem kerül ki nyersen", () => {
    renderOutput({ state: "valami_uj" });
    expect(q("ao-upnp-state")).toBeNull();
    expect(q("section-upnp")!.textContent).not.toContain("valami_uj");
  });
});
