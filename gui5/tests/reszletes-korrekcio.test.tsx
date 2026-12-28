/**
 * Részletes korrekció az Eredmény oldalon: két kártya, kérés, alkalmazás, hármas meghallgatás, visszaállítás. A valódi
 * komponensek és tárolók futnak. A motor helyén a híd Convolver-kezelésének kis mása válaszol (`ws_bridge.hpp`:
 * set_module_*, set_convolver, ir_select, ir_delete, clear_ir, measurement_ir_save), a válaszok pedig a motor valódi
 * hídtesztjének kimenetei (tests/fixtures/detailed-*.json).
 */
import { readFileSync } from "node:fs";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ConvolverParams, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

type Msg = { type: string; [k: string]: unknown };
const e = vi.hoisted(() => ({
  eq: true,
  conv: false,
  convCompare: 0,
  eqCompare: 0,
  params: { irWidth: 80, autogain: 1, dry: -100, wet: 0, inputGain: 0, outputGain: 0 } as Record<string, number>,
  ir: null as null | string,
  library: new Map<string, string>(),
  online: true,
  answerSaves: true,
  confirmsIr: true,
  /** A betöltött szűrő nincs a motor tárában: a state.ir.id üres. */
  loadedOnly: false,
  /** A mi szűrőnkből nem készül konvolver (state.ir.failed). */
  failsIr: false,
  /** Ugyanez, de a hiba csak a végleges beállítás (vagy a bekapcsolás) utáni építésnél derül ki. */
  failsLater: false,
  /** A szűrők nyers szintje (dB); ami nincs benne: a mi szűrőfájlunk, −3 dB. */
  level: new Map<string, number>(),
  /** A felhasználó szűrőjének szintje automatikus szinttel (dB); ami nincs benne: 0. */
  autoLevel: new Map<string, number>(),
  /** Az EQ-s jel szintje (dB); a nyers jelé 0. */
  eqDb: 0,
  /** Minden üzenet után a legrosszabb esetben hallható szint (dB, a bemenethez képest). */
  loud: [] as number[],
  fixture: "",
  sent: [] as Array<{ type: string; [k: string]: unknown }>,
  out: [] as Array<{ type: string; [k: string]: unknown }>,
}));

// Teljes helyettesítő: a valódi munkamenet betöltése közben a tárolók még a valódi küldőt kapnák
/**
 * Mi szólhat: a Convolver a most betöltött szűrővel és a mostani beállítással (a motor közben a régit a régi szintjével
 * játssza, ami az előző lépésben már be van számítva). Szűrő nélkül a nyers (0 dB) vagy az EQ-s jel. A szélesség a
 * csatornák összegzése miatt legfeljebb 1 + |(1 − w) / (1 + w)|-szeres; az automatikus szint a mi fájlunkat 0 dB-re emeli.
 */
const audible = vi.hoisted(() => (s: typeof e): number => {
  const eq = s.eq ? s.eqDb : 0;
  if (!s.conv || !s.ir) return eq;
  if (s.failsIr && !s.level.has(s.ir)) return eq + Math.min(0, s.params.outputGain!); // nem készült el: a nyers jel, erősítés nélkül
  const w = s.params.irWidth! / 100;
  const raw = (s.level.get(s.ir) ?? -3) + 20 * Math.log10(1 + Math.abs((1 - w) / (1 + w)));
  return eq + (s.params.autogain ? (s.autoLevel.get(s.ir) ?? 0) : raw) + s.params.inputGain! + s.params.wet! + s.params.outputGain!;
});

vi.mock("@/ws/session", () => {
  const state = () =>
    e.confirmsIr &&
    e.out.push({
      type: "state",
      reason: "ir",
      modules: { eq: e.eq ? 1 : 0, convolver: e.conv ? 1 : 0 },
      convolver: { ...e.params },
      ir: e.ir ? { id: e.loadedOnly ? "" : e.ir, name: e.library.get(e.ir) ?? "torolt", sr: 192000, channels: 2, frames: 131072, ...(e.failsIr && !e.level.has(e.ir) ? { failed: true } : {}) } : null,
    });
  return {
    subscribeSpectrum: () => () => {},
    subscribeEqResponse: () => () => {},
    getLastSpectrum: () => null,
    getLastEqResponse: () => null,
    reconnectEngineNow: () => {},
    changeLanguageAndSync: () => {},
    changeTargetAndReconnect: () => {},
    // Mentés a tárba (AEIS): ha a betöltött szűrő az, a motor mostantól azonosítóval ismeri
    sendEngineBinary: (b: Uint8Array) => {
      const id = new TextDecoder().decode(b.subarray(12, 12 + b[8]!));
      e.sent.push({ type: "AEIS", id });
      e.library.set(id, "Sajat.wav");
      e.out.push({ type: "ir_stored", id, ok: true });
      if (e.loadedOnly) {
        e.level.set(id, e.level.get(e.ir!)!);
        e.ir = id;
        e.loadedOnly = false;
        state();
      }
      return true;
    },
    sendEngineMessage: (m: Msg) => {
      if (!e.online) return false;
      e.sent.push(m);
      if (m.type === "set_module_eq") {
        e.eq = Boolean(m.val);
        if (e.eq) e.conv = false;
        else e.eqCompare = 0;
      } else if (m.type === "set_module_convolver") {
        e.conv = Boolean(m.val);
        if (e.conv) e.eq = false;
        else e.convCompare = 0;
      } else if (m.type === "set_conv_compare") e.convCompare = Number(m.compare);
      else if (m.type === "set_eq_compare") e.eqCompare = Number(m.compare);
      else if (m.type === "set_convolver") {
        for (const k of Object.keys(e.params)) e.params[k] = Number(m[k]);
      } else if (m.type === "ir_delete") e.library.delete(m.id as string);
      else if (m.type === "clear_ir") {
        e.ir = null;
        e.loadedOnly = false;
        state();
      } else if (m.type === "ir_select") {
        if (e.library.has(m.id as string)) {
          e.ir = m.id as string;
          e.loadedOnly = false;
          state();
        } else e.out.push({ type: "ir_missing", id: m.id });
      } else if (m.type === "analysis_request" && m.kind === "detailed_correction")
        e.out.push({ ...(JSON.parse(e.fixture) as Msg), req: m.req });
      else if (m.type === "measurement_ir_save" && e.answerSaves) {
        const id = m.variant === "detailed" ? "1bc6a062b81c0aa2" : "9f00aa11bb22cc33";
        const existed = e.library.has(id);
        e.library.set(id, String(m.name));
        e.out.push({ type: "measurement_ir_saved", point_id: 0, channel: "both", variant: m.variant, id, sr: 192000, frames: 131072, existed });
      } else if (m.type === "apply_measurement") {
        e.eq = true;
      }
      if (e.failsLater && e.conv && e.ir && !e.level.has(e.ir) && (m.type === "set_module_convolver" || m.type === "set_convolver")) {
        e.failsIr = true;
        state();
      }
      e.loud.push(audible(e));
      return true;
    },
  };
});

import {
  buildDetailedView,
  detailedBlock,
  detailedElsewhere,
  detailedReasonKey,
  detailedSelectable,
  mergeDips,
  parseDetailedCorrection,
} from "@/dsp/detailedCorrection";
import { readPresetsDocForTests } from "./reszletesHarness";
import { buildRoomResultView } from "@/dsp/roomResultView";
import { useAppStore } from "@/store/appStore";
import { resetDetailedForTests, startDetailedCorrection, TRIAL_ORPHAN_MS, TRIAL_STORAGE_KEY, useDetailedStore } from "@/store/detailedStore";
import { holdIrForProfile, useDspStore } from "@/store/dspStore";
import { CONV_PENDING_KEY, convolverDisconnected, convolverIngest, NEUTRAL_CONVOLVER, switchConvolver, switchTiming } from "@/store/roomConvolver";
import { useToolsStore } from "@/store/toolsStore";
import { profileMismatch } from "@/store/profileMatch";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { SoundStatusRow } from "@/views/sound/SoundStatusRow";
import { useMeasureStore } from "@/views/measure/measureStore";
import { guardLayer } from "@/views/measure/CorrectionCards";
import { roomAppliedKey } from "@/views/measure/roomPrimary";
import { click, clickAsync, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const FIX3 = readFileSync("tests/fixtures/detailed-3-points.json", "utf8");
const FIX2 = readFileSync("tests/fixtures/detailed-2-points.json", "utf8");
const payload = (raw: string, over: Record<string, unknown> = {}) =>
  ({ ...(JSON.parse(raw) as { detailed: Record<string, unknown> }).detailed, ...over }) as Record<string, unknown>;

const INITIAL_TOOLS = useToolsStore.getState();
const INITIAL_DSP = useDspStore.getState();
const USER_CONV: ConvolverParams = { irWidth: 80, autogain: true, dry: -100, wet: 0, inputGain: 0, outputGain: 0 };
const DET_ID = "1bc6a062b81c0aa2";
const SIM_ID = "9f00aa11bb22cc33";

const FREQS = Array.from({ length: 120 }, (_, i) => 20 * Math.pow(1000, i / 119));
function result(points = 3, over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const bump = FREQS.map((f) => 8 * Math.exp(-Math.pow(Math.log2(f / 60), 2) * 8));
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 40,
    peak_db: -10,
    recommended_preamp_db: 0,
    speaker_low_cutoff_hz: 30,
    point_count: points,
    points: Array.from({ length: points }, (_, i) => ({ id: i + 2, snr_db: 40, peak_db: -10, has_ir: true })),
    skipped_dips: [],
    freqs: FREQS,
    measured_dbs: bump,
    measured_left_dbs: bump,
    measured_right_dbs: bump,
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 60, gainDb: -7.9, q: 3 }],
    bands_left: [{ type: 1, freq: 60, gainDb: -7.9, q: 3 }],
    bands_right: [{ type: 1, freq: 60, gainDb: -7.9, q: 3 }],
    ...over,
  } as MeasurementResultMessage;
}

let container: HTMLDivElement;
let root: Root;

/** A motor válaszainak kézbesítése, amíg van (a válasz új kérést is kiválthat). */
const realTimeout = globalThis.setTimeout;
async function deliver(): Promise<void> {
  let quiet = 0;
  for (let i = 0; i < 20 && quiet < 2; i++) {
    const batch = e.out.splice(0);
    await act(async () => {
      for (const m of batch) {
        useDspStore.getState().ingestServerMessage(m as never);
        useToolsStore.getState().ingestServerMessage(m as never);
        convolverIngest(m as never);
        useDetailedStore.getState().ingestServerMessage(m as never);
      }
      await new Promise((r) => realTimeout(r, 2)); // az aszinkron lépések (mentés → betöltés) lefutnak
    });
    quiet = e.out.length === 0 && batch.length === 0 ? quiet + 1 : 0;
  }
}
const measure = async (m = result()) => {
  e.out.push(m as unknown as Msg);
  await deliver();
};
/** A motor teljes, a felhasználó által hallható állapota; közben a felület kapcsolóinak is ezt kell mutatniuk. */
const heard = () => {
  const { modules, ab } = useDspStore.getState();
  expect({ eq: modules.eq, conv: modules.convolver, compare: ab.conv }).toEqual({ eq: e.eq, conv: e.conv, compare: Boolean(e.convCompare) });
  return engine();
};
const engine = () => ({ eq: e.eq, conv: e.conv, eqCompare: e.eqCompare, convCompare: e.convCompare, params: { ...e.params }, ir: e.ir });
const sentTypes = () => e.sent.map((m) => m.type);

let stop: () => void = () => {};
beforeAll(() => {
  loadI18nAndRo();
  stop = startDetailedCorrection();
  switchTiming.settleMs = 0;
  switchTiming.buildMs = 0;
});
afterAll(() => stop());

beforeEach(() => {
  localStorage.clear();
  sessionStorage.clear();
  Object.assign(e, { eq: true, conv: false, convCompare: 0, eqCompare: 0, ir: null, online: true, answerSaves: true, confirmsIr: true, failsIr: false, failsLater: false, loadedOnly: false, fixture: FIX3 });
  e.level = new Map();
  e.autoLevel = new Map();
  e.eqDb = 0;
  e.loud.length = 0;
  e.params = { irWidth: 80, autogain: 1, dry: -100, wet: 0, inputGain: 0, outputGain: 0 };
  e.library = new Map();
  e.sent.length = 0;
  e.out.length = 0;
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  resetDetailedForTests();
  resetMeasure();
  useDspStore.setState({
    caps: ["room_analysis", "room_verify", "room_detailed"],
    hasEngineState: true,
    convolver: { ...USER_CONV },
    modules: { ...INITIAL_DSP.modules, eq: true, convolver: false },
    ir: null,
  });
  useMeasureStore.setState({ page: "result", eqOpen: true });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
});

/** Mérés, az oldal kirajzolása, számítás a gombbal. */
async function computed(): Promise<void> {
  await measure();
  renderMeasure(root);
  await clickAsync(q("btn-res-det-compute"));
  await deliver();
}

describe("Részletes korrekció: a motor válasza", () => {
  it("a valódi válasz feldolgozása, és az „arrébb ülve” szám csak a kihagyott pontokból", () => {
    const d = parseDetailedCorrection(payload(FIX3))!;
    expect(d.freqs.length).toBe(479);
    expect(d.advice).toBe("detailed");
    expect(d.loo.map((r) => r.pointId)).toEqual([2, 3, 4]);
    expect(detailedSelectable(d)).toBe(true);
    const el = detailedElsewhere(d)!;
    expect(el.none).toBeCloseTo(3.43, 2);
    expect(el.detailed).toBeLessThan(0.1);
    // Eltérő saját és kihagyott értéknél az arány: (5 − 4) / (5 − 3) = 50 %, a kiírt szám a kihagyotté
    const row = (id: number, n: number, x: number) => ({ point_id: id, none: [0, 0, n, 0], simple: [0, 0, n, 0], detailed: [0, 0, x, 0] });
    const h = detailedElsewhere(parseDetailedCorrection(payload(FIX3, { loo_points: [row(0, 5, 3), row(2, 5, 4), row(3, 5, 4), row(4, 5, 4)] }))!)!;
    expect(h.detailed).toBe(4);
    expect(h.kept.detailed).toBeCloseTo(0.5, 6);
    expect(h.kept.simple).toBeNull();
    // Két pontnál van görbe, de a Részletes nem választható
    const two = parseDetailedCorrection(payload(FIX2))!;
    expect(detailedSelectable(two)).toBe(false);
    expect(detailedElsewhere(two)).toBeNull();
    expect(detailedReasonKey(two)).toBe("res.det.why.too_few_points");
  });

  it("hibás válaszból nincs kártya; telefonos (szűrő nélküli) válasz érvényes, de nem választható", () => {
    expect(parseDetailedCorrection(null)).toBeNull();
    expect(parseDetailedCorrection(payload(FIX3, { filter_left_dbs: [1, 2] }))).toBeNull();
    expect(parseDetailedCorrection(payload(FIX3, { verdict: ["magic"] }))).toBeNull();
    expect(parseDetailedCorrection(payload(FIX3, { gain_cost_db: null }))).toBeNull();
    const phone = parseDetailedCorrection({
      ...payload(FIX3), freqs: [], filter_left_dbs: [], filter_right_dbs: [], loo_points: [], gain_cost_db: null, level_match_db: null, verdict: ["none", "phone_mic"],
    })!;
    expect(phone).not.toBeNull();
    expect(detailedSelectable(phone)).toBe(false);
  });

  it("az Utána görbe a mért görbe és a motor szűrőjének összege, oldalanként", () => {
    const d = parseDetailedCorrection(payload(FIX3))!;
    const base = buildRoomResultView(result(), true)!;
    const v = buildDetailedView(base, d)!;
    const i = FREQS.findIndex((f) => f >= 60);
    const k = d.freqs.findIndex((f) => f >= FREQS[i]!);
    expect(v.left!.after[i]! - v.left!.before[i]!).toBeGreaterThan(d.filterLeft[k]! - 0.4);
    expect(v.left!.after[i]! - v.left!.before[i]!).toBeLessThan(-6);
    expect(v.left!.before).toBe(base.left!.before);
  });

  it("az ajánlás indoka: ha az Egyszerű sem segít, egyiket sem ajánlja; a kioltás nem indok", () => {
    const key = (verdict: string[]) => detailedReasonKey(parseDetailedCorrection(payload(FIX3, { verdict }))!);
    expect(key(["detailed", "has_dips"])).toBe("res.det.why.detailed");
    expect(key(["simple", "no_gain"])).toBe("res.det.why.no_gain");
    expect(key(["none", "no_gain", "has_dips"])).toBe("res.det.why.none");
    expect(key(["simple", "not_better", "has_dips"])).toBe("res.det.why.not_better");
    expect(key(["none", "noisy", "no_gain"])).toBe("res.det.why.noisy");
    expect(mergeDips([90, 95], [40], undefined)).toEqual([40, 90]);
  });

  it("mikor nem kérhető a számítás", () => {
    const pt = (n: number, ir = true) => Array.from({ length: n }, () => ({ has_ir: ir }));
    const base = { connected: true, measuring: false, fromFile: false, result: { channel: "both" } as never, points: pt(3) };
    expect(detailedBlock(base)).toBeNull();
    expect(detailedBlock({ ...base, points: pt(2) })).toBe("points");
    expect(detailedBlock({ ...base, points: [...pt(2), ...pt(1, false)] })).toBe("ir");
    expect(detailedBlock({ ...base, result: { channel: "left" } as never })).toBe("channel");
    expect(detailedBlock({ ...base, fromFile: true })).toBe("file");
    expect(detailedBlock({ ...base, measuring: true })).toBe("busy");
    expect(detailedBlock({ ...base, connected: false })).toBe("offline");
  });
});

describe("Részletes korrekció: a két kártya", () => {
  it("a képesség nélkül az oldal a korábbi, és semmi új üzenet nem megy ki", async () => {
    act(() => useDspStore.setState({ caps: ["room_verify"] }));
    await measure();
    renderMeasure(root);
    expect(q("res-card-detailed")).toBeNull();
    expect(q("res-choices")).toBeNull();
    expect(q("res-card-simple")!.textContent).toContain("Javaslat: szűrők az EQ-ba");
    expect(q("btn-res-listen-corrected")).not.toBeNull();
    expect(useDetailedStore.getState().request()).toBe(false);
    expect(sentTypes()).not.toContain("analysis_request");
  });

  it("magától nem számol; 3 pont alatt le van tiltva, okkal; telefonos mérésnél nincs kártya", async () => {
    await measure(result(2));
    renderMeasure(root);
    expect(sentTypes()).not.toContain("analysis_request");
    expect((q("btn-res-det-compute") as HTMLButtonElement).disabled).toBe(true);
    expect(q("res-det-block")!.textContent).toContain("Most 2 mérési pont van, legalább 3 kell");
    await measure(result(3));
    expect((q("btn-res-det-compute") as HTMLButtonElement).disabled).toBe(false);
    expect(sentTypes()).not.toContain("analysis_request");
    await measure(result(3, { points: [2, 3, 4].map((id) => ({ id, snr_db: 40, peak_db: -10, has_ir: true, mic_id: "remote:phone:usb-1" })) as never }));
    expect(q("res-card-detailed")).toBeNull();
  });

  it("számítás után az ajánlott kártya van kiválasztva, és a számok, az ár, a kiemelt gomb hozzá igazodik", async () => {
    await computed();
    expect(e.sent.filter((m) => m.type === "analysis_request")).toEqual([{ type: "analysis_request", kind: "detailed_correction", req: expect.any(String) }]);
    expect(q("res-recommended-detailed")).not.toBeNull();
    expect(q("res-recommended-simple")).toBeNull();
    expect(q("res-why")!.textContent).toContain("A Részletes ajánlott");
    expect(q("btn-res-choose-detailed")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("res-elsewhere-detailed")!.textContent).toMatch(/3,4 dB\s*0,0 dB/);
    expect(q("res-elsewhere-detailed")!.textContent).toContain("100 %-a marad meg");
    expect(q("res-cost-detailed")!.textContent).toContain("0,1 dB-lel halkabb");
    expect(q("res-cost")!.textContent).toContain("0,1 dB");
    // Az Utána grafikon és a fő szám a kiválasztotté
    const det = q("res-deviation")!.textContent;
    const primaries = () => [...container.querySelectorAll(".aq-btn-primary")].map((b) => b.getAttribute("data-testid"));
    expect(primaries()).toEqual(["btn-room-apply"]);
    expect(q("btn-room-apply")!.textContent).toBe("Részletes alkalmazása");
    expect(q("room-headroom-slider")).toBeNull();
    expect(q("room-mode-row")).toBeNull();
    click(q("btn-res-choose-simple"));
    expect(q("btn-room-apply")!.textContent).toBe("Korrekció alkalmazása");
    expect(q("room-headroom-slider")).not.toBeNull();
    expect(q("room-mode-row")).not.toBeNull();
    expect(primaries()).toEqual(["btn-room-apply"]);
    expect(q("res-deviation")!.textContent).not.toBe(det);
    expect(container.querySelectorAll('[data-testid="btn-res-details"]').length).toBe(1);
  });

  it("ha arrébb ülve a kettő egyforma, az Egyszerű az ajánlott és a kiválasztott; a Részletes ettől választható", async () => {
    e.fixture = JSON.stringify({ ...JSON.parse(FIX3), detailed: payload(FIX3, { verdict: ["simple", "not_better"] }) });
    await computed();
    expect(q("res-recommended-simple")).not.toBeNull();
    expect(q("res-why")!.textContent).toBe("Az Egyszerű ajánlott: arrébb ülve a kettő közel egyforma, a Részletes nem ad többet.");
    expect(q("btn-res-choose-simple")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-res-choose-detailed")!.getAttribute("aria-disabled")).toBeNull();
  });

  it("2 használható pontból a Részletes nem választható, és nem is szólal meg", async () => {
    e.fixture = FIX2;
    await computed();
    expect(q("res-why")!.textContent).toContain("Háromnál kevesebb");
    expect(q("btn-res-choose-detailed")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("btn-res-listen-detailed")!.getAttribute("aria-disabled")).toBe("true");
    act(() => useDetailedStore.getState().choose("detailed"));
    expect(useDetailedStore.getState().choice).toBe("simple");
    expect(await useDetailedStore.getState().apply()).toBe(false);
    expect(sentTypes()).not.toContain("measurement_ir_save");
  });

  it("ha a mérés vagy a cél megváltozik, az eredmény elavul, és ezt ki is írja; az ellenőrző mérés nem érinti", async () => {
    await computed();
    await measure(result(3, { verify: true, verify_point_count: 1, verify_points: [{ id: 9, snr_db: 40, peak_db: -10 }] as never }));
    expect(useDetailedStore.getState().result).not.toBeNull();
    act(() => useToolsStore.getState().updateRoomTune({ bassDb: 6 }, false));
    expect(useDetailedStore.getState().result).toBeNull();
    expect(q("res-det-outdated")!.textContent).toContain("újra kell számolni");
    expect(q("btn-res-det-compute")).not.toBeNull();
    // Az elavulás után beérkező régi válasz sem jelenik meg
    act(() => void useDetailedStore.getState().request());
    act(() => useToolsStore.getState().updateRoomTune({ bassDb: 5 }, false));
    await deliver();
    expect(useDetailedStore.getState().result).toBeNull();
  });

  it("a hiba kódja látszik, és újra lehet próbálni", async () => {
    await measure();
    renderMeasure(root);
    await clickAsync(q("btn-res-det-compute"));
    const req = e.sent.at(-1)!.req;
    e.out.splice(0);
    e.out.push({ type: "measurement_error", step_id: "analysis_detailed_correction", error: "BUSY", kind: "detailed_correction", req, message: "" });
    await deliver();
    expect(q("res-det-error")!.textContent).toContain("BUSY");
    expect(useToolsStore.getState().room.measureError).toBeNull();
    await clickAsync(q("btn-res-det-compute"));
    await deliver();
    expect(q("res-recommended-detailed")).not.toBeNull();
  });
});

describe("Részletes korrekció: alkalmazás és visszavonás", () => {
  it("a szűrőfájl semleges Convolver-beállítással szól; a visszavonás mindent visszaad, a tárban nem marad fájl", async () => {
    e.library.set("aaaabbbbccccdddd", "Sajat");
    e.ir = "aaaabbbbccccdddd";
    act(() =>
      useDspStore.setState({
        ir: { id: "aaaabbbbccccdddd", name: "Sajat", sr: 48000, channels: 2, frames: 10 },
        presetsDoc: readPresetsDocForTests("aaaabbbbccccdddd"),
      })
    );
    const before = heard();
    await computed();
    await clickAsync(q("btn-room-apply"));
    await deliver();
    expect(heard()).toEqual({
      eq: false, conv: true, eqCompare: 0, convCompare: 0, ir: DET_ID,
      params: { irWidth: 100, autogain: 0, dry: -100, wet: 0, inputGain: 0, outputGain: 0 },
    });
    // Előbb a szűrő, a bekapcsolás csak a motor visszajelzése után: addig az EQ szól tovább, nem a nyers jel
    expect(sentTypes().lastIndexOf("ir_select")).toBeLessThan(sentTypes().lastIndexOf("set_module_convolver"));
    expect(q("res-applied-detailed")).not.toBeNull();
    expect(q("res-step-correct")!.hasAttribute("data-done")).toBe(true);
    expect(q("room-verify-detailed")).not.toBeNull();
    expect([...container.querySelectorAll(".aq-btn-primary")].map((b) => b.getAttribute("data-testid"))).toEqual(["btn-room-save-profile"]);
    // Az Egyszerű kártyán a teendő újra az alkalmazás (nem az szól)
    click(q("btn-res-choose-simple"));
    expect([...container.querySelectorAll(".aq-btn-primary")].map((b) => b.getAttribute("data-testid"))).toEqual(["btn-room-apply"]);
    await clickAsync(q("btn-room-undo"));
    await deliver();
    expect(heard()).toEqual(before);
    expect([...e.library.keys()]).toEqual(["aaaabbbbccccdddd"]);
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(useDspStore.getState().convolver).toEqual(USER_CONV);
  });

  it("Részletes után Egyszerű: az EQ szól, a Convolver a régi beállítását kapja vissza; a visszavonás az eredetihez visz", async () => {
    const before = heard();
    await computed();
    await clickAsync(q("btn-room-apply"));
    await deliver();
    click(q("btn-res-choose-simple"));
    await clickAsync(q("btn-room-apply"));
    await deliver();
    expect(e.eq).toBe(true);
    expect(e.conv).toBe(false);
    expect(e.params).toEqual(before.params);
    expect(e.ir).toBeNull();
    expect(e.library.size).toBe(0);
    expect(useToolsStore.getState().room.appliedDetailed).toBeNull();
    expect(e.sent.some((m) => m.type === "apply_measurement")).toBe(true);
    await clickAsync(q("btn-room-undo"));
    await deliver();
    expect(heard()).toEqual(before);
  });

  it("az Egyszerű alkalmazása és visszavonása a Convolverhez nem nyúl (az üzenetek a korábbiak)", async () => {
    await measure();
    act(() => useToolsStore.getState().applyRoomCorrection(-2));
    act(() => useToolsStore.getState().undoRoomCorrection());
    for (const t of ["set_convolver", "set_module_convolver", "ir_select", "clear_ir", "ir_delete", "set_conv_compare"])
      expect(sentTypes()).not.toContain(t);
  });

  it("mentés profilként: szűrőprofil a mérés szobai céljával; utána a visszavonás a fájlt megtartja", async () => {
    await computed();
    await clickAsync(q("btn-room-apply"));
    await deliver();
    const { saveDetailedRoomAsProfile } = await import("@/dsp/importApply");
    const name = saveDetailedRoomAsProfile("Nappali", useToolsStore.getState().room.appliedDetailed!);
    const p = useDspStore.getState().presetsDoc.presets[name]!;
    expect(p.kind).toBe("ir");
    expect(p.ir).toMatchObject({ id: DET_ID, sr: 192000, ch: 2, frames: 131072 });
    expect(p.target).toMatchObject({ kind: "room" });
    expect(roomAppliedKey(useToolsStore.getState().room)).toContain(DET_ID);
    act(() => useToolsStore.getState().undoRoomCorrection());
    await deliver();
    expect(e.library.has(DET_ID)).toBe(true); // a profil hivatkozik rá
    expect(e.conv).toBe(false);
  });
});

describe("Részletes korrekció: „Hallgasd meg”", () => {
  it("három állás; a próba végén a lánc az eredeti, és a tárban nem marad fájl", async () => {
    const before = heard();
    await computed();
    await clickAsync(q("btn-res-listen-simple"));
    await deliver();
    expect(heard()).toMatchObject({ eq: false, conv: true, convCompare: 0, ir: SIM_ID });
    expect(e.params).toMatchObject({ autogain: 0, irWidth: 100 });
    expect(q("btn-res-listen-simple")!.getAttribute("aria-pressed")).toBe("true");
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    expect(heard()).toMatchObject({ conv: true, convCompare: 0, ir: DET_ID });
    // Az Eredeti ugyanazon a szűrőn, a motor A/B kapcsolójával: nincs újratöltés
    const loads = () => e.sent.filter((m) => m.type === "ir_select").length;
    const n = loads();
    await clickAsync(q("btn-res-listen-original"));
    await deliver();
    expect(heard()).toMatchObject({ conv: true, convCompare: 1, ir: DET_ID });
    expect(loads()).toBe(n);
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    expect(heard()).toMatchObject({ convCompare: 0, ir: DET_ID });
    expect(loads()).toBe(n);
    expect(useToolsStore.getState().room.applied).toBe(false);
    await clickAsync(q("btn-res-listen-end"));
    await deliver();
    expect(heard()).toEqual(before);
    expect(e.library.size).toBe(0);
    expect(localStorage.getItem(TRIAL_STORAGE_KEY)).toBeNull();
    expect(useDspStore.getState().convolver).toEqual(USER_CONV);
  });

  it("az alkalmazott Részletes a próba után is szól, a fájlja megmarad", async () => {
    await computed();
    await clickAsync(q("btn-room-apply"));
    await deliver();
    const applied = heard();
    await clickAsync(q("btn-res-listen-original"));
    await deliver();
    await clickAsync(q("btn-res-listen-end"));
    await deliver();
    expect(heard()).toEqual(applied);
    expect([...e.library.keys()]).toEqual([DET_ID]);
  });

  it("a próba véget ér, ha mérés indul, elhagyják az oldalt, vagy megváltozik a mérés", async () => {
    const before = heard();
    const start = async () => {
      await clickAsync(q("btn-res-listen-detailed"));
      await deliver();
      expect(e.ir).toBe(DET_ID);
    };
    await computed();
    await start();
    e.sent.length = 0;
    act(() => useToolsStore.getState().startMeasurement({ verify: true }));
    // Előbb áll vissza teljesen a lánc, csak utána indul a mérés
    expect(sentTypes()).not.toContain("start_measurement");
    await deliver();
    expect(sentTypes().indexOf("start_measurement")).toBe(sentTypes().length - 1);
    expect(heard()).toEqual(before);
    act(() => useToolsStore.setState({ room: { ...useToolsStore.getState().room, sweepRunning: false } }));

    await start();
    click(q("btn-meas-page-analysis"));
    await deliver();
    expect(heard()).toEqual(before);
    click(q("btn-meas-page-result"));

    await start();
    act(() => useToolsStore.getState().updateRoomTune({ trebleDb: -1 }, false));
    await deliver();
    expect(heard()).toEqual(before);
    expect(e.library.size).toBe(0);
  });

  it("megszakadt próba (elveszett kapcsolat): az új csatlakozás első állapota után áll helyre", async () => {
    const before = heard();
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    act(() => {
      convolverDisconnected();
      useDetailedStore.getState().onDisconnected();
    });
    expect(useDetailedStore.getState().listening).toBeNull();
    expect(engine()).not.toEqual(before);
    // Új lapbetöltés ugyanabban az ablakban
    act(() => resetDetailedForTests());
    e.out.push({
      type: "state", modules: { eq: 0, convolver: 1 }, convolver: { ...e.params },
      ir: { id: DET_ID, name: "x", sr: 192000, channels: 2, frames: 131072 },
    });
    await deliver();
    expect(heard()).toEqual(before);
    expect(e.library.size).toBe(0);
    expect(localStorage.getItem(TRIAL_STORAGE_KEY)).toBeNull();
  });

  it("másik, még élő ablak próbájához nem nyúl; ha az már nem él, visszaállítja", async () => {
    vi.useFakeTimers({ toFake: ["setTimeout", "clearTimeout", "setInterval", "clearInterval"] });
    const before = heard();
    const rec = {
      v: 1, owner: "masik-ablak", beat: 1, eqOn: true, eqCompare: false,
      conv: { on: false, compare: false, params: USER_CONV, ir: null }, ids: [DET_ID], names: ["x"],
    };
    localStorage.setItem(TRIAL_STORAGE_KEY, JSON.stringify(rec));
    Object.assign(e, { eq: false, conv: true, ir: DET_ID });
    e.params = { ...e.params, irWidth: 100, autogain: 0 };
    e.library.set(DET_ID, "x");
    const state = { type: "state", modules: { eq: 0, convolver: 1 }, convolver: { ...e.params }, ir: { id: DET_ID, name: "x", sr: 192000, channels: 2, frames: 1 } };
    e.out.push(state);
    await deliver();
    localStorage.setItem(TRIAL_STORAGE_KEY, JSON.stringify({ ...rec, beat: 2 })); // a másik ablak él
    act(() => void vi.advanceTimersByTime(TRIAL_ORPHAN_MS + 10));
    expect(e.ir).toBe(DET_ID);
    act(() => useDetailedStore.getState().onDisconnected());
    e.out.push(state);
    await deliver();
    act(() => void vi.advanceTimersByTime(TRIAL_ORPHAN_MS + 10));
    await deliver();
    await act(async () => void vi.advanceTimersByTime(10)); // a végleges beállítás a visszajelzés után
    await deliver();
    expect(heard()).toEqual(before);
    expect(e.library.size).toBe(0);
  });

  it("ha közben más állítja át a láncot, az övé marad; a próba csak a nyomait takarítja el", async () => {
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    // A felhasználó maga kapcsolja be az EQ-t
    act(() => useDspStore.getState().setModuleEnabled("eq", true));
    await deliver();
    expect(useDetailedStore.getState().listening).toBeNull();
    expect(e.eq).toBe(true);
    expect(e.conv).toBe(false);
    expect(e.params).toMatchObject({ irWidth: 80, autogain: 1 });
    expect(e.library.size).toBe(0);
  });

  it("ha a szűrőfájl nem készül el, a lánc nem változik, és kiírja a hibát", async () => {
    const before = heard();
    await computed();
    e.answerSaves = false;
    await clickAsync(q("btn-res-listen-simple"));
    e.out.push({ type: "measurement_error", step_id: "ir_save", error: "IR_STORE_FAILED", point_id: 0, channel: "both", variant: "simple", message: "" });
    await deliver();
    expect(q("res-listen-note")!.textContent).toContain("nem sikerült");
    expect(heard()).toEqual(before);
    expect(useToolsStore.getState().room.irError).toBeNull();
  });

  it("új kapcsolat után a mentés előtt a felület újra kéri a számítást (a motor kliensenként őrzi)", async () => {
    await computed();
    act(() => useDetailedStore.getState().onDisconnected());
    e.sent.length = 0;
    await clickAsync(q("btn-room-apply"));
    await deliver();
    expect(sentTypes().indexOf("analysis_request")).toBeLessThan(sentTypes().indexOf("measurement_ir_save"));
    expect(sentTypes()).toContain("analysis_request");
    expect(e.ir).toBe(DET_ID);
  });
});

describe("Hallásvédelem: szűrőváltás közben semmi nem hangosabb a két végállapotnál", () => {
  const USER = "aaaabbbbccccdddd";
  /** A felhasználó szűrője (`level`: a nyers szintje; `null`: nincs betöltve), a hozzá tartozó beállítás, az EQ szintje. */
  interface Case {
    name: string;
    level: number | null;
    on: boolean;
    p: Partial<ConvolverParams>;
    eqDb?: number;
    auto?: number;
  }
  const cases: Case[] = [
    { name: "hangos (+20 dB) szűrő automatikus szinttel", level: 20, on: true, p: { autogain: true, outputGain: 0 } },
    { name: "hangos (+20 dB) szűrő −20 dB-re halkítva", level: 20, on: true, p: { autogain: false, outputGain: -20 } },
    { name: "halk (−20 dB) szűrő +20 dB-re erősítve", level: -20, on: true, p: { autogain: false, outputGain: 20 } },
    { name: "hangos (+20 dB) szűrő betöltve, de kikapcsolva", level: 20, on: false, p: { autogain: false, outputGain: 0 } },
    { name: "halk szűrő +20 dB erősítéssel, kikapcsolva", level: -20, on: false, p: { autogain: false, outputGain: 20 } },
    { name: "nincs betöltött szűrő, az EQ −10 dB", level: null, on: false, p: { autogain: true }, eqDb: -10 },
    { name: "hangos szűrő kikapcsolva, az EQ −10 dB", level: 20, on: false, p: { autogain: false }, eqDb: -10 },
    { name: "0-s szélesség", level: -12, on: true, p: { autogain: false, irWidth: 0 } },
    { name: "200-as szélesség", level: -8, on: true, p: { autogain: false, irWidth: 200 } },
    { name: "automatikus szinttel is halk (−15 dB) szűrő, 0-s szélesség", level: 5, auto: -15, on: true, p: { autogain: true, irWidth: 0 } },
  ];
  const setUser = (c: Case) => {
    const params: ConvolverParams = { irWidth: 100, dry: -100, wet: 0, inputGain: 0, outputGain: 0, autogain: false, ...c.p };
    if (c.level !== null) {
      e.library.set(USER, "Sajat");
      e.level.set(USER, c.level);
    }
    if (c.auto !== undefined) e.autoLevel.set(USER, c.auto);
    const id = c.level === null ? null : USER;
    Object.assign(e, { ir: id, conv: c.on, eq: !c.on, eqDb: c.eqDb ?? 0 });
    e.params = { ...(params as unknown as Record<string, number>), autogain: params.autogain ? 1 : 0 };
    act(() =>
      useDspStore.setState({
        ir: id ? { id, name: "Sajat", sr: 48000, channels: 2, frames: 10 } : null,
        presetsDoc: readPresetsDocForTests(USER),
        convolver: params,
        modules: { ...useDspStore.getState().modules, eq: !c.on, convolver: c.on },
      })
    );
  };  /** Egy művelet: közben egyetlen üzenet után sem szólhat hangosabban a két végállapotnál (+1 dB). */
  const quiet = async (what: string, run: () => Promise<void> | void) => {
    const start = audible(e);
    e.loud.length = 0;
    await run();
    await deliver();
    const limit = Math.max(start, audible(e)) + 1;
    expect(Math.max(...e.loud), what).toBeLessThanOrEqual(limit);
    expect(useDetailedStore.getState().busy, what).toBe(false);
  };

  for (const c of cases) {
    it(`${c.name}: próba, váltás, befejezés, alkalmazás, Egyszerűre váltás, visszavonás`, async () => {
      setUser(c);
      const before = heard();
      await computed();
      await quiet("próba indítása", () => clickAsync(q("btn-res-listen-simple")));
      expect(e.ir).toBe(SIM_ID);
      await quiet("Egyszerű → Részletes", () => clickAsync(q("btn-res-listen-detailed")));
      expect(e.ir).toBe(DET_ID);
      expect(e.params).toMatchObject({ autogain: 0, outputGain: 0 });
      await quiet("Eredeti", () => clickAsync(q("btn-res-listen-original")));
      await quiet("próba vége", () => clickAsync(q("btn-res-listen-end")));
      expect(heard()).toEqual(before);
      await quiet("alkalmazás", () => clickAsync(q("btn-room-apply")));
      expect(e.ir).toBe(DET_ID);
      await quiet("visszavonás", () => clickAsync(q("btn-room-undo")));
      expect(heard()).toEqual(before);
      await clickAsync(q("btn-room-apply"));
      await deliver();
      click(q("btn-res-choose-simple"));
      await quiet("Részletes → Egyszerű alkalmazása", () => clickAsync(q("btn-room-apply")));
      expect(e.conv).toBe(false);
      await clickAsync(q("btn-room-undo"));
      await deliver();
      expect(heard()).toEqual(before);
      expect([...e.library.keys()]).toEqual(c.level === null ? [] : [USER]);
    });
  }

  const LISTEN = ["original", "simple", "detailed"].map((k) => `btn-res-listen-${k}`);
  const disabled = (ids: string[]) => ids.map((id) => { const el = q(id) as HTMLButtonElement; return el.disabled || el.getAttribute("aria-disabled") === "true"; });
  const pressed = () => LISTEN.map((id) => q(id)!.getAttribute("aria-pressed"));
  const irProfiles = () => Object.values(useDspStore.getState().presetsDoc.presets).filter((p) => p.kind === "ir");
  /** A felhasználó szűrőjét egyetlen profil sem használja; `inLibrary: false`: a motor tárában sincs benne. */
  const setUnsaved = (c: Case, inLibrary: boolean) => {
    setUser(c);
    act(() => useDspStore.setState({ presetsDoc: { version: 1, active: null, presets: {} } }));
    if (inLibrary) return;
    e.library.delete(USER);
    e.loadedOnly = true;
    act(() => useDspStore.setState({ ir: { id: "", name: "Sajat.wav", sr: 48000, channels: 2, frames: 10 } }));
  };

  for (const c of [cases[2]!, cases[4]!]) {
    const conv = c.on ? "szóló" : "kikapcsolt";
    it(`${conv} Convolver, profil nélküli, de a tárban lévő szűrő: próba és alkalmazás is megy, és visszaáll`, async () => {
      setUnsaved(c, true);
      const before = heard();
      await computed();
      expect(disabled(LISTEN)).toEqual([false, false, false]);
      await quiet("próba indítása", () => clickAsync(q("btn-res-listen-simple")));
      expect(e.ir).toBe(SIM_ID);
      await quiet("Egyszerű → Részletes", () => clickAsync(q("btn-res-listen-detailed")));
      await quiet("próba vége", () => clickAsync(q("btn-res-listen-end")));
      expect(heard()).toEqual(before);
      await quiet("alkalmazás", () => clickAsync(q("btn-room-apply")));
      expect(e.ir).toBe(DET_ID);
      await quiet("visszavonás", () => clickAsync(q("btn-room-undo")));
      expect(heard()).toEqual(before);
      expect([...e.library.keys()]).toEqual([USER]);
    });

    it(`${conv} Convolver, a tárban nem lévő szűrő: az akadály előre látszik, a mentés gombja megoldja`, async () => {
      setUnsaved(c, false);
      holdIrForProfile({ name: "Sajat.wav", sr: 48000, channels: [new Float32Array(10).fill(0.1), new Float32Array(10)], frames: 10 });
      const before = heard();
      await computed();
      e.sent.length = 0;
      expect(disabled([...LISTEN, "btn-room-apply", "btn-res-apply"])).toEqual([true, true, true, true, true]);
      expect(pressed()).toEqual(["false", "false", "false"]);
      expect(q("res-listen-note")!.textContent).toContain("el nem mentett szűrő");
      expect(q("room-apply-help")!.textContent).toContain("el nem mentett szűrő");
      act(() => void useDetailedStore.getState().listen("simple"));
      expect(await useDetailedStore.getState().apply()).toBe(false);
      expect(e.sent).toEqual([]);
      expect(localStorage.getItem(TRIAL_STORAGE_KEY)).toBeNull();

      await quiet("mentés", () => clickAsync(q("btn-res-listen-ir-save")));
      const id = e.ir!;
      expect(sentTypes().filter((x) => x === "AEIS" || x.startsWith("ir_"))).toEqual(["AEIS"]); // újratöltés nélkül
      expect(irProfiles().map((p) => p.ir?.id)).toEqual([id]);
      expect(heard()).toEqual({ ...before, ir: id });
      expect(q("btn-res-listen-ir-save")).toBeNull();
      expect(disabled([...LISTEN, "btn-room-apply"])).toEqual([false, false, false, false]);

      await quiet("próba indítása", () => clickAsync(q("btn-res-listen-detailed")));
      expect(e.ir).toBe(DET_ID);
      await quiet("próba vége", () => clickAsync(q("btn-res-listen-end")));
      expect(heard()).toEqual({ ...before, ir: id });
      holdIrForProfile(null);
    });
  }

  it("a tárban nem lévő szűrő, amelynek az adata itt nincs meg: a mentés helyett a Convolvert nyitja meg", async () => {
    setUnsaved(cases[2]!, false);
    holdIrForProfile(null);
    await computed();
    expect(disabled(LISTEN)).toEqual([true, true, true]);
    expect(q("btn-res-listen-ir-save")).toBeNull();
    expect(q("res-listen-note")!.textContent).toContain("másik felületről");
    click(q("btn-res-listen-ir-open"));
    expect(useDspStore.getState().selectedModule).toBe("convolver");
    expect(useAppStore.getState().activeView).toBe("sound");
  });

  it("sikertelen próba után egyik állás sincs kiemelve, a fókuszkeret sem marad rajta", async () => {
    setUser(cases[2]!);
    await computed();
    e.answerSaves = false;
    (q("btn-res-listen-original") as HTMLButtonElement).focus();
    await clickAsync(q("btn-res-listen-original"));
    e.out.push({ type: "measurement_error", step_id: "ir_save", error: "IR_STORE_FAILED", point_id: 0, channel: "both", variant: "simple", message: "" });
    await deliver();
    expect(pressed()).toEqual(["false", "false", "false"]);
    expect(q("res-listen-note")!.textContent).toContain("nem sikerült elkészíteni");
    expect(document.activeElement).toBe(q("res-listen-note"));
  });

  it("a sorrend: halkítás, kapcsoló, szűrő; a teljes beállítás csak a motor visszajelzése után", async () => {
    setUser(cases[2]!);
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    e.sent.length = 0;
    // Befejezés: a felhasználó +20 dB-e nem mehet ki, amíg a motor nem az ő szűrőjét mutatja
    act(() => void useDetailedStore.getState().endListening());
    const gains = () => e.sent.filter((m) => m.type === "set_convolver").map((m) => m.outputGain);
    expect(sentTypes()).toEqual(["ir_select"]);
    expect(gains()).toEqual([]);
    await deliver();
    expect(sentTypes().slice(0, 2)).toEqual(["ir_select", "set_convolver"]);
    expect(gains()).toEqual([20]);
    // Indítás: előbb a +20 dB vissza 0-ra, utána a szűrő
    e.sent.length = 0;
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    const order = sentTypes().filter((t) => t !== "measurement_ir_save");
    expect(order.slice(0, 2)).toEqual(["set_convolver", "ir_select"]);
    expect(gains()[0]).toBe(0);
  });

  it("ha a Convolver eddig nem szólt: előbb a szűrő, és csak a visszajelzés után a kapcsoló", async () => {
    setUser(cases[5]!);
    await computed();
    e.sent.length = 0;
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    const order = sentTypes().filter((t) => t !== "measurement_ir_save");
    expect(order.filter((t) => !t.startsWith("set_convolver"))).toEqual(["ir_select", "set_module_convolver"]);
    expect(e.params).toMatchObject({ irWidth: 100, autogain: 0, outputGain: 0 });
    e.sent.length = 0;
    await clickAsync(q("btn-res-listen-end"));
    await deliver();
    // Vissza: az EQ bekapcsolása egyetlen üzenetben kapcsolja ki a Convolvert, utána ürül a szűrő
    expect(sentTypes().filter((t) => t.startsWith("set_module"))).toEqual(["set_module_eq"]);
    expect(sentTypes().indexOf("set_module_eq")).toBeLessThan(sentTypes().indexOf("clear_ir"));
  });

  it("időtúllépés után, ha a motor mégis válaszol, a felhasználó erősítése azonnal visszaáll", async () => {
    setUser(cases[2]!);
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    const saved = switchTiming.timeoutMs;
    switchTiming.timeoutMs = 20;
    e.confirmsIr = false;
    try {
      await clickAsync(q("btn-res-listen-end"));
      await act(async () => void (await new Promise((r) => realTimeout(r, 60))));
      expect(e.params.outputGain).toBe(0);
      e.confirmsIr = true;
      e.out.push({
        type: "state", modules: { eq: 0, convolver: 1 }, convolver: { ...e.params },
        ir: { id: USER, name: "Sajat", sr: 48000, channels: 2, frames: 10 },
      });
      await deliver();
      expect(e.params.outputGain).toBe(20);
      expect(localStorage.getItem(CONV_PENDING_KEY)).toBeNull();
    } finally {
      switchTiming.timeoutMs = saved;
    }
  });

  it("ha a motorban a szűrőből nem készül konvolver, nem lesz alkalmazva, és minden az eredeti", async () => {
    setUser(cases[2]!);
    const before = heard();
    await computed();
    e.failsIr = true;
    await quiet("alkalmazás hibás szűrővel", () => clickAsync(q("btn-room-apply")));
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(q("room-detailed-error")!.textContent).toContain("nem igazolta vissza");
    expect(heard()).toEqual(before);
  });

  for (const c of [cases[0]!, cases[5]!]) {
    it(`${c.on ? "szóló" : "kikapcsolt"} Convolver: ha csak a végleges beállítás utáni építés hibázik, a csere nem sikeres, és minden az eredeti`, async () => {
      setUser(c);
      const before = heard();
      await computed();
      const saved = switchTiming.buildMs;
      switchTiming.buildMs = 200;
      e.failsLater = true;
      try {
        e.loud.length = 0;
        await clickAsync(q("btn-room-apply"));
        await deliver();
        await act(async () => void (await new Promise((r) => realTimeout(r, 300)))); // a visszaállítás építési ideje is letelik
        await deliver();
        // A hiba jelzéséig a motor a nyers jelet adja (0 dB): az EQ-s állapotnál ez lehet hangosabb, a nyers jelnél semmi
        expect(Math.max(...e.loud)).toBeLessThanOrEqual(0.01);
        expect(useDetailedStore.getState().busy).toBe(false);
        expect(useToolsStore.getState().room.applied).toBe(false);
        expect(q("room-detailed-error")).not.toBeNull();
        expect(heard()).toEqual(before);
      } finally {
        switchTiming.buildMs = saved;
      }
    });
  }

  it("a csere eredménye: hiba nélkül igaz, későn jelzett hibánál, másik cserénél hamis; a kapcsolat elvesztésekor a szűrő marad", async () => {
    const saved = switchTiming.buildMs;
    switchTiming.buildMs = 100;
    const run = async (during: () => void): Promise<boolean> => {
      setUser(cases[5]!);
      e.library.set(DET_ID, "Reszletes");
      e.failsIr = false;
      let got: boolean | undefined;
      void switchConvolver({ params: NEUTRAL_CONVOLVER, irId: DET_ID, on: true, ours: true }).then((ok) => (got = ok));
      await deliver();
      expect(e.conv).toBe(true); // a végleges beállítás kiment, az eredmény még nem ismert
      if (!e.failsLater) expect(got).toBeUndefined();
      act(during);
      await act(async () => void (await new Promise((r) => realTimeout(r, 150))));
      return got!;
    };
    try {
      expect(await run(() => {})).toBe(true);
      expect(await run(() => convolverDisconnected())).toBe(true);
      expect(await run(() => void switchConvolver({ params: NEUTRAL_CONVOLVER, irId: null, on: false, ours: false }))).toBe(false);
      e.failsLater = true;
      expect(await run(() => {})).toBe(false);
    } finally {
      switchTiming.buildMs = saved;
    }
  });

  it("ha a felhasználó szűrője közben eltűnt a tárból, nem vár, és a mi szűrőnkre nem kerül a +20 dB", async () => {
    setUser(cases[2]!);
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    e.library.delete(USER);
    e.loud.length = 0;
    await clickAsync(q("btn-res-listen-end"));
    await deliver();
    expect(useDetailedStore.getState().busy).toBe(false);
    expect(Math.max(...e.loud)).toBeLessThanOrEqual(0);
    expect(e.params.outputGain).toBe(0);
    expect(useDspStore.getState().modules.convolver).toBe(e.conv);
  });

  it("ha a motor nem igazolja vissza a szűrőt, a halkabb beállítás marad, és kiírja a hibát", async () => {
    setUser(cases[2]!);
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    const saved = switchTiming.timeoutMs;
    switchTiming.timeoutMs = 20;
    e.confirmsIr = false;
    try {
      await clickAsync(q("btn-res-listen-end"));
      await act(async () => void (await new Promise((r) => realTimeout(r, 60))));
      await deliver();
      expect(e.params.outputGain).toBe(0); // a +20 dB nem ment ki
      expect(q("res-listen-note")!.textContent).toContain("a halkabb beállítás maradt");
      expect(localStorage.getItem(CONV_PENDING_KEY)).not.toBeNull();
      // Új lapbetöltés: a motor már a felhasználó szűrőjét mutatja, a hozzá tartozó erősítés most mehet ki
      e.confirmsIr = true;
      act(() => resetDetailedForTests());
      e.out.push({
        type: "state", modules: { eq: 0, convolver: 1 }, convolver: { ...e.params },
        ir: { id: USER, name: "Sajat", sr: 48000, channels: 2, frames: 10 },
      });
      await deliver();
      expect(e.params.outputGain).toBe(20);
      expect(localStorage.getItem(CONV_PENDING_KEY)).toBeNull();
    } finally {
      switchTiming.timeoutMs = saved;
    }
  });

  it("ha a próba közben más ablak tölt be szűrőt, a felhasználó +20 dB-e nem kerül rá", async () => {
    setUser(cases[2]!);
    await computed();
    await clickAsync(q("btn-res-listen-detailed"));
    await deliver();
    const OTHER = "1111222233334444";
    e.library.set(OTHER, "Mas");
    e.ir = OTHER;
    e.out.push({
      type: "state", modules: { eq: 0, convolver: 1 }, convolver: { ...e.params },
      ir: { id: OTHER, name: "Mas", sr: 48000, channels: 2, frames: 10 },
    });
    await deliver();
    expect(useDetailedStore.getState().listening).toBeNull();
    expect(e.ir).toBe(OTHER);
    expect(e.params.outputGain).toBe(0);
  });
  it("alkalmazásnál, ha nincs visszajelzés, nem lesz „alkalmazva”", async () => {
    setUser(cases[0]!);
    await computed();
    const saved = switchTiming.timeoutMs;
    switchTiming.timeoutMs = 20;
    e.confirmsIr = false;
    try {
      await clickAsync(q("btn-room-apply"));
      await deliver();
      await act(async () => void (await new Promise((r) => realTimeout(r, 120))));
      expect(useToolsStore.getState().room.applied).toBe(false);
      expect(q("room-detailed-error")!.textContent).toContain("nem igazolta vissza");
      expect(Math.max(...e.loud)).toBeLessThanOrEqual(1);
    } finally {
      switchTiming.timeoutMs = saved;
    }
  });
});

describe("Részletes korrekció: védett sáv és kihagyott kioltás", () => {
  const zone = { lo_hz: 43.02, hi_hz: 57.61, line_hz: 50, reason: "hum" };
  it("az óvatossági lista a kiválasztott kártyáé; ismeretlen okú sáv is látszik", async () => {
    e.fixture = JSON.stringify({ ...JSON.parse(FIX3), detailed: payload(FIX3, { guard_zones: [zone], skipped_dips: [90.2] }) });
    await measure(result(3, { guard_zones: [zone, { lo_hz: 200, hi_hz: 220, reason: "mas" }], skipped_dips: [41], skipped_dips_left: [42] }));
    renderMeasure(root);
    expect(q("res-caution")!.textContent).toContain("43–58 Hz: itt zúgás (hálózati brumm) is van");
    expect(q("res-caution")!.textContent).toContain("Ott nem javítottunk.");
    expect(q("res-caution")!.textContent).toContain("200–220 Hz: itt a mérés nem megbízható");
    expect(q("res-caution-dips")!.textContent).toContain("41 Hz körül");
    await clickAsync(q("btn-res-det-compute"));
    await deliver();
    expect(q("res-caution")!.textContent).toContain("a szomszédos hangokhoz igazodtunk");
    expect(q("res-caution-dips")!.textContent).toContain("90 Hz körül");
  });

  it("védett sáv és kioltás nélkül nincs lista és nincs réteg", async () => {
    await measure();
    renderMeasure(root);
    expect(q("res-caution")).toBeNull();
    expect(guardLayer([], "x")).toBeUndefined();
  });

  it("a sáv a grafikonon a frekvenciája szerint, a látható tartományra vágva rajzolódik, felirattal", () => {
    const rects: number[][] = [];
    const texts: string[] = [];
    const ctx = {
      save() {}, restore() {},
      fillRect: (...a: number[]) => rects.push(a),
      fillText: (s: string) => texts.push(s),
    } as unknown as CanvasRenderingContext2D;
    guardLayer([zone, { lo_hz: 5, hi_hz: 10 }], "zúgás")!.under!(ctx, {
      plot: { l: 10, t: 0, w: 100, h: 50 },
      xOf: (f: number) => 10 + (100 * Math.log(f / 20)) / Math.log(1000),
      yOf: (v: number) => v,
      domain: [20, 20000],
      yRange: [-10, 10],
      colors: { text: "gray", ui: {} } as never,
    });
    expect(rects.length).toBe(1);
    expect(rects[0]![0]).toBeCloseTo(10 + (100 * Math.log(43.02 / 20)) / Math.log(1000), 6);
    expect(rects[0]![2]).toBeCloseTo((100 * Math.log(57.61 / 43.02)) / Math.log(1000), 6);
    expect(texts).toEqual(["zúgás"]);
  });
});

describe("P15: a profilválasztó és az állapotsor azt mondja, ami szól", () => {
  const USER = "aaaabbbbccccdddd";
  let host: HTMLDivElement;
  let sound: Root;
  const s = <T extends HTMLElement>(id: string) =>
    host.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
  const select = () => s<HTMLButtonElement>("select-preset")!;
  const shown = () => select().querySelector(".aq-profile-trigger-text")?.textContent ?? select().textContent;
  const note = () => s("sound-status-profile-note")?.textContent ?? "";
  const doc = () => useDspStore.getState().presetsDoc;
  const pick = (name: string) => {
    act(() => {
      select().click();
    });
    act(() => {
      const opt = [...document.querySelectorAll<HTMLElement>('[role="option"]')].find(
        (o) => o.dataset.presetName === name
      );
      opt?.click();
    });
  };
  const dialogButton = (text: string) =>
    [...document.querySelectorAll<HTMLButtonElement>('[role="alertdialog"] button, [role="dialog"] button')].find((b) => b.textContent === text);
  const state = (): Msg => ({
    type: "state", reason: "full", modules: { eq: e.eq ? 1 : 0, convolver: e.conv ? 1 : 0 }, convolver: { ...e.params },
    ir: { id: e.ir, name: "Szobakorrekció, részletes", sr: 192000, channels: 2, frames: 131072 },
  });

  /** A „Sajat” szűrőprofil szól, majd a Részletes korrekció kerül a helyére. */
  const applied = async () => {
    e.library.set(USER, "Sajat");
    e.level.set(USER, 0);
    Object.assign(e, { ir: USER, conv: true, eq: false });
    act(() =>
      useDspStore.setState({
        ir: { id: USER, name: "Sajat", sr: 48000, channels: 2, frames: 10 },
        presetsDoc: { ...readPresetsDocForTests(USER), active: "Sajat" },
        modules: { ...useDspStore.getState().modules, eq: false, convolver: true },
      })
    );
    host = document.createElement("div");
    document.body.appendChild(host);
    sound = createRoot(host);
    act(() => sound.render(<><ProfileToolbar /><SoundStatusRow /></>));
    expect(shown()).toBe("Sajat");
    expect(note()).toBe(""); // szűrőprofilba semmi nem mentődik magától: nem is állítja
    await computed();
    await clickAsync(q("btn-room-apply"));
    await deliver();
    expect(e.ir).toBe(DET_ID);
  };
  const expectModified = () => {
    expect(shown()).toBe("(módosítva) Sajat");
    expect(s("sound-status-profile")!.textContent).toContain("(módosítva) Sajat");
    expect(note()).toBe("a szóló szűrő nincs profilba mentve");
    expect(s("btn-preset-save-playing")).not.toBeNull();
  };
  afterEach(() => {
    act(() => sound.unmount());
    host.remove();
  });

  it("alkalmazás és újraindítás után is kimondja; a régi profilba semmi nem íródik", async () => {
    const before = readPresetsDocForTests(USER).presets;
    await applied();
    expectModified();
    // A most választott cél sem a régi profilé
    act(() => useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_warm"));
    expect(doc().presets).toEqual(before);
    act(() => useDspStore.getState().resetEngineState());
    e.out.push(state());
    await deliver();
    expectModified();
    expect(doc().presets).toEqual(before);
    expect(sentTypes()).not.toContain("save_presets");
  });

  it("a profil újraválasztása előbb kérdez; elvetve marad a korrekció, elfogadva a profil szűrője szól", async () => {
    await applied();
    e.sent.length = 0;
    pick("Sajat");
    expect(sentTypes()).not.toContain("ir_select");
    expect(document.querySelector('[role="alertdialog"]')!.textContent).toContain("nincs profilba mentve");
    click(dialogButton("Mégse")!);
    await deliver();
    expect(e.ir).toBe(DET_ID);
    expectModified();
    pick("Sajat");
    click(dialogButton("Profil betöltése")!);
    await deliver();
    expect(e.ir).toBe(USER);
    expect(shown()).toBe("Sajat");
    expect(s("btn-preset-save-playing")).toBeNull();
  });

  it("visszavonás után újra a profil szól, a jelzés eltűnik", async () => {
    await applied();
    await clickAsync(q("btn-room-undo"));
    await deliver();
    expect(e.ir).toBe(USER);
    expect(shown()).toBe("Sajat");
    expect(note()).toBe("");
  });

  it("a mentés új profilt készít, a régi tartalma marad", async () => {
    const before = readPresetsDocForTests(USER).presets.Sajat;
    await applied();
    click(s("btn-preset-save-playing")!);
    const input = document.querySelector<HTMLInputElement>('[role="dialog"] input')!;
    expect(input.value).toBe("Szobakorrekció, részletes");
    act(() => input.closest("form")!.requestSubmit());
    await deliver();
    expect(doc().presets.Sajat).toEqual(before);
    expect(doc().active).toBe("Szobakorrekció, részletes");
    expect(doc().presets["Szobakorrekció, részletes"]!.ir!.id).toBe(DET_ID);
    expect(shown()).toBe("Szobakorrekció, részletes");
    // A régi profil most már kérdés nélkül betölthető: a korrekció megmarad a sajátjában
    pick("Sajat");
    expect(document.querySelector('[role="alertdialog"]')).toBeNull();
    await deliver();
    expect(e.ir).toBe(USER);
  });

  it("a döntés szűrőnél: azonosító, annak hiányában név és méret; zóna szerkesztésekor nincs jelzés", async () => {
    await applied();
    const base = useDspStore.getState();
    const ir = { id: "", name: "Sajat", sr: 48000, channels: 2, frames: 10 };
    expect(profileMismatch({ ...base, ir })).toBeNull();
    expect(profileMismatch({ ...base, ir: { ...ir, frames: 11 } })).toEqual({ playing: "ir", owner: null, unsaved: true });
    expect(profileMismatch({ ...base, editZone: 1 })).toBeNull();
  });
});

describe("P15: rendes profilváltásnál nincs téves jelzés és kérdés", () => {
  const band = (freq: number) => ({ type: 1, mode: 0, slope: 0, freq, gain: 3, q: 1, width: 1 });
  const FILTER = { id: "1111222233334444", name: "idegen.wav", sr: 48000, channels: 2, frames: 99 };
  const presets = {
    Eq: { kind: "manual" as const, bands: [band(100)], preamp: 0 },
    Eq2: { kind: "manual" as const, bands: [band(500)], preamp: -2 },
    Szuro: { kind: "ir" as const, bands: [], preamp: 0, ir: { id: "aaaabbbbccccdddd", name: "sajat.wav", sr: 48000, ch: 2, frames: 10 } },
  };
  const OWN = { id: "aaaabbbbccccdddd", name: "sajat.wav", sr: 48000, channels: 2, frames: 10 };
  type Row = [nev: string, active: string | null, eq: boolean, conv: boolean, ir: typeof FILTER | null, bands: ReturnType<typeof band>[], vart: "nincs" | "jelez" | "kerdez"];
  const rows: Row[] = [
    ["EQ-profil, bekapcsolt EQ", "Eq", true, false, null, [band(100)], "nincs"],
    ["EQ-profil, bekapcsolt EQ, még nem mentett sávmozgatás", "Eq", true, false, null, [band(120)], "nincs"],
    ["EQ-profil, bekapcsolt EQ, betöltött, de kikapcsolt szűrő", "Eq", true, false, FILTER, [band(100)], "nincs"],
    ["EQ-profil, kikapcsolt EQ, betöltött, de kikapcsolt szűrő", "Eq", false, false, FILTER, [band(100)], "nincs"],
    ["EQ-profil, EQ és Convolver egyszerre", "Eq", true, true, FILTER, [band(100)], "nincs"],
    ["profil nélküli indulás, semmi nem szól", null, false, false, null, [], "nincs"],
    ["profil nélküli indulás, szűrő szól", null, false, true, FILTER, [], "nincs"],
    ["az aktív profil már nem létezik", "Torolt", true, false, null, [band(100)], "nincs"],
    ["szűrőprofil, a saját szűrője szól", "Szuro", false, true, OWN, [band(100)], "nincs"],
    ["szűrőprofil, minden kikapcsolva", "Szuro", false, false, OWN, [band(100)], "nincs"],
    ["szűrőprofil, az EQ szól egy mentett profil sávjaival", "Szuro", true, false, OWN, [band(500)], "jelez"],
    ["szűrőprofil, az EQ be van kapcsolva, de nincs sáv", "Szuro", true, false, OWN, [], "jelez"],
    ["EQ-profil, de egy másik profil szűrője szól", "Eq", false, true, OWN, [band(100)], "jelez"],
    ["szűrőprofil, az EQ szól nem mentett sávokkal", "Szuro", true, false, OWN, [band(77)], "kerdez"],
    ["EQ-profil, de nem mentett szűrő szól", "Eq", false, true, FILTER, [band(100)], "kerdez"],
  ];
  for (const [nev, active, eq, conv, ir, bands, vart] of rows) {
    it(`${nev}: ${vart}`, () => {
      const cur = useDspStore.getState();
      act(() =>
        useDspStore.setState({ presetsDoc: { version: 1, active, presets }, modules: { ...cur.modules, eq, convolver: conv }, ir, bands, bandsR: [], eqSplit: false })
      );
      const m = profileMismatch(useDspStore.getState());
      expect(m === null ? "nincs" : m.unsaved ? "kerdez" : "jelez").toBe(vart);

      act(() => root.render(<ProfileToolbar />));
      const select = q("select-preset") as HTMLButtonElement;
      expect(select.textContent!.includes("(módosítva)")).toBe(vart !== "nincs");
      expect(q("btn-preset-save-playing") !== null).toBe(vart === "kerdez");
      // Egy másik profil kiválasztása: kérdés csak akkor, ha tényleg elveszne valami
      act(() => {
        select.click();
      });
      act(() => {
        const opt = [...document.querySelectorAll<HTMLElement>('[role="option"]')].find(
          (o) => o.dataset.presetName === "Eq2"
        );
        opt?.click();
      });
      expect(document.querySelector('[role="alertdialog"]') !== null).toBe(vart === "kerdez");
      expect(useDspStore.getState().presetsDoc.active).toBe(vart === "kerdez" ? active : "Eq2");
    });
  }
});
