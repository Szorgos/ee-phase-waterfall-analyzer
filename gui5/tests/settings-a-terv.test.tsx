// A Beállítások az elfogadott terv szerint (asztal-A-beallitasok-5.png): bal oldalt kereső és a hat csoport a
// mostani állapot sorával, jobbra kártyák sorokkal, a ritkán kellő sorok „További beállítások (n)” mögött.
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { SETTINGS_SEARCH_KEYS } from "@/views/settings/settingsSearchKeys";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL_SYS = useSystemStore.getState();
const INITIAL_DSP = useDspStore.getState();
/** A terv öt csoportja; a hatodik, a Billentyűk (rajzok-2026-12-29-video2/7-billentyuk.png) egyetlen kártya: billentyuk.test.tsx */
const TABS = ["device", "output", "player", "rate", "general"] as const;
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (el: HTMLElement | null) => {
  expect(el).not.toBeNull();
  act(() => void el!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
};
const type = (el: HTMLInputElement, value: string) =>
  act(() => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const key = (el: HTMLElement, k: string) =>
  act(() => void el.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true })));

function render() {
  const slots = buildSettingsViewSlots();
  act(() => root.render(<>{slots.stage}</>));
  return slots;
}
const selected = () =>
  [...container.querySelectorAll<HTMLElement>('[role="tab"]')].find((b) => b.getAttribute("aria-selected") === "true")
    ?.dataset.testid;
const status = (id: string) => q(`settings-subtab-status-${id}`)!.textContent;
/** A sor, amelyikben az adott vezérlő áll, és a „További beállítások” része, ha abban van. */
const moreBodyOf = (testId: string) => q(testId)!.closest<HTMLElement>("[data-set-more-body]");

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  localStorage.clear();
  useSystemStore.setState(INITIAL_SYS, true);
  useDspStore.setState(INITIAL_DSP, true);
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeView: "settings",
    activeTargetId: "local",
    sampleRate: 96000,
    themePref: "system",
  });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("Beállítások az elfogadott terv szerint", () => {
  it("hat csoport a bal oldalon, mindegyik alatt a mostani állapot; oldalsó panel nincs", () => {
    act(() =>
      useDspStore.setState({
        currentSink: "dac0",
        outputSinks: [{ name: "dac0", desc: "USB DAC A" }],
      })
    );
    act(() =>
      useSystemStore.setState((s) => ({
        audioOpts: { ...s.audioOpts, buffer: 512, rateMode: "follow", replayGain: "album", upsampleRule: 0 },
      }))
    );
    const slots = render();
    expect(slots.inspector).toBeUndefined();

    const tabs = [...container.querySelectorAll<HTMLElement>('[role="tab"]')];
    expect(tabs.map((b) => b.dataset.testid)).toEqual([...TABS, "keys"].map((id) => `settings-subtab-${id}`));
    expect(tabs.map((b) => b.querySelector("span")!.textContent)).toEqual([
      "Eszköz",
      "Hangkimenet",
      "Lejátszó",
      "Mintavételezés",
      "Általános",
      "Billentyűk",
    ]);
    expect(q("settings-tablist")!.getAttribute("aria-orientation")).toBe("vertical");

    expect(status("device")).toBe("USB DAC A · 96 kHz");
    expect(status("output")).toBe("512 · A forrást követi");
    expect(status("player")).toBe("ReplayGain: Album szerint");
    expect(status("rate")).toBe("Kikapcsolva");
    expect(status("general")).toBe("Magyar · Rendszer");

    // Az állapotsor él: a beállítás változását követi
    act(() =>
      useSystemStore.setState((s) => ({
        audioOpts: { ...s.audioOpts, buffer: 0, rateMode: "fixed", fixedRate: 88200, replayGain: "off" },
      }))
    );
    expect(status("output")).toBe("Automatikus · Rögzített: 88.2 kHz");
    expect(status("player")).toBe("ReplayGain: Ki (bitpontos)");
    act(() => useDspStore.setState({ currentSink: "" }));
    expect(status("device")).toBe("Rendszer alapértelmezett · 96 kHz");
  });

  it("a nyilak, a Home és az End csoportot váltanak; a választás megmarad", () => {
    render();
    const tabs = [...container.querySelectorAll<HTMLElement>('[role="tab"]')];
    expect(selected()).toBe("settings-subtab-device");
    expect(q("settings-tab-device")).not.toBeNull();
    key(tabs[0]!, "ArrowDown");
    expect(selected()).toBe("settings-subtab-output");
    expect(q("settings-tab-output")).not.toBeNull();
    expect(q("settings-tab-device")).toBeNull();
    key(tabs[1]!, "ArrowUp");
    expect(selected()).toBe("settings-subtab-device");
    key(tabs[0]!, "ArrowRight");
    expect(selected()).toBe("settings-subtab-output");
    key(tabs[1]!, "ArrowLeft");
    expect(selected()).toBe("settings-subtab-device");
    key(tabs[0]!, "ArrowUp");
    expect(selected()).toBe("settings-subtab-keys");
    key(tabs[5]!, "Home");
    expect(selected()).toBe("settings-subtab-device");
    key(tabs[0]!, "End");
    expect(selected()).toBe("settings-subtab-keys");
    expect(localStorage.getItem("aqDevPane")).toBe("keys");
    expect(tabs[5]!.tabIndex).toBe(0);
    expect(tabs[0]!.tabIndex).toBe(-1);
  });

  it("minden csoport kártyákból áll, a kártyán cím, alatta sorok névvel és vezérlővel", () => {
    render();
    for (const id of TABS) {
      click(q(`settings-subtab-${id}`));
      const page = q(`settings-tab-${id}`)!;
      expect(page.classList.contains("aq-set-page"), id).toBe(true);
      const cards = [...page.children];
      expect(cards.length, id).toBeGreaterThanOrEqual(2);
      for (const card of cards) expect(card.classList.contains("aq-card"), `${id}: ${card.className}`).toBe(true);
      expect(page.querySelector(".aq-set-card-head > h2")!.textContent!.length, id).toBeGreaterThan(3);
      const rows = [...page.querySelectorAll<HTMLElement>(".aq-set-row")].filter((r) => r.querySelector(".aq-set-row-name"));
      expect(rows.length, id).toBeGreaterThanOrEqual(3);
      // Egy sorban a név áll elöl, a vezérlő utána
      for (const row of rows) {
        const ctl = row.querySelector(":scope > .aq-set-row-ctl");
        if (ctl) expect(row.firstElementChild!.classList.contains("aq-set-row-text"), id).toBe(true);
      }
    }
  });

  it("a kapcsoló jelölőnégyzet marad, „KI / BE” felirattal, és ugyanazt a beállítást váltja", () => {
    render();
    click(q("settings-subtab-output"));
    const sw = q("ao-keepawake-chk") as HTMLInputElement;
    expect(sw.type).toBe("checkbox");
    expect(sw.classList.contains("aq-set-switch")).toBe(true);
    expect(sw.dataset.off).toBe("KI");
    expect(sw.dataset.on).toBe("BE");
    expect(sw.checked).toBe(false);
    click(sw);
    expect(useSystemStore.getState().audioOpts.keepAwake).toBe(true);
    expect((q("ao-keepawake-chk") as HTMLInputElement).checked).toBe(true);
    // A sor a kapcsoló címkéje: a névre kattintva is vált
    click(sw.closest("label")!.querySelector<HTMLElement>(".aq-set-row-name"));
    expect(useSystemStore.getState().audioOpts.keepAwake).toBe(false);
  });

  it("a ritkán kellő sorok „További beállítások (n)” mögött állnak: a szám a sorok száma, csukva is a lapon vannak", () => {
    render();
    click(q("settings-subtab-player"));
    const more = q("settings-more")!;
    expect(more.textContent).toBe("További beállítások (3)");
    expect(more.getAttribute("aria-expanded")).toBe("false");
    const body = moreBodyOf("ao-rg-preamp")!;
    expect(body.hidden).toBe(true);
    expect(more.getAttribute("aria-controls")).toBe(body.id);
    expect(body.querySelectorAll(":scope > .aq-set-row").length).toBe(3);
    for (const id of ["ao-rg-preamp", "ao-rg-clip", "ao-preload"]) expect(moreBodyOf(id), id).toBe(body);
    // A gyakori sorok elöl vannak, nem a lenyíló részben
    for (const id of ["btn-player-library-roots", "ao-rg-select"]) expect(moreBodyOf(id), id).toBeNull();
    click(more);
    expect(more.getAttribute("aria-expanded")).toBe("true");
    expect(body.hidden).toBe(false);
    click(more);
    expect(body.hidden).toBe(true);

    // A szám követi, mit tud a motor: kizárólagos mód és DoP mellett a natív DSD sora is ott van
    act(() => useSystemStore.setState({ audioCaps: { exclusive: true, dop: true } }));
    expect(q("settings-more")!.textContent).toBe("További beállítások (4)");
    expect(moreBodyOf("ao-dsd-dop-chk")).toBe(body);
    expect(body.querySelectorAll(":scope > .aq-set-row").length).toBe(4);

    // Hangkimenet: a nevek és a szűkítések csak akkor vannak, ha a motor tudja a vevőt, illetve az UPnP-t
    click(q("settings-subtab-output"));
    expect(q("settings-more")).toBeNull();
    act(() => useSystemStore.setState({ audioCaps: { netRecv: true, upnp: true } }));
    expect(q("settings-more")!.textContent).toBe("További beállítások (4)");
    const outBody = moreBodyOf("ao-netrecv-name")!;
    expect(outBody.querySelectorAll(":scope > .aq-set-row").length).toBe(4);
    for (const id of ["ao-upnp-name", "ao-upnp-allow", "ao-upnp-fixed-chk"]) expect(moreBodyOf(id), id).toBe(outBody);
    for (const id of ["ao-netrecv-chk", "ao-upnp-chk", "btn-streamers-search"]) expect(moreBodyOf(id), id).toBeNull();

    // Általános: a grafika és a mozgás sora együtt maradt a régi címe alatt, a lenyitható részben
    click(q("settings-subtab-general"));
    expect(q("settings-more")!.textContent).toBe("További beállítások (11)");
    const genBody = moreBodyOf("settings-gfx-full")!;
    expect(genBody.querySelectorAll(".aq-set-row").length).toBe(11);
    const gfxGroup = q("settings-gfx")!.closest(".aq-set-group")!;
    expect(gfxGroup.querySelector(":scope > h3")!.textContent).toBe("Grafika és mozgás");
    expect(gfxGroup.contains(q("settings-motion-now"))).toBe(true);
    expect(moreBodyOf("settings-motion-now")).toBe(genBody);
    for (const id of ["settings-theme-select", "settings-lang-select", "settings-inspector-dock"]) expect(moreBodyOf(id), id).toBeNull();
  });

  it("a kereső a csoportok szövegeiben keres, a találat a csoportjára visz és megjelöli a helyét", () => {
    render();
    const input = q("settings-search") as HTMLInputElement;
    expect(input.getAttribute("aria-label")).toBe("Keresés a beállítások között");
    type(input, "R");
    expect(q("settings-search-hits")).toBeNull();
    type(input, "replayg");
    const hit = q("settings-search-hit-0")!;
    expect(hit.textContent).toBe("LejátszóReplayGain");
    expect(q("settings-search-hit-1")).toBeNull();
    click(hit);
    expect(selected()).toBe("settings-subtab-player");
    const marked = container.querySelector<HTMLElement>('[data-set-hit="true"]');
    expect(marked).not.toBeNull();
    expect(marked!.textContent).toBe("ReplayGain");
    expect(container.querySelector('[role="tabpanel"]')!.contains(marked)).toBe(true);
    type(input, "xyzq-nincs-ilyen");
    expect(q("settings-search-none")!.textContent).toBe("Nincs ilyen szöveg a beállítások között.");
    type(input, "");
    expect(q("settings-search-hits")).toBeNull();
  });

  it("a csukott részben lévő találat kinyitja a részt: a „További beállítások” sorát és a haladó szűrőét is", () => {
    render();
    const input = q("settings-search") as HTMLInputElement;
    type(input, "előerős");
    expect(q("settings-search-hit-0")!.textContent).toBe("LejátszóElőerősítés");
    click(q("settings-search-hit-0"));
    expect(selected()).toBe("settings-subtab-player");
    expect(moreBodyOf("ao-rg-preamp")!.hidden).toBe(false);
    expect(q("settings-more")!.getAttribute("aria-expanded")).toBe("true");
    expect(container.querySelector<HTMLElement>('[data-set-hit="true"]')!.textContent).toBe("Előerősítés");

    // A haladó szűrő sorai csukva nincsenek a dokumentumban: a találat a részt is kinyitja
    type(input, "sávszéless");
    expect(q("settings-search-hit-0")!.textContent).toBe("MintavételezésSávszélesség (%)");
    click(q("settings-search-hit-0"));
    expect(selected()).toBe("settings-subtab-rate");
    expect(q("ups-passband-input")).not.toBeNull();
    expect(moreBodyOf("ups-passband-input")!.hidden).toBe(false);
    expect(container.querySelector<HTMLElement>('[data-set-hit="true"]')!.textContent).toBe("Sávszélesség (%)");
  });

  it("sok találatnál nyolc látszik, és kiírja, hogy több is van", () => {
    render();
    type(q("settings-search") as HTMLInputElement, "ás");
    expect(container.querySelectorAll('[data-testid^="settings-search-hit-"]').length).toBe(8);
    expect(q("settings-search-more")!.textContent).toBe("Több találat is van; írj be többet.");
  });

  it("a kereső szókészlete a lapok mai forrásából való (generált fájl, nem maradhat el a kódtól)", () => {
    const hu = JSON.parse(fs.readFileSync(path.resolve(process.cwd(), "../i18n/gui/hu.json"), "utf8")) as Record<
      string,
      string
    >;
    const files: Record<keyof typeof SETTINGS_SEARCH_KEYS, string[]> = {
      device: ["DeviceTab"],
      output: ["OutputTab", "StreamerList"],
      player: ["PlayerTab"],
      rate: ["RateTab", "LoadAdvisorCard"],
      general: ["GeneralTab"],
      keys: ["KeysTab"],
    };
    for (const [tab, names] of Object.entries(files)) {
      const keys: string[] = [];
      for (const name of names) {
        const src = fs.readFileSync(path.resolve(process.cwd(), `src/views/settings/${name}.tsx`), "utf8");
        for (const m of src.matchAll(/\bt\("([A-Za-z0-9_.]+)"\)/g)) if (!keys.includes(m[1]!)) keys.push(m[1]!);
      }
      const expected = keys.filter((k) => {
        const v = hu[k];
        return typeof v === "string" && v.length <= 48 && !/[{}]/.test(v) && !/[.!?:]$/.test(v);
      });
      expect([...SETTINGS_SEARCH_KEYS[tab as keyof typeof SETTINGS_SEARCH_KEYS]], tab).toEqual(expected);
      expect(expected.length, tab).toBeGreaterThan(3);
    }
  });
});
