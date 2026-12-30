// Billentyűk (elfogadott rajz: _eszkozok/rajzok-2026-12-29-video2/7-billentyuk.png): tároló, kiosztható billentyűk, és a
// Beállítások lapja: átírás, ütközés, visszaállítás, keresés. A figyelőket a valódi felület (Shell, videó) használja.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { assignable, comboOf, isListed, KEY_ACTIONS, KEY_DEFAULTS, keyActionOf, keyLabel, setOptionalKeys, STORAGE_KEYS, useKeysStore } from "@/store/keysStore";
import { useQueueKeys } from "@/components/useQueueKeys";
import { usePlayerStore } from "@/store/playerStore";
import { translate } from "@/i18n";
import { playerReasons } from "@/utils/playerReasons";
import { queueSize } from "@/utils/queueSize";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { loadI18nAndRo } from "./measureHarness";

let box: HTMLDivElement;
let root: Root;
const q = (id: string) => box.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const click = (id: string) => {
  const el = q(id);
  expect(el, id).not.toBeNull();
  act(() => { el!.focus(); el!.click(); });
};
const press = (init: KeyboardEventInit, target: EventTarget = document.activeElement ?? document.body) => {
  const e = new KeyboardEvent("keydown", { bubbles: true, cancelable: true, ...init });
  act(() => void target.dispatchEvent(e));
  return e;
};
const type = (id: string, value: string) =>
  act(() => {
    const el = q(id) as HTMLInputElement;
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
/** Film és új képességek nélkül ennyi művelet látszik */
const LISTED = KEY_ACTIONS.filter((a) => isListed(a, []));
const keys = () => useKeysStore.getState().keys;
const ev = (init: KeyboardEventInit) => new KeyboardEvent("keydown", init);

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  localStorage.setItem("aqDevPane", "keys");
  act(() => { useKeysStore.getState().resetAll(); setOptionalKeys([]); });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "settings", activeTargetId: "local" });
  box = document.createElement("div");
  document.body.appendChild(box);
  root = createRoot(box);
});
afterEach(() => {
  act(() => root.unmount());
  box.remove();
});
const render = () => act(() => root.render(<>{buildSettingsViewSlots().stage}</>));

describe("a billentyűk tárolója", () => {
  it("a leütés neve: módosítók, betű nagybetűvel, írásjel a kapott jelével; módosító és készülő ékezet magában semmi", () => {
    expect(comboOf(ev({ key: "f" }))).toBe("F");
    expect(comboOf(ev({ key: "F", shiftKey: true }))).toBe("Shift+F");
    expect(comboOf(ev({ key: "?", shiftKey: true }))).toBe("?");
    expect(comboOf(ev({ key: " ", code: "Space" }))).toBe("Space");
    expect(comboOf(ev({ key: "o", metaKey: true }))).toBe("Mod+O");
    const mac = vi.spyOn(window.navigator, "platform", "get").mockReturnValue("MacIntel");
    expect(comboOf(ev({ key: "¡", code: "Digit1", altKey: true }))).toBe("Alt+1");
    mac.mockRestore();
    // magyar kiosztáson az Ö a Digit0, az Ü a Minus helyén van: a jele számít, nem a helye
    expect(comboOf(ev({ key: "ö", code: "Digit0", altKey: true }))).toBe("Alt+Ö");
    expect(comboOf(ev({ key: "1", code: "Digit1", altKey: true }))).toBe("Alt+1");
    expect(comboOf(ev({ key: "@", ctrlKey: true, altKey: true, modifierAltGraph: true }))).toBe("@");
    for (const key of ["Shift", "Dead", "AltGraph"]) expect(comboOf(ev({ key }))).toBeNull();
    expect(keyLabel("Alt+Shift+ArrowLeft", "Szóköz")).toBe("Alt+Shift+←");
  });

  it("a rendszer, a böngésző és a program saját billentyűi nem oszthatók ki; minden alapbillentyű igen", () => {
    for (const c of ["Mod+W", "Mod+T", "Mod+Shift+T", "Mod+Alt+A", "Mod+C", "Alt+F4", "Alt+Space", "Alt+ArrowLeft", "Alt+Shift+ArrowLeft", "Escape", "Tab", "Shift+Tab", "Enter", "F5", "Shift+F5", "F11", "F12", "MediaPlayPause", "AudioVolumeUp"]) expect(assignable(c), c).toBe(false);
    for (const c of ["B", "Shift+B", "Alt+7", "F2", "ArrowLeft", "+", "-", "Ű", ...Object.values(KEY_DEFAULTS)]) expect(assignable(c), c).toBe(true);
    useKeysStore.getState().assign("mute", "Mod+W");
    expect(keys().mute).toBe("M");
  });

  it("egy billentyű egy műveleté: akitől elveszik, billentyű nélkül marad, és visszaállításkor visszakapja", () => {
    const { assign } = useKeysStore.getState();
    assign("mute", "S");
    expect([keys().mute, keys().snapshot]).toEqual(["S", ""]);
    expect(JSON.parse(localStorage.getItem(STORAGE_KEYS)!)).toEqual({ mute: "S" });
    assign("mute", "M");
    expect([keys().mute, keys().snapshot]).toEqual(["M", "S"]);
    expect(localStorage.getItem(STORAGE_KEYS)).toBeNull();
    // átírttól vett billentyű
    assign("mute", "B");
    assign("fullscreen", "B");
    expect([keys().mute, keys().fullscreen]).toEqual(["", "B"]);
    // két művelet egymás billentyűjével
    useKeysStore.getState().resetAll();
    assign("mute", "S");
    assign("snapshot", "M");
    expect([keys().mute, keys().snapshot]).toEqual(["S", "M"]);
    const used = KEY_ACTIONS.map((a) => keys()[a]).filter(Boolean);
    expect(new Set(used).size).toBe(used.length);
  });

  it("a mentett átírás újraindítás után él; a hibás, ismétlődő vagy tiltott bejegyzés kimarad", async () => {
    localStorage.setItem(STORAGE_KEYS, JSON.stringify({ mute: "S", snapshot: "S", fullscreen: "Mod+W", open: 5, ismeretlen: "X" }));
    vi.resetModules();
    const fresh = await import("@/store/keysStore");
    expect(fresh.useKeysStore.getState().own).toEqual({ mute: "S" });
    expect(fresh.useKeysStore.getState().keys.fullscreen).toBe("F");
    localStorage.setItem(STORAGE_KEYS, "{hibas");
    vi.resetModules();
    expect((await import("@/store/keysStore")).useKeysStore.getState().keys).toEqual(KEY_DEFAULTS);
  });

  it("sérült tárolt érték (kisbetűs, ismeretlen nevű, rossz sorrendű módosító) kimarad; a szabályos és ékezetes megmarad", async () => {
    localStorage.setItem(STORAGE_KEYS, JSON.stringify({
      play: "a",                  // kisbetűs: nem szabályos
      mute: "Ismeretlen",         // ismeretlen billentyűnév
      fullscreen: "Shift+Alt+F",  // rossz sorrendű módosítók
      snapshot: "Ctrl+B",         // nem Mod+
      subtitles: "ö",             // kisbetűs ékezetes
      seekBack: "Shift+?",        // írásjel Shift+-szal Alt/Mod nélkül
      seekForward: "Alt+Shift+B", // szabályos
      volumeUp: "Ű",              // szabályos ékezetes
      volumeDown: "Ж",            // szabályos nem latin nagybetű
      framePrev: "あ",            // szabályos nem latin (kis/nagybetű nélküli)
      frameNext: "F2",            // szabályos elnevezett
    }));
    vi.resetModules();
    const fresh = await import("@/store/keysStore");
    const st = fresh.useKeysStore.getState();
    expect(st.own).toEqual({ seekForward: "Alt+Shift+B", volumeUp: "Ű", volumeDown: "Ж", framePrev: "あ", frameNext: "F2" });
    expect(st.keys.play).toBe(KEY_DEFAULTS.play);
    expect(st.keys.mute).toBe(KEY_DEFAULTS.mute);
    expect(st.keys.fullscreen).toBe(KEY_DEFAULTS.fullscreen);
    expect(st.keys.snapshot).toBe(KEY_DEFAULTS.snapshot);
    expect(st.keys.subtitles).toBe(KEY_DEFAULTS.subtitles);
    expect(st.keys.seekBack).toBe(KEY_DEFAULTS.seekBack);
    expect(st.keys.seekForward).toBe("Alt+Shift+B");
    expect(st.keys.volumeUp).toBe("Ű");
    expect(st.keys.volumeDown).toBe("Ж");
    expect(st.keys.framePrev).toBe("あ");
    expect(st.keys.frameNext).toBe("F2");
  });

  it("gépelés közben a karaktert adó billentyű nem művelet, a Ctrl-os és az Altos igen (Macen az Option ír); a vezérlők a saját billentyűiket megtartják", () => {
    const at = (html: string, init: KeyboardEventInit) => {
      const d = document.createElement("div");
      d.innerHTML = html;
      document.body.append(d);
      let got: string | null = "nem futott";
      d.addEventListener("keydown", (e) => { got = keyActionOf(e); });
      d.firstElementChild!.dispatchEvent(new KeyboardEvent("keydown", { bubbles: true, ...init }));
      d.remove();
      return got;
    };
    for (const html of ["<input>", '<input type="search">', "<textarea></textarea>", '<div role="textbox"></div>', '<p contenteditable="true"></p>'])
    {
      for (const init of [{ key: "m" }, { key: "M", shiftKey: true }, { key: " ", code: "Space" }, { key: ",", ctrlKey: true, altKey: true, modifierAltGraph: true }, { key: "1", ctrlKey: true, altKey: true }, { key: "1", ctrlKey: true, altKey: true, modifierAltGraph: true }]) expect(at(html, init), html).toBeNull();
      expect(at(html, { key: "o", ctrlKey: true }), html).toBe("open");
      expect(at(html, { key: "1", altKey: true }), html).toBe("viewSound");
      const mac = vi.spyOn(window.navigator, "platform", "get").mockReturnValue("MacIntel");
      expect(at(html, { key: "¡", code: "Digit1", altKey: true }), html).toBeNull();
      expect(at(html, { key: "o", metaKey: true }), html).toBe("open");
      expect(at("<div></div>", { key: "¡", code: "Digit1", altKey: true })).toBe("viewSound");
      mac.mockRestore();
    }
    expect(at("<button></button>", { key: " ", code: "Space" })).toBeNull();
    expect(at('<button aria-disabled="true"></button>', { key: " ", code: "Space" })).toBe("play");
    expect(at("<button></button>", { key: "m" })).toBe("mute");
    expect(at('<div role="tab"></div>', { key: "ArrowLeft" })).toBeNull();
    expect(at('<div role="tab"></div>', { key: "f" })).toBe("fullscreen");
    expect(at('<div role="menuitem"></div>', { key: "m" })).toBeNull();
    expect(at('<input type="range">', { key: "1", altKey: true })).toBe("viewSound");
  });
});

describe("Beállítások › Billentyűk", () => {
  it("minden meglévő műveletnek van sora a mai billentyűjével; átírás előtt nincs mit visszaállítani", () => {
    render();
    for (const a of LISTED) expect(q(`key-${a}`)!.textContent, a).toBe(keyLabel(KEY_DEFAULTS[a], "Szóköz"));
    expect(q("key-volumeUp")!.getAttribute("aria-label")).toBe("Hangerő (fel): ↑");
    expect((q("keys-reset-all") as HTMLButtonElement).disabled).toBe(true);
    expect(q("settings-subtab-status-keys")!.textContent).toBe("Mind eredeti");
    expect(box.querySelector('[data-testid^="key-orig-"]')).toBeNull();
  });

  it("kattintás, új billentyű: átíródik, közben semmi más nem indul el, és az „Eredeti” gomb visszaállítja", () => {
    const other = vi.fn();
    window.addEventListener("keydown", other);
    render();
    click("key-mute");
    expect(q("key-mute")!.textContent).toBe("Nyomd meg az újat…");
    press({ key: "Shift", shiftKey: true });
    expect(q("key-mute")!.textContent).toBe("Nyomd meg az újat…");
    expect(press({ key: "b" }).defaultPrevented).toBe(true);
    expect(other).not.toHaveBeenCalled();
    window.removeEventListener("keydown", other);
    expect(q("key-mute")!.textContent).toBe("B");
    expect(q("key-mute")!.dataset.own).toBe("true");
    expect(document.activeElement).toBe(q("key-mute"));
    expect(q("settings-subtab-status-keys")!.textContent).toBe("1 átírva");
    expect(q("key-orig-mute")!.textContent).toBe("Eredeti: M");
    click("key-orig-mute");
    expect(keys().mute).toBe("M");
    expect(q("key-orig-mute")).toBeNull();
  });

  it("az Előtte / Utána csak akkor művelet, ha az ablak tudja; addig az E szabad, és aki megkapta, annál marad", () => {
    render();
    expect(q("key-compare")).toBeNull();
    click("key-mute");
    press({ key: "e" });
    expect(keys().mute).toBe("E");
    expect(q("settings-subtab-status-keys")!.textContent).toBe("1 átírva");
    expect(q("key-mini")).toBeNull();
    act(() => setOptionalKeys(["compare", "mini"]));
    expect(q("key-mini")!.textContent).toBe("K");
    expect(q("key-compare")!.textContent).toBe("—");
    click("keys-reset-all");
    expect(q("key-compare")!.textContent).toBe("E");
  });

  it("az Esc, a Tab és a máshová kattintás változtatás nélkül kilép", () => {
    render();
    click("key-mute");
    press({ key: "Escape" });
    expect(q("key-mute")!.textContent).toBe("M");
    click("key-mute");
    expect(press({ key: "Tab" }).defaultPrevented).toBe(false);
    expect(q("key-mute")!.textContent).toBe("M");
    click("key-mute");
    act(() => q("keys-search")!.focus());
    expect(q("key-mute")!.textContent).toBe("M");
    expect(keys()).toEqual(KEY_DEFAULTS);
  });

  it("nem kiosztható billentyűnél kiírja, és tovább vár", () => {
    render();
    click("key-mute");
    press({ key: "w", ctrlKey: true });
    expect(q("key-row-mute")!.querySelector('[role="alert"]')!.textContent).toContain("Ez nem választható");
    expect(q("key-mute")!.textContent).toBe("Ctrl+W");
    press({ key: "b" });
    expect(keys().mute).toBe("B");
  });

  it("foglalt billentyűnél megnevezi, kié; „Másikat választok” újra vár, „Legyen ez” átadja", () => {
    render();
    click("key-mute");
    press({ key: "s" });
    const row = q("key-row-mute")!;
    expect(row.dataset.edit).toBe("taken");
    expect(row.querySelector('[role="alert"]')!.textContent).toContain("S már foglalt: Pillanatkép.");
    expect(row.textContent).toContain("Ha ez lesz, ennek nem marad billentyűje: Pillanatkép.");
    expect(keys().mute).toBe("M");
    expect(document.activeElement).toBe(q("keys-other"));
    click("keys-other");
    expect(q("key-mute")!.textContent).toBe("Nyomd meg az újat…");
    press({ key: "ArrowLeft" });
    expect(row.textContent).toContain("← már foglalt: Ugrás 5 mp-et (vissza).");
    click("keys-other");
    press({ key: "s" });
    click("keys-take");
    expect([keys().mute, keys().snapshot]).toEqual(["S", ""]);
    expect(q("key-snapshot")!.textContent).toBe("—");
    expect(q("settings-subtab-status-keys")!.textContent).toBe("2 átírva");
    // a kérdésből Esc is kivisz; az eredeti visszakérése is rákérdez, ha közben másé
    click("key-orig-snapshot");
    expect(q("key-row-snapshot")!.dataset.edit).toBe("taken");
    press({ key: "Escape" });
    expect(q("key-row-snapshot")!.dataset.edit).toBeUndefined();
    click("keys-reset-all");
    expect(keys()).toEqual(KEY_DEFAULTS);
  });

  it("a kereső a művelet nevére és a billentyűre is talál, és kiírja, hányat", () => {
    render();
    type("keys-search", "felirat");
    expect([...box.querySelectorAll(".aq-key-row")].map((r) => (r as HTMLElement).dataset.testid)).toEqual(["key-row-subtitles"]);
    expect(q("keys-foot")!.textContent).toBe("1 találat");
    type("keys-search", "alt+3");
    expect([...box.querySelectorAll(".aq-key-row")].map((r) => (r as HTMLElement).dataset.testid)).toEqual(["key-row-viewCover"]);
    type("keys-search", "xyz");
    expect(q("keys-foot")!.textContent).toBe("0 találat");
    click("keys-search-clear");
    expect(box.querySelectorAll(".aq-key").length).toBe(LISTED.length);
  });
});

describe("léptetés a sorban", () => {
  const Keys = () => { useQueueKeys(); return null; };
  const media = (can: { next: boolean; previous: boolean }) => usePlayerStore.setState((s) => ({ media: { ...s.media, available: true, can: { ...s.media.can, ...can } } }));

  it("az átírható billentyű és a médiagomb is léptet; nyomva tartva egyszer, a sor végén nem", () => {
    const mediaAction = vi.fn(), togglePlay = vi.fn();
    const was = usePlayerStore.getState();
    usePlayerStore.setState({ mediaAction, togglePlay });
    media({ next: true, previous: true });
    act(() => root.render(<Keys />));
    const asked = () => mediaAction.mock.calls.splice(0).map((c) => c[0]);
    expect(press({ key: "N", shiftKey: true }, document.body).defaultPrevented).toBe(true);
    press({ key: "P", shiftKey: true }, document.body);
    expect(asked()).toEqual(["next", "previous"]);
    press({ key: "MediaTrackNext" }, document.body);
    press({ key: "MediaTrackNext", repeat: true }, document.body);
    press({ key: "MediaTrackPrevious" }, document.body);
    expect(asked()).toEqual(["next", "previous"]);
    press({ key: "MediaPlayPause" }, document.body);
    expect(togglePlay).toHaveBeenCalledTimes(1);
    act(() => useKeysStore.getState().assign("queueNext", "B"));
    press({ key: "N", shiftKey: true }, document.body);
    press({ key: "b" }, document.body);
    expect(asked()).toEqual(["next"]);

    // gépelés közben a betű betű, a médiagomb ott is él
    const input = document.createElement("input");
    document.body.append(input);
    press({ key: "b" }, input);
    press({ key: "MediaTrackNext" }, input);
    expect(asked()).toEqual(["next"]);
    input.remove();
    // párbeszéd mögött nem, a teljes képernyős filmen igen
    const dlg = document.createElement("div");
    dlg.setAttribute("role", "dialog");
    document.body.append(dlg);
    press({ key: "b" }, document.body);
    expect(asked()).toEqual([]);
    dlg.className = "aq-analog-fs aq-vid-fs";
    press({ key: "b" }, document.body);
    expect(asked()).toEqual(["next"]);
    dlg.remove();
    media({ next: false, previous: true });
    press({ key: "b" }, document.body);
    press({ key: "MediaTrackNext" }, document.body);
    expect(asked()).toEqual([]);
    usePlayerStore.setState({ mediaAction: was.mediaAction, togglePlay: was.togglePlay, media: was.media });
  });

  it("a sor hossza a tartalmához illő szóval", () => {
    const say = (kinds: string[]) => queueSize((k, v) => translate("hu", k, v), kinds.map((kind) => ({ kind })));
    expect([say(["video", "video"]), say(["music"]), say(["video", "music", "music"])]).toEqual(["2 film", "1 szám", "3 elem"]);
  });

  it("a sor végén filmnél filmről szól az ok, zenénél számról", () => {
    const m = usePlayerStore.getState().media;
    const why = (film: boolean) => playerReasons((k) => k, { connected: true, media: { ...m, available: true, app: "Aqulify", film, can: { ...m.can, next: false } }, queueIndex: 2, queueCount: 3 }).next;
    expect([why(true), why(false)]).toEqual(["why.lastFilm", "why.lastTrack"]);
  });
});

describe("az átírt billentyű a felületen", () => {
  it("a nézetváltás és a lejátszás az új billentyűre hallgat, a régire nem", () => {
    const onSelectView = vi.fn(), onSpacePlayPause = vi.fn();
    act(() => root.render(
      <InspektorShell navItems={[{ id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: <i /> }]} activeView="sound" onSelectView={onSelectView} slots={{ stage: <div /> }}
        topRight={<div />} playerBar={<div />} inspectorOpen={false} onToggleInspector={() => {}} onCloseInspector={() => {}} onSpacePlayPause={onSpacePlayPause}
        inspectorToggleLabel="Panel" mainNavAriaLabel="Fő navigáció" closeLabel="Bezárás" inspectorResizeLabel="Szélesség" inspectorResizeHeightLabel="Magasság" />,
    ));
    act(() => { useKeysStore.getState().assign("play", "P"); useKeysStore.getState().assign("viewSound", "H"); });
    press({ key: " ", code: "Space" }, document.body);
    press({ key: "1", altKey: true }, document.body);
    expect(onSpacePlayPause).not.toHaveBeenCalled();
    expect(onSelectView).not.toHaveBeenCalled();
    // nyitott párbeszéd mögött a nézet nem vált; a csukva a lapon maradó menü nem számít
    const dlg = document.createElement("div");
    dlg.setAttribute("role", "dialog");
    document.body.append(dlg);
    press({ key: "h" }, document.body);
    expect(onSelectView).not.toHaveBeenCalled();
    dlg.setAttribute("data-closed", "");
    press({ key: "h" }, document.body);
    expect(onSelectView).toHaveBeenCalledTimes(1);
    dlg.remove();
    press({ key: "p" }, document.body);
    press({ key: "h" }, document.body);
    expect(onSpacePlayPause).toHaveBeenCalledTimes(1);
    expect(onSelectView).toHaveBeenCalledWith("sound");
  });
});
