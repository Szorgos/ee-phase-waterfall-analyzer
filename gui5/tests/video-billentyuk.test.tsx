// @vitest-environment jsdom
// A film saját ablakában (kisablak, másik kijelző) leütött billentyűk: a módosítók átmennek, a film billentyűi más nézetben is
// élnek, amíg a film a kisablakban megy, és egy leütés csak egyszer fut le.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PlayExtras } from "@/components/PlayExtras";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { comboOf, useKeysStore } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { buildNowPlayingViewSlots } from "@/views/NowPlayingView";
import type { ServerMessage } from "@/ws/protocol";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let sent: Array<Record<string, unknown>>;
let box: HTMLDivElement;
let root: Root;
let unbind: () => void;
let heard: string[];   // amit a lap figyelői megkapnak
const view = vi.fn(), play = vi.fn(), mute = vi.fn(), seek = vi.fn(), volume = vi.fn();
const player = usePlayerStore.getState();

const ingest = (m: Record<string, unknown>) => act(() => useVideoStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const film = (extra: Record<string, unknown> = {}) => {
  if (useVideoStore.getState().hereToken !== 7) ingest({ type: "video_open", token: 7, path: "/film.mkv", start: 0, device: "", aid: 0, sid: 0, screen: "" });
  ingest({ type: "video_state", host: true, ready: true, token: 7, id: "v_1", status: "playing", playing: true, title: "Film", sid: 1, fullscreen: false, screen: "", tracks: [{ id: 1, kind: "sub", lang: "hun" }], features: ["mini", "night", "loop"], mini: true, ...extra });
  sent = [];
};
/** A film ablakának jelzése, ahogy a natív rész küldi */
const small = (key: string, mod: { ctrl?: boolean; shift?: boolean; alt?: boolean; repeat?: boolean } = {}) => act(() => window.aqVideoEvent!({ event: "key", key, ctrl: false, shift: false, alt: false, ...mod }));
const main = (key: string) => act(() => void document.body.dispatchEvent(new KeyboardEvent("keydown", { key, bubbles: true, cancelable: true })));
const sets = () => sent.filter((m) => m.type !== "video_list");
const listen = (e: KeyboardEvent) => { heard.push(comboOf(e) ?? "?"); };

/** Másik főnézet (Hangzás), a lejátszósáv R és J billentyűjével együtt */
const other = () => {
  act(() => useAppStore.setState({ activeView: "sound" }));
  act(() => root.render(
    <InspektorShell navItems={[{ id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: <i /> }, { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: <i /> }]} activeView="sound" onSelectView={view}
      slots={{ stage: <div role="dialog" data-closed="" /> }} topRight={<div />} playerBar={<PlayExtras />} inspectorOpen={false} onToggleInspector={() => {}} onCloseInspector={() => {}} onSpacePlayPause={play}
      inspectorToggleLabel="Panel" mainNavAriaLabel="Fő navigáció" closeLabel="Bezárás" inspectorResizeLabel="Szélesség" inspectorResizeHeightLabel="Magasság" />,
  ));
};

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  sent = [];
  heard = [];
  for (const f of [view, play, mute, seek, volume]) f.mockClear();
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => { sent.push(m as unknown as Record<string, unknown>); return true; });
  window.aqVideoNative = vi.fn(async () => null);
  act(() => {
    useKeysStore.getState().resetAll();
    useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeTargetId: "local" });
    useDspStore.setState({ caps: ["loop", "marks"] });
    usePlayerStore.setState({ volumeAvailable: true, volumeLevel: 0.5, toggleMute: mute, seekTo: seek, setVolumeLevel: volume, media: { ...player.media, available: true, playing: false, position: 100, duration: 600 } });
    useVideoStore.setState({ engine: null, hereToken: 0, screens: [], compare: null });
  });
  unbind = bindNativeVideo();
  box = document.createElement("div");
  document.body.appendChild(box);
  root = createRoot(box);
  window.addEventListener("keydown", listen);
});
afterEach(() => {
  window.removeEventListener("keydown", listen);
  act(() => root.unmount());
  unbind();
  box.remove();
  delete window.aqVideoNative;
  usePlayerStore.setState(player);
  vi.restoreAllMocks();
});

describe("a film saját ablakának billentyűi", () => {
  it("a módosítók átmennek: a Ctrl+S nem pillanatkép, az Alt+2 nézetet vált, az átírt Shiftes billentyű is él", () => {
    film();
    other();
    small("s", { ctrl: true });
    small("k", { ctrl: true });
    small("c", { ctrl: true });
    expect(sets()).toEqual([]);
    small("2", { alt: true });
    expect(view.mock.calls).toEqual([["library"]]);
    act(() => { useKeysStore.getState().assign("snapshot", "Shift+S"); });
    small("S", { shift: true });
    expect(sets()).toEqual([{ type: "video_set", key: "snapshot", value: true }]);
  });

  it("AltGr-es karakter (magyar kiosztás) nem vész el, akkor sem, ha Ctrl+Altként érkezik", () => {
    film();
    other();
    act(() => { useKeysStore.getState().assign("night", "&"); });
    small("&");   // így küldi a windowsos ablak
    small("&", { ctrl: true, alt: true });
    expect(sets()).toEqual([1, 2].map(() => ({ type: "video_set", key: "night", value: true })));
    small("@", { ctrl: true, alt: true });
    expect(heard).toEqual(["@"]);
  });

  it("más nézetben: vissza, némítás, tekerés, hangerő, ismétlés, jelölés; mind egyszer, és a nézet nem kapja meg", () => {
    film();
    other();
    small("k");
    expect(sets()).toEqual([{ type: "video_set", key: "mini", value: false }]);
    small("m");
    small("ArrowRight");
    small("ArrowLeft");
    small("ArrowUp");
    small("ArrowDown");
    expect(mute).toHaveBeenCalledTimes(1);
    expect(seek.mock.calls).toEqual([[105], [95]]);
    expect(volume.mock.calls.map(([v]) => Math.round(v * 100))).toEqual([55, 45]);
    sent = [];
    small("r");
    small("j");
    expect(sent.filter((m) => m.type === "loop_set")).toHaveLength(1);
    expect(sent.filter((m) => m.type === "mark_add")).toHaveLength(1);
    expect(heard).toEqual([]);
    small(" ");   // a lejátszás a főablaké: ő kapja meg, egyszer
    expect(play).toHaveBeenCalledTimes(1);
    expect(heard).toEqual(["Space"]);
  });

  it("a főablakban leütött billentyűk más nézetben változatlanok; kisablak nélkül a film sem veszi el őket", () => {
    film();
    other();
    for (const k of ["k", "m", "ArrowRight", "ArrowUp", "s"]) main(k);
    expect(sets()).toEqual([]);
    expect([mute, seek, volume].every((f) => f.mock.calls.length === 0)).toBe(true);
    film({ mini: false });   // például a másik kijelző ablakából
    small("m");
    expect(mute).not.toHaveBeenCalled();
    expect(heard).toEqual(["K", "M", "ArrowRight", "ArrowUp", "S", "M"]);
  });

  it("nyomva tartva a némítás és a kisablak egyszer vált, a tekerés és a hangerő ismétlődik", () => {
    film();
    other();
    const hold = (key: string) => { small(key, { repeat: false }); for (let i = 0; i < 4; ++i) small(key, { repeat: true }); };
    hold("m");
    expect(mute).toHaveBeenCalledTimes(1);
    hold("k");
    expect(sets().filter((m) => m.key === "mini")).toHaveLength(1);
    hold("ArrowRight");
    expect(seek).toHaveBeenCalledTimes(5);
    hold("ArrowUp");
    expect(volume).toHaveBeenCalledTimes(5);
    small("m");   // régebbi ablak: a hiányzó mező nem ismétlés
    small("m");
    expect(mute).toHaveBeenCalledTimes(3);
  });

  it("nyitott párbeszédnél nem fut le, csukva a lapon maradónál igen", () => {
    film();
    other();   // a színpadon egy csukott párbeszéd áll
    const dlg = document.createElement("div");
    dlg.setAttribute("role", "dialog");
    document.body.append(dlg);
    small("m");
    expect(mute).not.toHaveBeenCalled();
    dlg.remove();
    small("m");
    expect(mute).toHaveBeenCalledTimes(1);
  });

  it("a film lapján a lap figyelője kezeli, egyszer; onnan elváltva is egyszer", () => {
    film();
    act(() => useAppStore.setState({ activeView: "cover" }));
    act(() => root.render(buildNowPlayingViewSlots().stage as React.ReactElement));
    small("m");
    small("k");
    expect(mute).toHaveBeenCalledTimes(1);
    expect(sets()).toEqual([{ type: "video_set", key: "mini", value: false }]);
    expect(heard).toEqual(["M", "K"]);
    other();
    small("m");
    expect(mute).toHaveBeenCalledTimes(2);
  });
});
