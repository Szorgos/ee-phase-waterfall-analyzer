import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: Array<{ type: string; [k: string]: unknown }> = [];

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

import { sanitizePresetsDoc, type PresetEntry, type PresetsDoc } from "@/dsp/presets";
import {
  profileTargetFromSlots,
  readProfileTarget,
  slotsFromProfileTarget,
  targetKindOfId,
} from "@/dsp/profileTarget";
import { useAppStore } from "@/store/appStore";
import { flushPendingPresetEdits, PROFILE_TARGET_ADOPTED_KEY, useDspStore } from "@/store/dspStore";
import { QUICK_PROFILES_STORAGE_KEY, useQuickProfiles } from "@/store/quickProfilesStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { EqTargetPopover } from "@/views/sound/EqTargetPopover";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { SoundStatusRow } from "@/views/sound/SoundStatusRow";
import { TargetDownloadNotice } from "@/views/sound/TargetDownloadNotice";
import { loadI18nAndRo } from "./measureHarness";

/**
 * G3d (asztali újradizájn, Hangzás nézet): a célgörbe a profillal vált (a profil bejegyzésének `target` mezője),
 * a „Cél” lista a profil fajtájához igazodik, Hangfal / Fejhallgató gyorsváltó, kereső a profillistában.
 */

const ROOM = "builtin:room_warm";
const HP = "builtin:hp_neutral";

let container: HTMLDivElement;
let root: Root;

const render = (node: ReactNode) => act(() => root.render(node));
const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  container.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
const click = (el: Element | null) => act(() => (el as HTMLElement).click());
const overlay = () => useTargetOverlayStore.getState();
const dsp = () => useDspStore.getState();
const entry = (over: Partial<PresetEntry> = {}): PresetEntry => ({ kind: "manual", bands: [], preamp: 0, ...over });
const doc = (presets: Record<string, PresetEntry>, active: string | null): PresetsDoc => ({ version: 1, active, presets });
const lastSaved = (): PresetsDoc => {
  const m = [...sent].reverse().find((x) => x.type === "save_presets");
  return JSON.parse(String(m!.data)) as PresetsDoc;
};

/** A motor első állapota: kapcsolat nélkülről indul, majd megjön a profil-dokumentum. */
function connect(d: PresetsDoc, adopted = true) {
  if (adopted) localStorage.setItem(PROFILE_TARGET_ADOPTED_KEY, "1");
  act(() => useDspStore.setState({ hasEngineState: false }));
  act(() => useDspStore.setState({ hasEngineState: true, presetsDoc: d, editZone: 0 }));
  sent.splice(0);
}

const three = () =>
  doc(
    {
      Nappali: entry({ target: { id: ROOM, kind: "room" } }),
      Fejes: entry({ kind: "autoeq", target: { id: HP, kind: "headphone", compare: [ROOM] } }),
      Regi: entry(),
    },
    "Nappali"
  );

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  localStorage.clear();
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  act(() => useDspStore.setState({ hasEngineState: false, presetsDoc: doc({}, null), editZone: 0 }));
  act(() => overlay().resetForTests());
  act(() => useQuickProfiles.getState().hydrateFromStorage());
  useToolsStore.setState({ room: { ...useToolsStore.getState().room, result: null } });
  sent.splice(0);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("G3d: a profil célmezője", () => {
  it("a mezőt olvassa és ellenőrzi; hibás vagy hiányzó mezőnél nincs cél", () => {
    expect(readProfileTarget(entry({ target: { id: ROOM, kind: "room" } }))).toEqual({ id: ROOM, kind: "room" });
    expect(readProfileTarget(entry({ target: { id: HP, kind: "headphone", compare: [ROOM, HP, 7, ROOM] } }))).toEqual({
      id: HP,
      kind: "headphone",
      compare: [ROOM],
    });
    expect(readProfileTarget(entry())).toBeNull();
    expect(readProfileTarget(entry({ target: "builtin:room_warm" }))).toBeNull();
    expect(readProfileTarget(entry({ target: { id: ROOM, kind: "szoba" } }))).toBeNull();
    expect(readProfileTarget(entry({ target: { id: "valami", kind: "room" } }))).toBeNull();
  });

  it("a fajta a cél saját adatából jön: a szobai és a fejhallgatós cél nem keveredik", () => {
    expect(targetKindOfId(ROOM, [])).toBe("room");
    expect(targetKindOfId(HP, [])).toBe("headphone");
    expect(targetKindOfId("autoeq:Harman in-ear 2019", [])).toBe("iem");
    expect(targetKindOfId("autoeq:Harman over-ear 2018", [])).toBe("headphone");
    expect(targetKindOfId("lib:nincs-ilyen", [])).toBeNull();
    // Ismeretlen saját célgörbe: a profilban tárolt fajta marad; ha az sincs, nincs mit tárolni
    expect(profileTargetFromSlots(["lib:x", null, null], 0, [], { id: "lib:x", kind: "iem" })).toEqual({
      id: "lib:x",
      kind: "iem",
    });
    expect(profileTargetFromSlots(["lib:x", null, null], 0, [], null)).toBeNull();
    // Az aktív hely a profil célja, a többi az összehasonlítás
    const t = profileTargetFromSlots([ROOM, HP, null], 1, [], null);
    expect(t).toEqual({ id: HP, kind: "headphone", compare: [ROOM] });
    expect(slotsFromProfileTarget(t)).toEqual([HP, ROOM, null]);
    expect(slotsFromProfileTarget(null)).toEqual([null, null, null]);
  });

  it("a profil-dokumentum tisztítása megőrzi a mezőt", () => {
    const clean = sanitizePresetsDoc(JSON.parse(JSON.stringify(three())));
    expect(clean.presets.Fejes!.target).toEqual({ id: HP, kind: "headphone", compare: [ROOM] });
  });
});

describe("G3d: a cél a profillal vált", () => {
  it("csatlakozáskor és profilváltáskor a grafikon a profil célját kapja; cél nélküli profilnál nincs cél", () => {
    act(() => overlay().setSlotTarget(0, HP));
    connect(three());
    expect(overlay().slots).toEqual([ROOM, null, null]);

    act(() => dsp().selectPreset("Fejes"));
    expect(overlay().slots).toEqual([HP, ROOM, null]);
    expect(overlay().activeSlot).toBe(0);

    act(() => dsp().selectPreset("Regi"));
    expect(overlay().slots).toEqual([null, null, null]);

    act(() => dsp().selectPreset("Nappali"));
    expect(overlay().slots).toEqual([ROOM, null, null]);
    // A váltás a profilok célját nem írja át
    expect(lastSaved().presets.Fejes!.target).toEqual({ id: HP, kind: "headphone", compare: [ROOM] });
    expect(lastSaved().presets.Regi!.target).toBeUndefined();
  });

  it("a motor vagy másik kliens profilváltását és a cél máshol történt módosítását is követi", () => {
    connect(three());
    act(() => useDspStore.setState({ presetsDoc: { ...three(), active: "Fejes" } }));
    expect(overlay().slots[0]).toBe(HP);
    const d = three();
    d.active = "Fejes";
    d.presets.Fejes = entry({ kind: "autoeq", target: { id: ROOM, kind: "room" } });
    act(() => useDspStore.setState({ presetsDoc: d }));
    expect(overlay().slots).toEqual([ROOM, null, null]);
    expect(sent.filter((m) => m.type === "save_presets")).toEqual([]);
  });

  it("a kiválasztott cél az aktív profilba kerül, a törlés kiveszi belőle", () => {
    connect(three());
    act(() => dsp().selectPreset("Regi"));
    sent.splice(0);
    act(() => overlay().setSlotTarget(0, HP));
    expect(readProfileTarget(dsp().presetsDoc.presets.Regi)).toEqual({ id: HP, kind: "headphone" });
    expect(lastSaved().presets.Regi!.target).toEqual({ id: HP, kind: "headphone" });
    expect(lastSaved().presets.Nappali!.target).toEqual({ id: ROOM, kind: "room" });

    act(() => overlay().setSlotTarget(1, ROOM));
    act(() => overlay().setActiveSlot(1));
    expect(lastSaved().presets.Regi!.target).toEqual({ id: ROOM, kind: "room", compare: [HP] });

    act(() => overlay().clearTargets());
    expect("target" in lastSaved().presets.Regi!).toBe(false);
  });

  it("zóna szerkesztésekor és aktív profil nélkül a cél nem íródik profilba", () => {
    connect(three());
    act(() => useDspStore.setState({ editZone: 1 }));
    act(() => overlay().setSlotTarget(0, HP));
    expect(sent.filter((m) => m.type === "save_presets")).toEqual([]);
    expect(readProfileTarget(dsp().presetsDoc.presets.Nappali)).toEqual({ id: ROOM, kind: "room" });

    connect(doc({ Regi: entry() }, null));
    act(() => overlay().setSlotTarget(0, ROOM));
    expect(sent.filter((m) => m.type === "save_presets")).toEqual([]);
    expect(overlay().slots[0]).toBe(ROOM);
  });

  it("az első indulás az új mezővel: a korábban beállított cél az aktív profilé lesz, egyszer", () => {
    act(() => overlay().setSlotTarget(0, ROOM));
    connect(doc({ Regi: entry(), Masik: entry() }, "Regi"), false);
    expect(overlay().slots[0]).toBe(ROOM);
    expect(readProfileTarget(dsp().presetsDoc.presets.Regi)).toEqual({ id: ROOM, kind: "room" });
    expect(localStorage.getItem(PROFILE_TARGET_ADOPTED_KEY)).toBe("1");

    // Másodszor már a profil dönt: a cél nélküli profilnál a grafikonon sincs cél
    act(() => dsp().selectPreset("Masik"));
    expect(overlay().slots).toEqual([null, null, null]);
    act(() => useDspStore.setState({ hasEngineState: false }));
    act(() => overlay().setSlotTarget(0, HP));
    act(() => useDspStore.setState({ hasEngineState: true }));
    expect(overlay().slots).toEqual([null, null, null]);
    expect(dsp().presetsDoc.presets.Masik!.target).toBeUndefined();
  });

  it("az új profilként mentett és a módosított másolat viszi a célt", () => {
    connect(three());
    act(() => dsp().selectPreset("Fejes"));
    act(() => dsp().savePresetAs("Fejes 2"));
    expect(dsp().presetsDoc.active).toBe("Fejes 2");
    expect(readProfileTarget(dsp().presetsDoc.presets["Fejes 2"])).toEqual({
      id: HP,
      kind: "headphone",
      compare: [ROOM],
    });
    expect(overlay().slots).toEqual([HP, ROOM, null]);

    // Fejhallgató-adatbázisból készült profil sávjának állítása: „módosított” másolat készül, a céllal együtt
    act(() => dsp().selectPreset("Fejes"));
    act(() => dsp().addEqBand(1000, 2));
    act(() => flushPendingPresetEdits());
    const active = dsp().presetsDoc.active!;
    expect(active).not.toBe("Fejes");
    expect(dsp().presetsDoc.presets[active]!.kind).toBe("manual");
    expect(readProfileTarget(dsp().presetsDoc.presets[active])?.id).toBe(HP);
    expect(overlay().slots[0]).toBe(HP);
  });
});

describe("G3d: a felület", () => {
  it("az állapotsor kiírja, ha a profilnak nincs célja, és ha a saját célgörbe ezen a gépen nincs meg", () => {
    connect(three());
    render(<SoundStatusRow />);
    expect(q("sound-status-target")!.getAttribute("data-kind")).toBe("room");
    expect(q("sound-status-target-none")).toBeNull();
    act(() => dsp().selectPreset("Regi"));
    expect(q("sound-status-target")).toBeNull();
    expect(q("sound-status-target-none")!.textContent).toContain("nincs célja");

    const d = three();
    d.presets.Regi = entry({ target: { id: "lib:masik-gep", kind: "iem" } });
    d.active = "Regi";
    act(() => useDspStore.setState({ presetsDoc: d }));
    expect(q("sound-status-target")!.getAttribute("data-kind")).toBe("iem");
    expect(q("sound-status-target")!.textContent).toContain("ezen a gépen nincs meg");
    expect(q("sound-status-target")!.textContent).toContain("fülhallgatós cél");
  });

  it("a „Cél” lista a profil fajtájához igazodik, akkor is, ha szobamérés van a memóriában", () => {
    useToolsStore.setState({ room: { ...useToolsStore.getState().room, result: {} as never } });
    connect(three());
    act(() => dsp().selectPreset("Fejes"));
    render(<EqTargetPopover />);
    click(q("btn-eq-target"));
    const labels = (slot: number) =>
      [...q<HTMLSelectElement>(`select-eq-target-${slot}`)!.querySelectorAll("option")].map((o) => o.value);
    // Fejhallgató-profil: az üres harmadik hely fejhallgatós célokat kínál, szobait nem
    expect(labels(2)).toContain(HP);
    expect(labels(2)).not.toContain("builtin:room_flat");
    // A már kiválasztott (összehasonlításra felvett) szobai cél a saját helyén megmarad
    expect(labels(1)).toContain(ROOM);

    act(() => dsp().selectPreset("Nappali"));
    expect(labels(2)).toContain("builtin:room_flat");
    expect(labels(2)).not.toContain(HP);

    // Cél nélküli profilnál a korábbi szabály él: szobamérés mellett szobai célok
    act(() => dsp().selectPreset("Regi"));
    expect(labels(2)).toContain("builtin:room_flat");
  });

  it("le nem töltött kutatási célnál a grafikon alatt mondat és gomb áll; profilváltás magától nem tölt le", () => {
    const fetchSpy = vi.fn(() => Promise.reject(new Error("nincs hálózat a tesztben")));
    vi.stubGlobal("fetch", fetchSpy);
    const NAME = "Harman over-ear 2018";
    const d = three();
    d.presets.Regi = entry({ target: { id: `autoeq:${NAME}`, kind: "headphone" } });
    connect(d);
    render(<TargetDownloadNotice />);
    expect(q("target-download-notice")).toBeNull();
    act(() => dsp().selectPreset("Regi"));
    expect(overlay().slots[0]).toBe(`autoeq:${NAME}`);
    expect(fetchSpy).not.toHaveBeenCalled();
    expect(q("target-download-notice")!.textContent).toContain(NAME);
    expect(q("target-download-notice")!.textContent).toContain("nincs letöltve");
    expect(q("btn-target-download")).not.toBeNull();
    // Ha a görbe megvan (gyorsítótárból vagy letöltés után), a sor eltűnik
    act(() =>
      useTargetOverlayStore.setState({ remoteCurves: { [NAME]: { freq: [20, 20000], db: [0, 0] } } })
    );
    expect(q("target-download-notice")).toBeNull();
    vi.unstubAllGlobals();
  });

  it("gyorsváltó: a „Profil” menüből állítható, gépenként tárolódik, és a gombja profilt vált", () => {
    connect(three());
    render(<ProfileToolbar />);
    expect(q("btn-quick-speaker")).toBeNull();
    click(q("btn-preset-more"));
    click(q("btn-quick-set-speaker"));
    expect(JSON.parse(localStorage.getItem(QUICK_PROFILES_STORAGE_KEY)!)).toEqual({
      speaker: "Nappali",
      headphone: null,
    });
    act(() => dsp().selectPreset("Fejes"));
    click(q("btn-preset-more"));
    click(q("btn-quick-set-headphone"));
    expect(q("btn-quick-headphone")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-quick-speaker")!.getAttribute("aria-pressed")).toBe("false");
    // A beállítás a motornak nem megy el
    expect(sent.some((m) => JSON.stringify(m).includes("quick"))).toBe(false);

    click(q("btn-quick-speaker"));
    expect(dsp().presetsDoc.active).toBe("Nappali");
    expect(overlay().slots[0]).toBe(ROOM);
    click(q("btn-quick-headphone"));
    expect(dsp().presetsDoc.active).toBe("Fejes");
    expect(overlay().slots[0]).toBe(HP);

    // Törölt profil: a gomb megmarad, de nem nyomható, és megmondja, mi a teendő
    act(() => dsp().deleteActivePreset());
    expect(q<HTMLButtonElement>("btn-quick-headphone")!.disabled).toBe(true);
    expect(q("btn-quick-headphone")!.title).toContain("Fejes");
  });

  it("kereső: a profilválasztó tetején szűri a listát, Enterre az első találatot tölti be", () => {
    const presets: Record<string, PresetEntry> = { Nappali: entry({ target: { id: ROOM, kind: "room" } }) };
    for (let i = 1; i <= 12; i++) presets[`Fejhallgató ${i}`] = entry();
    presets["Stúdió monitor"] = entry();
    connect(doc(presets, "Nappali"));
    render(<ProfileToolbar />);

    click(q("select-preset"));
    const input = q<HTMLInputElement>("input-preset-search")!;
    const type = (v: string) =>
      act(() => {
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, v);
        input.dispatchEvent(new Event("input", { bubbles: true }));
      });
    const options = () => [...document.querySelectorAll<HTMLElement>('[role="option"]')].map((o) => o.dataset.presetName!);
    expect(options().length).toBeGreaterThan(0);

    type("stúd");
    expect(options()).toEqual(["Stúdió monitor"]);
    expect(q("preset-search-count")!.textContent).toBe("1 találat (14 profilból)");

    act(() => input.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true })));
    expect(dsp().presetsDoc.active).toBe("Stúdió monitor");

    click(q("select-preset"));
    const input2 = q<HTMLInputElement>("input-preset-search")!;
    act(() => {
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input2, "nincs ilyen");
      input2.dispatchEvent(new Event("input", { bubbles: true }));
    });
    expect(q("preset-search-count")!.textContent).toBe("0 találat (14 profilból)");
    act(() => input2.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true })));
    expect(dsp().presetsDoc.active).toBe("Stúdió monitor");
  });
});
