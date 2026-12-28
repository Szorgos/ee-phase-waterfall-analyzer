/**
 * A kikapcsolási bejárás leletei (2026-12-28): ami kikapcsolás után is bent maradt, vagy nem látszott. A valódi tároló és
 * felület fut, csak a motor válaszait adja a teszt. A motor oldala: `test_core kikapcs`, `test_multiout`.
 */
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
import type { PresetsDoc } from "@/dsp/presets";
import { currentHelpState, stateSummary } from "@/help/aiCopy";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_OUTSTAGE, flushPendingPresetEdits, useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { installRoomAbSync } from "@/store/roomAbSync";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { DspCard, STORAGE_NP_DSP_OPEN } from "@/views/nowplaying/DspCard";
import { LIM_OVS_LABELS } from "@/views/sound/modules/moduleModeLabels";
import { buildSoundViewSlots } from "@/views/SoundView";
import { loadI18nAndRo } from "./measureHarness";

const OFF = {
  eq: false, convolver: false, loudness: false, magic: false, crossfeed: false, stereo: false, bass: false, harmonics: false,
  compressor: false, mono: false, autogain: false, limiter: false, outstage: false,
};
const PS_OFF = { enabled: false, sections: [], blocked: null };
const PS_ON = { enabled: true, sections: [{ f0: 60, q: 0.7 }, { f0: 110, q: 0.7 }], blocked: null };
const band = { type: 1, mode: 0, slope: 0, freq: 100, gain: 2, q: 1, width: 4 };
const entry = (over: object = {}) => ({ kind: "manual", bands: [band], preamp: 0, eqMode: 0, ...over });

let host: HTMLDivElement;
let root: Root;
const dsp = () => useDspStore.getState();
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const sw = (id: string) => host.querySelector<HTMLButtonElement>(`[data-dsp-switch="${id}"]`)!;
const be = (id: string) => sw(id).getAttribute("aria-checked") === "true";
const katt = (id: string) => act(() => sw(id).click());
const render = (n: ReactNode) => act(() => root.render(n));
const motor = (over: object, reason = "sync") => act(() => dsp().ingestServerMessage({ type: "state", reason, ...over } as never));
const varj = (ms: number) => act(() => void vi.advanceTimersByTime(ms));
const kuldott = (type: string) => sent.filter((m) => m.type === type);

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", masterBypass: false });
  useSystemStore.setState({ lastStatus: { type: "status", sr: 48000 } as never, toasts: [] });
  useInspectorDockStore.setState({ dock: "end", isDrawer: false } as never);
  act(() => dsp().resetEngineState());
  useDspStore.setState({
    hasEngineState: true, caps: ["subsonic_1hz", "profile_chain", "phase_smooth"], editZone: 0, modules: { ...OFF }, selectedModule: "eq",
    moduleParamsOpen: false, monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 0 }, multiout: null,
    phaseSmooth: PS_OFF as never, outstage: { ...DEFAULT_OUTSTAGE }, presetsDoc: { version: 1, active: null, presets: {} }, bands: [], bandsR: [],
    ab: { eq: false, conv: false, bass: false, mono: false, loudness: false, stereo: false }, preamp: 0,
  });
  sent.length = 0;
});
afterEach(() => {
  act(() => vi.runOnlyPendingTimers());
  act(() => root.unmount());
  host.remove();
  vi.useRealTimers();
});

describe("2. a közös fázissimítás látszik", () => {
  it("a lánc fejlécében a neve és a szám, a Most szól jelútjában a neve; zónás módban és szakasz nélkül nem", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    motor({ modules: OFF, phase_smooth: PS_ON });
    expect(q("dsp-chain-status")!.textContent).toBe("1 aktív");
    expect(q("dsp-chain-phase-smooth")!.textContent).toBe("Közös fázissimítás");
    for (const ps of [{ ...PS_ON, blocked: "zones" }, { ...PS_ON, sections: [] }, PS_OFF]) {
      motor({ phase_smooth: ps });
      expect(q("dsp-chain-status")!.textContent).toBe("0 aktív");
      expect(q("dsp-chain-phase-smooth")).toBeNull();
    }
    motor({ phase_smooth: PS_ON });
    localStorage.setItem(STORAGE_NP_DSP_OPEN, "0");
    render(<DspCard key="csuk" />);
    expect(q("cover-state-badge")!.textContent).toBe("Közös fázissimítás");
    localStorage.setItem(STORAGE_NP_DSP_OPEN, "1");
    render(<DspCard key="nyit" />);
    expect(q("signal-path-card")!.textContent).toContain("1 aktív modul");
    expect(stateSummary(currentHelpState(), "hu").join("\n")).toContain("Bekapcsolt modulok: Közös fázissimítás");
  });
});

describe("4. Bass Enhancer „Csak a felharmonikusok”", () => {
  it("a modul kikapcsolásakor a felületen is visszaáll, így a következő set_bass sem küldi vissza", () => {
    act(() => dsp().setModuleEnabled("bass", true));
    act(() => dsp().setBass({ listen: true }));
    act(() => dsp().setModuleEnabled("bass", false));
    act(() => dsp().setModuleEnabled("bass", true));
    act(() => dsp().setBass({ amount: 3 }));
    expect(kuldott("set_bass").at(-1)).toMatchObject({ listen: 0, amount: 3 });
  });
});

describe("5. gyors ki-be kattintás", () => {
  it("a motor késve érkező, régi állapota nem fordítja vissza a kapcsolót, és a következő kattintás sem vész el", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("loudness"); // BE
    varj(150);
    katt("loudness"); // KI – az első kattintás válasza még úton van
    motor({ modules: { ...OFF, loudness: true }, quality: undefined });
    expect(be("loudness")).toBe(false);
    varj(20);
    katt("loudness"); // BE
    expect(kuldott("set_module_loudness").map((m) => m.val)).toEqual([1, 0, 1]);
    expect(be("loudness")).toBe(true);
  });

  it("ugyanez a kizáró pár mindkét tagjára, az A/B állására és a Mélyvágásra", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("convolver");
    katt("eq");
    act(() => dsp().setModuleCompare("eq", true));
    katt("subsonic");
    motor({ modules: { ...OFF, convolver: true }, ab: { eq: 0, conv: 0 }, monoBass: { subsonicHz: 0, amount: 0, freqHz: 100, mode: 0, subMode: 0 } });
    expect([be("eq"), be("convolver"), dsp().ab.eq, be("subsonic")]).toEqual([true, false, true, true]);
  });

  it("a késést és a többi mezőt az állapotból azonnal átveszi", () => {
    act(() => dsp().setModuleEnabled("loudness", true));
    motor({ modules: { ...OFF, loudness: false }, limiter: { threshold: -3 } });
    expect(dsp().modules.loudness).toBe(true);
    expect(dsp().limiter.threshold).toBe(-3);
  });

  it("telefonról vagy másik ablakból jövő változás azonnal látszik, ha ahhoz a kapcsolóhoz itt nem nyúltak", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("loudness");
    motor({ modules: { ...OFF, loudness: true, crossfeed: true }, monoBass: { subsonicHz: 25, amount: 0, freqHz: 100, mode: 0, subMode: 0 } });
    expect([be("crossfeed"), be("subsonic"), be("loudness")]).toEqual([true, true, true]);
    motor({ modules: { ...OFF, loudness: true } });
    expect(be("crossfeed")).toBe(false);
    expect(kuldott("get_state")).toHaveLength(0);
  });

  it("ugyanazt a kapcsolót a telefonról visszaváltva is: eltérésnél azonnal kérdez, és a válasz dönt, várakozás nélkül", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("loudness");
    varj(50);
    motor({ modules: { ...OFF, loudness: false } });
    expect(be("loudness")).toBe(true);
    motor({ modules: { ...OFF, loudness: false } });
    expect(kuldott("get_state")).toHaveLength(1);
    motor({ modules: { ...OFF, loudness: false } }, "full");
    expect(be("loudness")).toBe(false);
    // onnantól a következő távoli változás is azonnali
    motor({ modules: { ...OFF, loudness: true } });
    expect(be("loudness")).toBe(true);
  });

  it("a kérdés után, de a válasz előtt jött kattintást a válasz sem fordítja vissza; arra új kérdés megy", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("loudness"); // BE
    varj(150);
    katt("loudness"); // KI
    motor({ modules: { ...OFF, loudness: true } }); // késett: kérdez
    katt("loudness"); // BE
    motor({ modules: { ...OFF, loudness: false } }, "full"); // a kérdésre jött válasz még a KI-t mutatja
    expect(be("loudness")).toBe(true);
    expect(kuldott("get_state")).toHaveLength(2);
    motor({ modules: { ...OFF, loudness: true } }, "full");
    expect(be("loudness")).toBe(true);
    expect(kuldott("set_module_loudness").map((m) => m.val)).toEqual([1, 0, 1]);
  });

  it("egyező állapot után nincs fölös lekérdezés; profilváltás állapotát azonnal átveszi", () => {
    act(() => dsp().setModuleEnabled("loudness", true));
    sent.length = 0;
    motor({ modules: { ...OFF, loudness: true } });
    varj(3000);
    expect(kuldott("get_state")).toHaveLength(0);
    act(() => dsp().setModuleEnabled("loudness", false));
    motor({ modules: { ...OFF, loudness: true }, presets: JSON.stringify({ version: 1, active: "A", presets: { A: entry() } }) });
    expect(dsp().modules.loudness).toBe(true);
  });
});

describe("5b. a saját kérdésre jött, régi válasz sem fordítja vissza a kapcsolót (bejáró próba, 2026-12-28)", () => {
  const MB = { amount: 0, freqHz: 100, mode: 0, subMode: 0 };
  const allapot = (over: object, reason: string) => motor({ modules: OFF, monoBass: { subsonicHz: 0, ...MB }, ...over }, reason);

  it("Mélyvágás: KI, BE, majd az első kérdés régi válasza; a második válasz dönt", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    allapot({ monoBass: { subsonicHz: 20, ...MB } }, "full");
    katt("subsonic"); // KI, és vele az első kérdés
    varj(40);
    katt("subsonic"); // BE, és a második kérdés
    allapot({}, "full"); // az első kérdésre: a motor még csak a KI-t ismeri
    expect(be("subsonic")).toBe(true);
    katt("subsonic"); // KI: a kattintás a látott állást fordítja meg
    expect(kuldott("set_mono").map((m) => m.subsonic)).toEqual([0, 20, 0]);
    allapot({ monoBass: { subsonicHz: 20, ...MB } }, "full"); // a második kérdésre
    expect(be("subsonic")).toBe(false);
    allapot({}, "full"); // a harmadikra
    expect(be("subsonic")).toBe(false);
    // Nincs több függő kérdés: a telefonról jött változás azonnal látszik
    allapot({ monoBass: { subsonicHz: 30, ...MB } }, "sync");
    varj(1300);
    allapot({ monoBass: { subsonicHz: 30, ...MB } }, "sync");
    expect(be("subsonic")).toBe(true);
  });

  it("más modul kattintását sem fordítja vissza a Mélyvágás korábbi kérdésére jött válasz", () => {
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("subsonic");
    katt("loudness");
    allapot({ monoBass: { subsonicHz: 20, ...MB } }, "full");
    expect([be("subsonic"), be("loudness")]).toEqual([true, true]);
  });

  it("közös fázissimítás: a kattintás előtti állapot nem kapcsolja vissza", () => {
    motor({ modules: OFF, phase_smooth: PS_ON }, "full");
    act(() => dsp().commitPhaseSmooth({ ...PS_ON, enabled: false } as never));
    act(() => dsp().commitPhaseSmooth({ ...PS_ON, enabled: true } as never));
    motor({ modules: OFF, phase_smooth: { ...PS_ON, enabled: false } });
    expect(dsp().phaseSmooth.enabled).toBe(true);
    motor({ modules: OFF, phase_smooth: { ...PS_ON, enabled: false } }, "full");
    expect(dsp().phaseSmooth.enabled).toBe(false);
  });

  it("Kimenetek: két gyors kattintás első válasza nem kapcsolja vissza; a távoli változás utána azonnal látszik", () => {
    const st = (enabled: boolean) => ({
      enabled, mode: "crossover", slope: 24, crossovers: [2000], sinks: [],
      outputs: [0, 1].map((b) => ({ sink: `s${b}`, band: b, gain: 0, delay: 0, invert: false, enabled: true })),
    });
    const kim = (enabled: boolean) => act(() => dsp().ingestServerMessage({ type: "multiout", status: st(enabled) } as never));
    useDspStore.setState({ caps: ["multiout"], multiout: st(false) as never });
    render(<div>{buildSoundViewSlots().inspector}</div>);
    katt("outputs"); // BE
    katt("outputs"); // KI
    kim(true); // az első kattintás válasza
    expect(be("outputs")).toBe(false);
    kim(false);
    expect(be("outputs")).toBe(false);
    kim(true); // a telefonról
    expect(be("outputs")).toBe(true);
  });
});

describe("6. a profil csatornakésleltetése", () => {
  const doc = (active: string | null): PresetsDoc =>
    ({ version: 1, active, presets: {
      Kés: entry({ delayLMs: 0, delayRMs: 10 }), Kés2: entry({ delayLMs: 3, delayRMs: 0 }), Sima: entry(),
      Láncos: entry({ chain: { v: 1, modules: { outstage: 0 } } }),
    } }) as unknown as PresetsDoc;
  const kezd = (over: object = {}) => act(() => useDspStore.setState({ presetsDoc: doc("Sima"), ...over }));
  const valt = (n: string) => act(() => dsp().selectPreset(n));
  const ki = () => [dsp().modules.outstage, dsp().outstage.delayL, dsp().outstage.delayR];
  const utolso = () => kuldott("set_outstage").at(-1);

  it("a következő, késleltetés nélküli profilnál 0 lesz, és a Csatornák kikapcsol, mert a profil kapcsolta be", () => {
    kezd();
    valt("Kés");
    expect(ki()).toEqual([true, 0, 10]);
    valt("Sima");
    expect(ki()).toEqual([false, 0, 0]);
    expect(utolso()).toMatchObject({ delayL: 0, delayR: 0 });
    expect(kuldott("set_module_outstage").at(-1)).toMatchObject({ val: 0 });
  });

  it("a betöltés előtti kézi késleltetés jön vissza, két késleltetéses profil után is, és nem íródik az új profilba", () => {
    kezd({ modules: { ...OFF, outstage: true }, outstage: { ...DEFAULT_OUTSTAGE, delayL: 2 } });
    valt("Kés");
    valt("Kés2");
    expect(ki()).toEqual([true, 3, 0]);
    valt("Sima");
    expect(ki()).toEqual([true, 2, 0]);
    act(() => flushPendingPresetEdits());
    expect(dsp().presetsDoc.presets["Sima"]).not.toHaveProperty("delayLMs");
  });

  it("amit a profil alatt kézzel állítottak be, az marad", () => {
    kezd();
    valt("Kés");
    act(() => dsp().setOutstage({ delayR: 12 }));
    valt("Sima");
    expect(ki()).toEqual([true, 0, 12]);
  });

  it("profil nélkül, kézzel beállított késleltetés profilváltáskor marad", () => {
    kezd({ modules: { ...OFF, outstage: true }, outstage: { ...DEFAULT_OUTSTAGE, delayL: 5 } });
    valt("Sima");
    expect(ki()).toEqual([true, 5, 0]);
  });

  it("ha közben szintet is állítottak a Csatornákban, a modul bekapcsolva marad", () => {
    kezd();
    valt("Kés");
    act(() => dsp().setOutstage({ gainL: -2 }));
    valt("Sima");
    expect(ki()).toEqual([true, 0, 0]);
  });

  it("a motor által betöltött (automatikus) profil késleltetését is visszaveszi", () => {
    kezd();
    motor({ modules: { ...OFF, outstage: true }, outstage: { ...DEFAULT_OUTSTAGE, delayR: 10 }, presets: JSON.stringify(doc("Kés")) });
    expect(ki()).toEqual([true, 0, 10]);
    valt("Sima");
    expect(ki()).toEqual([false, 0, 0]);
  });

  it("az importált késleltetés is a profillal jön és megy", async () => {
    kezd();
    await act(async () => {
      await applyImportedConfig(
        { bandsL: [band], bandsR: [], eqSplit: false, preamp: 0, delayLMs: 4, delayRMs: 0, convL: null, convR: null } as never,
        { presetName: "Importált", kind: "imported", resetOtherModules: false } as never
      );
    });
    expect(ki()).toEqual([true, 4, 0]);
    valt("Sima");
    expect(ki()).toEqual([false, 0, 0]);
  });
});

describe("7. a Limiter „Full” fokozatai", () => {
  it("csak ezeknél áll ott, hogy a küszöböt túlléphetik, és mi tartja pontosan", () => {
    useDspStore.setState({ selectedModule: "limiter", moduleParamsOpen: true });
    render(<div>{buildSoundViewSlots().inspector}</div>);
    LIM_OVS_LABELS.forEach((label, oversampling) => {
      act(() => useDspStore.setState((s) => ({ limiter: { ...s.limiter, oversampling } })));
      expect(q("lim-full-overshoot")?.textContent ?? null, label).toBe(
        label.startsWith("Full") ? "A „Full” fokozatok a küszöböt legfeljebb kb. 2 dB-lel túlléphetik. A „Half” és a „True Peak” pontosan tartja." : null
      );
    });
  });
});

describe("8. profilválasztás után minden modul „Feldolgozott”", () => {
  const MIND = { eq: true, conv: true, bass: true, mono: true, loudness: true, stereo: true };
  const eredeti = () => {
    const s = dsp();
    return [...Object.entries(s.ab).filter(([, v]) => v).map(([k]) => k), ...(["magic", "harmonics", "compressor"] as const).filter((k) => s[k].compare)];
  };
  const kezd = () =>
    act(() =>
      useDspStore.setState((s) => ({
        ab: MIND, magic: { ...s.magic, compare: true }, harmonics: { ...s.harmonics, compare: true }, compressor: { ...s.compressor, compare: true },
        modules: { ...OFF, eq: true, bass: true, mono: true, loudness: true, stereo: true, magic: true, harmonics: true, compressor: true },
        presetsDoc: { version: 1, active: "A", presets: {
          A: entry(), B: entry(), Szűrő: entry({ kind: "ir", bands: [], ir: { id: "aabbccdd00112233", name: "s", sr: 48000, ch: 1, frames: 64 } }),
        } } as unknown as PresetsDoc,
      }))
    );

  it.each(["B", "Szűrő", "A"])("%s: a felületen és a motorban is, a modulok kapcsolója nem változik miatta", (nev) => {
    kezd();
    act(() => dsp().selectPreset(nev));
    expect(eredeti()).toEqual([]);
    const ki = (type: string) => kuldott(type).at(-1)?.compare;
    // A kizáró pár kikapcsolt tagjának állását a motor maga törli (set_module_eq / set_module_convolver)
    for (const m of ["bass", "mono", "loudness", "stereo", "harmonics", "compressor", nev === "Szűrő" ? "conv" : "eq"]) expect(ki(`set_${m}_compare`), m).toBe(0);
    expect(ki("set_magic")).toBe(0);
    for (const m of ["bass", "mono", "loudness", "magic", "harmonics"] as const) expect(dsp().modules[m], m).toBe(true);
  });

  it("„Feldolgozott” állásból nem megy ki fölös A/B-üzenet", () => {
    kezd();
    act(() => useDspStore.setState((s) => ({
      ab: { eq: false, conv: false, bass: false, mono: false, loudness: false, stereo: false },
      magic: { ...s.magic, compare: false }, harmonics: { ...s.harmonics, compare: false }, compressor: { ...s.compressor, compare: false },
    })));
    act(() => dsp().selectPreset("B"));
    expect(sent.filter((m) => /_compare$/.test(m.type) || m.type === "set_magic")).toEqual([]);
  });

  it("a szobakorrekció „Eredeti / Korrigált” váltója a tényleges állást mutatja, és utána is működik", () => {
    kezd();
    const le = installRoomAbSync();
    act(() => useDspStore.setState({ ab: { ...MIND, eq: false } }));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, applied: true, appliedDetailed: null, abOriginal: false } })));
    act(() => useToolsStore.getState().toggleRoomAbCompare());
    expect([useToolsStore.getState().room.abOriginal, dsp().ab.eq]).toEqual([true, true]);
    act(() => dsp().selectPreset("B"));
    expect([useToolsStore.getState().room.abOriginal, dsp().ab.eq]).toEqual([false, false]);
    act(() => useToolsStore.getState().toggleRoomAbCompare());
    expect([useToolsStore.getState().room.abOriginal, dsp().ab.eq]).toEqual([true, true]);
    le();
  });
});
