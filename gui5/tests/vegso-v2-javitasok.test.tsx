/**
 * A végső teszt V2 leleteinek javításai (F12, F5, F4, M4 és az „Imported EQ” felirat), a jelentés ismétlési
 * sorrendjével. A valódi tárolók és panelek futnak; a WebSocket helyén egy kis motor-utánzat áll, amely a
 * `include/ws_bridge.hpp` idevágó viselkedését követi:
 *   - `set_module_*`: az EQ és a Konvolver kizárja egymást; a Magic kikapcsolása NEM törli a `magic.compare`-t;
 *     a küldő nem kap vissza állapotot;
 *   - bináris IR és `clear_ir`: a küldő is kap `state`-et, az ÉPPEN érvényes modulkapcsolókkal;
 *   - `apply_measurement`: EQ be, sávok, preamp, késleltetés és polaritás, utána teljes `state`.
 * A válaszok a művelet után (`flush`) érkeznek meg, ahogy élőben is: egy művelet minden üzenete előbb megy ki.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { createRequire } from "node:module";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { ConvolverPanel } from "@/views/sound/modules/ConvolverPanel";
import { LimiterPanel } from "@/views/sound/modules/LimiterPanel";
import { MagicPanel } from "@/views/sound/modules/MagicPanel";
import type { ServerMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const require = createRequire(import.meta.url);

type Msg = { type: string } & Record<string, unknown>;

const INITIAL = {
  dsp: useDspStore.getState(),
  sys: useSystemStore.getState(),
  tools: useToolsStore.getState(),
};

function newEngine() {
  return {
    modules: { eq: 0, convolver: 0, limiter: 0, magic: 0, outstage: 0 } as Record<string, number>,
    magic: { amount: 50, compare: 0, character: 0, content: 0 },
    ab: { eq: 0 },
    preamp: 0,
    eqSplit: 0,
    bands: [] as unknown[],
    bandsR: [] as unknown[],
    outstage: { delayL: 0, delayR: 0, gainL: 0, gainR: 0, invertL: 0, invertR: 0, dither: 0, bits: 24 },
    ir: false,
  };
}

let engine = newEngine();
let sent: Msg[] = [];
let queue: ServerMessage[] = [];

const stateMsg = (reason: string): ServerMessage =>
  ({
    type: "state",
    reason,
    modules: { ...engine.modules },
    magic: { ...engine.magic },
    ab: { ...engine.ab },
    preamp: engine.preamp,
    eqSplit: engine.eqSplit,
    bands: engine.bands,
    bandsR: engine.bandsR,
    outstage: { ...engine.outstage },
    ir: engine.ir ? { name: "ir.wav", id: "", sr: 48000, channels: 2, frames: 256 } : null,
  }) as unknown as ServerMessage;

const num = (v: unknown, def: number) => (typeof v === "number" ? v : typeof v === "boolean" ? Number(v) : def);

function engineReceive(m: Msg): boolean {
  sent.push(m);
  const mod = /^set_module_(.+)$/.exec(m.type)?.[1];
  if (mod) {
    const on = num(m.val, 0) !== 0 ? 1 : 0;
    engine.modules[mod] = on;
    if (on && mod === "eq") engine.modules.convolver = 0;
    if (on && mod === "convolver") engine.modules.eq = 0;
    if (!on && mod === "eq") engine.ab.eq = 0;
    // a Magic kikapcsolása a motorban nem törli a magic.compare-t
  } else if (m.type === "set_magic") {
    engine.magic = {
      amount: num(m.amount, engine.magic.amount),
      compare: num(m.compare, engine.magic.compare) !== 0 ? 1 : 0,
      character: num(m.character, engine.magic.character),
      content: num(m.content, engine.magic.content),
    };
  } else if (m.type === "set_eq_compare") {
    engine.ab.eq = num(m.compare, 0) !== 0 ? 1 : 0;
  } else if (m.type === "clear_ir") {
    engine.ir = false;
    queue.push(stateMsg("ir"));
  } else if (m.type === "set_eq") {
    engine.bands = (m.bands as unknown[]) ?? engine.bands;
    if (m.bandsR) engine.bandsR = m.bandsR as unknown[];
    engine.eqSplit = num(m.split, engine.eqSplit);
    engine.preamp = num(m.preamp, engine.preamp);
  } else if (m.type === "set_preamp") {
    engine.preamp = num(m.val, engine.preamp);
  } else if (m.type === "set_outstage") {
    for (const k of Object.keys(engine.outstage) as Array<keyof typeof engine.outstage>) {
      engine.outstage[k] = num(m[k], engine.outstage[k]);
    }
  } else if (m.type === "apply_measurement") {
    engine.modules.eq = 1;
    engine.preamp = num(m.preamp_db, engine.preamp);
    engine.eqSplit = 0;
    engine.bands = [{ type: 1, mode: 0, slope: 0, freq: 100, gain: -4, q: 2, width: 4 }];
    engine.outstage.delayL = engine.outstage.delayR = num(m.delay_ms, 0);
    engine.outstage.invertL = engine.outstage.invertR = m.invert ? 1 : 0;
    queue.push(stateMsg("full"));
  }
  return true;
}

/** A motor válaszai megérkeznek (a művelet összes üzenete után). */
function flush() {
  act(() => {
    for (const m of queue.splice(0)) useDspStore.getState().ingestServerMessage(m);
  });
}

/** A kiment üzenetek típusa sorrendben (a görbe újrakérése nélkül: az a state-re adott válasz, nem a művelet része). */
const types = () => sent.map((m) => m.type).filter((ty) => ty !== "get_eq_response");
const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  document.querySelector<T>(`[data-testid="${id}"]`);

let container: HTMLDivElement;
let root: Root;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  engine = newEngine();
  sent = [];
  queue = [];
  useDspStore.setState(INITIAL.dsp, true);
  useSystemStore.setState({ ...INITIAL.sys, toasts: [] }, true);
  useToolsStore.setState(INITIAL.tools, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected" });
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => engineReceive(m as unknown as Msg));
  vi.spyOn(wsSession, "sendEngineBinary").mockImplementation(() => {
    sent.push({ type: "(binaris)" });
    engine.ir = true;
    queue.push(stateMsg("ir"));
    return true;
  });
  // A felület a motor kiinduló állapotából indul
  useDspStore.getState().ingestServerMessage(stateMsg("full"));
  sent = [];
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  document.body.innerHTML = "";
  vi.restoreAllMocks();
});

describe("F12: a szobakorrekció visszavonása mindent visszaállít, amit az alkalmazás megváltoztatott", () => {
  const setResult = (delayMs: number, inverted: boolean) =>
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        channel: "both",
        eqMode: "common",
        result: {
          type: "measurement_result",
          channel: "both",
          bands: [{ type: 1, freq: 100, gainDb: -4, q: 2 }],
          delay_ms: delayMs,
          inverted,
        } as never,
      },
    }));

  it("limiter ki → alkalmazás (preamp −7 dB) → visszavonás: a motor állapota az alkalmazás előttivel azonos", () => {
    const before = structuredClone(engine);
    setResult(2, true);

    act(() => useToolsStore.getState().applyRoomCorrection(-7));
    // A limiter bekapcsolása megelőzi az alkalmazást: a motor utána küldött állapota már ezt mutatja
    expect(types()).toEqual(["set_module_limiter", "apply_measurement"]);
    flush();
    // Az alkalmazás tényleg változtatott: EQ, sáv, preamp, limiter, késleltetés, polaritás
    expect(engine.modules).toMatchObject({ eq: 1, limiter: 1 });
    expect(engine.preamp).toBe(-7);
    expect(engine.outstage).toMatchObject({ delayL: 2, delayR: 2, invertL: 1, invertR: 1 });
    expect(useDspStore.getState().modules.limiter).toBe(true);

    act(() => useToolsStore.getState().undoRoomCorrection());
    flush();
    expect(engine).toEqual(before);
    const dsp = useDspStore.getState();
    expect(dsp.modules.limiter).toBe(false);
    expect(dsp.modules.eq).toBe(false);
    expect(dsp.outstage).toMatchObject({ delayL: 0, delayR: 0, invertL: false, invertR: false });
    expect(useToolsStore.getState().room.preApplySnapshot).toBeNull();
  });

  it("kétszeri alkalmazás után is az ELSŐ alkalmazás előtti állapot áll vissza", () => {
    const before = structuredClone(engine);
    setResult(1, false);
    act(() => useToolsStore.getState().applyRoomCorrection(-7));
    flush();
    act(() => useToolsStore.getState().applyRoomCorrection(-5));
    flush();
    act(() => useToolsStore.getState().undoRoomCorrection());
    flush();
    expect(engine).toEqual(before);
  });

  it("amit nem az alkalmazás kapcsolt be, azt a visszavonás nem kapcsolja ki", () => {
    setResult(0, false);
    // 1. a limiter már előtte is be volt kapcsolva
    act(() => useDspStore.getState().setModuleEnabled("limiter", true));
    sent = [];
    act(() => useToolsStore.getState().applyRoomCorrection(-7));
    flush();
    act(() => useToolsStore.getState().undoRoomCorrection());
    flush();
    expect(types()).not.toContain("set_module_limiter");
    expect(engine.modules.limiter).toBe(1);

    // 2. az alkalmazás nem nyúlt a limiterhez (preamp 0), a felhasználó kapcsolta be utána
    act(() => useDspStore.getState().setModuleEnabled("limiter", false));
    act(() => useToolsStore.getState().applyRoomCorrection(0));
    flush();
    expect(engine.modules.limiter).toBe(0);
    act(() => useDspStore.getState().setModuleEnabled("limiter", true));
    act(() => useToolsStore.getState().undoRoomCorrection());
    flush();
    expect(engine.modules.limiter).toBe(1);
    expect(useDspStore.getState().modules.limiter).toBe(true);
  });

  it("bekapcsolt EQ és A/B „Eredeti” mellett a visszavonás az A/B-t a motorban is kikapcsolja", () => {
    act(() => useDspStore.getState().setModuleEnabled("eq", true));
    setResult(0, false);
    act(() => useToolsStore.getState().applyRoomCorrection(0));
    flush();
    act(() => useToolsStore.getState().toggleRoomAbCompare());
    expect(engine.ab.eq).toBe(1);
    act(() => useToolsStore.getState().undoRoomCorrection());
    flush();
    expect(engine.modules.eq).toBe(1);
    expect(engine.ab.eq).toBe(0);
    expect(useDspStore.getState().ab.eq).toBe(false);
  });
});

describe("F5: a Magic A/B kijelzése ki-be kapcsolás után a motor állapotát mutatja", () => {
  const pressed = (id: string) => q(id)?.getAttribute("aria-pressed");

  it("Magic be → „Eredeti” → modul ki → modul be: a motor és a felület is „Feldolgozott”", () => {
    act(() => useDspStore.getState().setModuleEnabled("magic", true));
    act(() => root.render(<MagicPanel />));

    act(() => q("magic-ab-original")!.click());
    expect(engine.magic.compare).toBe(1);
    expect(pressed("magic-ab-original")).toBe("true");

    sent = [];
    act(() => q("magic-toggle")!.click());
    // Előbb a modul kapcsol ki, utána törlődik az A/B: közben nem szólal meg a feldolgozott jel
    expect(types()).toEqual(["set_module_magic", "set_magic"]);
    expect(engine.modules.magic).toBe(0);
    expect(engine.magic.compare).toBe(0);

    act(() => q("magic-toggle")!.click());
    expect(engine.modules.magic).toBe(1);
    expect(engine.magic.compare).toBe(0);
    expect(pressed("magic-ab-processed")).toBe("true");
    expect(pressed("magic-ab-original")).toBe("false");
    expect(useDspStore.getState().magic.compare).toBe(engine.magic.compare === 1);
  });

  it("ha az A/B nem állt „Eredeti”-n, a kikapcsolás nem küld fölösleges set_magic-et", () => {
    act(() => useDspStore.getState().setModuleEnabled("magic", true));
    sent = [];
    act(() => useDspStore.getState().setModuleEnabled("magic", false));
    expect(types()).toEqual(["set_module_magic"]);
  });

  it("ha más kliens hagyta a motort „Eredeti” álláson, a felület is azt mutatja", () => {
    engine.modules.magic = 1;
    engine.magic.compare = 1;
    queue.push(stateMsg("sync"));
    act(() => root.render(<MagicPanel />));
    flush();
    expect(pressed("magic-ab-original")).toBe("true");
    expect(pressed("magic-ab-processed")).toBe("false");
  });
});

describe("F4: a Konvolver kapcsolója IR betöltése és törlése után a motor állapotát követi", () => {
  const sw = () => q("conv-toggle")!.getAttribute("aria-checked");
  const egyezik = (be: boolean) => {
    expect(engine.modules.convolver).toBe(be ? 1 : 0);
    expect(useDspStore.getState().modules.convolver).toBe(be);
    expect(sw()).toBe(String(be));
  };
  const torol = () => {
    act(() => q("btn-conv-clear")!.click());
    const popup = document.querySelector("[role=alertdialog]");
    expect(popup?.textContent).toContain("A Convolver kikapcsol");
    act(() => popup!.querySelector<HTMLButtonElement>("button.aq-btn-danger-led")!.click());
    flush();
  };

  it("1. kör, a kapcsoló érintése nélkül: minta-IR → motor és felület BE; törlés → motor és felület KI", () => {
    act(() => root.render(<ConvolverPanel />));
    egyezik(false);

    act(() => q("btn-conv-sample-hp")!.click());
    // A bekapcsolás megelőzi az IR-t, így a motor IR utáni állapotszórása már bekapcsolt modult mutat
    expect(types()).toEqual(["set_module_convolver", "(binaris)"]);
    flush();
    egyezik(true);
    expect(engine.ir).toBe(true);

    sent = [];
    torol();
    expect(types()).toEqual(["set_module_convolver", "clear_ir"]);
    egyezik(false);
    expect(engine.ir).toBe(false);
    expect(useDspStore.getState().ir).toBeNull();
  });

  it("2. kör, a kapcsoló már BE: minta-IR → törlés → motor és felület KI", () => {
    act(() => root.render(<ConvolverPanel />));
    act(() => q("conv-toggle")!.click());
    egyezik(true);
    act(() => q("btn-conv-sample-hp")!.click());
    flush();
    egyezik(true);
    torol();
    egyezik(false);
  });

  it("ha a felület „KI”-t mutat, de a motorban be van kapcsolva, a törlés akkor is kikapcsolja", () => {
    engine.modules.convolver = 1;
    engine.ir = true;
    useDspStore.setState({ ir: { name: "ir.wav", id: "", sr: 48000, channels: 2, frames: 256 } as never });
    act(() => root.render(<ConvolverPanel />));
    expect(sw()).toBe("false");
    torol();
    egyezik(false);
  });
});

describe("M4: a limiterpanel kimondja, ha True Peak módban a túlmintavételezés nem fut", () => {
  const TRUE_PEAK_24 = 22;
  const setup = (oversampling: number, sr: number | undefined) => {
    useDspStore.setState((s) => ({ limiter: { ...s.limiter, oversampling } }));
    useSystemStore.setState({ lastStatus: sr === undefined ? null : ({ type: "status", sr } as never) });
  };
  const note = () => q("lim-true-peak-off");

  it("192 kHz-en True Peak/24 bit mellett megjelenik, a futó rátával és a motor határával", () => {
    setup(TRUE_PEAK_24, 192000);
    act(() => root.render(<LimiterPanel />));
    expect(note()).not.toBeNull();
    expect(note()!.textContent).toBe(
      "192 kHz mintavételen a True Peak túlmintavételezés nem fut (176.4 kHz-től a limiter nem túlmintavételez).",
    );
    act(() => useAppStore.setState({ lang: "en" }));
    expect(note()!.textContent).toBe(
      "At 192 kHz, True Peak oversampling does not run (from 176.4 kHz up the limiter does not oversample).",
    );
  });

  it("a határ a motoré: 176,4 kHz-en már megjelenik, 96 kHz-en és ismeretlen rátánál nem", () => {
    setup(21, 176400);
    act(() => root.render(<LimiterPanel />));
    expect(note()).not.toBeNull();
    act(() => setup(TRUE_PEAK_24, 96000));
    expect(note()).toBeNull();
    act(() => setup(TRUE_PEAK_24, undefined));
    expect(note()).toBeNull();
  });

  it("nem True Peak módban 192 kHz-en sem jelenik meg (ott a választott szorzó fut)", () => {
    setup(12, 192000);
    act(() => root.render(<LimiterPanel />));
    expect(note()).toBeNull();
    act(() => setup(0, 192000));
    expect(note()).toBeNull();
  });

  it("a felület határa egyezik a motor forrásával (src/ee_dsp_lsp.cpp, true_peak_modes)", () => {
    const src = fs.readFileSync(path.resolve(process.cwd(), "../src/ee_dsp_lsp.cpp"), "utf8");
    const table = /const true_peak_mode_t true_peak_modes\[\] = \{([\s\S]*?)\n\};/.exec(src)?.[1] ?? "";
    const rows = [...table.matchAll(/\{\s*(\d+),\s*\{\s*dspu::(\w+),\s*dspu::(\w+)\s*\}\s*\}/g)];
    expect(rows.length).toBeGreaterThan(1);
    const none = rows.filter((r) => r[2] === "OM_NONE" && r[3] === "OM_NONE").map((r) => Number(r[1]));
    // Egyetlen „nincs túlmintavételezés” sor van, az a legnagyobb frekvenciájú, és 176,4 kHz
    expect(none).toEqual([176400]);
    expect(Math.max(...rows.map((r) => Number(r[1])))).toBe(176400);
    const panel = fs.readFileSync(path.resolve(process.cwd(), "src/views/sound/modules/LimiterPanel.tsx"), "utf8");
    expect(panel).toContain("TRUE_PEAK_NO_OVERSAMPLING_HZ = 176400");
    // A True Peak módok sorszáma a motor felsorolásában (OVS_NONE = 0-tól számolva)
    const enumBody = /enum \{ OVS_NONE,([\s\S]*?)\};/.exec(src)?.[1] ?? "";
    const names = ["OVS_NONE", ...enumBody.split(",").map((s) => s.trim()).filter(Boolean)];
    expect(names.indexOf("OVS_TRUE_PEAK_16BIT")).toBe(21);
    expect(names.indexOf("OVS_TRUE_PEAK_24BIT")).toBe(22);
  });
});

describe("Fordítás: a szövegből importált EQ alapneve a felület nyelvén jelenik meg", { timeout: 60000 }, () => {
  beforeAll(() => {
    window.AqulifyImport = require("../../import_parser.js") as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = [];
  });

  async function waitFor(check: () => boolean, what: string, timeoutMs = 20000): Promise<void> {
    const start = Date.now();
    for (;;) {
      if (check()) return;
      if (Date.now() - start > timeoutMs) throw new Error(`Időtúllépés: ${what}`);
      await act(async () => {
        await new Promise((r) => setTimeout(r, 30));
      });
    }
  }

  async function importText(lang: "hu" | "en"): Promise<string> {
    useAppStore.setState({ lang });
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await act(async () => {
      q("import-tab-manual")!.click();
    });
    const ta = q<HTMLTextAreaElement>("manual-eq-textarea")!;
    await act(async () => {
      Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, "value")!.set!.call(
        ta,
        "Preamp: -6 dB\nFilter 1: ON PK Fc 1000 Hz Gain 6 dB Q 1.41\n",
      );
      ta.dispatchEvent(new Event("input", { bubbles: true }));
    });
    await act(async () => {
      q("btn-manual-apply")!.click();
    });
    await waitFor(() => q("manual-feedback") !== null, "visszajelzés");
    return q("manual-feedback")!.textContent ?? "";
  }

  it("magyarul „Importált EQ”, és a profil is ezen a néven jön létre", async () => {
    const text = await importText("hu");
    expect(text.startsWith("Importált EQ · Preamp -6.0 dB")).toBe(true);
    expect(text).not.toContain("Imported EQ");
    expect(Object.keys(useDspStore.getState().presetsDoc.presets)).toContain("Importált EQ");
  });

  it("angolul „Imported EQ”", async () => {
    const text = await importText("en");
    expect(text.startsWith("Imported EQ · Preamp -6.0 dB")).toBe(true);
  });
});
