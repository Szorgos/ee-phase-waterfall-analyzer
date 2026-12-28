/**
 * A tulajdonos megjegyzései a win-proba-540a próbacsomagra (2026-12-24), Hangzás nézet:
 * - P1: a „Hallod: Feldolgozott / Eredeti” váltó az EQ-fejléc sorában van („ezeket tedd egy sorba”);
 * - P2: vízszintes, húzható elválasztó a grafikon és a Sávtáblázat között („mint oldalt”);
 * - P3: a Preamp mező a leghosszabb értékre van mérve (a „-5.68” utolsó számjegye levágódott);
 * - P4: a Sávtáblázat nyila arra mutat, amerre a tábla mozdul (alulról nyílik felfelé).
 * A valódi összetevők futnak a valódi tárral; a motor felé menő üzeneteket a `sent` gyűjti.
 */
import fs from "node:fs";
import path from "node:path";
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

import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import {
  clampBandTableHeight,
  EQ_BAND_TABLE_H_DEFAULT,
  EQ_BAND_TABLE_H_KEY,
  EQ_BAND_TABLE_H_MAX_FALLBACK,
  EQ_BAND_TABLE_H_MIN,
  EQ_BAND_TABLE_OPEN_KEY,
  EqBandTable,
} from "@/views/sound/EqBandTable";
import { EqHeaderControls } from "@/views/sound/EqHeaderControls";
import { eqHeaderOnStage } from "@/views/sound/ListenSwitch";
import { ProfileToolbar } from "@/views/sound/ProfileToolbar";
import { loadI18nAndRo } from "./measureHarness";

let container: HTMLDivElement;
let root: Root;
/** A húzás képkockánként egyszer méretez: a tesztben a kért képkockákat a `flushFrames` futtatja le. */
let frames: FrameRequestCallback[] = [];
const flushFrames = () =>
  act(() => {
    const run = frames;
    frames = [];
    for (const cb of run) cb(0);
  });

const render = (node: ReactNode) => act(() => root.render(node));
const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  container.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
const band = (freq: number, gain: number, qv = 1, type = 1) => ({ type, freq, gain, q: qv, mode: 0, slope: 0 }) as never;
const css = (rel: string) =>
  fs.readFileSync(path.resolve(process.cwd(), rel), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  sent.splice(0);
  localStorage.clear();
  frames = [];
  vi.stubGlobal("requestAnimationFrame", (cb: FrameRequestCallback) => frames.push(cb));
  vi.stubGlobal("cancelAnimationFrame", () => {
    frames = [];
  });
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  useDspStore.setState({
    hasEngineState: true,
    bands: [band(60, 3), band(120, -4, 2), band(900, 1.5)],
    bandsR: [],
    eqSplit: false,
    eqActiveChannel: "L",
    selectedBandIndex: 0,
    editZone: 0,
    preamp: -5.68,
    preampOrigin: "manual",
    stageMode: "curve",
    selectedModule: "eq",
    ir: null,
    ab: { ...useDspStore.getState().ab, eq: false, conv: false },
    modules: { ...useDspStore.getState().modules, eq: true, convolver: false, limiter: false },
  });
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.unstubAllGlobals();
});

describe("P1: a „Hallod” váltó az EQ-fejléc sorában", () => {
  it("Görbe nézetben, kijelölt Equalizernél a váltó a fejléc fő sorában ül, és az eszköztárban nincs másodpéldány", () => {
    render(
      <>
        <ProfileToolbar />
        <EqHeaderControls />
      </>
    );
    const all = container.querySelectorAll('[data-testid="listen-switch"]');
    expect(all).toHaveLength(1);
    const sw = all[0] as HTMLElement;
    expect(sw.getAttribute("data-place")).toBe("eq-header");
    // ugyanabban a sorban, mint az EQ kapcsolója, az EQ mód és a Preamp
    const main = sw.closest(".aq-eq-header-main")!;
    expect(main).not.toBeNull();
    for (const id of ["btn-eq-header-toggle", "select-eq-mode", "preamp-control", "btn-auto-preamp"]) {
      expect(main.contains(q(id)), id).toBe(true);
    }
    expect(container.querySelector(".aq-sound-toolbar")!.contains(sw)).toBe(false);
    // a felirat és a hozzáférhető név megvan; a két szegmens a régi azonosítóval
    expect(sw.querySelector(".aq-listen-label")!.textContent).toBe("Hallod:");
    expect(sw.querySelector('[role="group"]')!.getAttribute("aria-label")).toContain("összehasonlítás");
    expect(q("btn-eq-ab-processed")!.getAttribute("aria-pressed")).toBe("true");
    expect(q("btn-eq-ab-original")!.textContent).toBe("Eredeti");
  });

  it("a fejlécbeli váltó ugyanazt az üzenetet küldi, mint eddig, és követi az állapotot", () => {
    render(<EqHeaderControls />);
    act(() => q("btn-eq-ab-original")!.click());
    expect(sent.filter((m) => m.type.endsWith("_compare"))).toEqual([{ type: "set_eq_compare", compare: 1 }]);
    expect(q("btn-eq-ab-original")!.getAttribute("aria-pressed")).toBe("true");
    act(() => q("btn-eq-ab-processed")!.click());
    expect(sent.filter((m) => m.type.endsWith("_compare")).at(-1)).toEqual({ type: "set_eq_compare", compare: 0 });
    // ha semmi nem szól feldolgozva: letiltva, halványan, és a buboréksúgó megmondja, miért
    act(() => useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false, convolver: false } }));
    expect(q<HTMLButtonElement>("btn-eq-ab-original")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("listen-switch")!.getAttribute("data-active")).toBe("false");
    expect(q("listen-switch")!.getAttribute("title")).toContain("kapcsold be az Equalizert vagy a Convolvert");
  });

  it.each([
    ["3D vízesés", { stageMode: "waterfall", selectedModule: "eq" }],
    ["Analóg", { stageMode: "analog", selectedModule: "eq" }],
    ["más modul színpada", { stageMode: "curve", selectedModule: "limiter" }],
  ] as const)("ahol nincs EQ-fejléc (%s), a váltó az eszköztárban marad, és ott is működik", (_n, st) => {
    act(() => useDspStore.setState(st as never));
    expect(eqHeaderOnStage(st.stageMode, st.selectedModule)).toBe(false);
    render(<ProfileToolbar />);
    const sw = q("listen-switch")!;
    expect(sw.getAttribute("data-place")).toBe("toolbar");
    expect(container.querySelector(".aq-sound-toolbar")!.contains(sw)).toBe(true);
    act(() => q("btn-eq-ab-original")!.click());
    expect(sent.filter((m) => m.type.endsWith("_compare"))).toEqual([{ type: "set_eq_compare", compare: 1 }]);
  });

  it("CSS-szerződés: a fejlécben a váltó a sor vezérlőivel egy magasságú, és szűk fejlécben csak a „Hallod:” szó marad el", () => {
    const app = css("src/styles/app.css");
    // a fejléc két szegmentált váltója (a „Hallod” és a csatornaválasztó) ugyanazt a méretet kapja; fémen nem
    const seg = /:root:not\(\[data-btn="metal"\]\) \.aq-listen\[data-place="eq-header"\] \.aq-seg,\s*:root:not\(\[data-btn="metal"\]\) \.aq-eq-header-main > \.aq-eq-ch-seg\s*\{([^}]*)\}/.exec(app)![1]!;
    expect(seg).toMatch(/grid-auto-columns:\s*auto/);
    expect(seg).toMatch(/padding:\s*1px/);
    const btn = /:root:not\(\[data-btn="metal"\]\) \.aq-listen\[data-place="eq-header"\] \.aq-seg > button,\s*:root:not\(\[data-btn="metal"\]\) \.aq-eq-header-main > \.aq-eq-ch-seg > button\s*\{([^}]*)\}/.exec(app)![1]!;
    // 20 px gomb + 2 × 1 px belső margó + 2 × 1 px keret = 24 px, mint az .aq-eq-ctl-sm vezérlők
    expect(btn).toMatch(/height:\s*20px/);
    expect(app).toMatch(/\.aq-eq-header\s*\{[^}]*container-type:\s*inline-size;[^}]*container-name:\s*eqhdr/);
    const narrow = /@container eqhdr \(max-width:\s*(\d+)px\)\s*\{\s*\.aq-listen\[data-place="eq-header"\] \.aq-listen-label\s*\{\s*display:\s*none/.exec(app)!;
    // 1440 px-es ablakban, alap szélességű oldalsó panellel a fejléc belső szélessége 1038 px (mérve): ott a
    // „Hallod:” szó már elmarad; 1500 px-es ablakban (1098 px) megjelenik
    expect(Number(narrow[1])).toBeGreaterThan(1038);
    expect(Number(narrow[1])).toBeLessThan(1098);
    // a váltó maga soha nincs elrejtve
    expect(app).not.toMatch(/\.aq-listen(\[[^\]]*\])?\s*\{[^}]*display:\s*none/);
  });

  it("külön bal / jobb szerkesztésnél a szűk fejléc tömörebb, de minden felirat megmarad a dokumentumban", () => {
    act(() => useDspStore.setState({ eqSplit: true, bandsR: [band(80, 2)] }));
    render(<EqHeaderControls />);
    const header = q("eq-header-controls")!;
    expect(header.getAttribute("data-split")).toBe("true");
    // a csatornaválasztó a „Hallod” váltó mellett, vele egyforma méretben
    const ch = q("btn-eq-ch-l")!.parentElement!;
    expect(ch.className).toContain("aq-eq-ch-seg");
    expect(ch.parentElement).toBe(q("listen-switch")!.parentElement);
    // a „További beállítások” gomb szövege ugyanaz; a toldat külön elemben van, hogy szűk fejlécben elmaradhasson
    const more = q("btn-eq-more-menu")!;
    expect(more.textContent).toBe("További beállítások: Külön B / J");
    expect(more.querySelector(".aq-eq-menu-state-split")!.textContent).toBe(": Külön B / J");
    // a Preamp forrása (a címke szava) a mező buboréksúgójában is megvan
    const origin = q("preamp-origin")!.textContent!;
    expect(origin.length).toBeGreaterThan(0);
    expect(q("input-preamp")!.getAttribute("title")).toContain(origin);
    // ha más állás is van a gombon (pl. Decramp), a toldat nem rejthető el: az csak onnan látszik
    act(() => useDspStore.setState({ decramp: 1 }));
    expect(q("btn-eq-more-menu")!.textContent).toContain("Külön B / J");
    expect(q("btn-eq-more-menu")!.querySelector(".aq-eq-menu-state-split")).toBeNull();
    act(() => useDspStore.setState({ decramp: 0, eqSplit: false, bandsR: [] }));
    expect(q("eq-header-controls")!.hasAttribute("data-split")).toBe(false);
    expect(q("btn-eq-more-menu")!.textContent).toBe("További beállítások");

    const app = css("src/styles/app.css");
    const split = /@container eqhdr \(max-width:\s*(\d+)px\)\s*\{\s*\.aq-eq-header\[data-split\] \.aq-listen\[data-place="eq-header"\] \.aq-listen-label,\s*\.aq-eq-header\[data-split\] \.aq-eq-menu-state-split\s*\{\s*display:\s*none/.exec(app)!;
    expect(Number(split[1])).toBeGreaterThan(1098);
    // a forrás címkéje és a „dB” szűk fejlécben csak látványra tűnik el (a képernyőolvasónak megmarad), és csak
    // külön B / J módban
    const origin2 = /\.aq-eq-header\[data-split\] \.aq-eq-header-main \.aq-preamp-origin,\s*\.aq-eq-header\[data-split\] \.aq-eq-header-main \.aq-preamp-unit\s*\{([^}]*)\}/.exec(app)![1]!;
    expect(origin2).toMatch(/clip-path:\s*inset\(50%\)/);
    expect(origin2).not.toMatch(/display:\s*none/);
    expect(app).not.toMatch(/\.aq-preamp-origin\s*\{[^}]*display:\s*none/);
  });
});

describe("P2: húzható elválasztó a grafikon és a Sávtáblázat között", () => {
  const sep = () => q("eq-band-table-resizer")!;
  const body = () => container.querySelector<HTMLElement>(".aq-eq-table-body")!;
  const key = (k: string, shiftKey = false) =>
    act(() => {
      sep().dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true }));
    });
  const pointer = (kind: string, y: number) => {
    const ev = new MouseEvent(kind, { bubbles: true, button: 0, clientX: 300, clientY: y });
    Object.defineProperty(ev, "pointerId", { value: 1 });
    act(() => {
      sep().dispatchEvent(ev);
    });
    flushFrames();
  };

  it("vízszintes elválasztó a táblázat tetején, hozzáférhető névvel; alapméretben a táblázat a tartalmához igazodik", () => {
    render(<EqBandTable />);
    const s = sep();
    expect(s.getAttribute("role")).toBe("separator");
    expect(s.getAttribute("aria-orientation")).toBe("horizontal");
    expect(s.tabIndex).toBe(0);
    expect(s.getAttribute("aria-label")).toBe("A Sávtáblázat magassága (húzás vagy a nyilak; dupla kattintás: alapméret)");
    expect(s.getAttribute("title")).toBe(s.getAttribute("aria-label"));
    expect(s.getAttribute("aria-controls")).toBe(body().id);
    expect(s.getAttribute("aria-valuemin")).toBe(String(EQ_BAND_TABLE_H_MIN));
    expect(s.getAttribute("aria-valuenow")).toBe(String(EQ_BAND_TABLE_H_DEFAULT));
    expect(s.getAttribute("aria-valuetext")).toBe("alapméret");
    // a táblázat szakaszának első eleme: a grafikon (és az Összevetés sora) meg a táblázat határán ül
    expect(q("eq-band-table")!.firstElementChild).toBe(s);
    expect(body().style.height).toBe("");
    expect(body().hasAttribute("data-sized")).toBe(false);
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBeNull();
  });

  it("billentyűzettel: ↑ nagyobb, ↓ kisebb (Shift: nagy lépés), Home és End a két határ, Enter az alapméret; megjegyzi", () => {
    render(<EqBandTable />);
    key("ArrowUp");
    expect(body().style.height).toBe("192px");
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBe("192");
    expect(sep().getAttribute("aria-valuenow")).toBe("192");
    expect(sep().getAttribute("aria-valuetext")).toBe("192 px");
    expect(body().getAttribute("data-sized")).toBe("true");
    key("ArrowUp", true);
    expect(body().style.height).toBe("256px");
    key("ArrowDown");
    expect(body().style.height).toBe("240px");
    key("ArrowDown", true);
    expect(body().style.height).toBe("176px");
    key("Home");
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MIN}px`);
    key("ArrowDown");
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MIN}px`);
    key("End");
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MAX_FALLBACK}px`);
    key("ArrowUp");
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MAX_FALLBACK}px`);
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBe(String(EQ_BAND_TABLE_H_MAX_FALLBACK));
    key("Enter");
    expect(body().style.height).toBe("");
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBeNull();
    // más billentyű nem nyúl hozzá
    key("a");
    expect(body().style.height).toBe("");
  });

  it("húzás: felfelé nő, lefelé csökken, a határokon megáll; elengedéskor megjegyzi, dupla kattintásra alapméret", () => {
    render(<EqBandTable />);
    pointer("pointerdown", 400);
    expect(sep().getAttribute("data-active")).toBe("true");
    expect(document.documentElement.classList.contains("e2-resizing-y")).toBe(true);
    pointer("pointermove", 340);
    expect(body().style.height).toBe("236px");
    // húzás közben még nincs mentés
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBeNull();
    pointer("pointermove", 430);
    expect(body().style.height).toBe("146px");
    pointer("pointermove", 900);
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MIN}px`);
    pointer("pointermove", -2000);
    expect(body().style.height).toBe(`${EQ_BAND_TABLE_H_MAX_FALLBACK}px`);
    // két mozdulat egy képkockán belül: a képkocka az utolsót alkalmazza
    act(() => {
      for (const y of [380, 300]) {
        const ev = new MouseEvent("pointermove", { bubbles: true, button: 0, clientX: 300, clientY: y });
        Object.defineProperty(ev, "pointerId", { value: 1 });
        sep().dispatchEvent(ev);
      }
    });
    expect(frames).toHaveLength(1);
    pointer("pointerup", 300);
    expect(body().style.height).toBe("276px");
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBe("276");
    expect(sep().hasAttribute("data-active")).toBe(false);
    expect(document.documentElement.classList.contains("e2-resizing-y")).toBe(false);
    // elengedés után a mozgás már nem méretez
    pointer("pointermove", 100);
    expect(body().style.height).toBe("276px");
    act(() => {
      sep().dispatchEvent(new MouseEvent("dblclick", { bubbles: true }));
    });
    expect(body().style.height).toBe("");
    expect(localStorage.getItem(EQ_BAND_TABLE_H_KEY)).toBeNull();
  });

  it("a megjegyzett magasság újranyitáskor visszajön; hibás tárolt érték helyett alapméret; csukott táblánál nincs elválasztó", () => {
    localStorage.setItem(EQ_BAND_TABLE_H_KEY, "240");
    render(<EqBandTable />);
    expect(body().style.height).toBe("240px");
    act(() => root.unmount());
    root = createRoot(container);
    for (const bad of ["abc", "10", "-50", ""]) {
      localStorage.setItem(EQ_BAND_TABLE_H_KEY, bad);
      render(<EqBandTable />);
      expect(body().style.height, bad).toBe("");
      act(() => root.unmount());
      root = createRoot(container);
    }
    localStorage.setItem(EQ_BAND_TABLE_H_KEY, "240");
    localStorage.setItem(EQ_BAND_TABLE_OPEN_KEY, "0");
    render(<EqBandTable />);
    expect(q("eq-band-table-resizer")).toBeNull();
    // kinyitva ugyanazzal a magassággal jön vissza
    act(() => q("btn-eq-band-table")!.click());
    expect(q("eq-band-table-resizer")).not.toBeNull();
    expect(body().style.height).toBe("240px");
  });

  it("a határolás: legalább a fejléc és két sor, legfeljebb annyi, hogy a grafikonnak maradjon hely", () => {
    expect(EQ_BAND_TABLE_H_MIN).toBeGreaterThanOrEqual(72);
    expect(EQ_BAND_TABLE_H_MIN).toBeLessThan(EQ_BAND_TABLE_H_DEFAULT);
    expect(clampBandTableHeight(10, 400)).toBe(EQ_BAND_TABLE_H_MIN);
    expect(clampBandTableHeight(999, 400)).toBe(400);
    expect(clampBandTableHeight(200.4, 400)).toBe(200);
    // ha a hely a legkisebbnél is kevesebb, a legkisebb marad (a táblázat nem tűnik el)
    expect(clampBandTableHeight(300, 20)).toBe(EQ_BAND_TABLE_H_MIN);
  });

  it("CSS-szerződés: ugyanaz a rajz, mint az oldalsó panel méretezőjénél, és az állított magasság felülírja a 176 px-es plafont", () => {
    const app = css("src/styles/app.css");
    const shell = css("src/shell/inspektor/shell.css");
    const r = /\.aq-eq-table-resizer\s*\{([^}]*)\}/.exec(app)![1]!;
    expect(r).toMatch(/cursor:\s*row-resize/);
    expect(r).toMatch(/touch-action:\s*none/);
    expect(r).toMatch(/height:\s*8px/);
    expect(app).toMatch(/\.aq-eq-table-resizer:hover::after,\s*\.aq-eq-table-resizer\[data-active="true"\]::after\s*\{\s*background-color:\s*var\(--accent\)/);
    expect(app).toMatch(/\.aq-eq-table-resizer:focus-visible\s*\{\s*outline:\s*2px solid var\(--focus\)/);
    // az oldalsó panelé ugyanilyen: 8 px-es fogósáv, 2 px-es kiemelt vonal, fókuszkeret
    expect(shell).toMatch(/\.e2-insp-resizer-h\s*\{[^}]*height:\s*8px;[^}]*cursor:\s*row-resize/);
    expect(shell).toMatch(/\.e2-insp-resizer:focus-visible\s*\{\s*outline:\s*2px solid var\(--focus\)/);
    expect(app).toMatch(/\.aq-eq-table-body\s*\{[^}]*max-height:\s*176px/);
    expect(app).toMatch(/\.aq-eq-table-body\[data-sized="true"\]\s*\{\s*max-height:\s*none/);
    expect(app).toMatch(/\.aq-eq-table\s*\{[^}]*position:\s*relative/);
  });
});

describe("P3: a számmezők a leghosszabb értékre mérve", () => {
  it("a Preamp mező szélessége hat karakterre és a léptetőnyilakra van számolva, a mező pedig a valódi értéket mutatja", () => {
    const app = css("src/styles/app.css");
    const rule = /\.aq-num-input\.aq-preamp-input\s*\{([^}]*)\}/.exec(app)![1]!;
    const m = /width:\s*calc\((\d+)ch \+ (\d+)px\)/.exec(rule)!;
    // „-36.00” és „-24.00”: hat karakter; a többi: 2 × 7 px belső margó, 2 px keret, kb. 16 px léptetőnyíl
    expect(Number(m[1])).toBeGreaterThanOrEqual(6);
    expect(Number(m[2])).toBeGreaterThanOrEqual(14 + 2 + 16);
    expect(rule).not.toMatch(/width:\s*64px/);
    const base = /(^|[}\s])\.aq-num-input\s*\{([^}]*)\}/.exec(app)![2]!;
    expect(base).toMatch(/padding:\s*0 7px/);
    render(<EqHeaderControls />);
    const input = q<HTMLInputElement>("input-preamp")!;
    expect(input.value).toBe("-5.68");
    expect(input.min).toBe("-36");
    expect(input.className).toContain("aq-preamp-input");
  });

  it("a Sávtáblázat számoszlopai a legkisebb szélességükön is kiférnek (frekvencia, erősítés, Q)", () => {
    const app = css("src/styles/app.css");
    const cols = /\.aq-eq-table-head,\s*\.aq-eq-table-row\s*\{[^}]*grid-template-columns:\s*([^;]+);/.exec(app)![1]!;
    const mins = [...cols.matchAll(/minmax\((\d+)px/g)].map((x) => Number(x[1]));
    // típus, frekvencia, erősítés, Q; a számmezőben a szövegnek a 31 px-es keret (margó, keret, nyilak) után
    // 5–6 karakter kell 12 px-es, kb. 7,2 px széles betűvel
    expect(mins).toHaveLength(4);
    const room = (min: number) => min - 31;
    expect(room(mins[1]!)).toBeGreaterThanOrEqual(5 * 7.2); // „24000”
    expect(room(mins[2]!)).toBeGreaterThanOrEqual(5 * 7.2); // „-36.0”
    expect(room(mins[3]!)).toBeGreaterThanOrEqual(6 * 7.2); // „100.00”
  });
});

describe("P4: a Sávtáblázat nyila arra mutat, amerre a tábla mozdul", () => {
  it("nyitva lefelé (arra csukódik), csukva felfelé (alulról nyílik)", () => {
    render(<EqBandTable />);
    const dir = () => q("btn-eq-band-table")!.querySelector("svg")!.getAttribute("data-dir");
    expect(q("btn-eq-band-table")!.getAttribute("aria-expanded")).toBe("true");
    expect(dir()).toBe("down");
    act(() => q("btn-eq-band-table")!.click());
    expect(q("btn-eq-band-table")!.getAttribute("aria-expanded")).toBe("false");
    expect(dir()).toBe("up");
  });

  it("a Most szól jelút-sorának nyila: az ikon felfelé mutat, nyitva a CSS fordítja lefelé", () => {
    const src = fs.readFileSync(path.resolve(process.cwd(), "src/views/nowplaying/DspCard.tsx"), "utf8");
    expect(src).toMatch(/<ChevronUp size=\{14\} className="aq-np-dsp-chevron"/);
    expect(src).not.toMatch(/ChevronDown/);
    const app = css("src/styles/app.css");
    expect(app).toMatch(/\.aq-np-dsp-card\[data-open="true"\] \.aq-np-dsp-chevron\s*\{\s*transform:\s*rotate\(180deg\)/);
  });
});
