/**
 * A nyolc kényelmi javítás (2026-12-28, az elfogadott két rajz szerint). A valódi komponensek és tárak futnak; csak a
 * WebSocket küldése van elfogva.
 */
import fs from "node:fs";
import path from "node:path";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ChartRangeButton } from "@/components/chart/ChartRangeButton";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { LibraryRootsDialog } from "@/components/dialogs/LibraryRootsDialog";
import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { OutputPicker } from "@/components/OutputPicker";
import { PlayerBar } from "@/components/PlayerBar";
import { compBandsPatch, compDefaults, COMP_PRESETS, compPresetPatch, DEFAULT_COMPRESSOR } from "@/dsp/compressor";
import { DEFAULT_HARMONICS, defaultPct, MAX_PCT, mergeHarmonics, MOODS, moodPatch, rebandPatch } from "@/dsp/harmonics";
import { translate } from "@/i18n";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { useAppStore } from "@/store/appStore";
import * as dspModule from "@/store/dspStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { QueueFullPane } from "@/views/library/QueueFullPane";
import { RadioPane } from "@/views/library/RadioPane";
import { buildSoundViewSlots } from "@/views/SoundView";
import { CompareCurves } from "@/views/sound/CompareCurves";
import { CompressorInspector } from "@/views/sound/compressor/CompressorInspector";
import { CompressorStage } from "@/views/sound/compressor/CompressorStage";
import { EQ_BAND_TABLE_OPEN_KEY, EqBandTable } from "@/views/sound/EqBandTable";
import { EqInspectorPanel } from "@/views/sound/EqInspectorPanel";
import { HarmonicsInspector } from "@/views/sound/harmonics/HarmonicsInspector";
import { HarmonicsStage } from "@/views/sound/harmonics/HarmonicsStage";
import { AutogainPanel } from "@/views/sound/modules/AutogainPanel";
import { BassPanel } from "@/views/sound/modules/BassPanel";
import { ConvolverPanel } from "@/views/sound/modules/ConvolverPanel";
import { CrossfeedPanel } from "@/views/sound/modules/CrossfeedPanel";
import { LimiterPanel } from "@/views/sound/modules/LimiterPanel";
import { LoudnessPanel } from "@/views/sound/modules/LoudnessPanel";
import { MagicPanel } from "@/views/sound/modules/MagicPanel";
import { MonoPanel } from "@/views/sound/modules/MonoPanel";
import { OutstagePanel } from "@/views/sound/modules/OutstagePanel";
import { StereoPanel } from "@/views/sound/modules/StereoPanel";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import type { EqBandPayload } from "@/ws/protocol";
import * as wsSession from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const DSP = useDspStore.getState();
const PLAYER = usePlayerStore.getState();
const SYSTEM = useSystemStore.getState();
const APP = useAppStore.getState();
const TOOLS = useToolsStore.getState();
const hu = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const band = (freq: number, gain = 0, q = 1): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq, gain, q, width: 4 });

let host: HTMLDivElement;
let root: Root;
let send: ReturnType<typeof vi.fn>;

const show = (node: ReactNode) => act(async () => root.render(node));
const q = <E extends HTMLElement = HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);
const click = (el: Element | null) => {
  expect(el).not.toBeNull();
  return act(async () => (el as HTMLElement).click());
};
const setValue = (el: HTMLInputElement, v: string) =>
  act(async () => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const dblclick = (el: Element) => act(async () => void el.dispatchEvent(new MouseEvent("dblclick", { bubbles: true, cancelable: true })));
const key = (el: Element, k: string) => act(async () => void el.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
const button = (text: string) => [...document.querySelectorAll("button")].filter((b) => b.textContent!.trim() === text).at(-1) ?? null;
/** A profil menüjének pontja a felirata szerint. */
const item = (id: string) => (id === "rename" ? button(hu("preset.rename")) : id === "delete" ? button(hu("preset.delete")) : q(id));
const css = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), rel), "utf8");

/** A Hangzás nézet a valódi keretben; a szóköz kezelője figyelt. */
const space = vi.fn();
function Frame() {
  return (
    <InspektorShell
      navItems={[]}
      activeView={useAppStore((s) => s.activeView)}
      onSelectView={() => {}}
      slots={buildSoundViewSlots()}
      playerBar={<PlayerBar />}
      inspectorOpen={useAppStore((s) => s.inspectorOpen)}
      onToggleInspector={() => {}}
      onCloseInspector={() => {}}
      onSpacePlayPause={space}
      inspectorToggleLabel="Inspektor"
      mainNavAriaLabel="Fő navigáció"
      closeLabel="Bezárás"
    />
  );
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  send = vi.fn(() => true);
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(send as never);
  useAppStore.setState({ ...APP, lang: "hu", connectionPhase: "connected", activeTargetId: "local", activeView: "sound" }, true);
  useDspStore.setState({ ...DSP, hasEngineState: true, caps: ["harmonics", "compressor"] }, true);
  usePlayerStore.setState(PLAYER, true);
  useSystemStore.setState(SYSTEM, true);
  useToolsStore.setState(TOOLS, true);
  useMicStore.getState().reset();
  useStreamerStore.setState({ target: null });
  useChartPrefs.setState({ zoom: {} });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

describe("1. lejátszósáv", () => {
  it("kerek kártya, ugyanazzal a réssel és sarokkal, mint a többi; a gombjai a régiek", async () => {
    const bar = /\n\.e2-playerbar \{([^}]*)\}/.exec(css("src/shell/inspektor/shell.css"))![1]!;
    expect(bar).toMatch(/margin:\s*0 var\(--frame-gap\) var\(--frame-gap\)/);
    expect(bar).toMatch(/border-radius:\s*var\(--r-card\)/);
    expect(bar).toMatch(/border:\s*var\(--stroke\) solid var\(--card-edge\)/);
    await show(<PlayerBar />);
    const ids = [...host.querySelectorAll<HTMLElement>(".aq-pb-transport > button")].map((b) => b.dataset.testid);
    expect(ids).toEqual(["player-shuffle", "player-prev", "player-play", "player-next", "player-stop", "player-repeat", "player-queue-btn", "player-open"]);
  });
});

describe("2. üres Sávtáblázat", () => {
  const open = () => q("eq-band-table")!.getAttribute("data-open");

  it("sáv nélkül csukva; a fejléc „Új Sáv” gombja sávot ad, és a táblázat magától kinyílik", async () => {
    await show(<EqBandTable />);
    expect(open()).toBe("false");
    expect(q("eq-band-table-state")!.textContent).toBe("Még nincs sáv · az első sávnál magától kinyílik");
    await click(q("btn-tbl-head-add"));
    expect(useDspStore.getState().bands).toHaveLength(1);
    expect(open()).toBe("true");
    expect(q("tbl-l-0-freq")).not.toBeNull();
    // Nyitva a táblázat saját gombja van meg, a fejlécé nem ismétli
    expect(q("btn-tbl-head-add")).toBeNull();
    expect(q("btn-tbl-l-add")).not.toBeNull();
    // Az utolsó sáv törlésére visszacsukódik; a felhasználó nem választott, ezért semmi nem íródik
    await click(q("tbl-l-0-del"));
    expect(open()).toBe("false");
    expect(localStorage.getItem(EQ_BAND_TABLE_OPEN_KEY)).toBeNull();
  });

  it("a felhasználó választása az erősebb: üresen kinyitva nyitva marad, becsukva az első sávnál is csukva", async () => {
    await show(<EqBandTable />);
    await click(q("btn-eq-band-table"));
    expect(open()).toBe("true");
    await click(q("btn-eq-band-table"));
    expect(open()).toBe("false");
    // Ilyenkor nem ígér kinyílást
    expect(q("eq-band-table-state")!.textContent).toBe("Még nincs sáv");
    await click(q("btn-tbl-head-add"));
    expect(useDspStore.getState().bands).toHaveLength(1);
    expect(open()).toBe("false");
  });

  it("külön B / J szerkesztésnél akkor üres, ha egyik oldalon sincs sáv; kapcsolat nélkül a gomb tiltott", async () => {
    useDspStore.setState({ eqSplit: true, bands: [], bandsR: [band(100)] });
    await show(<EqBandTable />);
    expect(open()).toBe("true");
    act(() => useDspStore.setState({ bandsR: [] }));
    expect(open()).toBe("false");
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    expect(q<HTMLButtonElement>("btn-tbl-head-add")!.disabled).toBe(true);
  });
});

describe("3. a letiltott gomb megmondja az okát", () => {
  /** A gomb nem nyomható, de Tabbal elérhető; az ok a buborékban és a képernyőolvasónak is ott van. */
  const blocked = (el: HTMLElement | null, why: string) => {
    expect(el, why).not.toBeNull();
    expect(el!.getAttribute("aria-disabled")).toBe("true");
    expect((el as HTMLButtonElement).disabled).toBe(false);
    expect(el!.tabIndex).toBe(0);
    expect(el!.title).toBe(why);
    expect(document.getElementById(el!.getAttribute("aria-describedby")!)!.textContent).toBe(why);
  };
  const free = (el: HTMLElement | null) => {
    expect(el!.hasAttribute("aria-disabled")).toBe(false);
    expect(el!.hasAttribute("aria-describedby")).toBe(false);
  };

  it("a profil menüje: átnevezés, törlés, eszközhöz rendelés, Hangfal, Fejhallgató (5 gomb)", async () => {
    useDspStore.setState({ currentSink: "dac", outputSinks: [{ name: "dac", desc: "DAC A" }] as never });
    await show(<ProfileToolbar />);
    await click(q("btn-preset-more"));
    const ids = ["rename", "delete", "btn-preset-chain", "btn-preset-device", "btn-quick-set-speaker", "btn-quick-set-headphone"];
    for (const id of ids) blocked(item(id), "Előbb válassz profilt");
    // Kattintásra nem történik semmi: a menü nyitva marad, ablak nem nyílik
    for (const id of ids) await click(item(id));
    expect(item("rename")).not.toBeNull();
    expect(document.querySelector('[role="dialog"] input, [role="alertdialog"]')).toBeNull();

    act(() =>
      useDspStore.setState({ presetsDoc: { ...useDspStore.getState().presetsDoc, active: "A", presets: { A: { kind: "eq", bands: [], preamp: 0, eqMode: 0 } as never } } })
    );
    for (const id of ids.filter((x) => x !== "btn-preset-chain")) free(item(id));
    // Minden ok a saját feltételéé: zónánál csak a hozzárendelés áll, kapcsolat nélkül a gépenkénti szerepek élnek
    act(() => useDspStore.setState({ editZone: 1 }));
    blocked(q("btn-preset-device"), hu("why.zone", { out: "1. kimenet" }));
    free(item("delete"));
    act(() => useDspStore.setState({ editZone: 0, currentSink: "", outputSinks: [] }));
    blocked(q("btn-preset-device"), hu("preset.deviceAssignNoSink"));
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    blocked(item("rename"), "Nincs kapcsolat a motorral.");
    free(q("btn-quick-set-speaker"));
  });

  it("Zenetár, Sor: mentés listaként és ürítés (2 gomb)", async () => {
    await show(<QueueFullPane />);
    blocked(q("btn-queue-save-list"), "A sor üres. Előbb tegyél bele legalább egy számot.");
    blocked(q("btn-queue-full-clear"), "A sor már üres");
    act(() => usePlayerStore.setState({ queueItems: [{ id: 1, title: "Dal" }] as never, queueCount: 1 }));
    free(q("btn-queue-save-list"));
    free(q("btn-queue-full-clear"));
  });

  it("Zenei mappák: Hozzáadás, és Rádió, Új állomás: Mentés (2 gomb)", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots" });
    await show(<LibraryRootsDialog />);
    blocked(button("Hozzáadás"), "Előbb írd be a mappa útvonalát");
    await setValue(q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!, "/zene");
    free(button("Hozzáadás"));

    usePlayerStore.setState({ radioItems: [], radioStatus: { state: "idle" } as never });
    await show(<RadioPane />);
    const { useRadioViewStore } = await import("@/views/library/radioViewStore");
    act(() => useRadioViewStore.getState().openAdd());
    blocked(button("Mentés"), "Előbb írd be az állomás nevét és címét");
    act(() => useRadioViewStore.getState().patchModal({ name: "Adó", url: "" }));
    blocked(button("Mentés"), "Előbb írd be az állomás nevét és címét");
    act(() => useRadioViewStore.getState().patchModal({ url: "https://ado.example" }));
    free(button("Mentés"));
  });

  it("Hol szóljon?: Keresés; grafikon Tartománya: Alaphelyzet; Összevetés: Különbség (3 gomb)", async () => {
    useStreamerStore.setState({ target: { id: "", name: "" } as never });
    useSystemStore.setState({ streamers: { devices: [], loading: true, error: null, searched: true } as never });
    await show(<OutputPicker />);
    await click(q("btn-output-picker"));
    blocked(q("btn-output-search"), "A keresés már fut");
    act(() => useSystemStore.setState({ streamers: { devices: [], loading: false, error: null, searched: true } as never }));
    free(q("btn-output-search"));

    const axes = { kind: "logFreq", domain: [20, 20000], yRange: [-30, 20], yUnit: "dB" };
    await show(<ChartRangeButton chartId="proba" axes={axes as never} xTitle="f" yTitle="dB" t={hu} testId="p" />);
    await click(q("p-range"));
    blocked(q("p-range-reset"), "A grafikon most is az alaphelyzetben van");
    await click(q("p-range-bass"));
    free(q("p-range-reset"));

    await show(<CompareCurves cursor={null} />);
    blocked(q("btn-eq-compare-diff"), "Előbb válassz legalább egy profilt az összevetéshez");
    await click(q("btn-eq-compare-diff"));
    expect(useDspStore.getState().compareDiffMode).toBe(false);
  });

  it("Új mérés: Vissza, a kalibráció törlése és a név mentése (3 gomb)", async () => {
    useDspStore.setState({ caps: ["mic_cal_store"] });
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, step: 1 } })));
    useSystemStore.setState({ activeModal: "roomCorrection" });
    await show(<RoomCorrectionDialog />);
    blocked(q("btn-room-prev"), "Ez az első lépés");
    blocked(q("mcal-delete"), "A kalibrációk még töltődnek");
    act(() => useMicStore.getState().ingestServerMessage({ type: "mic_cal_list", rev: 1, items: [], bindings: [], names: [] } as never));
    blocked(q("mcal-delete"), "Ehhez a mikrofonhoz nincs kalibráció kötve.");
    blocked(q("mcal-name-save"), "Előbb írj be egy nevet");
    await setValue(q<HTMLInputElement>("mcal-name")!, "Asztali mikrofon");
    free(q("mcal-name-save"));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, step: 2 } })));
    free(q("btn-room-prev"));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, sweepRunning: true } })));
    blocked(q("btn-room-prev"), "Mérés közben nem lehet lépést váltani");
  });

  it("lejátszósáv: Előző, Lejátszás, Következő, Leállítás a saját okával; a szóköz a régi módon működik", async () => {
    const media = (patch: object, can: object = {}) => {
      const m = { ...PLAYER.media, app: "Aqulify", available: true, title: "Dal", ...patch };
      act(() => usePlayerStore.setState({ media: { ...m, can: { ...PLAYER.media.can, play: true, pause: true, next: true, previous: true, seek: true, ...can } } as never }));
    };
    const all = ["prev", "play", "next", "stop"].map((x) => `player-${x}`);
    await show(<Frame />);
    for (const id of all) {
      blocked(q(id), "Nincs betöltött zene. Válassz egyet a Zenetárban.");
      expect(q(id)!.getAttribute("aria-label")!.length).toBeGreaterThan(3);
    }
    expect(q("player-play")!.className).toBe("aq-btn aq-btn-primary aq-player-play");
    // Üres lejátszónál a Lejátszás a sort folytatja, ha van benne szám
    act(() => usePlayerStore.setState({ queueCount: 3, queueIndex: 1 }));
    free(q("player-play"));
    blocked(q("player-next"), "Nincs betöltött zene. Válassz egyet a Zenetárban.");
    media({});
    for (const id of all) free(q(id));
    // A sor végén; más forrásnál a forrás a határ
    act(() => usePlayerStore.setState({ queueIndex: 2 }));
    media({}, { next: false });
    blocked(q("player-next"), "Ez a sor utolsó száma");
    media({ app: "Más lejátszó" }, { next: false, previous: false, play: false, pause: false });
    blocked(q("player-next"), "Ennél a forrásnál nincs következő szám");
    blocked(q("player-prev"), "Ennél a forrásnál nincs előző szám");
    blocked(q("player-play"), "Ezt a forrást innen nem lehet elindítani vagy megállítani");
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    for (const id of all) blocked(q(id), "Nincs kapcsolat a motorral.");

    // Szóköz: a letiltott gombon állva is a lejátszást kapcsolja; az élő gombé marad a gomb
    act(() => useAppStore.setState({ connectionPhase: "connected" }));
    media({}, { next: false });
    space.mockClear();
    const press = async (el: HTMLElement) => {
      act(() => el.focus());
      await act(async () => void el.dispatchEvent(new KeyboardEvent("keydown", { key: " ", code: "Space", bubbles: true, cancelable: true })));
    };
    blocked(q("player-next"), "Ez a sor utolsó száma");
    await press(q("player-next")!);
    expect(space).toHaveBeenCalledTimes(1);
    await press(q("player-play")!);
    expect(space).toHaveBeenCalledTimes(1);
  });

  it("teljes képernyő: ugyanaz a három ok", async () => {
    const { StageFullscreen } = await import("@/views/sound/StageFullscreen");
    await show(<StageFullscreen dialogLabel="x" dialogTestId="fs" barTestIdPrefix="fs" t={hu} onClose={() => {}}>{null}</StageFullscreen>);
    for (const id of ["fs-prev", "fs-play", "fs-next"]) blocked(q(id), "Nincs betöltött zene. Válassz egyet a Zenetárban.");
    expect(css("src/styles/analog.css")).toMatch(/\.aq-analog-fs-playbtn:is\(:disabled, \[aria-disabled="true"\]\)/);
  });

  it("„Cél:” kapcsoló, a sor Ürítése, a Spektrogram és a Convolver-grafikon gombja", async () => {
    const { useTargetOverlayStore } = await import("@/store/targetOverlayStore");
    const { CurveSwitches } = await import("@/views/sound/CurveSwitches");
    const { QueuePanel } = await import("@/components/QueuePanel");
    const slots = useTargetOverlayStore.getState().slots;
    act(() => useTargetOverlayStore.setState({ slots: [null, null, null] }));
    await show(<><CurveSwitches /><QueuePanel /></>);
    blocked(q("switch-curve-target"), "Előbb válassz célgörbét a mellette lévő listából");
    act(() => useTargetOverlayStore.setState({ slots: ["builtin:room_flat", null, null] as never }));
    free(q("switch-curve-target"));
    act(() => useTargetOverlayStore.setState({ slots }));
    blocked(q("btn-queue-clear"), "A sor már üres");
    act(() => usePlayerStore.setState({ queueItems: [{ id: 1, title: "Dal" }] as never, queueCount: 1 }));
    free(q("btn-queue-clear"));
    act(() => useAppStore.setState({ connectionPhase: "disconnected" }));
    blocked(q("btn-queue-clear"), "Nincs kapcsolat a motorral.");
  });

  it("a letiltott küldőgomb az űrlapot sem küldi el, és ugyanúgy néz ki, mint a többi letiltott gomb", () => {
    const app = css("src/styles/app.css");
    expect(app).toMatch(/\.aq-btn:is\(:disabled, \[aria-disabled="true"\]\) \{\s*opacity: 0\.48;\s*cursor: not-allowed;/);
    // Rámutatásra és lenyomásra nem viselkedik élő gombként
    expect(app).not.toMatch(/\.aq-btn(-primary|-ghost)?:(hover|active):not\(:disabled\)/);
  });
});

describe("4. Keverés", () => {
  it("a buborék kiírja az állapotot, az aria-pressed követi", async () => {
    await show(<PlayerBar />);
    const b = q("player-shuffle")!;
    expect([b.title, b.getAttribute("aria-pressed"), b.getAttribute("aria-label")]).toEqual(["Keverés: ki", "false", "Keverés"]);
    act(() => usePlayerStore.setState({ queueShuffle: true }));
    expect([b.title, b.getAttribute("aria-pressed"), b.getAttribute("aria-label")]).toEqual(["Keverés: be", "true", "Keverés"]);
  });
});

describe("5. Ugrás a DSP-lánchoz", () => {
  const jump = async () => {
    await click(q("btn-skip-to-chain"));
    await act(async () => void (await new Promise((r) => setTimeout(r, 20))));
  };

  it("az oldal legelső Tab-állomása; a lánc első moduljára lép; csak fókuszban látszik, csak a Hangzás nézetben", async () => {
    await show(<Frame />);
    const first = [...host.querySelectorAll<HTMLElement>("button, input, select, a[href], [tabindex]")].find((e) => e.tabIndex >= 0);
    expect(first).toBe(q("btn-skip-to-chain"));
    expect(first!.textContent).toBe("Ugrás a DSP-lánchoz · Enter");
    await jump();
    expect(document.activeElement).toBe(document.getElementById("dsp-name-eq"));
    expect(css("src/shell/inspektor/shell.css")).toMatch(/\.e2-skip:not\(:focus\) \{\s*opacity: 0;\s*pointer-events: none;/);
    act(() => useAppStore.setState({ activeView: "library" }));
    expect(q("btn-skip-to-chain")).toBeNull();
  });

  it("ha a sor vagy egy modul saját panelje áll a lista helyén, előbb a listát hozza vissza", async () => {
    act(() => useDspStore.setState({ selectedModule: "harmonics", moduleParamsOpen: true }));
    act(() => usePlayerStore.setState({ queuePanelInSound: true }));
    await show(<Frame />);
    expect(document.getElementById("dsp-name-eq")).toBeNull();
    await jump();
    expect(usePlayerStore.getState().queuePanelInSound).toBe(false);
    expect(document.activeElement).toBe(document.getElementById("dsp-name-eq"));
  });
});

describe("Szóköz a Hangzás nézetben: lejátszás / szünet", () => {
  const press = async (el: Element, repeat = false) => {
    space.mockClear();
    const e = new KeyboardEvent("keydown", { key: " ", code: "Space", bubbles: true, cancelable: true, repeat });
    await act(async () => void el.dispatchEvent(e));
    return [space.mock.calls.length, e.defaultPrevented];
  };

  it("a kijelölt Equalizernél is működik: a csukva a lapon maradó menük nem számítanak nyitott ablaknak", async () => {
    await show(<Frame />);
    // A feltétel, amelyen a régi kód elbukott: két csukott menü van a lapon
    expect([...document.querySelectorAll('[role="dialog"]')].map((d) => d.hasAttribute("data-closed"))).toEqual([true, true]);
    expect(await press(document.body)).toEqual([1, true]);
    // Nyomva tartva egyszer vált, és a lap sem görög
    expect(await press(document.body, true)).toEqual([0, true]);
  });

  it("nyitott menünél, nyitott ablaknál, beviteli mezőben és gombon marad a régi: nem kapcsol", async () => {
    await show(<Frame />);
    await click(q("btn-eq-view-menu"));
    expect(q("eq-view-menu")!.hasAttribute("data-closed")).toBe(false);
    expect(await press(document.body)).toEqual([0, false]);
    await click(q("btn-eq-view-menu"));
    expect(q("eq-view-menu")!.hasAttribute("data-closed")).toBe(true);
    expect(await press(document.body)).toEqual([1, true]);

    // Megerősítő ablak: a profil törlése
    act(() => useDspStore.setState({ presetsDoc: { ...useDspStore.getState().presetsDoc, active: "A", presets: { A: { kind: "eq", bands: [], preamp: 0, eqMode: 0 } as never } } }));
    await click(q("btn-preset-more"));
    await click(button(hu("preset.delete")));
    expect(document.querySelector('[role="alertdialog"]')).not.toBeNull();
    expect(await press(document.body)).toEqual([0, false]);
    await click(button(hu("common.cancel")));
    expect(await press(document.body)).toEqual([1, true]);

    expect(await press(q("input-preamp")!)).toEqual([0, false]);
    expect(await press(q("select-eq-freq-range")!)).toEqual([0, false]);
    expect(await press(q("player-shuffle")!)).toEqual([0, false]);
  });
});

describe("6. számmező a csúszkák mellett", () => {
  const num = (id: string) => q<HTMLInputElement>(`${id}-num`)!;
  const enter = async (id: string, text: string) => {
    act(() => num(id).focus());
    await setValue(num(id), text);
    await key(num(id), "Enter");
  };

  it("mind a hét csúszkánál ott van, a csúszkával együtt mozog", async () => {
    act(() => useDspStore.getState().setCompressor(compBandsPatch(3)));
    await show(<><HarmonicsStage /><HarmonicsInspector /><CompressorStage /><CompressorInspector /></>);
    for (const id of ["harm-amount", "harm-pct-2", "harm-pct-3", "harm-pct-4", "harm-pct-5", "comp-amount", "comp-band-pct"]) {
      const el = num(id);
      expect(el, id).not.toBeNull();
      expect(el.classList.contains("aq-num-input"), id).toBe(true);
      expect(el.getAttribute("aria-label")!.length, id).toBeGreaterThan(4);
      await setValue(q<HTMLInputElement>(id)!, "3");
      expect(num(id).value, id).toBe("3");
    }
  });

  it("vessző és pont is jó; a tartományon kívüli a határra áll; a félkész szöveg nem megy ki", async () => {
    await show(<HarmonicsInspector />);
    const pct = () => useDspStore.getState().harmonics.pct[1]!;
    await click(q("harm-band-1"));
    await enter("harm-pct-4", "2,5");
    expect(pct()[2]).toBe(2.5);
    await enter("harm-pct-4", "3.5");
    expect(pct()[2]).toBe(3.5);
    expect(num("harm-pct-4").value).toBe("3,5");
    await enter("harm-pct-4", "99");
    expect(pct()[2]).toBe(MAX_PCT[2]);
    await enter("harm-pct-4", "-4");
    expect(pct()[2]).toBe(0);
    // Két tizedes: a kiírt és az elküldött szám ugyanaz
    await enter("harm-pct-4", "1,26");
    expect(pct()[2]).toBe(1.3);
    expect(num("harm-pct-4").value).toBe("1,3");
    send.mockClear();
    await setValue(num("harm-pct-4"), "1,");
    await setValue(num("harm-pct-4"), "");
    await setValue(num("harm-pct-4"), "sok");
    expect(num("harm-pct-4").getAttribute("aria-invalid")).toBe("true");
    expect(send.mock.calls.map(([m]) => (m as { pct?: number[][] }).pct?.[1]?.[2]).filter((v) => v !== undefined && v !== 1)).toEqual([]);
    await act(async () => num("harm-pct-4").blur());
    expect(Number(num("harm-pct-4").value.replace(",", "."))).toBe(pct()[2]);
  });

  it("nyíllal a csúszka lépésével állít, Esc a belépéskori értéket hozza vissza", async () => {
    await show(<CompressorStage />);
    const amount = () => useDspStore.getState().compressor.amount;
    act(() => num("comp-amount").focus());
    await key(num("comp-amount"), "ArrowUp");
    await key(num("comp-amount"), "ArrowUp");
    expect(amount()).toBe(67);
    expect(num("comp-amount").value).toBe("67");
    await key(num("comp-amount"), "Escape");
    expect(amount()).toBe(65);
  });
});

describe("7. dupla kattintás: vissza az alapértékre", () => {
  it("minden csúszkának van alapértéke; kivétel a lejátszás helye és a hangerő", () => {
    const files: string[] = [];
    const walk = (dir: string) => {
      for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, e.name);
        if (e.isDirectory()) walk(p);
        else if (/(?<!\.test)\.tsx$/.test(e.name)) files.push(p);
      }
    };
    walk(path.resolve(process.cwd(), "src"));
    const without: string[] = [];
    let all = 0;
    for (const f of files) {
      const src = fs.readFileSync(f, "utf8");
      for (const m of src.matchAll(/<input\s[^]*?\/>/g)) {
        if (!m[0].includes('type="range"')) continue;
        all++;
        if (!m[0].includes("sliderReset(") && !m[0].includes("{...reset}") && !m[0].includes("resetVisual(")) without.push(`${path.basename(f)}: ${/np\.(seek|volume)/.exec(m[0])?.[0]}`);
      }
    }
    expect(all).toBeGreaterThan(30);
    expect(without.sort()).toEqual(["PiShell.tsx: np.seek", "PlayerBar.tsx: np.seek", "PlayerBar.tsx: np.volume", "StageFullscreen.tsx: np.seek", "StageFullscreen.tsx: np.volume"]);
  });

  const PANELS: Array<[string, () => ReactNode, string, keyof typeof dspModule, object?]> = [
    ["Autogain", () => <AutogainPanel />, "autogain", "DEFAULT_AUTOGAIN"],
    ["Bass", () => <BassPanel />, "bass", "DEFAULT_BASS", { floorActive: true }],
    ["Convolver", () => <ConvolverPanel />, "convolver", "DEFAULT_CONVOLVER"],
    ["Crossfeed", () => <CrossfeedPanel />, "crossfeed", "DEFAULT_CROSSFEED"],
    ["Limiter", () => <LimiterPanel />, "limiter", "DEFAULT_LIMITER", { alr: true }],
    ["Loudness", () => <LoudnessPanel />, "loudness", "DEFAULT_LOUDNESS", { hclip: true }],
    ["Magic Touch", () => <MagicPanel />, "magic", "DEFAULT_MAGIC"],
    ["Mono", () => <MonoPanel />, "monoBass", "DEFAULT_MONO"],
    ["Csatornák", () => <OutstagePanel />, "outstage", "DEFAULT_OUTSTAGE"],
    ["Stereo Tools", () => <StereoPanel />, "stereo", "DEFAULT_STEREO", { softclip: true }],
  ];
  it.each(PANELS)("%s: minden csúszka a saját alapértékére áll, a buborék a számot írja, és a motor megkapja", async (_n, panel, slot, defKey, extra) => {
    const def = { ...(dspModule[defKey] as object), ...extra } as Record<string, unknown>;
    const { modules, preamp, preampOrigin, bands } = useDspStore.getState();
    useDspStore.setState({ [slot]: { ...def } } as never);
    await show(panel());
    const sliders = () => [...host.querySelectorAll<HTMLInputElement>('input[type="range"]')];
    const start = sliders().map((s) => s.value);
    expect(start.length).toBeGreaterThan(0);
    for (let i = 0; i < start.length; i++) {
      const s = sliders()[i]!;
      await setValue(s, s.value === s.max ? s.min : s.max);
    }
    const moved = sliders().map((s) => s.value);
    expect(moved.every((v, i) => v !== start[i])).toBe(true);
    send.mockClear();
    for (let i = 0; i < start.length; i++) await dblclick(sliders()[i]!);
    expect(useDspStore.getState()[slot as "bass"]).toEqual(def);
    // Máshol nem hagy nyomot: a kapcsolók, a preamp és a sávok a régiek
    expect(useDspStore.getState()).toMatchObject({ modules, preamp, preampOrigin, bands });
    expect(send.mock.calls.length).toBeGreaterThanOrEqual(start.length);
    for (const s of sliders()) {
      const shown = s.parentElement!.previousElementSibling!.querySelector(".tabular-nums")!.textContent;
      expect(s.title).toBe(`Dupla kattintás: vissza az alapértékre (${shown})`);
    }
  });

  it("a hangulathoz kötött érték a hangulaté, elállítva is; a fő mérték 100%", async () => {
    for (const m of MOODS) {
      const mood = mergeHarmonics(DEFAULT_HARMONICS, moodPatch(m.id));
      expect(defaultPct(mood), m.id).toEqual(m.pct.map((r) => [...r]));
      // Bármelyik csúszka a két végére húzva sem téveszti el, melyik hangulatból indult
      for (let b = 0; b < 4; b++)
        for (let k = 0; k < 4; k++)
          for (const v of [0, MAX_PCT[k]!]) {
            const pct = mood.pct.map((r, i) => (i === b ? r.map((x, j) => (j === k ? v : x)) : r));
            expect(defaultPct({ ...mood, pct }), `${m.id} ${b}/${k}=${v}`).toEqual(m.pct.map((r) => [...r]));
          }
      for (const n of [3, 5]) {
        const other = mergeHarmonics(mood, rebandPatch(mood, n));
        expect(defaultPct(other), `${m.id}, ${n} sáv`).toEqual(other.pct.slice(0, n));
      }
    }
    act(() => useDspStore.getState().setHarmonics({ ...moodPatch("tape"), amount: 60 }));
    await show(<><HarmonicsStage /><HarmonicsInspector /></>);
    expect(q("harm-amount")!.title).toBe("Dupla kattintás: vissza az alapértékre (100%)");
    await click(q("harm-band-1"));
    await setValue(q<HTMLInputElement>("harm-pct-3")!, "2");
    expect(q("harm-pct-3")!.title).toBe("Dupla kattintás: vissza az alapértékre (11%)");
    await dblclick(q("harm-pct-3")!);
    expect(useDspStore.getState().harmonics.pct[1]).toEqual([2.5, 11, 0, 3.5]);
    expect(q("harm-mood-tape")!.getAttribute("aria-pressed")).toBe("true");
    await dblclick(q("harm-amount")!);
    expect(useDspStore.getState().harmonics.amount).toBe(100);
  });

  it("Kompresszor: a választott mód értékei jönnek vissza", async () => {
    for (const p of COMP_PRESETS) {
      const cur = { ...DEFAULT_COMPRESSOR, ...compPresetPatch(p.id) };
      for (const patch of [{ amount: 3 }, { attack: 199 }, { release: 2990 }, { maxUp: 24 }, { floor: 79 }, { pct: [0, 0, 0, 0] }])
        expect(compDefaults({ ...cur, ...patch }), p.id).toMatchObject({ amount: p.amount, attack: p.attack, release: p.release, maxUp: p.maxUp, floor: p.floor, pct: p.pct });
    }
    act(() => useDspStore.getState().setCompressor(compPresetPatch("noisy")));
    await show(<><CompressorStage /><CompressorInspector /></>);
    await setValue(q<HTMLInputElement>("comp-amount")!, "10");
    expect(q("comp-amount")!.title).toContain("(55%)");
    await dblclick(q("comp-amount")!);
    await setValue(q<HTMLInputElement>("comp-band-pct")!, "10");
    await dblclick(q("comp-band-pct")!);
    expect(useDspStore.getState().compressor).toMatchObject({ amount: 55, pct: [85, 100, 90, 100] });
  });

  it("EQ-sáv: 0 dB, Q 1, és a frekvencia oda, ahová az „Új Sáv” tenné; a letiltott csúszka nem mozdul", async () => {
    act(() => useDspStore.setState({ bands: [band(100, 3), band(5000, -6, 4)], selectedBandIndex: 1 }));
    await show(<EqInspectorPanel />);
    await dblclick(q("slider-band-gain")!);
    await dblclick(q("slider-band-q")!);
    // 100 Hz mellett a legnagyobb rés a 100 … 20000 Hz: a mértani közepe 1414 Hz
    expect(q("slider-band-freq")!.title).toBe("Dupla kattintás: vissza az alapértékre (1414 Hz)");
    await dblclick(q("slider-band-freq")!);
    expect(useDspStore.getState().bands[1]).toMatchObject({ freq: 1414, gain: 0, q: 1 });
    expect(useDspStore.getState().bands[0]).toMatchObject({ freq: 100, gain: 3 });
    act(() => useDspStore.setState({ bands: [band(100, 3)], selectedBandIndex: 0 }));
    await show(<fieldset disabled><EqInspectorPanel /></fieldset>);
    await dblclick(q("slider-band-gain")!);
    expect(useDspStore.getState().bands[0]!.gain).toBe(3);
  });
});

describe("7. a dupla kattintás máshol sem hagy nyomot", () => {
  const st = () => useDspStore.getState();
  const down = (el: Element) => act(async () => void el.dispatchEvent(new MouseEvent("pointerdown", { bubbles: true })));
  /** Valódi sorrend: az első lenyomás a kattintás helyére viszi a csúszkát, a második után jön a dupla kattintás. */
  const doubleAt = async (id: string, value: string, between?: () => void) => {
    await down(q(id)!);
    await setValue(q<HTMLInputElement>(id)!, value);
    if (between) act(between);
    await down(q(id)!);
    await dblclick(q(id)!);
  };
  const eq = (bands: EqBandPayload[], patch: object = {}, limiter = false) =>
    act(() => useDspStore.setState({ bands, selectedBandIndex: 0, preamp: 0, preampOrigin: "clean", modules: { ...DSP.modules, eq: true, limiter }, ...patch }));

  it("EQ-erősítés: a védelem által levitt preamp és a bekapcsolt Limiter visszaáll, a motor is ezt kapja", async () => {
    eq([band(1000, -3)]);
    await show(<EqInspectorPanel />);
    await down(q("slider-band-gain")!);
    await setValue(q<HTMLInputElement>("slider-band-gain")!, "20");
    expect(st().preamp).toBeLessThan(-19);
    expect(st().modules.limiter).toBe(true);
    await down(q("slider-band-gain")!);
    await dblclick(q("slider-band-gain")!);
    expect(st()).toMatchObject({ preamp: 0, preampOrigin: "clean", modules: { limiter: false } });
    expect(st().bands[0]!.gain).toBe(0);
    dspModule.flushPendingDspSends();
    const sent = send.mock.calls.map(([m]) => m as { type: string; val?: number; preamp?: number; bands?: EqBandPayload[] });
    expect(sent.filter((m) => m.type === "set_module_limiter").map((m) => m.val)).toEqual([1, 0]);
    const last = sent.filter((m) => m.type === "set_eq").at(-1)!;
    expect([last.preamp, last.bands![0]!.gain]).toEqual([0, 0]);
    // Egy késve érkező motorállapot (a védelem bekapcsolásának visszhangja) sem kapcsolja vissza a Limitert
    act(() => st().ingestServerMessage({ type: "state", reason: "sync", modules: { limiter: 1 } } as never));
    expect(st().modules.limiter).toBe(false);
  });

  it("a kézi preamp és a kézzel bekapcsolt Limiter marad", async () => {
    eq([band(1000, -3)], { preamp: -2, preampOrigin: "manual" }, true);
    await show(<EqInspectorPanel />);
    await doubleAt("slider-band-gain", "20");
    expect(st()).toMatchObject({ preamp: -2, preampOrigin: "manual", modules: { limiter: true } });
    // Amit a két kattintás közt a felhasználó (vagy másik kliens) állított, azt nem írja felül
    eq([band(1000, -3)]);
    await doubleAt("slider-band-gain", "20", () => {
      st().setPreamp(-24, "manual");
      st().setModuleEnabled("limiter", false);
      st().setModuleEnabled("limiter", true);
    });
    expect(st()).toMatchObject({ preamp: -24, preampOrigin: "manual", modules: { limiter: true } });
  });

  it("ha más sáv miatt tényleg kell a védelem, a szokásos számítás dönt: a preamp ahhoz igazodik, a Limiter bekapcsolva marad", async () => {
    eq([band(1000, -3), band(80, 6)]);
    await show(<EqInspectorPanel />);
    await doubleAt("slider-band-gain", "20");
    expect(st().bands.map((b) => b.gain)).toEqual([0, 6]);
    expect(st().preamp).toBeLessThanOrEqual(-6);
    expect(st().preamp).toBeGreaterThan(-8);
    expect(st()).toMatchObject({ preampOrigin: "auto", modules: { limiter: true } });
  });

  it("importált profilnál, ha az érték eleve az alap volt, nem készül miatta új profil", async () => {
    vi.useFakeTimers();
    try {
      const bands = [band(1000, 0)];
      eq(bands, { presetsDoc: { ...st().presetsDoc, active: "HP", presets: { HP: { kind: "import", bands, preamp: 0, eqMode: 0 } as never } } });
      await show(<EqInspectorPanel />);
      await doubleAt("slider-band-gain", "20");
      act(() => void vi.advanceTimersByTime(2000));
      expect(Object.keys(st().presetsDoc.presets)).toEqual(["HP"]);
      expect(send.mock.calls.some(([m]) => (m as { type: string }).type === "save_presets")).toBe(false);
    } finally {
      vi.useRealTimers();
    }
  });

  it("húzás utáni dupla kattintásnál a dupla kattintás előtti állapot számít", async () => {
    eq([band(1000, 0)]);
    await show(<EqInspectorPanel />);
    // Előbb egy szándékos húzás +5 dB-re: a védelem ekkor bekapcsolta a Limitert
    await down(q("slider-band-gain")!);
    await setValue(q<HTMLInputElement>("slider-band-gain")!, "5");
    expect(st().modules.limiter).toBe(true);
    await doubleAt("slider-band-gain", "20");
    expect(st()).toMatchObject({ preamp: 0, preampOrigin: "clean", modules: { limiter: true } });
  });

  it("szobarajz: a belmagasság pillanatnyi kis értéke nem szorítja össze a ferde mennyezetet és a nyílásokat", async () => {
    const { useRoomShapeStore } = await import("@/views/measure/roomShapeStore");
    const { RoomPlanView } = await import("@/views/measure/RoomPlanView");
    const room = useRoomShapeStore.getState();
    act(() => {
      room.setActive(true);
      room.setHeight(3);
      room.addOpening(0, false);
      room.updateOpening(0, { height: 2.7 });
      room.setSlope(1, { low: 2.4 });
    });
    const before = useRoomShapeStore.getState().shape;
    await show(<RoomPlanView />);
    await down(q("shape-height-range")!);
    await setValue(q<HTMLInputElement>("shape-height-range")!, "2");
    expect(useRoomShapeStore.getState().shape.openings![0]!.height).toBeLessThan(2.1);
    await down(q("shape-height-range")!);
    await dblclick(q("shape-height-range")!);
    const after = useRoomShapeStore.getState().shape;
    expect(after.height).toBe(2.6);
    expect(after.slopes).toEqual(before.slopes);
    expect(after.openings![0]).toEqual({ ...before.openings![0], height: 2.6 });
    act(() => useRoomShapeStore.setState(room, true));
    // A nézet a szoba görbéit is számolja (magában kb. 4 s): terhelt gépen az alap 5 s-os határ kevés
  }, 30_000);
});

describe("8. a törlés távolabb", () => {
  it("a profil menüjében legalul, vonal alatt; a rákérdezés marad", async () => {
    act(() =>
      useDspStore.setState({ presetsDoc: { ...useDspStore.getState().presetsDoc, active: "A", presets: { A: { kind: "eq", bands: [], preamp: 0, eqMode: 0 } as never } } })
    );
    await show(<ProfileToolbar />);
    await click(q("btn-preset-more"));
    const del = item("delete")!;
    const items = [...del.parentElement!.querySelectorAll("button")];
    expect(items.at(-1)).toBe(del);
    expect(del.previousElementSibling!.classList.contains("border-t")).toBe(true);
    // Az eddigi pontok mind megvannak, ugyanabban a sorrendben
    expect(items.map((b) => b.textContent!.trim())).toEqual([
      hu("preset.saveAs"), hu("preset.rename"), hu("chainp.add"), hu("preset.deviceAssignPlain"),
      hu("quick.set", { role: hu("quick.speaker") }), hu("quick.set", { role: hu("quick.headphone") }),
      hu("eq.exportApo"), hu("room.wizardBtn"), hu("sgram.menu"), hu("preset.delete"),
    ]);
    await click(del);
    expect(document.querySelector('[role="alertdialog"], [role="dialog"]')!.textContent).toContain(hu("preset.confirmDelete", { name: "A" }));
    expect(useDspStore.getState().presetsDoc.presets.A).toBeDefined();
  });

  it("a Sávtáblázatban külön, vonallal elválasztott oszlop; a visszavonás marad", async () => {
    act(() => useDspStore.setState({ bands: [band(100, 3), band(1000, 1)] }));
    await show(<EqBandTable />);
    const rule = /\.aq-eq-table-row > \[data-col="del"\] \{([^}]*)\}/.exec(css("src/styles/app.css"))![1]!;
    expect(rule).toMatch(/border-inline-start:/);
    expect(rule).toMatch(/justify-content:\s*flex-end/);
    expect(q("tbl-l-0-del")!.parentElement!.dataset.col).toBe("del");
    await click(q("tbl-l-0-del"));
    expect(useDspStore.getState().bands.map((b) => b.freq)).toEqual([1000]);
    act(() => useSystemStore.getState().toasts.at(-1)!.action!.onClick());
    expect(useDspStore.getState().bands.map((b) => b.freq)).toEqual([100, 1000]);
  });
});
