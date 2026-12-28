import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

type Msg = { type: string; [k: string]: unknown };
const sent: Msg[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { applyImportedConfig } from "@/dsp/importApply";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import { buildProfileChain, chainBoostsWithoutLimiter, patchedChain, readProfileChain, sameChain } from "@/dsp/profileChain";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_AUTOGAIN, DEFAULT_LIMITER, DEFAULT_STEREO, flushPendingPresetEdits, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { SoundStatusRow } from "@/views/sound/SoundStatusRow";
import { loadI18nAndRo } from "./measureHarness";

/** A9 / L3: teljes hanglánc a profilban. A valódi tároló és felület fut, csak a motor válaszait adja a teszt. */

const OFF = {
  eq: false, convolver: false, loudness: false, magic: false, crossfeed: false, stereo: false, bass: false, mono: false,
  autogain: false, limiter: false, outstage: false,
};
const band = (gain: number) => ({ type: 1, mode: 0, slope: 0, freq: 100, gain, q: 1, width: 4 });
const entry = (over: Partial<PresetEntry> = {}): PresetEntry => ({ kind: "manual", bands: [band(2)], preamp: -3, eqMode: 0, ...over });
const chain = (modules: Record<string, number>, over: Record<string, unknown> = {}) => ({ v: 1, modules, ...over });
const FILM = chain({ autogain: 1, limiter: 1, stereo: 0 }, { limiter: { threshold: -2.5 }, autogain: { target: -23, maxGain: 11 } });

let container: HTMLDivElement;
let root: Root;
const dsp = () => useDspStore.getState();
const doc = () => dsp().presetsDoc;
const q = <T extends HTMLElement = HTMLElement>(id: string) => document.querySelector<T>(`[data-testid="${id}"]`);
const click = (el: Element | null) => act(() => (el as HTMLElement).click());
const render = (node: ReactNode) => act(() => root.render(node));
const saves = (): PresetsDoc[] => sent.filter((m) => m.type === "save_presets").map((m) => JSON.parse(m.data as string) as PresetsDoc);
const types = () => sent.map((m) => m.type);
const toasts = () => useSystemStore.getState().toasts.map((t) => t.text);
const engine = (msg: Msg) => act(() => dsp().ingestServerMessage(msg as never));

/** A motor állapota; a hiányzó rész a tárolóban marad. */
const state = (over: Record<string, unknown> = {}) => engine({ type: "state", reason: "sync", ...over });

function start(presets: Record<string, PresetEntry>, active: string | null, over: Record<string, unknown> = {}): void {
  act(() => dsp().resetEngineState()); // az előző eset kattintásai és függő kérdései ne érjenek át
  act(() =>
    useDspStore.setState({
      hasEngineState: true, caps: ["profile_chain"], editZone: 0, presetsDoc: { version: 1, active, presets },
      modules: { ...OFF, eq: true }, limiter: { ...DEFAULT_LIMITER }, autogain: { ...DEFAULT_AUTOGAIN }, stereo: { ...DEFAULT_STEREO },
      bands: [band(2)], bandsR: [], eqSplit: false, preamp: -3, ir: null, chainOwner: null, chainNoticeOpen: false, ...over,
    })
  );
  sent.length = 0;
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  useSystemStore.setState({ toasts: [] });
});

afterEach(() => {
  act(() => vi.runOnlyPendingTimers());
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
});

describe("A9: a lánc adatai", () => {
  it("minden modul bekerül, a közös mezők nem", () => {
    start({}, null);
    const c = buildProfileChain({ ...dsp(), modules: { ...OFF, eq: true, convolver: true, bass: true } });
    expect(c.v).toBe(1);
    expect(Object.keys(c.modules!).sort()).toEqual(
      ["autogain", "bass", "compressor", "crossfeed", "harmonics", "limiter", "loudness", "magic", "mono", "outstage", "stereo"]);
    expect(c.modules!.bass).toBe(1);
    expect(Object.keys(c.limiter!)).toHaveLength(14);
    for (const [sec, common] of [
      ["limiter", ["oversampling", "dither"]], ["loudness", ["mode"]], ["bass", ["listen"]], ["magic", ["compare"]],
      ["monoBass", ["mode", "subMode"]], ["outstage", ["dither", "bits"]],
    ] as const)
      for (const f of common) expect(c[sec]).not.toHaveProperty(f);
    expect(JSON.stringify(c)).not.toMatch(/true|false|null/);
  });

  it("ismeretlen változat vagy hibás alak: nincs lánc; a javítás megőrzi az ismeretlen mezőt", () => {
    expect(readProfileChain(entry({ chain: { v: 2, modules: {} } }))).toBeNull();
    expect(readProfileChain(entry({ chain: [1] }))).toBeNull();
    expect(readProfileChain(entry())).toBeNull();
    const p = entry({ chain: { ...FILM, jovo: { x: 1 } } });
    expect(patchedChain(p, { modules: { limiter: 0 } })).toEqual({ ...FILM, jovo: { x: 1 }, modules: { autogain: 1, limiter: 0, stereo: 0 } });
    expect(patchedChain(p, { modules: { limiter: 1 }, limiter: { threshold: -2.5 } })).toBeNull();
    expect(patchedChain(entry(), { modules: { limiter: 0 } })).toBeNull();
  });

  it("összevetés: a kerekítés és a kikapcsolt modul beállítása nem eltérés", () => {
    const live = (over: Record<string, unknown>, mods: Record<string, number> = {}) =>
      ({ ...FILM, ...over, modules: { ...FILM.modules, ...mods } }) as never;
    expect(sameChain(FILM as never, live({ limiter: { threshold: -2.52 }, stereo: { wet: -9 } }))).toBe(true);
    expect(sameChain(FILM as never, live({ limiter: { threshold: -3 } }))).toBe(false);
    expect(sameChain(FILM as never, live({}, { limiter: 0 }))).toBe(false);
  });

  it("Limiter-figyelmeztetés csak kikapcsolt Limiternél és erősítő modulnál", () => {
    start({}, null);
    const s = (m: object, over: object = {}) => ({ ...dsp(), ...over, modules: { ...OFF, ...m } });
    expect(chainBoostsWithoutLimiter(s({ autogain: true }))).toBe(true);
    expect(chainBoostsWithoutLimiter(s({ autogain: true, limiter: true }))).toBe(false);
    expect(chainBoostsWithoutLimiter(s({ stereo: true, crossfeed: true }))).toBe(false);
    expect(chainBoostsWithoutLimiter(s({ stereo: true }, { stereo: { ...DEFAULT_STEREO, outputGain: 3 } }))).toBe(true);
  });
});

describe("A9: betöltés", () => {
  const both = () => ({ Film: entry({ chain: FILM }), Zene: entry({ bands: [band(5)] }) });

  it("láncos profil: egyetlen load_profile, a felület a motor állapotáig a régit mutatja, üzenet csak a válasz után", () => {
    start(both(), "Zene");
    act(() => dsp().selectPreset("Film"));
    expect(sent).toEqual([{ type: "load_profile", name: "Film" }]);
    expect(doc().active).toBe("Zene");
    expect(toasts()).toEqual([]);

    state({ modules: { autogain: 1, limiter: 1 }, limiter: { threshold: -2.5 }, bands: [band(2)], presets: { ...doc(), active: "Film" } });
    expect(doc().active).toBe("Film");
    expect(toasts()).toEqual([]);
    engine({ type: "profile_loaded", ok: true, name: "Film", chain: true });
    expect(toasts()).toEqual(["Film: hangszín és teljes lánc betöltve"]);
    // A betöltés és a visszhangja nem ment semmit
    act(() => vi.advanceTimersByTime(20000));
    expect(saves()).toEqual([]);
    expect(types()).not.toContain("set_limiter");
  });

  it("lánc nélküli profil: a mai üzenetsor változatlan", () => {
    start(both(), "Film", { modules: { ...OFF, eq: true, limiter: true } });
    act(() => dsp().selectPreset("Zene"));
    expect(types()).toEqual(["save_presets", "set_eq", "get_eq_response", "set_eq_mode", "set_module_eq"]);
    expect(doc().active).toBe("Zene");
    expect(saves()[0]!.presets.Film!.chain).toEqual(FILM);
  });

  it.each([
    ["missing", "nem találja"],
    ["measuring", "mérés fut"],
    ["ir_missing", "szűrőfájlja nincs meg"],
    ["valami_uj", "nem igazolta vissza"],
  ])("hiba (%s): érthető szöveg, semmi nem változik", (error, text) => {
    start(both(), "Zene");
    act(() => dsp().selectPreset("Film"));
    engine({ type: "profile_loaded", ok: false, name: "Film", chain: false, error });
    expect(toasts()).toHaveLength(1);
    expect(toasts()[0]).toContain("Film: ");
    expect(toasts()[0]).toContain(text);
    expect(doc().active).toBe("Zene");
    expect(saves()).toEqual([]);
  });

  it("nem válaszoló motor: a felület nem állítja, hogy betöltődött", () => {
    start(both(), "Zene");
    act(() => dsp().selectPreset("Film"));
    act(() => vi.advanceTimersByTime(5100));
    expect(toasts()[0]).toContain("nem igazolta vissza");
  });

  it("régi motornál és zóna szerkesztésekor csak a hangszín megy, és ezt kimondja", () => {
    start(both(), "Zene", { caps: [] });
    act(() => dsp().selectPreset("Film"));
    expect(types()).not.toContain("load_profile");
    expect(types()).toContain("set_eq");
    expect(toasts().at(-1)).toContain("régebbi");
    // A mai út Limiter-bekapcsolása nem írja át a profil láncát
    act(() => vi.advanceTimersByTime(3000));
    expect(doc().presets.Film!.chain).toEqual(FILM);

    start(both(), "Zene", { editZone: 1 });
    act(() => dsp().selectPreset("Film"));
    expect(types()).not.toContain("load_profile");
    expect(toasts().at(-1)).toContain("zónát szerkesztesz");
  });
});

describe("A9: automatikus mentés", () => {
  it("csak a kézzel állított mező mentődik; közben érkező régebbi állapot nem íródik vissza", () => {
    start({ Film: entry({ chain: FILM }) }, "Film", { modules: { ...OFF, eq: true, autogain: true, limiter: true } });
    act(() => dsp().setLimiter({ threshold: -6 }));
    act(() => dsp().setModuleEnabled("autogain", false));
    // Egy korábban feladott állapot: a régi értékekkel
    state({ modules: { autogain: 1, limiter: 1 }, limiter: { threshold: -2.5, release: 40 }, autogain: { target: -18, maxGain: 6 } });
    act(() => vi.advanceTimersByTime(1000));
    expect(saves()).toHaveLength(1);
    expect(saves()[0]!.presets.Film!.chain).toEqual({ ...FILM, modules: { autogain: 0, limiter: 1, stereo: 0 }, limiter: { threshold: -6 } });
  });

  it("más kliens állítása és a motor állapota magában nem ment", () => {
    start({ Film: entry({ chain: FILM }) }, "Film");
    state({ modules: { limiter: 0, bass: 1 }, limiter: { threshold: -20 }, presets: doc() });
    act(() => vi.advanceTimersByTime(3000));
    expect(saves()).toEqual([]);
  });

  it("közös mező (túlmintavételezés, dither, A/B) és lánc nélküli profil: nincs mentés", () => {
    start({ Film: entry({ chain: FILM }), Zene: entry() }, "Film");
    act(() => {
      dsp().setLimiter({ oversampling: 5, dither: 2 });
      dsp().setModuleCompare("bass", true);
      dsp().setMagic({ compare: true });
    });
    act(() => vi.advanceTimersByTime(1000));
    expect(saves()).toEqual([]);
    start({ Zene: entry() }, "Zene");
    act(() => dsp().setModuleEnabled("limiter", true));
    act(() => vi.advanceTimersByTime(1000));
    expect(saves()).toEqual([]);
  });

  it("szűrőprofilnál is mentődik", () => {
    start({ Mozi: entry({ kind: "ir", bands: [], ir: { id: "aa", name: "x.wav" }, chain: FILM } as Partial<PresetEntry>) }, "Mozi");
    act(() => dsp().setModuleEnabled("stereo", true));
    act(() => vi.advanceTimersByTime(1000));
    expect((saves()[0]!.presets.Mozi!.chain as typeof FILM).modules.stereo).toBe(1);
  });

  it("gyors váltásnál a függő állítás a régi profil láncába kerül, a load_profile előtt; az aktív a régi marad", () => {
    start({ Film: entry({ chain: FILM }), Zene: entry({ chain: chain({ limiter: 0 }) }) }, "Film");
    act(() => dsp().setModuleEnabled("stereo", true));
    act(() => dsp().selectPreset("Zene"));
    expect(types()).toEqual(["set_module_stereo", "save_presets", "load_profile"]);
    expect(saves()[0]!.active).toBe("Film");
    expect((saves()[0]!.presets.Film!.chain as typeof FILM).modules.stereo).toBe(1);
    expect(saves()[0]!.presets.Zene!.chain).toEqual(chain({ limiter: 0 }));
    act(() => vi.advanceTimersByTime(3000));
    expect(saves()).toHaveLength(1);
  });

  it("a motor vagy a telefon vált: a függő állítás a régi profilé, a másikba nem kerül", () => {
    const p = { Film: entry({ chain: FILM }), Zene: entry({ chain: chain({ limiter: 0 }) }) };
    start(p, "Film");
    act(() => dsp().setModuleEnabled("stereo", true));
    state({ presets: { version: 1, active: "Zene", presets: p } });
    act(() => vi.advanceTimersByTime(3000));
    expect(doc().active).toBe("Zene");
    expect((doc().presets.Film!.chain as typeof FILM).modules.stereo).toBe(1);
    expect(doc().presets.Zene!.chain).toEqual(chain({ limiter: 0 }));
  });

  it("átnevezés után az új néven mentődik; importált profil „– egyedi” másolata viszi a láncot", () => {
    start({ Film: entry({ kind: "import", chain: FILM }) }, "Film");
    act(() => dsp().setModuleEnabled("stereo", true));
    act(() => dsp().renameActivePreset("Mozi"));
    act(() => dsp().updateActiveBands((b) => b.map((x) => ({ ...x, gain: -4 }))));
    act(() => vi.advanceTimersByTime(3000));
    const copy = Object.keys(doc().presets).find((n) => n !== "Mozi")!;
    expect(doc().active).toBe(copy);
    expect((doc().presets[copy]!.chain as typeof FILM).modules.stereo).toBe(1);
    expect((doc().presets.Mozi!.chain as typeof FILM).modules.stereo).toBe(1);
    expect(doc().presets.Mozi!.bands[0]!.gain).toBe(2);
  });

  it("az import modulkapcsolásai nem az addig aktív profil láncát írják", async () => {
    start({ Film: entry({ chain: FILM }) }, "Film", { modules: { ...OFF, eq: true, autogain: true, limiter: false } });
    await act(async () => {
      await applyImportedConfig(
        { bandsL: [band(3)], bandsR: [], eqSplit: false, preamp: -8, delayLMs: 1, delayRMs: 0 } as never,
        { presetName: "Uj", kind: "manual", resetOtherModules: true } as never
      );
    });
    act(() => vi.advanceTimersByTime(3000));
    expect(doc().active).toBe("Uj");
    expect(doc().presets.Film!.chain).toEqual(FILM);
    expect(dsp().chainOwner).toBe("Film");
  });
});

describe("A9: mentés és levétel", () => {
  const full = (over: Record<string, unknown> = {}) => state({ reason: "full", presets: doc(), ...over });

  it("új profil teljes lánccal: a motor friss állapotából, a régi mezőértékek nélkül", () => {
    start({ Zene: entry() }, "Zene");
    act(() => dsp().savePresetAs("Film", true));
    expect(types()).toEqual(["get_state"]);
    expect(saves()).toEqual([]);
    full({ modules: { autogain: 1, limiter: 1 }, limiter: { threshold: -7 } });
    const film = saves()[0]!.presets.Film!;
    expect(saves()[0]!.active).toBe("Film");
    expect((film.chain as typeof FILM).modules).toMatchObject({ autogain: 1, limiter: 1, bass: 0 });
    expect((film.chain as typeof FILM).limiter.threshold).toBe(-7);
    expect(saves()).toHaveLength(1);
  });

  it("csak hangszín: a mai mentés, lánc nélkül, azonnal", () => {
    start({}, null);
    act(() => dsp().savePresetAs("Zene"));
    expect(types()).toEqual(["save_presets"]);
    expect(saves()[0]!.presets.Zene).not.toHaveProperty("chain");
  });

  it("néma motor: nincs fél profil, és szól", () => {
    start({ Zene: entry() }, "Zene");
    act(() => dsp().savePresetAs("Film", true));
    act(() => vi.advanceTimersByTime(6000));
    expect(saves()).toEqual([]);
    expect(toasts().at(-1)).toContain("nem mentődött el");
  });

  it("lánc az aktív profilhoz, majd levétel: a hangszín változatlan", () => {
    start({ Zene: entry() }, "Zene");
    act(() => dsp().saveChainToActive());
    full({ modules: { bass: 1 } });
    const withChain = doc().presets.Zene!;
    expect((withChain.chain as typeof FILM).modules).toMatchObject({ bass: 1 });
    expect(withChain.bands).toEqual(entry().bands);
    act(() => dsp().removeChainFromActive());
    const { updated: _u, ...rest } = doc().presets.Zene!;
    expect(rest).toEqual(entry());
    act(() => dsp().setModuleEnabled("bass", false));
    act(() => vi.advanceTimersByTime(3000));
    expect(doc().presets.Zene).not.toHaveProperty("chain");
  });
});

describe("A9: felület", () => {
  const ui = (
    <>
      <ProfileToolbar />
      <SoundStatusRow />
    </>
  );
  const openMenu = () => click(q("btn-preset-more"));
  const menuSave = () => [...document.querySelectorAll<HTMLElement>(".aq-popover-panel button")].find((b) => b.textContent === "Mentés új profilként")!;

  it("mentési ablak: alapból csak hangszín; teljes láncnál a bekapcsolt modulok neve és a figyelmeztetés", () => {
    start({ Zene: entry() }, "Zene", { modules: { ...OFF, eq: true, autogain: true, loudness: true } });
    render(ui);
    openMenu();
    click(menuSave());
    expect(q<HTMLInputElement>("radio-profile-tone")!.checked).toBe(true);
    expect(q("chain-active-modules")!.textContent).toBe("Loudness · Autogain");
    expect(q("chain-limiter-warning")).toBeNull();
    click(q("radio-profile-chain"));
    expect(q("chain-limiter-warning")!.textContent).toContain("Limiter ki van kapcsolva");
    act(() => q("save-profile-dialog")!.querySelector("form")!.requestSubmit());
    expect(types()).toEqual(["get_state"]);
  });

  it("régi motornál a teljes lánc szürke, okkal; a menü sora is", () => {
    start({ Zene: entry() }, "Zene", { caps: [] });
    render(ui);
    openMenu();
    expect(q("btn-preset-chain")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("btn-preset-chain")!.title).toContain("régebbi");
    click(menuSave());
    expect(q<HTMLInputElement>("radio-profile-chain")!.disabled).toBe(true);
    expect(q("chain-blocked-why")!.textContent).toContain("régebbi");
  });

  it("jelölés: a listában szövegként, a zárt választón és az állapotsorban címkeként; lánc nélkül sehol", () => {
    start({ Film: entry({ chain: FILM }), Zene: entry() }, "Film");
    render(ui);
    const select = q<HTMLButtonElement>("select-preset")!;
    expect(select.textContent).toContain("Film");
    expect(q("chain-tag-select")!.textContent).toBe("Teljes lánc");
    expect(q("chain-tag-select")!.closest("[aria-hidden]")).not.toBeNull();
    expect(q("chain-tag-status")!.textContent).toBe("Teljes lánc");
    click(select);
    const options = [...document.querySelectorAll<HTMLElement>('[role="option"]')];
    expect(options.find((o) => o.dataset.presetName === "Film")!.textContent).toContain("Teljes lánc");
    expect(options.find((o) => o.dataset.presetName === "Zene")!.textContent).not.toContain("Teljes lánc");
    click(select);
    openMenu();
    expect(q("btn-preset-chain")!.textContent).toBe("Hanglánc levétele a profilról");
    click(q("btn-preset-chain"));
    expect(q("chain-tag-select")).toBeNull();
    expect(q("chain-tag-status")).toBeNull();
    expect(doc().presets.Film).not.toHaveProperty("chain");
  });

  it("„csak hangszín” sáv: távoli váltás után is; a láncos profilt csak addig nevezi meg, amíg az szól; gomb és bezárás", () => {
    const p = { Film: entry({ chain: FILM }), Zene: entry() };
    start(p, "Film", {
      modules: { ...OFF, eq: true, autogain: true, limiter: true }, limiter: { ...DEFAULT_LIMITER, threshold: -2.5 },
      autogain: { target: -23, maxGain: 11 },
    });
    render(ui);
    expect(q("chain-notice")).toBeNull();
    state({ presets: { version: 1, active: "Zene", presets: p } });   // a telefon váltott
    expect(q("chain-notice")!.textContent).toContain("Zene: csak hangszín. A modulok a „Film” profil beállításával szólnak tovább.");
    act(() => dsp().setModuleEnabled("limiter", false));
    expect(q("chain-notice")!.textContent).toContain("A modulok állása nem ehhez a profilhoz tartozik.");
    act(() => dsp().setModuleEnabled("autogain", false));
    expect(q("chain-notice")).toBeNull();   // egy modul sem szól
    act(() => dsp().setModuleEnabled("autogain", true));
    click(q("btn-chain-notice-close"));
    expect(q("chain-notice")).toBeNull();
    act(() => vi.advanceTimersByTime(3000));
    expect(doc().presets.Film!.chain).toEqual(FILM);

    // Újabb váltás után újra szól; a gombbal a lánc ehhez is bekerül, és a sáv eltűnik
    state({ presets: { version: 1, active: "Film", presets: p } });
    state({ presets: { version: 1, active: "Zene", presets: p } });
    click(q("btn-chain-notice-save"));
    state({ reason: "full", modules: { autogain: 1, limiter: 0 }, presets: doc() });
    expect((doc().presets.Zene!.chain as typeof FILM).modules).toMatchObject({ autogain: 1, limiter: 0 });
    expect(q("chain-notice")).toBeNull();
    expect(q("chain-tag-select")!.textContent).toBe("Teljes lánc");
  });

  it("csatlakozás és mentés csak hangszínnel: nincs sáv", () => {
    start({ Film: entry({ chain: FILM }), Zene: entry() }, "Film", { hasEngineState: false, modules: { ...OFF, autogain: true } });
    render(ui);
    state({ reason: "full", presets: { ...doc(), active: "Zene" } });
    expect(q("chain-notice")).toBeNull();
    start({ Film: entry({ chain: FILM }) }, "Film", { modules: { ...OFF, eq: true, autogain: true } });
    act(() => dsp().savePresetAs("Zene"));
    expect(doc().active).toBe("Zene");
    expect(q("chain-notice")).toBeNull();
    act(() => flushPendingPresetEdits());
  });
});
