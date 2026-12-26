/**
 * 2.1 mélynyomó-illesztés (A út, L3): komponenstesztek a valódi Mérés nézeten és tárolókon át.
 * Csak a WebSocket-küldés van kiváltva; minden üzenetforma a motor `ws_bridge.hpp`, `measurement_session.hpp` és
 * `sub_align_json.hpp` kimenete.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type {
  AnalysisSubAlignPolarityResult,
  AnalysisSubAlignResult,
  ClientMessage,
  SubAlignProposal,
} from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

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

import { levelToTarget, subAlignYRange } from "@/dsp/subAlign";
import { helpArticle } from "@/help/articles";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSubAlignStore } from "@/store/subAlignStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore, visiblePages } from "@/views/measure/measureStore";
import { SubAlignPage } from "@/views/measure/SubAlignPage";
import { translate } from "@/i18n";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

function makeProposal(id: string, fc: number, delta: number, slope: 12 | 24 | 48 = 12): SubAlignProposal {
  const n = 20;
  return {
    id,
    crossover_hz: fc,
    sub_slope_db_per_oct: slope,
    sub_gain_delta_db: delta,
    rms_db: 1.8,
    baseline_rms_db: 3.5,
    cost: 2.0,
    energy_sum_db: Array.from({ length: n }, () => 0.5),
    band_worst_db: Array.from({ length: n }, () => -4.0),
    band_best_db: Array.from({ length: n }, () => 2.5),
  };
}

function makeSubAlignResult(opts: {
  req?: string;
  maxHz?: number;
  spkHz?: number;
  noBetter?: boolean;
  cutoffAbove?: boolean;
  proposals?: SubAlignProposal[];
} = {}): AnalysisSubAlignResult {
  const n = 20;
  const freq = Array.from({ length: n }, (_, i) => 20 * Math.pow(250 / 20, i / (n - 1)));
  return {
    type: "analysis_result",
    kind: "sub_align",
    point_id: 0,
    channel: "sum",
    req: opts.req,
    max_hz: opts.maxHz ?? 70,
    speaker_low_cutoff_hz: opts.spkHz ?? 62,
    speaker_slope_db_per_oct: 18,
    speaker_steep_rolloff: true,
    estimated_sub_cutoff_hz: 95,
    eval_lo_hz: 25,
    eval_hi_hz: 160,
    baseline_rms_db: 3.5,
    no_better: opts.noBetter ?? false,
    cutoff_above_limit: opts.cutoffAbove ?? false,
    freq,
    target_db: Array.from({ length: n }, (_, i) => 2 - (2 * i) / (n - 1)),
    baseline_energy_sum_db: Array.from({ length: n }, () => -1.5),
    proposals:
      opts.proposals ??
      (opts.noBetter
        ? []
        : [
            makeProposal("recommended", 65, -3.0, 24),
            makeProposal("alt_low", 58, -2.0, 12),
            makeProposal("alt_high", 70, -1.5, 24),
          ]),
  };
}

let host: HTMLDivElement | null = null;
let root: Root | null = null;

function mountSubAlign(): HTMLElement {
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  const t = (key: string, vars?: Record<string, string | number>) => translate(useAppStore.getState().lang, key, vars);
  act(() => {
    root!.render(<SubAlignPage t={t} />);
  });
  return host;
}

function setRange(el: Element, value: number) {
  const input = el as HTMLInputElement;
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")?.set;
  act(() => {
    setter?.call(input, String(value));
    input.dispatchEvent(new Event("input", { bubbles: true }));
    input.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

beforeAll(async () => {
  await loadI18nAndRo();
});

beforeEach(() => {
  sent.length = 0;
  resetMeasure();
  useSubAlignStore.getState().resetSession();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["sub_align", "room_analysis"] });
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      inputs: [{ id: "mic-usb", name: "UMIK-1 USB" }],
      selectedMicId: "mic-usb",
      levelDb: -20,
      sweepRunning: false,
      levelCheckRunning: false,
      micPeakDb: -90,
      micHoldDb: -90,
      micAgcWarning: false,
    },
  }));
});

afterEach(() => {
  if (root) {
    act(() => root!.unmount());
    root = null;
  }
  host?.remove();
  host = null;
});

describe("2.1 mélynyomó-illesztés (L3)", () => {
  it("a Mélynyomó fül csak caps sub_align esetén látható", () => {
    expect(visiblePages([])).not.toContain("subalign");
    expect(visiblePages(["room_analysis"])).not.toContain("subalign");
    expect(visiblePages(["sub_align"])).toContain("subalign");
  });

  it("1. lépés: szűrt kimenet kérdés, meredekség-kapcsoló, mikrofon és szintpróba", () => {
    const c = mountSubAlign();
    expect(q("subalign-experimental")?.textContent).toBe("Kísérleti");
    expect(q("subalign-no-protect-note")).not.toBeNull();
    expect(q("subalign-no-change-note")).not.toBeNull();

    // Ha szűrt kimenetről kapják a jelet, a figyelmeztetés eltűnik
    click(q("subalign-hp-yes")!);
    expect(q("subalign-no-protect-note")).toBeNull();

    // Ha van ilyen kimenet, de nincs használatban, javasolja
    click(q("subalign-hp-no_has_out")!);
    expect(q("subalign-hp-suggest")).not.toBeNull();
    expect(q("subalign-no-protect-note")).not.toBeNull();

    // Meredekség-kapcsoló bekapcsolása és 48 dB/okt hozzáadása
    click(q("subalign-slope-switch-yes")!);
    expect(q("subalign-slope-options")).not.toBeNull();
    click(q("subalign-slope-opt-48")!);
    expect(useSubAlignStore.getState().availableSlopes).toEqual([12, 24, 48]);

    // Szintpróba nélkül a tovább gomb tiltott
    expect((q("subalign-s1-next") as HTMLButtonElement).disabled).toBe(true);

    // Szintpróba indítása + érvényes mic_level → tovább engedélyezve
    click(q("subalign-level-start")!);
    expect(sent.some((m) => m.type === "start_level_check")).toBe(true);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "mic_level",
        peak_db: -18.5,
        hold_db: -16.0,
      });
    });
    expect(q("subalign-level-ok")).not.toBeNull();
    expect((q("subalign-s1-next") as HTMLButtonElement).disabled).toBe(false);
  });

  it("1. lépés külön állapotok: nincs mikrofon és telefonos mikrofon", () => {
    useToolsStore.setState((prev) => ({
      room: { ...prev.room, inputs: [], selectedMicId: "" },
    }));
    const c = mountSubAlign();
    expect(q("subalign-no-mic")).not.toBeNull();
    expect((q("subalign-level-start") as HTMLButtonElement).disabled).toBe(true);

    act(() => {
      useToolsStore.setState((prev) => ({
        room: {
          ...prev.room,
          inputs: [{ id: "remote:phone1", name: "Telefon mikrofon", remote: true }],
          selectedMicId: "remote:phone1",
        },
      }));
    });
    expect(q("subalign-phone-mic")).not.toBeNull();
  });

  it("2. lépés: hangfalak mérése, alsó határ, LEVEL_CHECK_REQUIRED visszairányítás és megszakítás", () => {
    useSubAlignStore.setState({ step: 2, levelChecked: true });
    const c = mountSubAlign();
    click(q("subalign-s2-start")!);

    const startMsg = sent.find((m) => m.type === "start_measurement");
    expect(startMsg).toBeDefined();
    expect(startMsg && "sub_role" in startMsg ? startMsg.sub_role : null).toBe("mains");
    expect(startMsg && "channel" in startMsg ? startMsg.channel : null).toBe("both");

    // Megszakítás gombbal
    click(q("subalign-s2-abort")!);
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(true);
    expect(q("subalign-s2-aborted")).not.toBeNull();

    // Újraindítás + sikeres mérés
    click(q("subalign-s2-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "sub_align_measured",
        role: "mains",
        ok: true,
        snr_db: 34.2,
        peak_db: -12.1,
        speaker_low_cutoff_hz: 61.8,
        speaker_slope_db_per_oct: 18.0,
        speaker_steep_rolloff: true,
      });
    });
    expect(q("subalign-s2-cutoff")?.textContent).toContain("62 Hz");

    // LEVEL_CHECK_REQUIRED visszavisz az 1. lépésre magyarázattal
    click(q("subalign-s2-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "measuring",
        error: "LEVEL_CHECK_REQUIRED",
      });
    });
    expect(useSubAlignStore.getState().step).toBe(1);
    expect(q("subalign-level-notice")).not.toBeNull();
  });

  it("3. lépés: némítás-ellenőrzési hibák (sub_still_playing, mains_still_playing, NO_SIGNAL) és siker", () => {
    useSubAlignStore.setState({
      step: 3,
      levelChecked: true,
      mains: { snrDb: 34, peakDb: -12, speakerLowCutoffHz: 62, speakerSlopeDbPerOct: 18, speakerSteepRolloff: true },
    });
    const c = mountSubAlign();

    // 1. mains_still_playing
    click(q("subalign-s3-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "sub_align_isolation",
        error: "mains_still_playing",
        mid_drop_db: 4.2,
      });
    });
    expect(q("subalign-s3-error")?.textContent).toContain("4,2");

    // 2. sub_still_playing → felajánlja a visszalépést a 2. lépésre
    click(q("subalign-s3-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "sub_align_isolation",
        error: "sub_still_playing",
        deep_bass_diff_db: 1.1,
      });
    });
    expect(q("subalign-s3-back-mains")).not.toBeNull();

    // 3. NO_SIGNAL (lemaradt némítás-próba)
    click(q("subalign-s3-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "analysis",
        error: "NO_SIGNAL",
      });
    });
    expect(q("subalign-s3-error")).not.toBeNull();

    // 4. Sikeres mérés → tovább a 4. lépésre és analysis_request küldése
    click(q("subalign-s3-start")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "sub_align_measured",
        role: "sub",
        ok: true,
        isolation: "ok",
        snr_db: 31.0,
        peak_db: -14.0,
        mid_drop_db: 24.5,
        deep_bass_diff_db: 12.0,
      });
    });
    expect(q("subalign-s3-result")).not.toBeNull();
    click(q("subalign-s3-next")!);
    expect(useSubAlignStore.getState().step).toBe(4);
    const req = sent.find((m) => m.type === "analysis_request" && m.kind === "sub_align");
    expect(req).toBeDefined();
    expect(req && "max_hz" in req ? req.max_hz : null).toBe(70);
    // Meredekség-kapcsoló kikapcsolva → sub_slopes elhagyva
    expect(req && "sub_slopes" in req ? req.sub_slopes : undefined).toBeUndefined();
  });

  it("4. lépés: javaslatok neve (nincs Kímélő), 4 gomb meredekséggel, felső határ újrakérés, no_better és cutoff_above_limit", () => {
    useSubAlignStore.setState({
      step: 4,
      levelChecked: true,
      hasSlopeSwitch: true,
      availableSlopes: [12, 24],
      currentSlope: 12,
      mains: { snrDb: 34, peakDb: -12, speakerLowCutoffHz: 62, speakerSlopeDbPerOct: 18, speakerSteepRolloff: true },
      sub: { snrDb: 31, peakDb: -14, midDropDb: 24, deepBassDiffDb: 12 },
      analysisStatus: "ok",
      analysisResult: makeSubAlignResult({ maxHz: 70, spkHz: 62 }),
      selectedProposalId: "recommended",
    });
    const c = mountSubAlign();

    // Nevek ellenőrzése: nincs „Kímélő”
    expect(c.textContent).not.toContain("Kímélő");
    expect(q("subalign-prop-recommended")?.textContent).toContain("Ajánlott");
    expect(q("subalign-prop-alt_low")?.textContent).toContain("Mélyebb váltás");
    expect(q("subalign-prop-alt_high")?.textContent).toContain("Magasabb váltás");

    // Tekerőgombok a motor válaszából (4 gomb meredekséggel)
    expect(q("subalign-knob-crossover")?.textContent).toContain("65 Hz");
    expect(q("subalign-knob-gain")?.textContent).toContain("3,0 dB");
    expect(q("subalign-knob-phase")?.textContent).toContain("0°");
    expect(q("subalign-knob-slope")?.textContent).toContain("24 dB/okt");

    // Másik javaslat választása frissíti a gombokat
    click(q("subalign-prop-alt_low")!);
    expect(q("subalign-knob-crossover")?.textContent).toContain("58 Hz");
    expect(q("subalign-knob-slope")?.textContent).toContain("12 dB/okt");

    // Felső határ csúszka módosítása új sub_align kérést küld sub_slopes mezővel
    sent.length = 0;
    setRange(q("subalign-s4-maxhz")!, 85);
    const req = sent.find((m) => m.type === "analysis_request" && m.kind === "sub_align");
    expect(req).toBeDefined();
    if (req && req.type === "analysis_request" && req.kind === "sub_align") {
      expect(req.max_hz).toBe(85);
      expect(req.sub_slopes).toEqual([12, 24]);
      expect(req.current_slope_db_per_oct).toBe(12);
    }

    // Külön állapotok: no_better + cutoff_above_limit
    act(() => {
      useSubAlignStore.getState().ingestServerMessage(
        makeSubAlignResult({
          req: useSubAlignStore.getState().analysisReq ?? undefined,
          maxHz: 55,
          spkHz: 68,
          noBetter: true,
          cutoffAbove: true,
        })
      );
    });
    expect(q("subalign-no-better")).not.toBeNull();
    expect(q("subalign-cutoff-above")).not.toBeNull();

    // A program semmit nem állított át a hangláncon
    expect(sent.some((m) => m.type === "set_eq" || m.type === "set_mono" || m.type === "set_multiout")).toBe(false);
  });

  it("5. lépés: 0° és 180° mérés, polaritás-döntés (deg0, deg180, undecided) és tovább a szobakorrekcióhoz", () => {
    useSubAlignStore.setState({
      step: 5,
      levelChecked: true,
      mains: { snrDb: 34, peakDb: -12, speakerLowCutoffHz: 62, speakerSlopeDbPerOct: 18, speakerSteepRolloff: true },
      sub: { snrDb: 31, peakDb: -14, midDropDb: 24, deepBassDiffDb: 12 },
      analysisStatus: "ok",
      analysisResult: makeSubAlignResult({ maxHz: 70, spkHz: 62 }),
      selectedProposalId: "recommended",
    });
    const c = mountSubAlign();

    // 0° mérés
    click(q("subalign-s5-measure-0")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "sub_align_measured",
        role: "together_0",
        ok: true,
        snr_db: 35,
        peak_db: -11,
      });
    });

    // 180° mérés → automatikusan elküldi a sub_align_polarity kérést
    click(q("subalign-s5-measure-180")!);
    act(() => {
      useSubAlignStore.getState().ingestServerMessage({
        type: "sub_align_measured",
        role: "together_180",
        ok: true,
        snr_db: 35,
        peak_db: -11,
      });
    });
    const polReq = sent.find((m) => m.type === "analysis_request" && m.kind === "sub_align_polarity");
    expect(polReq).toBeDefined();
    if (polReq && polReq.type === "analysis_request" && polReq.kind === "sub_align_polarity") {
      expect(polReq.crossover_hz).toBe(65);
    }

    // deg180 eredmény
    const polBase: AnalysisSubAlignPolarityResult = {
      type: "analysis_result",
      kind: "sub_align_polarity",
      point_id: 0,
      channel: "sum",
      req: useSubAlignStore.getState().polarityReq ?? undefined,
      crossover_hz: 65,
      decision: "deg180",
      diff_db: -4.6,
      mean_0_db: -12.0,
      mean_180_db: -7.4,
      min_diff_db: 1.5,
    };
    act(() => useSubAlignStore.getState().ingestServerMessage(polBase));
    expect(q("subalign-s5-verdict")?.getAttribute("data-verdict")).toBe("switch180");

    // deg0 eredmény
    act(() => useSubAlignStore.getState().ingestServerMessage({ ...polBase, req: undefined, decision: "deg0", diff_db: 3.2 }));
    expect(q("subalign-s5-verdict")?.getAttribute("data-verdict")).toBe("ok");

    // undecided eredmény
    act(() => useSubAlignStore.getState().ingestServerMessage({ ...polBase, req: undefined, decision: "undecided", diff_db: 0.4 }));
    expect(q("subalign-s5-verdict")?.getAttribute("data-verdict")).toBe("undecided");

    // Tovább a szobakorrekcióhoz
    click(q("subalign-go-room")!);
    expect(useMeasureStore.getState().page).toBe("result");
  });

  it("a mért görbék a célhoz illesztve látszanak, és új választásnál a régi ellenőrzés nem marad ott", () => {
    const st = useSubAlignStore.getState;
    const res = makeSubAlignResult();
    res.proposals.forEach((p, i) => Object.assign(p, { offset_db: -40 - i, energy_sum_db: p.energy_sum_db.map((v) => v - 40 - i) }));
    Object.assign(res, { sat_db: res.freq.map(() => -43), sub_db: res.freq.map(() => -39), baseline_offset_db: -38 });
    const l = levelToTarget(res, res.proposals[0]!);
    expect(l.res.sat_db![5]).toBeCloseTo(-3, 9);
    expect(l.res.sub_db![5]).toBeCloseTo(1, 9);
    expect(l.res.target_db).toEqual(res.target_db);
    expect(l.prop!.energy_sum_db[5]).toBeCloseTo(0.5, 9);
    expect(levelToTarget(res, null).res.sat_db![0]).toBeCloseTo(-5, 9);
    const [lo, hi] = subAlignYRange(l.res, l.prop);
    expect(lo).toBeGreaterThanOrEqual(-35);
    expect(hi).toBeLessThanOrEqual(20);

    act(() => st().ingestServerMessage(res));
    const verified = { together0: { snrDb: 30, peakDb: -20 }, together180: { snrDb: 30, peakDb: -20 }, polarityStatus: "ok" as const };
    act(() => useSubAlignStore.setState(verified));
    act(() => st().selectProposal("recommended"));
    expect(st().together0).not.toBeNull();
    act(() => st().selectProposal("alt_low"));
    expect([st().together0, st().together180, st().polarityStatus]).toEqual([null, null, "idle"]);
    // Új mélynyomó-mérés után a régi javaslat sem marad
    act(() => st().ingestServerMessage({ type: "sub_align_measured", role: "sub", ok: true, isolation: "ok", snr_db: 30, peak_db: -20 }));
    expect([st().analysisResult, st().analysisStatus]).toEqual([null, "idle"]);
  });

  it("elhagyáskor (unmount) megszakítja a futó mérést, de megőrzi az előző lépéseket", () => {
    useSubAlignStore.setState({
      step: 3,
      levelChecked: true,
      mains: { snrDb: 34, peakDb: -12, speakerLowCutoffHz: 62, speakerSlopeDbPerOct: 18, speakerSteepRolloff: true },
    });
    const c = mountSubAlign();
    click(q("subalign-s3-start")!);
    expect(useSubAlignStore.getState().measuringRole).toBe("sub");

    act(() => {
      root!.unmount();
      root = null;
    });
    expect(sent.some((m) => m.type === "stop_measurement")).toBe(true);
    expect(useSubAlignStore.getState().measuringRole).toBeNull();
    // A korábban elkészült lépés megmarad
    expect(useSubAlignStore.getState().mains).not.toBeNull();
  });

  it("a súgócikk elérhető magyarul és angolul a kért keresőszavakkal", () => {
    const hu = helpArticle("hu", "melynyomo-illesztese");
    const en = helpArticle("en", "melynyomo-illesztese");
    expect(hu).toBeDefined();
    expect(en).toBeDefined();
    for (const kw of ["szub", "mélyláda", "crossover", "fázis", "búg", "vágás"]) {
      expect(hu!.keywords).toContain(kw);
    }
  });
});
