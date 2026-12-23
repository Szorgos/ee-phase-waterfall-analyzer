/**
 * K2, 3. lépés: a telefonos mérőmikrofon a gui5-ben.
 * A valódi tárolók (`useToolsStore`, `useMicStore`) és a valódi mérődialógus (`RoomCorrectionDialog`) futnak, a motor
 * üzenetei a ws-protokoll.md 8. fejezete szerintiek (a mezőket a motor forrása igazolja).
 *  - lista: név, fajta, út állapota, ráta, kötött kalibráció; az ajánlott előre kiválasztva (csak amíg a felhasználó
 *    nem választott); tiltott mikrofon látszik, okkal, de nem választható;
 *  - útvonal-próba: `start_mic_path_test`, a ~25 s-os várakozás jelzése, ítélet érthető mondatokban, J8 → megismétlés;
 *  - mérés `remote:<mic_key>` bemenettel, `MIC_*` hibák, az eredmény telefonos mezői, `verify` átadása.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AudioInputDeviceInfo, ClientMessage } from "@/ws/protocol";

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
}));

import { RoomCorrectionDialog, roomMeasureErrorText } from "@/components/dialogs/RoomCorrectionDialog";
import { remoteMicResultText, verdictSentences } from "@/components/dialogs/RemoteMicList";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { PATH_TEST_TIMEOUT_MS, pathVerdict } from "@/utils/remoteMic";
import { translate } from "@/i18n";
import { choose, click, loadI18nAndRo, q } from "./measureHarness";

const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const ingestMic = (m: unknown) => act(() => useMicStore.getState().ingestServerMessage(m as never));
const both = (m: unknown) => {
  ingest(m);
  ingestMic(m);
};
const setRoom = (patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) =>
  act(() => useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } })));
const msgs = (type: string) => sent.filter((m) => m.type === type);

const NOW = Math.floor(Date.now() / 1000);

const PC_MIC: AudioInputDeviceInfo = { id: "alsa_input.usb-umik", name: "UMIK-1 (PC)", default: false };
const JACK: AudioInputDeviceInfo = {
  id: "remote:phone:dev1:jack",
  name: "Jack-mikrofon (3,5 mm)",
  name_en: "Jack microphone (3.5 mm)",
  default: false,
  remote: true,
  mic_key: "phone:dev1:jack",
  kind: "jack",
  path: "verified",
  path_date: NOW,
  rate: 48000,
  recommended: true,
  cal_id: "cal-a",
};
const USB: AudioInputDeviceInfo = {
  id: "remote:phone:dev1:usb:umik-1",
  name: "USB-C mikrofon – „UMIK-1”",
  name_en: "USB-C microphone – “UMIK-1”",
  default: false,
  remote: true,
  mic_key: "phone:dev1:usb:umik-1",
  kind: "usb",
  path: "untested",
  rate: 48000,
  recommended: false,
};
const BUILTIN_BLOCKED: AudioInputDeviceInfo = {
  id: "remote:phone:dev1:builtin:back",
  name: "Beépített mikrofon – hátsó (a kamera mellett)",
  name_en: "Built-in microphone – rear (next to the camera)",
  default: false,
  remote: true,
  mic_key: "phone:dev1:builtin:back",
  kind: "builtin",
  path: "blocked",
  path_reason: "J1,J3",
  path_date: NOW,
  rate: 48000,
  recommended: false,
};
const devices = (...inputs: AudioInputDeviceInfo[]) => ({ type: "audio_devices", inputs, available: true });

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ["remote_mic", "mic_cal_store"] });
  useMicStore.getState().reset();
  useMicStore.setState({ pathResults: {} });
  setRoom({
    step: 1,
    channel: "both",
    levelDb: -20,
    selectedMicId: "default",
    micUserChose: false,
    micAutoSelected: false,
    cal: null,
    inputs: [],
    devicesAvailable: true,
    measureError: null,
    measureErrorMessage: null,
    measureDone: null,
    result: null,
    sweepRunning: false,
    levelCheckRunning: false,
    remoteLevel: false,
  });
});

afterEach(() => {
  vi.useRealTimers();
  act(() => root.unmount());
  container.remove();
});

const renderDialog = () => {
  act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
  act(() => root.render(<RoomCorrectionDialog />));
};
const rows = () => Array.from(document.querySelectorAll('[data-testid="rmic-row"]')) as HTMLElement[];
const rowOf = (micKey: string) => rows().find((r) => r.dataset.micKey === micKey)!;
const within = (el: HTMLElement, id: string) => el.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;

describe("K2: a telefonos mikrofonok listája", () => {
  it("név, állapot, ráta és kalibráció látszik; az ajánlott előre ki van választva", () => {
    useMicStore.setState({
      loaded: true,
      rev: 3,
      items: [{ id: "cal-a", file_name: "umik1_90deg.txt", angle: 90, sensitivity_db: null, serial: null, points_n: 40, min_hz: 20, max_hz: 20000, added: NOW }],
      bindings: { "phone:dev1:jack": "cal-a" },
    });
    renderDialog();
    ingest(devices(PC_MIC, JACK, USB, BUILTIN_BLOCKED));

    // az ajánlott telefonos mikrofon előre kiválasztva (a felhasználó még nem választott)
    expect(useToolsStore.getState().room.selectedMicId).toBe(JACK.id);
    expect(useToolsStore.getState().room.micAutoSelected).toBe(true);
    expect(rows()).toHaveLength(3);

    const jack = rowOf("phone:dev1:jack");
    expect(within(jack, "rmic-name")!.textContent).toBe("Jack-mikrofon (3,5 mm)");
    expect(within(jack, "rmic-recommended")!.textContent).toBe("Ajánlott");
    expect((within(jack, "rmic-radio") as HTMLInputElement).checked).toBe(true);
    expect(within(jack, "rmic-status")!.textContent).toMatch(/^Nyers út igazolva \(\d{4}-\d{2}-\d{2}\)$/);
    expect(within(jack, "rmic-meta")!.textContent).toBe("48 kHz · Kalibráció: umik1_90deg.txt, 90°");

    const usb = rowOf("phone:dev1:usb:umik-1");
    expect(within(usb, "rmic-status")!.textContent).toBe("Még nincs útvonal-próba; mérni csak a próba után lehet.");
    expect(within(usb, "rmic-meta")!.textContent).toBe("48 kHz · Nincs hozzá kötött kalibráció");
    expect(within(usb, "rmic-recommended")).toBeNull();
    expect((within(usb, "rmic-radio") as HTMLInputElement).disabled).toBe(false);
  });

  it("K30: a rész „Kísérleti” jelölést kap, és mérés előtt kimondja, hogy korrekció nem készül; az „Ajánlott” sem mond mást", () => {
    renderDialog();
    ingest(devices(JACK));
    expect(document.querySelector('[data-testid="rmic-experimental"]')?.textContent).toBe("Kísérleti");
    const why = document.querySelector('[data-testid="rmic-experimental-why"]')?.textContent ?? "";
    expect(why).toContain("csak tájékoztató, korrekció nem készül belőle");
    expect(within(rowOf("phone:dev1:jack"), "rmic-recommended")!.title).toContain("Korrekció ebből a mérésből sem készül");
  });

  it("angolul az angol név jelenik meg; a gépen tárolt (átnevezett) név előnyben van", () => {
    useAppStore.setState({ lang: "en" });
    useMicStore.setState({ loaded: true, names: { "phone:dev1:usb:umik-1": "Szobamikrofon" } });
    renderDialog();
    ingest(devices(JACK, USB));
    expect(within(rowOf("phone:dev1:jack"), "rmic-name")!.textContent).toBe("Jack microphone (3.5 mm)");
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-name")!.textContent).toBe("Szobamikrofon");
    expect(within(rowOf("phone:dev1:jack"), "rmic-status")!.textContent).toMatch(/^Raw path verified \(/);
  });

  it("tiltott mikrofon: látszik, okkal és javaslattal, de nem választható", () => {
    renderDialog();
    ingest(devices(JACK, BUILTIN_BLOCKED));
    const b = rowOf("phone:dev1:builtin:back");
    expect(b.dataset.path).toBe("blocked");
    const radio = within(b, "rmic-radio") as HTMLInputElement;
    expect(radio.disabled).toBe(true);
    expect(within(b, "rmic-status")!.textContent).toContain("Tiltva:");
    expect(within(b, "rmic-status")!.textContent).toContain("A jelszint-lépcső nem a várt 6 dB-t adta");
    expect(within(b, "rmic-verdict")!.textContent).toContain("A szint visszalépés után túllőtt vagy pumpált");
    // javaslat: egy igazolt másik mikrofon
    expect(within(b, "rmic-suggest")!.textContent).toBe("Mérj ezzel: Jack-mikrofon (3,5 mm)");
    // a kattintás nem választja ki
    click(radio);
    expect(useToolsStore.getState().room.selectedMicId).toBe(JACK.id);
  });

  it("ha nincs igazolt másik mikrofon, a javaslat a PC-s mikrofont mondja", () => {
    renderDialog();
    ingest(devices(BUILTIN_BLOCKED));
    expect(within(rowOf("phone:dev1:builtin:back"), "rmic-suggest")!.textContent).toBe(
      "Ezzel a telefonnal most nem mérhetsz. A PC-hez csatlakoztatott mikrofonnal igen."
    );
  });

  it("platformhiba és üres ok: érthető tiltási mondat", () => {
    const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);
    expect(verdictSentences(t, { ok: false, reason: "platform: Android 9 – a hangfeldolgozás nem ellenőrizhető", checks: {} })).toEqual([
      "A telefon jelzése szerint ezen az úton nem mérhetsz: Android 9 – a hangfeldolgozás nem ellenőrizhető",
    ]);
    renderDialog();
    ingest(devices({ ...BUILTIN_BLOCKED, path_reason: undefined }));
    expect(within(rowOf("phone:dev1:builtin:back"), "rmic-status")!.textContent).toContain("Az egyik ellenőrzés nem teljesült.");
  });

  it("a felhasználó választása után az ajánlott nem vált át magától; a magától választott eltűnésekor visszaáll", () => {
    renderDialog();
    ingest(devices(PC_MIC, JACK));
    expect(useToolsStore.getState().room.selectedMicId).toBe(JACK.id);
    // a telefon lecsatlakozott: a magától választott mikrofon eltűnt → alapértelmezett
    ingest(devices(PC_MIC));
    expect(useToolsStore.getState().room.selectedMicId).toBe("default");
    expect(useToolsStore.getState().room.micAutoSelected).toBe(false);

    // a felhasználó maga választ (PC-s mikrofon): a telefon megjelenése nem írja felül
    act(() => useToolsStore.getState().selectRoomMic(PC_MIC.id));
    ingest(devices(PC_MIC, JACK));
    expect(useToolsStore.getState().room.selectedMicId).toBe(PC_MIC.id);
    expect(useToolsStore.getState().room.micUserChose).toBe(true);
  });

  it("ha a felhasználó kifejezetten az alapértelmezett mikrofont választotta, a megjelenő ajánlott telefon nem írja felül", () => {
    renderDialog();
    ingest(devices(PC_MIC));
    act(() => useToolsStore.getState().selectRoomMic("default"));
    ingest(devices(PC_MIC, JACK));
    expect(useToolsStore.getState().room.selectedMicId).toBe("default");
    expect(useToolsStore.getState().room.micAutoSelected).toBe(false);
  });

  it("a felhasználó által választott telefonos mikrofon eltűnése után a választás megmarad, és a felület figyelmeztet", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-radio"));
    expect(useToolsStore.getState().room.selectedMicId).toBe(USB.id);
    ingest(devices(JACK));
    expect(useToolsStore.getState().room.selectedMicId).toBe(USB.id);
    expect(container.ownerDocument.body.textContent).toContain("jelenleg nem elérhető");
  });

  it("telefonos mikrofon nélkül, de képességgel: üres lista magyarázattal; régi motornál nincs telefonos blokk", () => {
    renderDialog();
    ingest(devices(PC_MIC));
    expect(q("rmic-none")!.textContent).toContain("Nincs csatlakoztatott telefonos mikrofon.");
    act(() => useDspStore.setState({ caps: [] }));
    expect(q("rmic-panel")).toBeNull();
  });

  it("a PC-s választó csak a helyi bemeneteket tartalmazza; a telefonos kiválasztás jelölt", () => {
    renderDialog();
    ingest(devices(PC_MIC, JACK));
    const sel = q("room-mic-select") as HTMLSelectElement;
    const values = Array.from(sel.options).map((o) => o.value);
    expect(values).toEqual(["default", PC_MIC.id, JACK.id]);
    expect(sel.options[2]!.textContent).toBe("Telefonos mikrofon (lásd lent)");
  });

  it("a frissítés lista nélkül is csak a megjelenő feliratot változtatja: a titkosítatlan átvitel és a Bluetooth kizárása kiírva", () => {
    renderDialog();
    ingest(devices(JACK));
    const notes = q("rmic-notes")!.textContent!;
    expect(notes).toContain("titkosítatlanul (ws://)");
    expect(notes).toContain("Bluetooth-os mikrofon nem használható mérésre");
  });
});

describe("K2: útvonal-próba", () => {
  it("a próba elindul a választott csatornával és szinttel, a ~25 s-os várakozást a felület jelzi", () => {
    vi.useFakeTimers();
    renderDialog();
    ingest(devices(JACK, USB));
    setRoom({ channel: "left", levelDb: -24 });
    const usb = rowOf("phone:dev1:usb:umik-1");
    click(within(usb, "rmic-test"));
    expect(sent.filter((m) => m.type === "start_mic_path_test")).toEqual([
      { type: "start_mic_path_test", input_device: USB.id, channel: "left", level_db: -24 },
    ]);
    const running = within(rowOf("phone:dev1:usb:umik-1"), "rmic-running")!;
    expect(running.textContent).toContain("Útvonal-próba fut (kb. 25 s)");
    expect(running.textContent).toContain("nincs haladásjelzés");
    // közben minden más gomb és rádió tiltott, egy második próba nem indul
    expect((within(rowOf("phone:dev1:jack"), "rmic-test") as HTMLButtonElement).disabled).toBe(true);
    expect((within(rowOf("phone:dev1:jack"), "rmic-radio") as HTMLInputElement).disabled).toBe(true);
    act(() => {
      vi.advanceTimersByTime(10_000);
    });
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-running")!.textContent).toContain("10 s telt el");
    expect(useMicStore.getState().startPathTest(USB.id, "both", -20)).toBe(false);
    expect(msgs("start_mic_path_test")).toHaveLength(1);
  });

  it("igazolt eredmény: a felület az új állapotot mutatja, a mondat a viselkedés korlátját is kimondja", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    const res = {
      type: "mic_path_result",
      mic_key: "phone:dev1:usb:umik-1",
      ok: true,
      checks: { J1: { value: 6.02, ok: true } },
      reason: "verified_behavior",
      suggest_input: null,
    };
    both(res);
    both(devices({ ...USB, path: "verified_behavior", path_date: NOW }, JACK));
    const usb = rowOf("phone:dev1:usb:umik-1");
    expect(within(usb, "rmic-running")).toBeNull();
    expect(within(usb, "rmic-status")!.textContent).toContain("Nyers út igazolva a viselkedés alapján");
    expect(within(usb, "rmic-verdict")!.textContent).toContain("Rejtett mélyvágást vagy rögzített hangszínszabályzást ez a próba nem mutat ki");
    expect(useMicStore.getState().pathTest).toBeNull();
  });

  it("J8 (óraeltérés) tiltás: érthető mondat a mért értékkel, és a próba megismétlése felajánlva; a gomb új próbát indít", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    both({
      type: "mic_path_result",
      mic_key: "phone:dev1:usb:umik-1",
      ok: false,
      checks: { J8: { value: 3228, ok: false } },
      reason: "J8",
      suggest_input: JACK.id,
    });
    both(devices({ ...USB, path: "blocked", path_reason: "J8", path_date: NOW }, JACK));
    const usb = rowOf("phone:dev1:usb:umik-1");
    expect(within(usb, "rmic-status")!.textContent).toContain("A telefon és a gép órája túl nagy mértékben eltér");
    expect(within(usb, "rmic-status")!.textContent).toContain("mért: 3228 ppm");
    expect(within(usb, "rmic-verdict")!.textContent).toContain("Ez a tiltás egyszeri hiba is lehet");
    const btn = within(usb, "rmic-test")!;
    expect(btn.textContent).toBe("Próba megismétlése");
    sent.length = 0;
    click(btn);
    expect(msgs("start_mic_path_test")).toHaveLength(1);
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-running")).not.toBeNull();
  });

  it("más tiltásnál (J1) nincs megismétlés-felajánlás, csak a „Próba újra” gomb", () => {
    renderDialog();
    ingest(devices(JACK, BUILTIN_BLOCKED));
    const b = rowOf("phone:dev1:builtin:back");
    expect(within(b, "rmic-test")!.textContent).toBe("Próba újra");
    expect(b.textContent).not.toContain("egyszeri hiba");
  });

  it("nem eldönthető eredmény (túl halk): útmutató, az út állapota nem változik", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    both({ type: "mic_path_result", mic_key: "phone:dev1:usb:umik-1", ok: false, checks: {}, reason: "too_quiet", suggest_input: null });
    const usb = rowOf("phone:dev1:usb:umik-1");
    expect(usb.dataset.path).toBe("untested");
    expect(within(usb, "rmic-verdict")!.textContent).toContain("túl halk volt a kiértékeléshez");
    expect(within(usb, "rmic-verdict")!.textContent).toContain("a korábbi eredmény nem változott");
  });

  it("K26: mentett tiltás és friss „túl halk” eredmény: a friss mondat látszik, a tiltás is, és a mikrofon nem választható", () => {
    renderDialog();
    ingest(devices(JACK, { ...USB, path: "blocked", path_reason: "J1", path_date: NOW }));
    const key = "phone:dev1:usb:umik-1";
    // csak a mentett tiltás: nincs friss eredmény
    expect(within(rowOf(key), "rmic-fresh")).toBeNull();
    expect(within(rowOf(key), "rmic-status")!.textContent).toContain("Tiltva: A jelszint-lépcső nem a várt 6 dB-t adta");
    click(within(rowOf(key), "rmic-test"));
    both({ type: "mic_path_result", mic_key: key, ok: false, checks: { J1: { value: 5.4, ok: true } }, reason: "too_quiet", suggest_input: null });
    const usb = rowOf(key);
    expect(within(usb, "rmic-fresh")!.textContent).toContain("túl halk volt a kiértékeléshez. Emeld a mérési hangerőt");
    expect(within(usb, "rmic-fresh")!.textContent).toContain("a korábbi eredmény nem változott");
    expect(usb.dataset.path).toBe("blocked");
    expect(within(usb, "rmic-status")!.textContent).toContain("Tiltva: A jelszint-lépcső");
    // a friss próba mért értéke nem kerül a régi tiltás mondatába
    expect(within(usb, "rmic-status")!.textContent).not.toContain("5.4 dB");
    expect((within(usb, "rmic-radio") as HTMLInputElement).disabled).toBe(true);
    expect(within(usb, "rmic-test")!.textContent).toBe("Próba megismétlése");
    // új, szintén tiltó eredmény: újra csak a tiltás, a mért értékkel
    both({ type: "mic_path_result", mic_key: key, ok: false, checks: { J1: { value: 3.2, ok: false } }, reason: "J1", suggest_input: null });
    expect(within(rowOf(key), "rmic-fresh")).toBeNull();
    expect(within(rowOf(key), "rmic-status")!.textContent).toContain("3.2 dB");
  });

  it("K26: mentett tiltás és friss igazolt eredmény: a friss mondat látszik, és az új lista feloldja a tiltást", () => {
    renderDialog();
    ingest(devices(JACK, { ...USB, path: "blocked", path_reason: "J5", path_date: NOW }));
    const key = "phone:dev1:usb:umik-1";
    both({ type: "mic_path_result", mic_key: key, ok: true, checks: {}, reason: "verified", suggest_input: null });
    expect(within(rowOf(key), "rmic-fresh")!.textContent).toContain("A nyers út igazolva");
    both(devices({ ...USB, path: "verified", path_reason: "verified", path_date: NOW }, JACK));
    const usb = rowOf(key);
    expect(within(usb, "rmic-fresh")).toBeNull();
    expect(within(usb, "rmic-status")!.textContent).toContain("Nyers út igazolva");
    expect((within(usb, "rmic-radio") as HTMLInputElement).disabled).toBe(false);
  });

  it("el sem induló próba (nincs élesítve): a motor okát mondja ki", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    both({ type: "mic_path_result", mic_key: "phone:dev1:usb:umik-1", ok: false, checks: {}, reason: "not_armed", suggest_input: null });
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-verdict")!.textContent).toBe("A telefon nem élesítette a mérést.");
    both({ type: "mic_path_result", mic_key: "phone:dev1:usb:umik-1", ok: false, checks: {}, reason: "valami_uj", suggest_input: null });
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-verdict")!.textContent).toBe("A próba nem indult el (valami_uj).");
  });

  it("válasz nélkül a próba időtúllépéssel véget ér, és újra indítható", () => {
    vi.useFakeTimers();
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    act(() => {
      vi.advanceTimersByTime(PATH_TEST_TIMEOUT_MS + 1000);
    });
    expect(useMicStore.getState().pathTest).toBeNull();
    expect(within(rowOf("phone:dev1:usb:umik-1"), "rmic-timeout")!.textContent).toContain("nem kapott választ (75 s)");
    expect((within(rowOf("phone:dev1:usb:umik-1"), "rmic-test") as HTMLButtonElement).disabled).toBe(false);
  });

  it("a Megszakítás leállítja a próbát (stop_measurement)", () => {
    renderDialog();
    ingest(devices(JACK, USB));
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-test"));
    sent.length = 0;
    click(within(rowOf("phone:dev1:usb:umik-1"), "rmic-cancel"));
    expect(sent).toEqual([{ type: "stop_measurement" }]);
  });

  it("pathVerdict: a J-lista, a platform, a nem eldönthető és az el nem induló ok külön fajta", () => {
    expect(pathVerdict({ ok: false, reason: "J1,J3", checks: {} })).toMatchObject({ kind: "blocked", failed: ["J1", "J3"], offerRetry: false });
    expect(pathVerdict({ ok: false, reason: "J8", checks: {} })).toMatchObject({ kind: "blocked", offerRetry: true });
    expect(pathVerdict({ ok: false, reason: "platform: x", checks: {} }).kind).toBe("blocked");
    expect(pathVerdict({ ok: false, reason: "clipping", checks: {} }).kind).toBe("undecided");
    expect(pathVerdict({ ok: false, reason: "busy", checks: {} }).kind).toBe("notStarted");
    expect(pathVerdict({ ok: true, reason: "verified", checks: {} }).kind).toBe("ok");
  });
});

describe("K2: mérés telefonos mikrofonnal", () => {
  const selectRemote = (dev: AudioInputDeviceInfo) => {
    ingest(devices(PC_MIC, dev));
    act(() => useToolsStore.getState().selectRoomMic(dev.id));
  };

  it("igazolatlan úton a mérés nem indítható, és a felület megmondja, mit kell tenni; a szintpróba igen", () => {
    renderDialog();
    selectRemote(USB);
    act(() => useToolsStore.getState().setRoomStep(2));
    expect((q("btn-room-level-check") as HTMLButtonElement).disabled).toBe(false);
    act(() => useToolsStore.getState().setRoomStep(3));
    expect((q("btn-room-start-sweep") as HTMLButtonElement).disabled).toBe(true);
    expect(q("room-remote-needtest")!.textContent).toContain("Futtasd le az útvonal-próbát az 1. lépésben");
  });

  it("igazolt úton a mérés remote:<mic_key> bemenettel indul, a kötött kalibráció cal_id-ként megy (cal_points nélkül)", () => {
    useMicStore.setState({ loaded: true, rev: 2, bindings: { "phone:dev1:jack": "cal-a" }, items: [] });
    renderDialog();
    selectRemote(JACK);
    act(() => useToolsStore.getState().setRoomStep(3));
    expect((q("btn-room-start-sweep") as HTMLButtonElement).disabled).toBe(false);
    click(q("btn-room-start-sweep"));
    const start = sent.find((m) => m.type === "start_measurement") as Extract<ClientMessage, { type: "start_measurement" }>;
    expect(start.input_device).toBe("remote:phone:dev1:jack");
    expect(start.cal_id).toBe("cal-a");
    expect("cal_points" in start).toBe(false);
    expect("verify" in start).toBe(false);
  });

  it("verify: true átmegy a telefonos mikrofonos méréssel is (U1)", () => {
    // U3: az ellenőrző mérést a felület csak „room_verify” képességű motornak küldi
    useDspStore.setState({ caps: ["remote_mic", "mic_cal_store", "room_verify"] });
    useMicStore.setState({ loaded: true, rev: 2, bindings: {}, items: [] });
    renderDialog();
    selectRemote(JACK);
    act(() => useToolsStore.getState().startMeasurement({ verify: true }));
    const start = sent.find((m) => m.type === "start_measurement") as Extract<ClientMessage, { type: "start_measurement" }>;
    expect(start.verify).toBe(true);
    expect(start.input_device).toBe("remote:phone:dev1:jack");
    expect("cal_id" in start).toBe(false);
  });

  it("a szintpróba telefonos bemenettel indul, és a telefon szintje jelölt", () => {
    renderDialog();
    selectRemote(JACK);
    act(() => useToolsStore.getState().startLevelCheck());
    const lc = sent.find((m) => m.type === "start_level_check") as Extract<ClientMessage, { type: "start_level_check" }>;
    expect(lc.input_device).toBe("remote:phone:dev1:jack");
    act(() => useToolsStore.getState().setRoomStep(2));
    ingest({ type: "level_check_started" });
    ingest({ type: "mic_level", peak_db: -22, hold_db: -20, remote_mic: true });
    expect(q("room-level-remote")!.textContent).toBe("A szint a telefon felvételéből jön.");
    ingest({ type: "mic_level", peak_db: -22, hold_db: -20 });
    expect(q("room-level-remote")).toBeNull();
  });

  it("minden új MIC_* hibakód saját, érthető szöveget kap magyarul és angolul (nem az általános hibaszöveget)", () => {
    const codes = [
      "MIC_PATH_UNVERIFIED",
      "MIC_CLOCK_DRIFT",
      "MIC_PILOT_MISSING",
      "MIC_RESAMPLE",
      "MIC_DIGITAL_SILENCE",
      "MIC_not_armed",
      "MIC_platform",
      "MIC_gone",
      "MIC_overrun",
      "MIC_too_large",
      "MIC_invalid",
      "MIC_cancelled",
      "MIC_STOPPED",
    ];
    for (const code of codes) {
      for (const lang of ["hu", "en"] as const) {
        const text = roomMeasureErrorText(lang, code);
        expect(text, `${lang}:${code}`).not.toContain(code);
        expect(text.length, `${lang}:${code}`).toBeGreaterThan(10);
      }
    }
    expect(roomMeasureErrorText("hu", "MIC_PATH_UNVERIFIED")).toContain("Futtasd le az útvonal-próbát az 1. lépésben");
    expect(roomMeasureErrorText("hu", "MIC_platform", "A rendszer elnémította a felvételt")).toBe(
      "A telefon jelzése szerint ezen az úton nem mérhetsz. A telefon oka: A rendszer elnémította a felvételt"
    );
    expect(roomMeasureErrorText("en", "MIC_CLOCK_DRIFT")).toContain("clocks differ too much");
    // ismeretlen kódnál marad az általános szöveg
    expect(roomMeasureErrorText("hu", "MIC_valami_uj")).toBe("Mérési hiba (MIC_valami_uj).");
  });

  it("a MIC_platform hibaüzenet a telefon okával jelenik meg a dialógusban, és a mikrofonlista frissül", () => {
    renderDialog();
    selectRemote(JACK);
    act(() => useToolsStore.getState().setRoomStep(3));
    sent.length = 0;
    ingest({ type: "measurement_started" });
    ingest({ type: "measurement_error", step_id: "microphone", error: "MIC_platform", message: "isClientSilenced" });
    expect(document.body.textContent).toContain("A telefon oka: isClientSilenced");
    expect(sent.some((m) => m.type === "list_audio_devices")).toBe(true);
    // a mikrofonválasztó a hiba után is elérhető
    expect(q("room-mic-retry-select")).not.toBeNull();
  });

  it("az eredmény telefonos mezői: a mérés vége sorában és a részletekben látszanak", () => {
    renderDialog();
    selectRemote(JACK);
    act(() => useToolsStore.getState().setRoomStep(3));
    const result = {
      type: "measurement_result",
      channel: "both",
      snr_db: 48,
      peak_db: -12,
      recommended_preamp_db: -3,
      speaker_low_cutoff_hz: 40,
      point_count: 1,
      points: [{ id: 1, snr_db: 48, peak_db: -12 }],
      freqs: [100, 1000, 10000],
      measured_dbs: [0, 0, 0],
      target_dbs: [0, 0, 0],
      bands: [],
      cal_id: "cal-a",
      cal_file: "umik1_90deg.txt",
      cal_angle: 90,
      remote_mic: true,
      remote_mic_drift_ppm: 59.12,
      remote_mic_path: "verified_behavior",
    };
    ingest(result);
    const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);
    expect(remoteMicResultText(t, result)).toBe("Telefonos mikrofon · óraeltérés 59.1 ppm (korrigálva) · nyers út igazolva (viselkedés alapján)");
    expect(useToolsStore.getState().room.result?.cal_file).toBe("umik1_90deg.txt");
    expect(q("room-done-remote")!.textContent).toContain("óraeltérés 59.1 ppm");
    // helyi mikrofonnál nincs ilyen sor
    expect(remoteMicResultText(t, { ...result, remote_mic: undefined })).toBeNull();
  });
});
