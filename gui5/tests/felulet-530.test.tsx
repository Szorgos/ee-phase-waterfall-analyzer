/**
 * Az 5.3.0 előtti felületbejárás javításai (1.1–1.10), a valódi komponensekkel és tárolókkal.
 * A harang-előnézet mintaadata a motor saját válasza: `eq-harang-motor.test.ts`.
 */
import fs from "node:fs";
import path from "node:path";
import { act, type ReactElement } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisExcessCommonResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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

import { HumResultInfo } from "@/components/dialogs/MicHumInfo";
import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { SoundQualityDialog } from "@/components/dialogs/SoundQualityDialog";
import { EXCESS_COMMON_CAP, excessCommonKey, excessCommonRequest } from "@/dsp/excessCommon";
import { measurementBandToEqPayload, ownEqBands } from "@/dsp/roomMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_MIC_STORAGE_KEY, useToolsStore } from "@/store/toolsStore";
import { THEME_OPTIONS } from "@/theme/themes";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { useMeasureStore } from "@/views/measure/measureStore";
import { useT } from "@/views/measure/useMeasureModel";
import { DeviceTab } from "@/views/settings/DeviceTab";
import { buildSoundViewSlots } from "@/views/SoundView";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const hu = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const en = (key: string, vars?: Record<string, string | number>) => translate("en", key, vars);
const setRoom = (patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) =>
  act(() => useToolsStore.setState((s) => ({ room: { ...s.room, ...patch } })));

let host: HTMLDivElement;
let root: Root;
const render = (el: ReactElement) => act(() => root.render(el));

beforeAll(loadI18nAndRo);
beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null, lastStatus: null });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

const LIVE_AUTO = {
  tier: "custom",
  undo: false,
  liveCapMs: 30,
  liveCap: { mode: "auto", active: false, reason: "idle", detection: true, sources: [] },
  live: { ms: 0, overrides: [], modes: { eq: 0, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 } },
  player: { ms: 0, ownChain: false, modes: { eq: 0, loudness: 5, mono: 0, subsonic: 0, limiterOversampling: 22 } },
  notImplemented: [],
};

describe("1.1 kijelölt gomb a Hangminőség ablakban", () => {
  const appCss = ["tokens.css", "app.css"]
    .map((f) => fs.readFileSync(path.resolve(process.cwd(), "src/styles", f), "utf8"))
    .join("\n")
    .replace(/\/\*[\s\S]*?\*\//g, "");

  const openDialog = () => {
    useSystemStore.setState({ activeModal: "soundQuality" });
    act(() => useDspStore.getState().ingestServerMessage({ type: "state", quality: LIVE_AUTO } as never));
    render(<SoundQualityDialog />);
  };

  it("a kijelölt gomb kitöltése és betűszíne létező token, és a pár mind a 18 témán legalább 4,5:1", () => {
    openDialog();
    const btn = q("btn-live-cap-auto")!;
    expect(btn.getAttribute("aria-pressed")).toBe("true");
    const cls = [...btn.classList];
    const bg = cls.find((c) => c.startsWith("bg-"))!.slice(3);
    const fg = cls.find((c) => /^text-(?!\[)/.test(c))!.slice(5);
    // Tailwind 4: a nem bejegyzett szín osztálya csendben hatástalan, ez volt a hiba oka
    expect(appCss).toContain(`--color-${bg}:`);
    expect(appCss).toContain(`--color-${fg}:`);

    const lum = (hex: string) => {
      const ch = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
      const [r, g, b] = ch.map((x) => (x <= 0.04045 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4)) as [number, number, number];
      return 0.2126 * r + 0.7152 * g + 0.0722 * b;
    };
    expect(THEME_OPTIONS.length).toBe(18);
    const low: string[] = [];
    for (const { id } of THEME_OPTIONS) {
      const mode = id.endsWith("-light") ? "light" : "dark";
      const vars: Record<string, string> = {};
      for (const m of appCss.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
        const sels = m[1]!.split(",").map((s) => s.trim());
        if (!sels.some((s) => s === ":root" || s === `:root[data-theme="${id}"]` || s === `:root[data-theme$="-${mode}"]`)) continue;
        for (const d of m[2]!.matchAll(/(--[\w-]+)\s*:\s*(#[0-9a-fA-F]{6})\s*;/g)) vars[d[1]!] = d[2]!;
      }
      const [a, b] = [lum(vars[`--${fg}`]!), lum(vars[`--${bg}`]!)].sort((x, y) => y - x) as [number, number];
      const ratio = (a + 0.05) / (b + 0.05);
      if (!(ratio >= 4.5)) low.push(`${id}: ${ratio.toFixed(2)}`);
    }
    expect(low).toEqual([]);
  });

  it("a forrásban sehol nincs bejegyzetlen accent-osztály", () => {
    const bad: string[] = [];
    const walk = (dir: string) => {
      for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, e.name);
        if (e.isDirectory()) walk(p);
        else if (/\.tsx?$/.test(e.name))
          for (const m of fs.readFileSync(p, "utf8").matchAll(/\b(?:text|bg|border)-(accent(?:-[a-z]+)*)\b/g))
            if (!appCss.includes(`--color-${m[1]}:`)) bad.push(`${e.name}: ${m[0]}`);
      }
    };
    walk(path.resolve(process.cwd(), "src"));
    expect(bad).toEqual([]);
  });

  it("1.2: a figyelmeztetés az ismert videólejátszókra szól, és kimondja, hogy a böngészőt nem ismeri fel", () => {
    openDialog();
    const text = q("sound-quality-video-warn")!.textContent!;
    expect(text).toContain("ismert videólejátszóknál");
    expect(text).toContain("A böngészőt nem ismeri fel");
    expect(text).toContain("Mindig rövid");
    expect(q("btn-live-cap-auto")!.title).toContain("böngészőt nem ismeri fel");
  });
});

describe("1.3 brumm-szöveg 0,5 dB alatti, elvetett kivonásnál", () => {
  const show = (r: Record<string, unknown>, removeHum = false) =>
    render(<HumResultInfo t={hu} result={r as never} removeHum={removeHum} onToggle={() => {}} disabled={false} />);
  const base = { hum_hz: 50, hum_rejected: true };

  it("0,00 dB: nem állít brummot; 2,5 dB: a régi szöveg marad", () => {
    show({ ...base, hum_effect_db: 0 });
    expect(q("room-hum")).toBeNull();
    show({ ...base, hum_effect_db: 2.5 });
    expect(q("room-hum")!.textContent).toContain(hu("hum.rejected"));
    // hatásérték nélkül (régebbi motor) az elvetés oka marad
    show(base);
    expect(q("room-hum")!.textContent).toContain(hu("hum.rejected"));
  });

  it("bekapcsolt kivonásnál a kapcsoló kikapcsolható marad, brumm-állítás nélkül", () => {
    show({ ...base, hum_effect_db: 0 }, true);
    expect(q("room-hum")).not.toBeNull();
    expect(q("room-hum")!.textContent).not.toContain(hu("hum.found", { hz: 50 }));
  });
});

describe("1.4 figyelmeztetés a saját EQ-sávok lecserélésére", () => {
  const peak = (freq: number, gainDb: number) => ({ type: 1, freq, gainDb, q: 2 });
  const own = { type: 1, mode: 6, slope: 0, freq: 3000, gain: 2, q: 1, width: 4 };
  const result = {
    type: "measurement_result",
    channel: "both",
    freqs: [100, 1000],
    measured_dbs: [0, 0],
    target_dbs: [0, 0],
    bands: [peak(60, -6), peak(120, -3)],
  } as unknown as MeasurementResultMessage;
  const Panel = () => <CorrectionPanel t={useT()} />;
  const chain = (bands: unknown[], bandsR: unknown[] = [], eqSplit = false) =>
    act(() => useDspStore.setState({ bands: bands as never, bandsR: bandsR as never, eqSplit }));
  const warn = () => q("room-apply-own-bands");

  beforeEach(() => {
    setRoom({ result, eqMode: "common", applied: false, appliedBands: null, preApplySnapshot: null, refineUndo: [] });
    chain([]);
  });

  it("üres láncnál nincs, saját sávnál van; a kikapcsolt (0. típusú) sáv nem számít", () => {
    render(<Panel />);
    expect(warn()).toBeNull();
    chain([{ ...own, type: 0 }]);
    expect(warn()).toBeNull();
    chain([own]);
    expect(warn()!.textContent).toBe(hu("rw.applyReplacesBands"));
  });

  it("alkalmazás után a saját korrekció sávjaira nem figyelmeztet, egy később hozzáadott sávra igen", () => {
    render(<Panel />);
    act(() => useToolsStore.getState().applyRoomCorrection(-3));
    const applied = result.bands!.map(measurementBandToEqPayload);
    expect(useToolsStore.getState().room.appliedBands).toEqual(applied);
    // a motor float32-ben adja vissza
    chain(applied.map((b) => ({ ...b, freq: Math.fround(b.freq * 1.00001), gain: Math.fround(b.gain) })));
    expect(warn()).toBeNull();
    chain([...applied, own]);
    expect(warn()).not.toBeNull();
    // ha a felhasználó áthangol egy javasolt sávot, az már a sajátja
    chain([{ ...applied[0]!, gain: -4 }, applied[1]!]);
    expect(warn()).not.toBeNull();
  });

  it("egy csatornás mérésnél csak a lecserélt csatorna sávja számít", () => {
    setRoom({ result: { ...result, channel: "left" } as MeasurementResultMessage });
    render(<Panel />);
    chain([], [own], true);
    expect(warn()).toBeNull();
    chain([own], [], true);
    expect(warn()).not.toBeNull();
  });

  it("ownEqBands: ismeretlen alkalmazott korrekciónál minden élő sáv saját", () => {
    expect(ownEqBands([own], null)).toEqual([own]);
    expect(ownEqBands([own], [own])).toEqual([]);
  });
});

describe("1.5 a mikrofon neve a mérés lépésén", () => {
  const MIC = "alsa_input.usb-merokapszula";
  const openStep3 = () => {
    useSystemStore.setState({ activeModal: "roomCorrection" });
    render(<RoomCorrectionDialog />);
  };
  beforeEach(() =>
    setRoom({
      step: 3,
      channel: "left",
      selectedMicId: MIC,
      cal: null,
      inputs: [{ id: MIC, name: "USB mérőmikrofon", default: false }] as never,
      devicesAvailable: true,
      measureError: null,
      measureDone: null,
      sweepRunning: false,
      levelCheckRunning: false,
    })
  );

  it("a 3. lépés kiírja a mikrofont, és a „Módosítás” az 1. lépésre visz; mérés közben tiltott", () => {
    openStep3();
    expect(q("room-step3-summary")!.textContent).toContain("Mikrofon: USB mérőmikrofon");
    setRoom({ sweepRunning: true });
    expect((q("btn-room-change-mic") as HTMLButtonElement).disabled).toBe(true);
    setRoom({ sweepRunning: false });
    expect(q("btn-room-change-mic")!.textContent).toBe("Módosítás");
    click(q("btn-room-change-mic"));
    expect(useToolsStore.getState().room.step).toBe(1);
  });

  it("a hiányzó, korábban választott mikrofonnál kimondja, hogy nem érhető el", () => {
    setRoom({ inputs: [{ id: "masik", name: "Beépített", default: true }] as never });
    openStep3();
    expect(q("room-step3-summary")!.textContent).toContain(`(${hu("rw.micUnavailableTag")})`);
  });

  it("a választott helyi mikrofon újratöltés után is megmarad; az alapértelmezettet és a telefonosat nem jegyzi meg", async () => {
    useToolsStore.getState().selectRoomMic(MIC);
    expect(localStorage.getItem(ROOM_MIC_STORAGE_KEY)).toBe(MIC);
    vi.resetModules();
    const fresh = (await import("@/store/toolsStore")).useToolsStore;
    expect(fresh.getState().room.selectedMicId).toBe(MIC);
    fresh.getState().startMeasurement();
    const start = sent.filter((m) => m.type === "start_measurement").pop() as unknown as Record<string, unknown>;
    expect(JSON.stringify(start)).toContain(MIC);

    useToolsStore.getState().selectRoomMic("default");
    expect(localStorage.getItem(ROOM_MIC_STORAGE_KEY)).toBeNull();
    localStorage.setItem(ROOM_MIC_STORAGE_KEY, "remote:telefon");
    vi.resetModules();
    const again = (await import("@/store/toolsStore")).useToolsStore;
    expect(again.getState().room.selectedMicId).toBe("default");
  });
});

describe("1.6 élő mélyvágás kikapcsolt Mono mellett", () => {
  const setSub = (subsonicHz: number) =>
    act(() =>
      useDspStore.setState((s) => ({
        hasEngineState: true,
        modules: { ...s.modules, mono: false },
        monoBass: { ...s.monoBass, subsonicHz, mode: 0, subMode: 0 },
      }))
    );
  it("a Mélyvágás saját sora BE, 0-nál KI; a Mono sora nem beszél róla (2026-12-28)", () => {
    const be = (id: string) => host.querySelector(`[data-dsp-switch="${id}"]`)!.getAttribute("aria-checked");
    setSub(38);
    render(<div>{buildSoundViewSlots().inspector}</div>);
    expect([be("mono"), be("subsonic")]).toEqual(["false", "true"]);
    expect(host.querySelector('[data-dsp-row="mono"]')!.textContent).not.toContain("Mélyvágás");
    setSub(0);
    expect(be("subsonic")).toBe("false");
    expect(hu("mono.subHint1hz")).toContain("Mono kapcsolójától függetlenül");
  });
});

describe("1.8 a közös fázis „csak kijelzés” mondata", () => {
  const FX = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")) as Record<
    string,
    AnalysisExcessCommonResult
  >;
  it("bekapcsolt simításnál eltűnik; kikapcsolva és tiltott ágnál látszik", () => {
    const res = FX.b13a!;
    resetMeasure("excess_common");
    useMeasureStore.setState({ commonBandHi: 500, settingsOpen: false, helpOpen: false });
    useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP] });
    const request = excessCommonRequest("left", res.point_ids, 500);
    setRoom({
      result: null,
      analysis: {},
      points: res.point_ids.map((id) => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true })) as never,
      pointCount: res.point_ids.length,
      loadedFromFile: false,
      pointsSyncing: false,
      sweepRunning: false,
      excessCommon: {
        [excessCommonKey(request)]: {
          req: "x1",
          request,
          status: "ok",
          result: { ...res, channel: "left" },
          error: null,
          at: Date.now(),
        },
      } as never,
    });
    const smooth = (patch: object) =>
      act(() => useDspStore.setState((s) => ({ phaseSmooth: { ...s.phaseSmooth, ...patch } })));
    smooth({ enabled: false, sections: [], blocked: null });
    render(<MeasureInspector />);
    const off = hu("phase.common.insp.noteOff");
    expect(q("common-insp-note")!.textContent).toContain(off);
    smooth({ enabled: true, sections: [{ f0: 60, q: 1 }] });
    expect(q("common-insp-note")!.textContent).toBe(hu("phase.common.insp.note"));
    smooth({ blocked: "bypass" });
    expect(q("common-insp-note")!.textContent).toContain(off);
  });
});

describe("1.9 a Hangeszköz lap szövege a gép rendszere szerint", () => {
  it.each(["linux", "macos", "windows"])("%s", (platform) => {
    useSystemStore.setState({ lastStatus: { platform } as never });
    render(<DeviceTab />);
    const text = q("settings-sink-hint")!.textContent!;
    if (platform === "windows") expect(text).toBe(hu("sink.systemHint"));
    else {
      expect(text).toBe(hu("sink.systemHintPlain"));
      expect(text).not.toMatch(/Windows|APO|VST/i);
    }
  });
});

describe("1.10 az angol szövegek a választó valódi feliratát idézik", () => {
  it("„Follow the source” és „System setting”", () => {
    const follow = en("ao.rateFollow");
    expect(follow).toContain("Follow the source");
    for (const key of ["ao.rateHint", "ups.followRateWarn", "ups.switchFollowBtn", "ups.statusWarnResample"]) {
      expect(en(key), key).toContain("Follow the source");
      expect(en(key), key).not.toMatch(/Follow source|System default/);
    }
    expect(en("ups.followRateWarn")).toContain("'System setting'");
  });
});
