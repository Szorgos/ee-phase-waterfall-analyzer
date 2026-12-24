// Az Eszközök nyitólapja az elfogadott terv szerint (asztal-A-eszkozok-5.png): felül a mérés kártyája a legutóbbi
// mérés képével és a profilok kártyája, alatta a többi eszköz egy kártyán, soronként állapottal és gombbal.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { buildRoomResultView } from "@/dsp/roomResultView";
import { useHelpStore } from "@/help/helpStore";
import { HELP_TOPICS } from "@/help/topics";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildToolsViewSlots } from "@/views/ToolsView";
import { useCompareStore } from "@/views/tools/compare/compareStore";
import type { MeasurementResultMessage } from "@/ws/protocol";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL_SYS = useSystemStore.getState();
const INITIAL_DSP = useDspStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();
const INITIAL_COMPARE = useCompareStore.getState();
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const qa = (id: string) => [...container.querySelectorAll<HTMLElement>(`[data-testid="${id}"]`)];
const click = (el: HTMLElement | null) => {
  expect(el).not.toBeNull();
  act(() => void el!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
};
const type = (el: HTMLInputElement, value: string) =>
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });

// Kitalált mérés: 20 Hz – 20 kHz, 61 pont; a mért görbén 60 Hz körül +9 dB-es kiemelés
const FREQS = Array.from({ length: 61 }, (_, i) => 20 * 10 ** (i / 20));
const MEASURED = FREQS.map((f) => 9 * Math.exp(-((Math.log2(f / 60)) ** 2) / 0.18));
function roomResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "left",
    snr_db: 40,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [],
    freqs: FREQS,
    measured_dbs: MEASURED,
    target_dbs: FREQS.map(() => 0),
    bands: [{ freq: 60, gain: -9, q: 2.2 }],
    ...over,
  } as MeasurementResultMessage;
}
const band = (freq: number, gain: number) => ({ type: 1, mode: 0, slope: 0, freq, gain, q: 1.2, width: 4 });
function profiles(active: string | null) {
  return {
    version: 1,
    active,
    presets: {
      "Nyitott referencia": { kind: "autoeq", bands: [band(100, 3), band(3000, -2), band(8000, 1)], preamp: -3.5, eqMode: 0 },
      "Zárt stúdió": { kind: "manual", bands: [band(200, -2)], preamp: -4, eqMode: 0 },
      "Szoba impulzus": {
        kind: "ir",
        bands: [],
        preamp: 0,
        eqMode: 0,
        ir: { id: "abcdef0123456789", name: "szoba.wav", sr: 48000, ch: 2, frames: 4096 },
      },
    },
  };
}
const render = () => act(() => root.render(<>{buildToolsViewSlots("cards").stage}</>));

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  useSystemStore.setState(INITIAL_SYS, true);
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  useCompareStore.setState(INITIAL_COMPARE, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "cards" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("Eszközök nyitólapja az elfogadott terv szerint", () => {
  it("felül két kártya (mérés, profilok), alatta a többi eszköz egy kártyán, soronként; oldalsó panel nincs", async () => {
    expect(buildToolsViewSlots("cards").inspector).toBeUndefined();
    render();
    const ws = q("tools-workspace")!;
    expect([...ws.children].map((c) => c.tagName)).toEqual(["HEADER", "DIV", "SECTION"]);
    expect(ws.querySelector("header > h1")!.textContent).toBe("Eszközök");

    const top = ws.children[1]!;
    expect([...top.children].map((c) => (c as HTMLElement).dataset.testid)).toEqual(["tool-card-room", "tool-card-autoeq"]);
    for (const card of top.children) expect(card.classList.contains("aq-card")).toBe(true);
    expect(q("tool-card-room")!.querySelector("h2")!.textContent).toBe("Mérés és szobakorrekció");
    expect(q("tool-card-autoeq")!.querySelector("h2")!.textContent).toBe("AutoEq & Profil Importáló");

    const more = q("tools-more")!;
    expect(more.classList.contains("aq-card")).toBe(true);
    expect(more.querySelector("header > h2")!.textContent).toBe("További eszközök");
    // a Hangminőség sora csak akkor van, ha a motor küldi: nélküle négy eszköz
    expect([...more.querySelectorAll<HTMLElement>(":scope > section")].map((r) => r.dataset.testid)).toEqual([
      "tool-card-compare",
      "tool-card-remote",
      "tool-card-burnin",
      "tool-card-autoprofile",
    ]);
    expect(more.querySelector("header > span")!.textContent).toBe("4 eszköz");
    expect([...more.querySelectorAll(":scope > section h3")].map((h) => h.textContent)).toEqual([
      "Fejhallgatók összevetése",
      "Telefonos távirányító",
      "Burn-in (fejhallgató-bejárató)",
      "Auto Profil",
    ]);
    // minden sorban: leírás, állapot és legalább egy gomb; saját „Súgó” felirat a sorokban nincs (K2)
    for (const row of more.querySelectorAll(":scope > section")) {
      expect(row.querySelector(".aq-tools-row-text > p")!.textContent!.length).toBeGreaterThan(20);
      expect(row.querySelector(".aq-tools-row-state")!.textContent!.length).toBeGreaterThan(1);
      expect(row.querySelectorAll(".aq-tools-row-ctl > button").length).toBeGreaterThanOrEqual(1);
      expect(row.querySelector('[data-testid^="help-"]')).toBeNull();
    }
    // kártyánként egy súgó: a két felső kártyán a saját cikk, a harmadikon a sorok cikkeinek közös menüje
    const helps = (card: HTMLElement) => [...card.querySelectorAll<HTMLElement>(".aq-help-link")].map((b) => b.dataset.testid);
    expect(helps(q("tool-card-room")!)).toEqual(["help-link-tool.room"]);
    expect(helps(q("tool-card-autoeq")!)).toEqual(["help-link-tool.autoeq"]);
    expect(helps(more)).toEqual(["tools-more-help"]);
    expect(container.querySelectorAll(".aq-help-link")).toHaveLength(3);
    expect(q("tools-more-help")!.textContent).toBe("Súgó");

    // a menüben a sorok cikkei a sorok sorrendjében, a cikk címével; a Hangminőségé a sorával együtt jelenik meg
    await act(async () => q("tools-more-help")!.click());
    const menu = document.querySelector<HTMLElement>('[data-testid="tools-more-help-menu"]')!;
    expect(menu).not.toBeNull();
    const items = [...menu.querySelectorAll<HTMLElement>('[data-testid^="help-link-"]')];
    expect(items.map((i) => i.dataset.testid)).toEqual([
      "help-link-tool.compare",
      "help-link-tool.remote",
      "help-link-tool.burnin",
      "help-link-tool.autoprofile",
    ]);
    for (const item of items) expect(item.textContent!.length).toBeGreaterThan(5);
    expect(new Set(items.map((i) => i.textContent)).size).toBe(4);
    // egy pont a saját cikkét nyitja a Súgó ablakában
    await act(async () => items[2]!.click());
    expect(useSystemStore.getState().activeModal).toBe("help");
    expect(useHelpStore.getState().articleId).toBe(HELP_TOPICS["tool.burnin"]);
  });

  it("a sorok állapota él, és a gombok ugyanazt nyitják, mint eddig", async () => {
    render();
    const state = (id: string) => q(id)!.querySelector(".aq-tools-row-state")!;
    expect(state("tool-card-compare").textContent).toBe("Max. 3 görbe");
    expect(state("tool-card-remote").textContent).toBe("Kikapcsolva");
    expect(state("tool-card-burnin").textContent).toBe("Készenlét");
    expect(state("tool-card-autoprofile").textContent).toBe("Kikapcsolva");
    expect(state("tool-card-remote").getAttribute("data-active")).toBe("false");

    act(() => useSystemStore.setState({ remoteState: { enabled: true, devices: [{ online: true }, { online: false }] } as never }));
    expect(state("tool-card-remote").textContent).toBe("BE · 1 eszköz");
    expect(state("tool-card-remote").getAttribute("data-active")).toBe("true");
    act(() => useToolsStore.setState((s) => ({ burnIn: { ...s.burnIn, running: true }, autoProfile: { ...s.autoProfile, enabled: true } })));
    expect(state("tool-card-burnin").textContent).toBe("Fut…");
    expect(state("tool-card-autoprofile").textContent).toBe("Bekapcsolva");

    const opens: Array<[string, string]> = [
      ["btn-tool-autoeq", "importAutoEq"],
      ["btn-tool-remote", "remote"],
      ["btn-tool-target-pair", "targetPair"],
      ["btn-tool-burnin", "burnIn"],
      ["btn-tool-autoprofile", "autoProfile"],
    ];
    for (const [btn, modal] of opens) {
      act(() => useSystemStore.setState({ activeModal: null }));
      click(q(btn));
      expect(useSystemStore.getState().activeModal, btn).toBe(modal);
    }
    click(q("btn-tool-compare"));
    expect(useAppStore.getState().toolsPage).toBe("compare");

    // a Hangminőség sora a motor adatával jelenik meg, ötödik eszközként
    act(() => useDspStore.setState({ quality: { tier: "balanced" } as never }));
    expect(q("tool-card-soundquality")).not.toBeNull();
    expect(q("tools-more")!.querySelector("header > span")!.textContent).toBe("5 eszköz");
    await act(async () => q("tools-more-help")!.click());
    const qualityHelp = document.querySelector<HTMLElement>('[data-testid="help-link-tool.quality"]');
    expect(qualityHelp).not.toBeNull();
    await act(async () => qualityHelp!.click());
    expect(useHelpStore.getState().articleId).toBe(HELP_TOPICS["tool.quality"]);
    act(() => useSystemStore.setState({ activeModal: null }));
    click(q("btn-tool-soundquality"));
    expect(useSystemStore.getState().activeModal).toBe("soundQuality");
  });

  it("kapcsolat nélkül a motort igénylő gombok tiltottak; a mérés és az összevetés megnyitható", () => {
    act(() => useAppStore.setState({ connectionPhase: "offline" as never }));
    render();
    for (const id of ["btn-tool-room-new", "btn-tool-autoeq", "btn-tool-remote", "btn-tool-target-pair", "btn-tool-burnin", "btn-tool-autoprofile"]) {
      expect((q(id) as HTMLButtonElement).disabled, id).toBe(true);
    }
    for (const id of ["btn-tool-room", "btn-tool-compare"]) expect((q(id) as HTMLButtonElement).disabled, id).toBe(false);
  });

  it("mérés nélkül a kártya ezt írja ki, kép nincs; méréssel a kép az Eredmény oldal adataiból rajzol", () => {
    render();
    expect(q("tool-room-chart")).toBeNull();
    expect(qa("tool-room-state").length).toBe(1);
    expect(q("tool-room-state")!.textContent).toBe("Még nincs mérés.");
    expect(q("tool-card-room")!.textContent).not.toContain("Előtte");
    // a pontok számának jelvénye (az eltérés jelvényét a meres-negy-oldal teszt nézi)
    const roomBadge = () => q("tool-card-room")!.querySelector(".aq-tools-badge:not([data-testid])");
    expect(roomBadge()!.textContent).toBe("Nincs mérés");

    const result = roomResult();
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result, resultAt: Date.now(), eqMode: "common" } })));
    const chart = q("tool-room-chart")!;
    expect(chart.tagName.toLowerCase()).toBe("svg");
    // a jelvény a tárolt mérés pontjainak számát mondja, nem azt, hogy „Nincs mérés”
    expect(roomBadge()!.textContent).toBe("1 pont");
    expect(roomBadge()!.getAttribute("data-active")).toBe("true");
    expect(qa("tool-room-state").length).toBe(1);
    expect(q("tool-room-state")!.textContent).toContain("A korrekció még nincs alkalmazva.");
    expect([...q("tool-card-room")!.querySelectorAll(".aq-tools-legend")].map((l) => l.textContent)).toEqual([
      "Előtte",
      "Utána (számított)",
    ]);

    // egy görbe előtte, egy utána; a pontok a mérés minden frekvenciájára esnek
    const before = [...chart.querySelectorAll<SVGPathElement>('path[data-series="before"]')];
    const after = [...chart.querySelectorAll<SVGPathElement>('path[data-series="after"]')];
    expect(before.length).toBe(1);
    expect(after.length).toBe(1);
    const pts = (p: SVGPathElement) =>
      p.getAttribute("d")!.split(/[ML]/).filter(Boolean).map((s) => s.trim().split(" ").map(Number) as [number, number]);
    const b = pts(before[0]!);
    const a = pts(after[0]!);
    expect(b.length).toBe(FREQS.length);
    expect(a.length).toBe(FREQS.length);
    // a vízszintes tengely logaritmikus: 20 Hz a bal szélen, 20 kHz a jobb szélen, 632 Hz középen
    expect(b[0]![0]).toBeCloseTo(34, 0);
    expect(b[60]![0]).toBeCloseTo(552, 0);
    expect(b[30]![0]).toBeCloseTo((34 + 552) / 2, 0);
    // a függőleges tartomány ±12 dB: a 0 dB a rajz közepén, a +9 dB-es csúcs fölötte
    const view = buildRoomResultView(result, false)!;
    const yOf = (db: number) => 10 + ((12 - db) / 24) * 118;
    const iPeak = MEASURED.indexOf(Math.max(...MEASURED));
    expect(b[iPeak]![1]).toBeCloseTo(yOf(MEASURED[iPeak]!), 0);
    expect(b[60]![1]).toBeCloseTo(yOf(0), 0);
    // az „Utána” ugyanaz a számított görbe, mint az Eredmény oldalon, és a csúcsnál laposabb az „Előtte” görbénél
    expect(a[iPeak]![1]).toBeCloseTo(yOf(view.single!.after[iPeak]!), 0);
    expect(Math.abs(view.single!.after[iPeak]!)).toBeLessThan(MEASURED[iPeak]! / 2);
    expect(a[iPeak]![1]).toBeGreaterThan(b[iPeak]![1] + 20);
    expect([...chart.querySelectorAll("text")].map((x) => x.textContent)).toEqual(
      expect.arrayContaining(["20", "100", "1k", "20k", "+12", "0", "-12"])
    );

    // bal és jobb mérésnél oldalanként egy-egy görbe; nagy kitérésnél a tartomány nő (6 dB-es lépésben)
    const lr = roomResult({
      channel: "both",
      measured_left_dbs: MEASURED.map((v) => v * 2),
      measured_right_dbs: MEASURED,
      bands_left: [],
      bands_right: [],
      bands: [],
    });
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: lr, applied: true } })));
    expect(q("tool-room-chart")!.querySelectorAll('path[data-series="before"]').length).toBe(2);
    expect(q("tool-room-chart")!.querySelectorAll('path[data-series="after"]').length).toBe(2);
    expect([...q("tool-room-chart")!.querySelectorAll("text")].map((x) => x.textContent)).toEqual(
      expect.arrayContaining(["+18", "-18"])
    );
    expect(q("tool-room-state")!.textContent).toContain("A korrekció alkalmazva.");

    // használhatatlan görbénél (a célgörbe hossza nem egyezik) nincs kép, az állapot akkor is egyszer látszik
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: roomResult({ target_dbs: [0, 0] }) } })));
    expect(q("tool-room-chart")).toBeNull();
    expect(qa("tool-room-state").length).toBe(1);

    // ha a tárolt mérés nem mondja meg a pontok számát, nincs jelvény (a „Nincs mérés” itt nem volna igaz);
    // a folyamatban lévő mérés pontjai elsőbbséget kapnak
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, result: roomResult({ point_count: 0 }) } })));
    expect(roomBadge()).toBeNull();
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, points: [{}, {}] as never } })));
    expect(roomBadge()!.textContent).toBe("2 pont");
  });

  it("a profilok kártyája a mentett profilokat sorolja: keresővel szűrhető, az „Alkalmaz” betölti, az aktív meg van jelölve", () => {
    render();
    expect(q("tool-profile-list")).toBeNull();
    expect(q("tool-profile-none")!.textContent).toBe("Még nincs mentett profil.");
    expect(q("tool-profile-count")!.textContent).toBe("0 profil");

    act(() => useDspStore.setState({ presetsDoc: profiles("Zárt stúdió") as never }));
    const rows = () => qa("tool-profile-row");
    expect(rows().map((r) => r.querySelector("b")!.textContent)).toEqual(["Nyitott referencia", "Zárt stúdió", "Szoba impulzus"]);
    expect(rows().map((r) => r.querySelector("small")!.textContent)).toEqual([
      "3 sáv · Preamp: -3.5 dB",
      "1 sáv · Preamp: -4.0 dB",
      "szoba.wav",
    ]);
    expect(q("tool-profile-count")!.textContent).toBe("3 profil");
    // az aktív profil sorában nincs gomb, a többiben van
    expect(rows().map((r) => r.getAttribute("data-active"))).toEqual(["false", "true", "false"]);
    expect(rows()[1]!.querySelector("button")).toBeNull();
    expect(rows()[1]!.textContent).toContain("Aktív");
    expect(rows()[0]!.querySelector("button")!.textContent).toBe("Alkalmaz");
    expect(rows()[0]!.querySelector("button")!.getAttribute("aria-label")).toBe("Alkalmaz: Nyitott referencia");
    // a kártya jelvénye az aktív profil neve
    expect(q("tool-card-autoeq")!.querySelector(".aq-tools-badge")!.textContent).toBe("Zárt stúdió");

    click(rows()[0]!.querySelector("button"));
    expect(useDspStore.getState().presetsDoc.active).toBe("Nyitott referencia");
    expect(rows().map((r) => r.getAttribute("data-active"))).toEqual(["true", "false", "false"]);

    const input = q("tool-profile-search") as HTMLInputElement;
    type(input, "STÚD");
    expect(rows().map((r) => r.querySelector("b")!.textContent)).toEqual(["Zárt stúdió"]);
    expect(q("tool-profile-count")!.textContent).toBe("1 profil");
    type(input, "nincs ilyen");
    expect(q("tool-profile-list")).toBeNull();
    expect(q("tool-profile-none")!.textContent).toBe("Nincs ilyen nevű profil.");
    type(input, "");
    expect(rows().length).toBe(3);
  });
});
