// @vitest-environment jsdom
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { loadI18nAndRo } from "./measureHarness";
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import {
  MINI_CURVE_DB_LIMIT,
  MINI_CURVE_FREQS,
  MINI_CURVE_POINTS,
  MINI_CURVE_SR,
  computeProfileMiniCurve,
  describeMiniCurve,
  miniCurveEvalStats,
  resetMiniCurveEvalCount,
} from "@/dsp/profileMiniCurve";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useQuickProfiles } from "@/store/quickProfilesStore";
import { useToolsStore } from "@/store/toolsStore";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const BASE_DSP = useDspStore.getState();
const BASE_TOOLS = useToolsStore.getState();

function bell(freq: number, gain: number, q = 1.4) {
  return { type: 1, mode: 0, slope: 0, freq, gain, q, width: 1 };
}

function makeEntry(extra: Partial<PresetEntry> = {}): PresetEntry {
  return { kind: "manual", bands: [bell(60, 4, 1.4), bell(230, -4, 2.0)], preamp: -3.5, eqMode: 0, ...extra };
}

let host: HTMLDivElement;
let root: Root;

function q<T extends HTMLElement = HTMLElement>(id: string): T | null {
  return document.querySelector<T>(`[data-testid="${id}"]`);
}

function click(el: Element | null) {
  if (!el) throw new Error("hiányzó elem kattintáshoz");
  act(() => {
    (el as HTMLElement).click();
  });
}

function typeInto(input: HTMLInputElement, value: string) {
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(input, value);
    input.dispatchEvent(new Event("input", { bubbles: true }));
  });
}

function keyDown(el: Element, key: string) {
  act(() => {
    el.dispatchEvent(new KeyboardEvent("keydown", { key, bubbles: true, cancelable: true }));
  });
}

function setupPresets(presets: Record<string, PresetEntry>, active: string | null) {
  const doc: PresetsDoc = { version: 1, active, presets };
  act(() => {
    useDspStore.setState({
      ...BASE_DSP,
      hasEngineState: true,
      caps: ["profile_chain"],
      presetsDoc: doc,
      bands: active && presets[active] ? presets[active]!.bands : [],
      outputSinks: [
        { name: "alsa.spk", desc: "Asztali hangfal", kind: "speakers" },
        { name: "alsa.hp", desc: "Fejhallgató DAC", kind: "headphones" },
      ],
    });
    useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  });
}

beforeAll(() => {
  loadI18nAndRo();
});

beforeEach(() => {
  localStorage.clear();
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
  useDspStore.setState(BASE_DSP, true);
  useToolsStore.setState(BASE_TOOLS, true);
  useQuickProfiles.setState({ speaker: null, headphone: null });
  resetMiniCurveEvalCount();
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

describe("profileMiniCurve matematika és gyorstár", () => {
  it("a 90 logaritmikus pont pontosan egyezik a compileBands + evalCompiledAt értékével, preamp nélkül", () => {
    const entry = makeEntry({ preamp: -9.5 });
    const curve = computeProfileMiniCurve(entry);
    expect(curve.dbL).toHaveLength(MINI_CURVE_POINTS);
    expect(MINI_CURVE_FREQS[0]).toBeCloseTo(20, 4);
    expect(MINI_CURVE_FREQS[MINI_CURVE_POINTS - 1]).toBeCloseTo(20000, 1);

    const compiled = compileBands(entry.bands, MINI_CURVE_SR);
    for (let i = 0; i < MINI_CURVE_POINTS; i += 9) {
      const expected = evalCompiledAt(compiled, MINI_CURVE_FREQS[i]!, MINI_CURVE_SR).magDb;
      expect(curve.dbL[i]).toBeCloseTo(expected, 4);
    }
  });

  it("±12 dB rögzített skálán levágja a kilógó értékeket", () => {
    const entry = makeEntry({ bands: [bell(80, 20, 1.0), bell(1000, -18, 1.0)], preamp: 0 });
    const curve = computeProfileMiniCurve(entry);
    const maxClamped = Math.max(...curve.clampedL);
    const minClamped = Math.min(...curve.clampedL);
    expect(maxClamped).toBe(MINI_CURVE_DB_LIMIT);
    expect(minClamped).toBe(-MINI_CURVE_DB_LIMIT);
  });

  it("külön bal/jobb sávoknál mindkét csatornát kiszámolja", () => {
    const entry = makeEntry({
      eqSplit: true,
      bands: [bell(100, 5, 1.4)],
      bandsR: [bell(100, -5, 1.4)],
    });
    const curve = computeProfileMiniCurve(entry);
    expect(curve.dbR).not.toBeNull();
    expect(curve.clampedR).not.toBeNull();
    // 100 Hz környékén ellentétes előjelűek
    const idx100 = MINI_CURVE_FREQS.findIndex((f) => f >= 100);
    expect(curve.dbL[idx100]!).toBeGreaterThan(2);
    expect(curve.dbR![idx100]!).toBeLessThan(-2);
  });

  it("kikapcsolt EQ-jú teljes lánc és tiszta IR-profilnál lapos vonal; Convolver jelölve", () => {
    const eqOffChain = makeEntry({
      bands: [bell(100, 8, 1.0)],
      chain: { v: 1, modules: { eq: 0, limiter: 1 } },
    });
    const c1 = computeProfileMiniCurve(eqOffChain);
    expect(c1.isFlat).toBe(true);
    expect(Math.max(...c1.dbL.map(Math.abs))).toBe(0);

    const irProfile = makeEntry({
      kind: "ir",
      bands: [bell(100, 8, 1.0)],
      ir: { id: "ir-1", name: "szoba.wav" },
    });
    const c2 = computeProfileMiniCurve(irProfile);
    expect(c2.isFlat).toBe(true);
    expect(c2.hasConvolver).toBe(true);
  });

  it("képernyőolvasó szöveg: két legnagyobb eltérés, laposnál „nem módosít”", () => {
    const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);
    const flat = computeProfileMiniCurve(makeEntry({ bands: [] }));
    expect(describeMiniCurve(flat, t)).toBe("nem módosít");

    const shaped = computeProfileMiniCurve(makeEntry({ bands: [bell(60, 4, 1.4), bell(230, -4, 2.0)] }));
    const desc = describeMiniCurve(shaped, t);
    expect(desc).toContain("mélykiemelés");
    expect(desc).toContain("vágás");
  });

  it("gyorstárazott: ugyanazon PresetEntry példányra nem számol újra, élő sáv nem érinti", () => {
    const entry = makeEntry();
    resetMiniCurveEvalCount();
    computeProfileMiniCurve(entry);
    computeProfileMiniCurve(entry);
    expect(miniCurveEvalStats.count).toBe(1);

    // Élő sávok módosítása nem változtatja a mentett profil görbéjét
    act(() => useDspStore.setState({ bands: [bell(1000, 12, 1.0)] }));
    const again = computeProfileMiniCurve(entry);
    expect(miniCurveEvalStats.count).toBe(1);
    expect(again.dbL).toEqual(computeProfileMiniCurve(entry).dbL);
  });
});

describe("ProfilePicker felület, csoportok, kereső, átnevezés, billentyűzet és teljesítmény", () => {
  it("csoportok: gyorsváltó és eszközhöz rendelés alapján, üres csoport nem látszik, névből nem találgat", () => {
    setupPresets(
      {
        "Nappali": makeEntry(),
        "Fejhallgató név de nincs hozzárendelve": makeEntry({ bands: [] }),
        "Stúdió": makeEntry({ eqSplit: true, bandsR: [bell(3000, 3, 1.4)] }),
        "Convolveres": makeEntry({ ir: { id: "ir-1", name: "korr.wav" } }),
      },
      "Nappali"
    );
    act(() => {
      useQuickProfiles.getState().setQuickProfile("speaker", "Nappali");
      useToolsStore.setState({
        autoProfile: {
          enabled: true,
          mappings: { headphones: "Stúdió", speakers: "", usb_dac: "", bluetooth: "" },
          devices: {},
        },
      });
    });

    act(() => root.render(<ProfileToolbar />));
    click(q("select-preset"));

    expect(q("preset-group-speaker")!.textContent).toBe("Hangfal");
    expect(q("preset-group-headphone")!.textContent).toBe("Fejhallgató");
    expect(q("preset-group-other")!.textContent).toBe("Többi");

    const options = [...document.querySelectorAll<HTMLElement>('[role="option"]')];
    expect(options.map((o) => o.dataset.presetName)).toEqual([
      "Nappali",
      "Stúdió",
      "Convolveres",
      "Fejhallgató név de nincs hozzárendelve",
    ]);

    // Convolver jelzés és buborék
    const badge = q("preset-convolver-badge")!;
    expect(badge.textContent).toBe("+ szűrőfájl");
    expect(badge.title).toBe("A szűrőfájl hatása nem látszik a görbén.");

    // Külön bal/jobb két vonallal
    const studioRow = options.find((o) => o.dataset.presetName === "Stúdió")!;
    expect(studioRow.querySelectorAll(".aq-profile-curve-path")).toHaveLength(2);
  });

  it("helyben átnevezés: F2 és ceruza, Enter ment, Esc elveti, üres/foglalt hiba, hivatkozások követése", () => {
    setupPresets({ Nappali: makeEntry(), Esti: makeEntry({ bands: [] }) }, "Nappali");
    act(() => {
      useQuickProfiles.getState().setQuickProfile("headphone", "Esti");
      useToolsStore.setState({
        autoProfile: {
          enabled: true,
          mappings: { headphones: "Esti", speakers: "", usb_dac: "", bluetooth: "" },
          devices: { "alsa.hp": "Esti" },
        },
      });
    });

    act(() => root.render(<ProfileToolbar />));
    click(q("select-preset"));

    // Nem aktív profil ("Esti") átnevezése ceruza gombbal
    const estiRow = [...document.querySelectorAll<HTMLElement>('[role="option"]')].find(
      (o) => o.dataset.presetName === "Esti"
    )!;
    click(estiRow.querySelector('[data-testid="btn-preset-inline-rename"]'));
    const input = q<HTMLInputElement>("input-preset-inline-rename")!;
    expect(input.value).toBe("Esti");

    // Üres név → hiba
    typeInto(input, "   ");
    keyDown(input, "Enter");
    expect(q("preset-rename-error")!.textContent).toBe("A név nem lehet üres");

    // Foglalt név → hiba
    typeInto(input, "Nappali");
    keyDown(input, "Enter");
    expect(q("preset-rename-error")!.textContent).toBe("Már van ilyen nevű profil");

    // Esc elveti
    keyDown(input, "Escape");
    expect(q("input-preset-inline-rename")).toBeNull();
    expect(useDspStore.getState().presetsDoc.presets).toHaveProperty("Esti");

    // F2-vel átnevezés érvényes névre → minden hivatkozás követi
    const listbox = q("profile-picker-listbox")!;
    // Esti a 0. elem (Fejhallgató csoport előbb van, mint Többi)
    keyDown(listbox, "Home");
    keyDown(listbox, "F2");
    const input2 = q<HTMLInputElement>("input-preset-inline-rename")!;
    expect(input2.value).toBe("Esti");
    typeInto(input2, "Éjszakai");
    keyDown(input2, "Enter");

    expect(q("input-preset-inline-rename")).toBeNull();
    expect(useDspStore.getState().presetsDoc.presets).toHaveProperty("Éjszakai");
    expect(useDspStore.getState().presetsDoc.presets).not.toHaveProperty("Esti");
    // Aktív profil változatlanul Nappali maradt
    expect(useDspStore.getState().presetsDoc.active).toBe("Nappali");
    // Gyorsváltó + automatikus váltás + eszközhöz rendelés követte
    expect(useQuickProfiles.getState().headphone).toBe("Éjszakai");
    expect(useToolsStore.getState().autoProfile.mappings.headphones).toBe("Éjszakai");
    expect(useToolsStore.getState().autoProfile.devices["alsa.hp"]).toBe("Éjszakai");
  });

  it("keresés és billentyűzet (nyíl, betűre ugrás, Enter, Esc, fókusz vissza a gombra)", () => {
    setupPresets(
      { Alfa: makeEntry(), Béta: makeEntry(), Gamma: makeEntry(), Delta: makeEntry() },
      "Alfa"
    );
    act(() => root.render(<ProfileToolbar />));
    const trigger = q<HTMLButtonElement>("select-preset")!;
    click(trigger);

    const listbox = q("profile-picker-listbox")!;
    // Nyíl le → Béta
    keyDown(listbox, "ArrowDown");
    expect(listbox.getAttribute("aria-activedescendant")).toContain("-opt-1");

    // Betűre ugrás: 'g' → Gamma (ABC-sorrend: Alfa, Béta, Delta, Gamma)
    keyDown(listbox, "g");
    expect(listbox.getAttribute("aria-activedescendant")).toContain("-opt-3");

    // Keresés: "del" → 1 találat, Enter kiválasztja és bezárja
    const search = q<HTMLInputElement>("input-preset-search")!;
    typeInto(search, "del");
    expect(q("preset-search-count")!.textContent).toBe("1 találat (4 profilból)");
    keyDown(search, "Enter");
    expect(useDspStore.getState().presetsDoc.active).toBe("Delta");
    expect(q("profile-picker-popup")).toBeNull();

    // Újranyitás és Esc bezárja
    click(trigger);
    expect(q("profile-picker-popup")).not.toBeNull();
    keyDown(q("profile-picker-listbox")!, "Escape");
    expect(q("profile-picker-popup")).toBeNull();
  });

  it("300 profilnál csak a látható sorok görbéi számolódnak", () => {
    const many: Record<string, PresetEntry> = {};
    for (let i = 1; i <= 300; i++) {
      many[`Profil ${String(i).padStart(3, "0")}`] = makeEntry({ bands: [bell(80 + i, 3, 1.4)] });
    }
    setupPresets(many, "Profil 001");
    resetMiniCurveEvalCount();

    act(() => root.render(<ProfileToolbar />));
    // Zárt állapotban 0 görbe számolódik
    expect(miniCurveEvalStats.count).toBe(0);

    click(q("select-preset"));
    // Nyitott állapotban csak a látható tartomány + overscan (~12–16 sor), NEM 300!
    expect(miniCurveEvalStats.count).toBeGreaterThan(0);
    expect(miniCurveEvalStats.count).toBeLessThan(30);
  });
});
