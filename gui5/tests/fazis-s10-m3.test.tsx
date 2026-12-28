/**
 * S10-M3: kézi fázissimítás a Közös fázis nézetben (terv 5.1/M3, 6.1/1b–1e, 4.2).
 *  - az előnézet az RBJ all-pass képlete szerint (független ellenőrzés: a fázis numerikus deriváltja);
 *  - a segédvonal a sáv mért csúcsa, a beírt értékektől független;
 *  - völgyadatok; figyelmeztetések a beírt beállításra (helyes beállításnál egy sem);
 *  - a figyelmeztetések szövegében nincs szám, irány- vagy lépésszó; angolul nincs magyar;
 *  - a valódi panel: caps-kapu, semleges új szakasz, küldés csak elengedéskor, zónás mód, nincs javaslat;
 *  - profil: mentéskor a mező, betöltéskor `set_phase_smooth` (hiányzó mező → ki, 0 szakasz); state-feldolgozás.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisExcessCommonResult, ClientMessage, MeasurementPointSummary } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import { EXCESS_COMMON_CAP, excessCommonKey, excessCommonRequest, type ExcessCommonEntry } from "@/dsp/excessCommon";
import {
  addedGdMs,
  allpassGdMs,
  evaluatePhaseSmooth,
  helperLineMs,
  PHASE_SMOOTH_CAP,
  phaseValleys,
  previewGdMs,
  profilePhaseSmooth,
  psBand,
  type PhaseSmoothSection,
} from "@/dsp/phaseSmooth";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { previewSeries } from "@/views/measure/CommonPhaseView";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { PS_WARN_KEYS } from "@/views/measure/PhaseSmoothPanel";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

const SR = 48000;

/** 96 pont/oktáv, 10 Hz – 20 kHz (mint a motor rácsa). */
function grid(): number[] {
  const out: number[] = [];
  for (let i = 0; ; i++) {
    const f = 10 * Math.pow(2, i / 96);
    if (f > 20000) break;
    out.push(f);
  }
  return out;
}

/**
 * Szintetikus mérés: a mért közös csoportkésés C − ap(f), ahol ap egy 40 Hz-es, Q = 2 all-pass. Erre a „helyes”
 * beállítás éppen ez a szakasz: az előnézet vízszintes, és a sáv tetején (300 Hz) az ap már 0,1 ms alatt van.
 */
const GOOD: PhaseSmoothSection = { f0: 40, q: 2 };
function fixture(over: Partial<AnalysisExcessCommonResult> = {}): AnalysisExcessCommonResult {
  const freq = grid();
  const ap = addedGdMs(freq, [GOOD], SR);
  const n = freq.length;
  return {
    type: "analysis_result",
    kind: "excess_common",
    point_id: -1,
    channel: "left",
    sr: SR,
    freq,
    excess_gd_ms: ap.map((a) => 40 - a),
    excess_deg: new Array(n).fill(0),
    spread_deg: new Array(n).fill(5),
    coherence: new Array(n).fill(0.98),
    correctable: [[30, 60]],
    point_ids: [1, 2, 3, 4],
    loo_ok: true,
    dip_bands: [],
    raw_correctable: [[30, 60]],
    loo_fail_ids: [],
    ...over,
  };
}
const BAND = psBand(30, 500)!;

describe("S10-M3: előnézet és segédvonal", () => {
  it("az all-pass csoportkésése a fázis numerikus deriváltjával egyezik (RBJ, mint a motor)", () => {
    // Független számolás: H(e^jw) fázisa komplex kiértékeléssel, középponti differencia
    const phase = (f: number, f0: number, q: number) => {
      const w0 = (2 * Math.PI * f0) / SR;
      const al = Math.sin(w0) / (2 * q);
      const a1 = (-2 * Math.cos(w0)) / (1 + al);
      const a2 = (1 - al) / (1 + al);
      const w = (2 * Math.PI * f) / SR;
      const re = (c0: number, c1: number, c2: number) => c0 + c1 * Math.cos(w) + c2 * Math.cos(2 * w);
      const im = (c1: number, c2: number) => -c1 * Math.sin(w) - c2 * Math.sin(2 * w);
      return Math.atan2(im(a1, 1), re(a2, a1, 1)) - Math.atan2(im(a1, a2), re(1, a1, a2));
    };
    for (const [f, f0, q] of [
      [50, 80, 0.7],
      [80, 80, 0.7],
      [200, 120, 2.5],
      [35, 30, 0.3],
    ] as const) {
      const h = 0.01;
      let d = phase(f + h, f0, q) - phase(f - h, f0, q);
      while (d > Math.PI) d -= 2 * Math.PI;
      while (d < -Math.PI) d += 2 * Math.PI;
      const gdNum = (-d / (2 * Math.PI * 2 * h)) * 1000;
      expect(allpassGdMs(f, f0, q, SR)).toBeCloseTo(gdNum, 4);
    }
    // Az analóg közelítés f0-n: 4Q / ω0
    expect(allpassGdMs(80, 80, 0.7, SR)).toBeCloseTo(((4 * 0.7) / (2 * Math.PI * 80)) * 1000, 1);
  });

  it("az előnézet = mért + a beírt szakaszok; az érvénytelen pont null marad", () => {
    const res = fixture();
    res.excess_gd_ms[100] = null;
    const secs = [{ f0: 100, q: 1 }];
    const pv = previewGdMs(res, secs);
    const add = addedGdMs(res.freq, secs, SR);
    expect(pv[100]).toBeNull();
    for (const i of [50, 200, 400]) expect(pv[i]).toBeCloseTo((res.excess_gd_ms[i] as number) + add[i]!, 9);
    // A más értékre más görbe
    const pv2 = previewGdMs(res, [{ f0: 150, q: 1 }]);
    expect(pv2[300]).not.toBeCloseTo(pv[300] as number, 3);
    // A grafikon sorozata a corrected (pontozott) fajta, a tartományon kívül megszakad
    const t = (k: string) => k;
    const s = previewSeries(res, pv, t, [-1, 1]);
    expect(s.kind).toBe("corrected");
    expect(s.y.every((v) => v === null || (v >= -1 && v <= 1))).toBe(true);
  });

  it("a segédvonal a sáv mért csúcsa, és független a beírt értékektől", () => {
    const res = fixture();
    const h = helperLineMs(res, BAND)!;
    let best = -Infinity;
    res.freq.forEach((f, i) => {
      if (f >= 30 && f <= 300) best = Math.max(best, res.excess_gd_ms[i] as number);
    });
    expect(h).toBe(best);
    // A szakaszok a segédvonalat nem mozdítják (a függvény nem is kapja meg őket), és 30–300 Hz-re vág
    const resPeakOutside = fixture();
    resPeakOutside.excess_gd_ms = resPeakOutside.excess_gd_ms.map((v, i) => (res.freq[i]! > 400 ? 99 : v));
    expect(helperLineMs(resPeakOutside, BAND)).toBe(best);
    expect(helperLineMs(res, null)).toBeNull();
  });

  it("völgyadatok a motor correctable sávjából: középfrekvencia, mélység, szélesség", () => {
    const res = fixture();
    const h = helperLineMs(res, BAND)!;
    const v = phaseValleys(res, BAND, h);
    expect(v).toHaveLength(1);
    expect(v[0]!.centerHz).toBeGreaterThan(38);
    expect(v[0]!.centerHz).toBeLessThan(42.5);
    expect(v[0]!.depthMs).toBeGreaterThan(20);
    expect(v[0]!.widthOct).toBeCloseTo(1, 6);
  });
});

describe("S10-M3: figyelmeztetések", () => {
  it("helyes beállításnál nincs figyelmeztetés", () => {
    const ev = evaluatePhaseSmooth(fixture(), [GOOD], BAND);
    expect(ev.warnings).toEqual([]);
    expect(ev.sectionNoValley).toEqual([false]);
  });

  it("völgy nélküli szakasz, túllógás, szórásnövekedés", () => {
    const ev = evaluatePhaseSmooth(fixture(), [GOOD, { f0: 150, q: 1 }], BAND);
    expect(ev.sectionNoValley).toEqual([false, true]);
    expect(ev.warnings).toContain("over_helper");
    // Sík mérésen bármely szakasz növeli a sávon belüli szórást
    const flat = fixture({ correctable: [[100, 200]] });
    flat.excess_gd_ms = flat.excess_gd_ms.map(() => 5);
    const ev2 = evaluatePhaseSmooth(flat, [{ f0: 150, q: 1 }], BAND);
    expect(ev2.warnings).toContain("spread_up");
    expect(ev2.warnings).toContain("over_helper");
    expect(ev2.sectionNoValley).toEqual([false]);
  });

  it("sáv fölötti és sáv alatti késés", () => {
    expect(evaluatePhaseSmooth(fixture(), [{ f0: 280, q: 0.7 }], BAND).warnings).toContain("out_high");
    expect(evaluatePhaseSmooth(fixture(), [GOOD], BAND).warnings).not.toContain("out_high");
    expect(evaluatePhaseSmooth(fixture(), [{ f0: 40, q: 0.3 }], BAND).warnings).toContain("out_low");
  });

  it("bizonytalan völgyrész és völgy nélküli mérés", () => {
    const unc = fixture({ dip_bands: [[60, 90]] });
    expect(evaluatePhaseSmooth(unc, [GOOD], BAND).warnings).toContain("uncertain");
    const looRemoved = fixture({ raw_correctable: [[30, 90]], loo_ok: false });
    expect(evaluatePhaseSmooth(looRemoved, [GOOD], BAND).warnings).toContain("uncertain");
    const none = fixture({ correctable: [] });
    expect(evaluatePhaseSmooth(none, [GOOD], BAND).warnings).toContain("no_valleys");
    // Szakasz nélkül nincs figyelmeztetés
    expect(evaluatePhaseSmooth(none, [], BAND).warnings).toEqual([]);
  });
});

describe("S10-M3: szövegek", () => {
  beforeAll(loadI18nAndRo);
  const DIRECTION = /\d|feljebb|lejjebb|magasabb|alacsonyabb|szélesebb|keskenyebb|növeld|csökkentsd|próbáld|állítsd|tedd|higher|lower|wider|narrower|increase|decrease|raise|reduce|try|move|set it|should/i;
  it("a figyelmeztetésekben nincs szám, irány vagy lépés (hu, en)", () => {
    for (const lang of ["hu", "en"]) {
      for (const key of Object.values(PS_WARN_KEYS)) {
        const s = translate(lang, key);
        expect(s, `${lang} ${key}`).not.toBe(key);
        expect(s, `${lang} ${key}`).not.toMatch(DIRECTION);
      }
    }
  });
  it("az angol szövegekben nincs magyar", () => {
    const keys = [...Object.values(PS_WARN_KEYS), "phase.smooth.title", "phase.smooth.blocked", "phase.smooth.empty",
      "phase.smooth.help.onlyDelay", "phase.smooth.help.helper", "phase.smooth.valleys.note", "phase.smooth.helper"];
    for (const k of keys) expect(translate("en", k)).not.toMatch(/[áéíóöőúüűÁÉÍÓÖŐÚÜŰ]/);
  });
});

describe("S10-M3: a valódi panel és a profil", () => {
  beforeAll(loadI18nAndRo);
  let host: HTMLDivElement;
  let root: Root;
  const byTestId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

  function putResult(res: AnalysisExcessCommonResult) {
    const ids = res.point_ids;
    act(() =>
      useToolsStore.setState((s) => ({
        room: {
          ...s.room,
          points: ids.map((id): MeasurementPointSummary => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true })),
          pointCount: ids.length,
          loadedFromFile: false,
          pointsSyncing: false,
        },
      }))
    );
    const request = excessCommonRequest("left", ids, 500);
    const entry: ExcessCommonEntry = { req: "x", request, status: "ok", result: res, error: null, at: Date.now() };
    act(() =>
      useToolsStore.setState((s) => ({
        room: { ...s.room, excessCommon: { [excessCommonKey(request)]: entry } },
      }))
    );
  }

  beforeEach(() => {
    sent.length = 0;
    localStorage.clear();
    resetMeasure("excess_common");
    useMeasureStore.setState({ commonBandHi: 500, settingsOpen: false, helpOpen: false });
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
    useDspStore.setState({
      caps: ["room_analysis", "room_phase", EXCESS_COMMON_CAP, PHASE_SMOOTH_CAP],
      phaseSmooth: { enabled: false, sections: [], blocked: null },
      phaseSmoothDraft: null,
      editZone: 0,
    });
    useSystemStore.setState({ activeModal: null });
    useToolsStore.setState((s) => ({ room: { ...s.room, result: null, analysis: {}, excessCommon: {}, sweepRunning: false } }));
    vi.stubGlobal("ResizeObserver", class { observe() {} disconnect() {} });
    vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
    vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });
  afterEach(async () => {
    await act(async () => root.unmount());
    host.remove();
    vi.restoreAllMocks();
    vi.unstubAllGlobals();
  });
  const render = () => act(() => root.render(<MeasureInspector />));
  const psMsgs = () => sent.filter((m) => (m as { type: string }).type === "set_phase_smooth");

  it("caps-kapu: régi motornál nincs Fázissimítás rész", () => {
    useDspStore.setState({ caps: ["room_analysis", "room_phase", EXCESS_COMMON_CAP] });
    putResult(fixture());
    render();
    expect(byTestId("ps-panel")).toBeNull();
    expect(byTestId("meas-sec-phase-smooth")).toBeNull();
  });

  it("új szakasz semleges alapértékkel, azonnal elküldve; gépelés csak előnézet, elengedéskor küld", () => {
    putResult(fixture());
    render();
    expect(byTestId("ps-panel")).not.toBeNull();
    // Nincs illesztő / javasló gomb, nincs pontszám vagy zöld/piros minősítés
    expect(host.querySelector('[data-testid*="fit"], [data-testid*="suggest"], [data-testid*="score"]')).toBeNull();
    expect(host.querySelector(".text-ok, .text-danger, .bg-ok, .bg-danger")).toBeNull();
    act(() => byTestId("ps-add")!.click());
    expect(psMsgs()).toEqual([{ type: "set_phase_smooth", enabled: false, sections: [{ f0: 80, q: 0.7 }] }]);
    const f0 = byTestId("ps-f0-0") as HTMLInputElement;
    // Az új szakasz mezői nem a völgy adatai (a völgy ~40 Hz)
    expect(f0.value).toBe("80");
    // Gépelés: piszkozat, nincs küldés
    const setVal = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
    act(() => {
      f0.focus();
      setVal.call(f0, "45");
      f0.dispatchEvent(new Event("input", { bubbles: true }));
    });
    expect(useDspStore.getState().phaseSmoothDraft?.sections[0]?.f0).toBe(45);
    expect(psMsgs()).toHaveLength(1);
    // Elengedés (blur): egy küldés a piszkozattal
    act(() => f0.blur());
    expect(psMsgs()).toHaveLength(2);
    expect(psMsgs()[1]).toEqual({ type: "set_phase_smooth", enabled: false, sections: [{ f0: 45, q: 0.7 }] });
    expect(useDspStore.getState().phaseSmoothDraft).toBeNull();
    // Be/ki
    act(() => byTestId("ps-toggle")!.click());
    expect(psMsgs()[2]).toEqual({ type: "set_phase_smooth", enabled: true, sections: [{ f0: 45, q: 0.7 }] });
  });

  it("figyelmeztetés a panelen völgy nélküli szakasznál; völgyadatok láthatók", () => {
    putResult(fixture());
    useDspStore.setState({ phaseSmooth: { enabled: true, sections: [{ f0: 150, q: 1 }], blocked: null } });
    render();
    expect(byTestId("ps-warn-section-0")?.textContent).toBe(translate("hu", PS_WARN_KEYS.center_no_valley));
    expect(byTestId("ps-warnings")).not.toBeNull();
    expect(byTestId("ps-valley-0")?.textContent).toContain("Hz");
  });

  it("zónás módban csak a tény, a mezők tiltva, nincs küldés", () => {
    putResult(fixture());
    useDspStore.setState({ phaseSmooth: { enabled: true, sections: [{ f0: 60, q: 1 }], blocked: "zones" } });
    render();
    expect(byTestId("ps-blocked")?.textContent).toBe(translate("hu", "phase.smooth.blocked"));
    expect((byTestId("ps-toggle") as HTMLButtonElement).disabled).toBe(true);
    expect((byTestId("ps-f0-0") as HTMLInputElement).disabled).toBe(true);
    useDspStore.getState().commitPhaseSmooth({ enabled: false, sections: [] });
    expect(psMsgs()).toHaveLength(0);
  });

  it("K30: telefonos ponttal nem kapcsolható be és nem állítható, az ok kiírva; a bekapcsolt kikapcsolható", () => {
    const setMics = (...mics: string[]) =>
      act(() =>
        useToolsStore.setState((s) => ({
          room: { ...s.room, result: { points: mics.map((mic_id, i) => ({ id: i + 1, snr_db: 40, peak_db: -6, mic_id })) } as never },
        }))
      );
    const disabled = (id: string) => {
      const el = byTestId(id) as HTMLButtonElement | HTMLInputElement;
      return el.disabled || el.getAttribute("aria-disabled") === "true";
    };
    putResult(fixture());
    useDspStore.setState({ phaseSmooth: { enabled: false, sections: [{ f0: 60, q: 1 }], blocked: null } });
    setMics("mic1", "remote:phone:d:jack");
    render();
    expect(byTestId("ps-phone")?.textContent).toBe(translate("hu", "meas.phoneMixedNotice"));
    for (const id of ["ps-toggle", "ps-add", "ps-f0-0", "ps-q-0", "ps-remove-0"]) expect(disabled(id)).toBe(true);
    // Az elemzés nézhető marad
    expect(byTestId("ps-valley-0")?.textContent).toContain("Hz");
    act(() => byTestId("ps-toggle")!.click());
    expect(psMsgs()).toHaveLength(0);

    // Már bekapcsolt simítás: csak a kikapcsolás megy
    act(() => useDspStore.setState({ phaseSmooth: { enabled: true, sections: [{ f0: 60, q: 1 }], blocked: null } }));
    expect(disabled("ps-toggle")).toBe(false);
    expect(disabled("ps-f0-0")).toBe(true);
    act(() => byTestId("ps-toggle")!.click());
    expect(psMsgs()).toEqual([{ type: "set_phase_smooth", enabled: false, sections: [{ f0: 60, q: 1 }] }]);
    expect(disabled("ps-toggle")).toBe(true);

    // A telefonos pont nélkül minden a régi
    setMics("mic1");
    expect(byTestId("ps-phone")).toBeNull();
    for (const id of ["ps-toggle", "ps-add", "ps-f0-0"]) expect(disabled(id)).toBe(false);
    act(() => byTestId("ps-toggle")!.click());
    expect(psMsgs()[1]).toEqual({ type: "set_phase_smooth", enabled: true, sections: [{ f0: 60, q: 1 }] });
  });

  it("state: a fő lánc phase_smooth mezője frissít, a hiányzó (zóna-state) megtartja", () => {
    const ingest = useDspStore.getState().ingestServerMessage;
    ingest({ type: "state", phase_smooth: { enabled: true, sections: [{ f0: 70, q: 1.2 }], blocked: null } } as never);
    expect(useDspStore.getState().phaseSmooth).toEqual({ enabled: true, sections: [{ f0: 70, q: 1.2 }], blocked: null });
    ingest({ type: "state", zone: 1 } as never);
    expect(useDspStore.getState().phaseSmooth.sections).toEqual([{ f0: 70, q: 1.2 }]);
    ingest({ type: "state", phase_smooth: { enabled: true, sections: [], blocked: "zones" } } as never);
    expect(useDspStore.getState().phaseSmooth.blocked).toBe("zones");
  });

  it("profil: mentéskor a mező (blocked nélkül), betöltéskor set_phase_smooth; hiányzó mező → ki, 0 szakasz", () => {
    useDspStore.setState({
      phaseSmooth: { enabled: true, sections: [{ f0: 63.456, q: 1.23456 }], blocked: null },
      presetsDoc: {
        version: 1,
        active: null,
        presets: {
          Regi: { kind: "manual", bands: [] },
          Uj: { kind: "manual", bands: [], phase_smooth: { enabled: 1, sections: [{ f0: 90, q: 0.9 }, { f0: 500, q: 1 }] } },
        },
      },
    });
    useDspStore.getState().savePresetAs("Mentett");
    expect(useDspStore.getState().presetsDoc.presets.Mentett!.phase_smooth).toEqual({
      enabled: true,
      sections: [{ f0: 63.46, q: 1.235 }],
    });
    sent.length = 0;
    useDspStore.getState().selectPreset("Regi");
    expect(psMsgs()).toEqual([{ type: "set_phase_smooth", enabled: false, sections: [] }]);
    sent.length = 0;
    useDspStore.getState().selectPreset("Uj");
    // A motor szabálya: igazságérték, az érvénytelen (500 Hz) szakasz kimarad
    expect(psMsgs()).toEqual([{ type: "set_phase_smooth", enabled: true, sections: [{ f0: 90, q: 0.9 }] }]);
    expect(profilePhaseSmooth("x")).toEqual({ enabled: false, sections: [] });
    // Régi motornál a profilba nem kerül mező, és betöltéskor nincs üzenet
    useDspStore.setState({ caps: [] });
    useDspStore.getState().savePresetAs("RegiMotor");
    expect(useDspStore.getState().presetsDoc.presets.RegiMotor!.phase_smooth).toBeUndefined();
    sent.length = 0;
    useDspStore.getState().selectPreset("Regi");
    expect(psMsgs()).toHaveLength(0);
  });
});
