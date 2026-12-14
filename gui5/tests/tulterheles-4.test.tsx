import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { GlobalBanners } from "@/components/GlobalBanners";
import { LoadAdvisorOptionsDialog } from "@/components/dialogs/LoadAdvisorOptionsDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import {
  computeSmoothedReserve,
  EMPTY_RESERVE_HISTORY,
  minReserve,
  pushReserveSample,
  type ReserveHistory,
} from "@/utils/loadAdvisor";
import { PlayerTab } from "@/views/settings/PlayerTab";
import { RateTab } from "@/views/settings/RateTab";
import { SoundQualityCard } from "@/views/sound/SoundQualityCard";
import type { ClientMessage, LoadAdvisorPhase, LoadAdvisorReserve, QualityState } from "@/ws/protocol";

const sentMessages: ClientMessage[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn((msg: ClientMessage) => {
    sentMessages.push(msg);
  }),
  changeTargetAndReconnect: vi.fn(),
  reconnectEngineNow: vi.fn(),
}));

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let container: HTMLDivElement;
let root: Root;

const INITIAL_SYS = useSystemStore.getState();

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  sentMessages.length = 0;
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeTargetId: "local",
    targets: [],
    sampleRate: 48000,
    outputRate: 48000,
    audioOpts: null,
    masterBypass: false,
  });
  useDspStore.setState({
    modules: {
      eq: true,
      crossfeed: false,
      convolver: false,
      limiter: false,
      bass: false,
      magic: false,
      mono: false,
      autogain: false,
      outstage: false,
      loudness: false,
      stereo: false,
    },
    quality: null,
  });
  useSystemStore.setState(
    {
      ...INITIAL_SYS,
      audioOpts: {
        ...INITIAL_SYS.audioOpts,
        loadAdvisor: true,
        upsampleRule: 1,
        upsampleMaxRate: 384000,
      },
      audioCaps: { player: true, upsample: true, systemUpsample: true },
      lastStatus: null,
      laSnoozed: false,
      laUndoSnapshot: null,
      laPending: false,
      laError: null,
      laReserveHistory: EMPTY_RESERVE_HISTORY,
      activeModal: null,
      toasts: [],
    },
    true,
  );
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  vi.useRealTimers();
  await act(async () => root.unmount());
  container.remove();
});

const q = <T extends HTMLElement = HTMLElement>(id: string, parent: ParentNode = document) =>
  parent.querySelector<T>(`[data-testid="${id}"]`);

function pushStatus(status: Record<string, unknown>) {
  useSystemStore.getState().ingestServerMessage({
    type: "status",
    platform: "linux",
    sr: 48000,
    ...status,
  } as never);
}

describe("Túlterhelés-javaslat v2 – sávok és M1/M2/K1/K3 szabályok", () => {
  it("overload állapotban megjelenik a javaslat sáv, és az Átállítás load_advisor_apply-t küld (M1: nem set_audio_opts 96 kHz)", async () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "overload",
        where: "decoder",
        badSec30: 4,
        warn: true,
        step: "lower_target",
        options: [
          { id: "max_rate", from: 384000, to: 192000 },
          { id: "upsample_off" },
        ],
      },
    });

    await act(async () => root.render(<GlobalBanners />));

    const v2 = q("banner-load-advisor-v2", container)!;
    expect(v2).not.toBeNull();
    expect(v2.getAttribute("data-phase")).toBe("overload");
    expect(v2.textContent).toContain("4");
    expect(v2.textContent).toContain("192 kHz");
    // M2: overload állapotban soha nem ír „Átállítva”-t
    expect(v2.textContent).not.toContain("Átállítva");
    // A régi és az új sáv soha nincs együtt
    expect(q("banner-load-advisor", container)).toBeNull();
    expect(q("banner-load-advisor-undo", container)).toBeNull();

    // Kattintás az Átállítás gombra → load_advisor_apply, és NEM set_audio_opts 96 kHz
    const applyBtn = q<HTMLButtonElement>("btn-la2-apply", container)!;
    await act(async () => applyBtn.click());

    expect(sentMessages).toEqual([
      { type: "load_advisor_apply", id: "max_rate", to: 192000 },
    ]);
    expect(sentMessages.some((m) => m.type === "set_audio_opts")).toBe(false);

    // M2: azonnal „Átállítás folyamatban…” jelenik meg, nem „Átállítva”
    const applyingBanner = q("banner-load-advisor-v2", container)!;
    expect(applyingBanner.getAttribute("data-phase")).toBe("applying");
    expect(applyingBanner.textContent).toContain("Átállítás folyamatban");
    expect(applyingBanner.textContent).not.toContain("Átállítva");
  });

  it("M1: közvetlen laOptimize() hívás is load_advisor_apply-t küld v2 mellett, nem set_audio_opts 96 kHz-et", () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "overload",
        where: "decoder",
        step: "lower_target",
        options: [{ id: "engine", from: 2, to: 1 }],
      },
    });

    useSystemStore.getState().laOptimize();
    expect(sentMessages).toEqual([
      { type: "load_advisor_apply", id: "engine", to: 1 },
    ]);
  });

  it("M2: az „Átállítva” csak applied és observe (vagy resolved) mellett jelenik meg, applying-nél nem", async () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "applying",
        where: "decoder",
        applied: [{ id: "max_rate", from: 384000, to: 192000 }],
      },
    });

    await act(async () => root.render(<GlobalBanners />));
    let banner = q("banner-load-advisor-v2", container)!;
    expect(banner.getAttribute("data-phase")).toBe("applying");
    expect(banner.textContent).toContain("Átállítás folyamatban");
    expect(banner.textContent).not.toContain("Átállítva");

    // observe applied nélkül: még mindig nem állít „Átállítva”-t
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "observe",
          observeSec: 25,
        },
      });
    });
    banner = q("banner-load-advisor-v2", container)!;
    expect(banner.getAttribute("data-phase")).toBe("observe");
    expect(banner.textContent).not.toContain("Átállítva");

    // observe + applied: megjelenik az „Átállítva” és a Visszavonás gomb
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "observe",
          observeSec: 20,
          applied: [{ id: "max_rate", from: 384000, to: 192000 }],
          appliedAt: 1734181320,
        },
      });
    });
    banner = q("banner-load-advisor-v2", container)!;
    expect(banner.textContent).toContain("Átállítva");
    expect(banner.textContent).toContain("192 kHz");
    expect(q("btn-la2-undo", container)).not.toBeNull();

    // resolved + K1: Bezárás -> load_advisor_snooze, Visszavonás -> load_advisor_undo
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "resolved",
          applied: [{ id: "max_rate", from: 384000, to: 192000 }],
          appliedAt: 1734181320,
        },
      });
    });
    banner = q("banner-load-advisor-v2", container)!;
    expect(banner.getAttribute("data-phase")).toBe("resolved");
    expect(banner.textContent).toContain("Az átállítás óta nincs kimaradás");

    await act(async () => q<HTMLButtonElement>("btn-la2-dismiss", container)!.click());
    expect(sentMessages).toContainEqual({ type: "load_advisor_snooze" });

    await act(async () => q<HTMLButtonElement>("btn-la2-undo", container)!.click());
    expect(sentMessages).toContainEqual({ type: "load_advisor_undo" });
  });

  it("v nélkül a régi sáv marad, v: 2 mellett a régi és az új sáv soha nincs együtt", async () => {
    pushStatus({
      loadAdvisor: {
        warn: true,
        recentUnderruns: 3,
        step: "two_threads",
      },
    });

    await act(async () => root.render(<GlobalBanners />));
    expect(q("banner-load-advisor", container)).not.toBeNull();
    expect(q("banner-load-advisor-v2", container)).toBeNull();

    // Régi undo sáv is működik v nélkül
    await act(async () => {
      useSystemStore.setState({ laUndoSnapshot: { ...useSystemStore.getState().audioOpts } });
    });
    expect(q("banner-load-advisor-undo", container)).not.toBeNull();
    expect(q("banner-load-advisor-v2", container)).toBeNull();

    // Amint v: 2 érkezik (akár warn: true-val és korábbi laUndoSnapshot-tal is), csak az új sáv látszik
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "overload",
          where: "decoder",
          warn: true,
          step: "two_threads",
          options: [{ id: "two_threads" }],
        },
      });
    });
    expect(q("banner-load-advisor-v2", container)).not.toBeNull();
    expect(q("banner-load-advisor", container)).toBeNull();
    expect(q("banner-load-advisor-undo", container)).toBeNull();
  });

  it("hibaválasznál (not_offered / busy / failed / remote) nem ragad be folyamatban állapot", async () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "overload",
        where: "decoder",
        options: [{ id: "two_threads" }],
      },
    });

    await act(async () => root.render(<GlobalBanners />));
    await act(async () => q<HTMLButtonElement>("btn-la2-apply", container)!.click());
    expect(useSystemStore.getState().laPending).toBe(true);
    expect(q("banner-load-advisor-v2", container)!.getAttribute("data-phase")).toBe("applying");

    for (const reason of ["not_offered", "busy", "failed"] as const) {
      await act(async () => {
        useSystemStore.setState({ laPending: true });
        useSystemStore.getState().ingestServerMessage({
          type: "error",
          error: "load_advisor",
          reason,
        } as never);
      });
      expect(useSystemStore.getState().laPending).toBe(false);
      expect(q("banner-load-advisor-v2", container)!.getAttribute("data-phase")).toBe("overload");
      const errBanner = q("banner-load-advisor-error", container)!;
      expect(errBanner).not.toBeNull();
      expect(errBanner.textContent?.trim().length).toBeGreaterThan(5);
    }

    // Távoli (nem admin) hiba is feloldja a folyamatban állapotot
    await act(async () => {
      useSystemStore.setState({ laPending: true, laError: null });
      useSystemStore.getState().ingestServerMessage({
        type: "error",
        error: "remote",
      } as never);
    });
    expect(useSystemStore.getState().laPending).toBe(false);
    expect(q("banner-load-advisor-error", container)).not.toBeNull();
  });

  it("system, io (K3 preload) és üres options szövegek helyesek", async () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "watch",
        sustained: true,
        where: "system",
      },
    });
    await act(async () => root.render(<GlobalBanners />));
    let banner = q("banner-load-advisor-v2", container)!;
    expect(banner.getAttribute("data-phase")).toBe("system");
    expect(banner.textContent).toContain("más program");
    expect(q("btn-la2-apply", container)).toBeNull();

    // K3: watch + io + options: [preload]
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "watch",
          sustained: true,
          where: "io",
          options: [{ id: "preload" }],
        },
      });
    });
    banner = q("banner-load-advisor-v2", container)!;
    expect(banner.getAttribute("data-phase")).toBe("io");
    expect(banner.textContent).toContain("lassú lehet a fájl olvasása");
    const preloadBtn = q<HTMLButtonElement>("btn-la2-preload", container)!;
    expect(preloadBtn).not.toBeNull();
    await act(async () => preloadBtn.click());
    expect(sentMessages).toContainEqual({ type: "load_advisor_apply", id: "preload" });

    // Üres options lista
    await act(async () => {
      useSystemStore.setState({ laPending: false });
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "overload",
          where: "decoder",
          options: [],
        },
      });
    });
    banner = q("banner-load-advisor-v2", container)!;
    expect(banner.textContent).toContain("Nincs alkalmazható könnyítés");
    expect(q("btn-la2-apply", container)).toBeNull();
  });

  it("hiszterézis: hirtelen ok-ra váltáskor legalább 20 s-ig látszik, Most nem-re viszont azonnal eltűnik", async () => {
    vi.useFakeTimers();
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "overload",
        where: "decoder",
        options: [{ id: "two_threads" }],
      },
    });
    await act(async () => root.render(<GlobalBanners />));
    expect(q("banner-load-advisor-v2", container)).not.toBeNull();

    await act(async () => {
      vi.advanceTimersByTime(5000);
      pushStatus({ loadAdvisor: { v: 2, phase: "ok" } });
    });
    // 5 s után még tartja a sávot
    expect(q("banner-load-advisor-v2", container)).not.toBeNull();

    await act(async () => {
      vi.advanceTimersByTime(16000);
    });
    // 21 s után eltűnik
    expect(q("banner-load-advisor-v2", container)).toBeNull();

    // Most nem azonnal elrejti és load_advisor_snooze-t küld
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "overload",
          where: "decoder",
          options: [{ id: "two_threads" }],
        },
      });
    });
    await act(async () => q<HTMLButtonElement>("btn-la2-snooze", container)!.click());
    expect(sentMessages).toContainEqual({ type: "load_advisor_snooze" });
  });

  it("védőháló sávja (liveUpsample.safetyOff) a tanácsadó kikapcsolásától függetlenül látszik és live_upsample_retry-t küld", async () => {
    useSystemStore.setState((prev) => ({
      audioOpts: { ...prev.audioOpts, loadAdvisor: false },
    }));
    pushStatus({
      loadAdvisor: { v: 2, phase: "ok" },
      liveUpsample: { active: false, safetyOff: true, reason: "rate_mismatch" },
    });

    await act(async () => root.render(<GlobalBanners />));
    const safety = q("banner-live-safety", container)!;
    expect(safety).not.toBeNull();
    expect(safety.textContent).toContain("A rendszerhang felmintavételezése akadozás miatt szünetel");

    await act(async () => q<HTMLButtonElement>("btn-live-upsample-retry", container)!.click());
    expect(sentMessages).toEqual([{ type: "live_upsample_retry" }]);
  });
});

describe("„Más könnyítés…” ablak (LoadAdvisorOptionsDialog)", () => {
  it("megjeleníti a hatáscímkéket és a kiválasztott id / to párost küldi", async () => {
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "overload",
        where: "decoder",
        options: [
          { id: "engine", from: 2, to: 1 },
          { id: "max_rate", from: 768000, to: 384000 },
          { id: "tier", from: "best", to: "balanced" },
        ],
      },
    });
    useSystemStore.setState({ activeModal: "loadAdvisorOptions" });

    await act(async () => root.render(<LoadAdvisorOptionsDialog />));

    const dialog = q("dialog-load-advisor-options")!;
    expect(dialog).not.toBeNull();
    // 768 -> 384 kHz aktív EQ mellett: „Bekapcsol a hangzás-lánc” és „Hallható lehet”
    const maxRateRow = q("la-opt-max_rate-384000")!;
    expect(maxRateRow.textContent).toContain("Más mintavételen szól");
    expect(maxRateRow.textContent).toContain("Hallható lehet");
    expect(maxRateRow.textContent).toContain("Bekapcsol a hangzás-lánc");

    // Kiválasztjuk a 3. lépést (tier -> balanced), majd elfogadjuk
    const tierRadio = q<HTMLInputElement>("la-opt-tier-balanced-radio")!;
    await act(async () => tierRadio.click());
    await act(async () => q<HTMLButtonElement>("btn-la-opt-apply")!.click());

    expect(sentMessages).toEqual([
      { type: "load_advisor_apply", id: "tier", to: "balanced" },
    ]);
  });
});

describe("Tartalék „nincs adat” állapota, ha egy addig mért szál eltűnik", () => {
  /** A minták sorban a valódi `pushReserveSample`-ön; a mérő értéke a kártyával azonos úton számolva. */
  const run = (samples: Array<[LoadAdvisorPhase, LoadAdvisorReserve | undefined]>) => {
    let hist: ReserveHistory = EMPTY_RESERVE_HISTORY;
    let raw: LoadAdvisorReserve | undefined;
    for (const [phase, reserve] of samples) {
      raw = reserve;
      hist = pushReserveSample(hist, reserve, phase);
    }
    const smoothed = computeSmoothedReserve(hist, raw);
    return { noData: hist.noData, smoothed, gauge: minReserve(smoothed, hist.noData) };
  };
  const both: LoadAdvisorReserve = { bridge: 0.82, dsp: 0.9 };

  it("kiéheztetett híd: bridge + dsp után {dsp: 1.0} watch mellett → nincs adat, a mérő null, és az is marad", () => {
    for (const phase of ["watch", "overload"] as const) {
      const r = run([["ok", both], [phase, { dsp: 1.0 }], [phase, { dsp: 1.0 }]]);
      expect(r.noData).toEqual({ decoder: false, bridge: true, dsp: false });
      expect(r.smoothed.bridge).toBeUndefined();
      expect(r.smoothed.dsp).toBe(1);
      expect(r.gauge).toBeNull();
    }
    // Ha a teljes reserve mező kimarad, minden addig mért szál „nincs adat”
    expect(run([["watch", both], ["watch", undefined]]).noData).toEqual({ decoder: false, bridge: true, dsp: true });
  });

  it("helyreállás: a bridge újra megjön → a mostani módon számol", () => {
    const r = run([["ok", both], ["watch", { dsp: 1.0 }], ["watch", { bridge: 0.4, dsp: 1.0 }]]);
    expect(r.noData.bridge).toBe(false);
    expect(r.smoothed.bridge).toBe(0.4);
    expect(r.gauge).toBe(0.4);
  });

  it("minden más fázisban a „nincs adat” megszűnik, és ok-ból eltűnő szál nem is lesz az", () => {
    for (const phase of ["ok", "applying", "observe", "resolved", "snoozed"] as const) {
      const r = run([["ok", both], ["watch", { dsp: 1.0 }], [phase, { dsp: 1.0 }]]);
      expect(r.noData.bridge).toBe(false);
      expect(r.smoothed.bridge).toBeUndefined();
      expect(r.gauge).toBe(1);
    }
    expect(run([["ok", both], ["ok", { dsp: 1.0 }]]).gauge).toBeCloseTo(0.95); // medián(0,9; 1,0)
  });

  it("a sosem mért szál nem jelenik meg", () => {
    const r = run([["watch", { dsp: 0.9 }], ["overload", { dsp: 0.8 }]]);
    expect(r.noData).toEqual(EMPTY_RESERVE_HISTORY.noData);
    expect(r.smoothed).not.toHaveProperty("decoder");
    expect(r.smoothed).not.toHaveProperty("bridge");
    expect(r.gauge).toBeCloseTo(0.85);
  });

  it("kártya: a sor megmarad „nincs adat” felirattal, a mérő „—”; status és state üzenetből is", async () => {
    pushStatus({ loadAdvisor: { v: 2, phase: "ok", reserve: both } });
    pushStatus({ loadAdvisor: { v: 2, phase: "watch", where: "system", reserve: { dsp: 1.0 } } });
    await act(async () => root.render(<RateTab readOnly={false} />));

    const bridge = () => q("la-reserve-bridge", container);
    const gauge = () => q("la-reserve-gauge", container)!;
    expect(bridge()!.getAttribute("data-nodata")).toBe("1");
    expect(bridge()!.textContent).toContain("nincs adat");
    expect(gauge().getAttribute("data-reserve")).toBe("");
    expect(gauge().textContent).toContain("—");
    expect(q("la-reserve-dsp", container)!.textContent).toContain("95 %"); // medián(0,9; 1,0)
    expect(q("la-reserve-decoder", container)).toBeNull();

    // Helyreállás `state` üzenetből
    await act(async () => {
      useSystemStore.getState().ingestServerMessage({
        type: "state",
        loadAdvisor: { v: 2, phase: "watch", where: "system", reserve: { bridge: 0.4, dsp: 1.0 } },
      } as never);
    });
    expect(bridge()!.getAttribute("data-nodata")).toBeNull();
    expect(bridge()!.textContent).toContain("40 %");
    expect(gauge().getAttribute("data-reserve")).toBe("40");

    // Újra eltűnik, majd ok: a sor eltűnik, a mérő a maradékból számol
    await act(async () => pushStatus({ loadAdvisor: { v: 2, phase: "overload", reserve: { dsp: 1.0 } } }));
    expect(gauge().getAttribute("data-reserve")).toBe("");
    await act(async () => pushStatus({ loadAdvisor: { v: 2, phase: "ok", reserve: { dsp: 1.0 } } }));
    expect(bridge()).toBeNull();
    expect(gauge().getAttribute("data-reserve")).toBe("100");
  });
});

describe("Terhelés kártya (RateTab) és Hangzás chip (SoundQualityCard)", () => {
  it("A6 medián simítás, T4 reteszelés, alkalmazott könnyítés + visszaállítás, és M6 súgószöveg", async () => {
    // 5 minta: egyetlen 0.10-es kiugró ne rántsa le az ívmérőt (medián: 0.71 -> 71 %)
    for (const dec of [0.7, 0.72, 0.71, 0.73, 0.1]) {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "watch",
          where: "decoder",
          reserve: { decoder: dec, dsp: 0.9 },
          helperFallback: true,
          applied: [{ id: "max_rate", from: 384000, to: 192000 }],
          appliedAt: 1734181320,
        },
      });
    }

    await act(async () => root.render(<RateTab readOnly={false} />));

    expect(q("card-load-advisor", container)).not.toBeNull();
    expect(q("la-status-badge", container)!.textContent).toBe("Kevés a tartalék");
    expect(q("la-reserve-gauge", container)!.getAttribute("data-reserve")).toBe("71");
    expect(q("la-helper-fallback", container)).not.toBeNull();

    const appliedBox = q("la-applied-box", container)!;
    expect(appliedBox.textContent).toContain("Könnyítés:");
    expect(appliedBox.textContent).toContain("192 kHz");

    await act(async () => q<HTMLButtonElement>("btn-la-card-undo", container)!.click());
    expect(sentMessages).toContainEqual({ type: "load_advisor_undo" });

    // M6: a kapcsoló itt van, és a súgószöveg nem állítja, hogy „Magától soha nem változtat”
    const toggle = q<HTMLInputElement>("ao-load-advisor", container)!;
    expect(toggle).not.toBeNull();
    expect(q("card-load-advisor", container)!.textContent).not.toContain("Magától soha nem változtat");
    expect(q("card-load-advisor", container)!.textContent).toContain("védőhálóját");

    // PlayerTab-on nincs duplikált kapcsoló
    await act(async () => root.render(<PlayerTab readOnly={false} isRemote={false} />));
    expect(q("ao-load-advisor", container)).toBeNull();
  });

  it("Hangzás chip: megjelenik, ha az applied tartalmaz tier lépést (hu és en)", async () => {
    const quality: QualityState = {
      tier: "balanced",
      undo: false,
      liveCapMs: 50,
      live: { ms: 20, overrides: [], modes: { eq: 1, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 2 } },
      player: { ms: 40, ownChain: false, modes: { eq: 1, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 2 } },
      notImplemented: [],
    };
    useDspStore.setState({ quality });
    pushStatus({
      loadAdvisor: {
        v: 2,
        phase: "resolved",
        applied: [{ id: "tier", from: "best", to: "balanced" }],
        appliedAt: 1734181320,
      },
    });

    await act(async () => root.render(<SoundQualityCard />));
    let chip = q("sound-quality-relief-chip", container)!;
    expect(chip).not.toBeNull();
    expect(chip.textContent).toBe("Könnyítve: Kiegyensúlyozott (volt: Legjobb)");

    await act(async () => {
      useAppStore.setState({ lang: "en" });
    });
    chip = q("sound-quality-relief-chip", container)!;
    expect(chip.textContent).toBe("Relieved: Balanced (was: Best)");

    // Ha nincs tier az applied-ban, a chip eltűnik
    await act(async () => {
      pushStatus({
        loadAdvisor: {
          v: 2,
          phase: "ok",
          applied: [{ id: "max_rate", from: 384000, to: 192000 }],
        },
      });
    });
    expect(q("sound-quality-relief-chip", container)).toBeNull();
  });
});
