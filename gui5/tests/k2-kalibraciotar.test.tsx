/**
 * K2, 3. lépés: a motoroldali kalibrációtár (`mic_cal_*`, caps „mic_cal_store”) a gui5-ben.
 * A valódi `useMicStore`, `useToolsStore` és a valódi `RoomCorrectionDialog` fut; a motor üzenetei a
 * ws-protokoll.md 7. fejezete szerintiek.
 *  - kötés, átnevezés, törlés (megerősítéssel), feltöltés: mindig a legutóbb látott `rev` megy `base_rev`-ként;
 *  - ütközés: ha a mikrofon értékét senki nem módosította, a felület magától megismétli; ha igen, megkérdezi;
 *  - átköltöztetés: nincs adatvesztés (a helyi kulcs csak a `mic_cal_saved` után törlődik), meglévő kötést nem ír felül;
 *  - régi motor (nincs cap): marad a régi út (`cal_points`), nincs `cal_id`;
 *  - öröklés nincs: a felület nem küld `mic_keys`-t, és nem ír ki „átvéve” szöveget.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AudioInputDeviceInfo, ClientMessage, MicCalItem } from "@/ws/protocol";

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

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { calErrorText } from "@/components/dialogs/MicCalPanel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { CAL_OP_TIMEOUT_MS, LOCAL_CAL_PREFIX, scanLocalCals, useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { calFieldsForMeasurement, useToolsStore } from "@/store/toolsStore";
import { translate } from "@/i18n";
import { choose, click, loadI18nAndRo, q } from "./measureHarness";

const ingestMic = (m: unknown) => act(() => useMicStore.getState().ingestServerMessage(m as never));
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const msgs = (type: string) => sent.filter((m) => m.type === type);
const last = <T extends ClientMessage["type"]>(type: T) =>
  msgs(type).at(-1) as Extract<ClientMessage, { type: T }> | undefined;

const NOW = Math.floor(Date.now() / 1000);
const item = (id: string, file_name: string, angle: 0 | 90 | null = null, serial: string | null = null): MicCalItem => ({
  id,
  file_name,
  angle,
  sensitivity_db: null,
  serial,
  points_n: 40,
  min_hz: 20,
  max_hz: 20000,
  added: NOW,
});
const CAL_A = item("a".repeat(64), "umik1_90deg.txt", 90, "7001234");
const CAL_B = item("b".repeat(64), "szoba.cal");
const list = (rev: number, items: MicCalItem[], bindings: Record<string, string> = {}, names: Record<string, string> = {}) => ({
  type: "mic_cal_list",
  rev,
  items,
  bindings: Object.entries(bindings).map(([mic_key, cal_id]) => ({ mic_key, cal_id })),
  names: Object.entries(names).map(([mic_key, name]) => ({ mic_key, name })),
});
const sendList = (...a: Parameters<typeof list>) => ingestMic(list(...a));

const PC_MIC: AudioInputDeviceInfo = { id: "alsa_input.usb-umik", name: "UMIK-1 (PC)", default: false };
const JACK: AudioInputDeviceInfo = {
  id: "remote:phone:dev1:jack",
  name: "Jack-mikrofon (3,5 mm)",
  default: false,
  remote: true,
  mic_key: "phone:dev1:jack",
  kind: "jack",
  path: "verified",
  path_date: NOW,
  rate: 48000,
  recommended: false,
};

const legacyCal = (fileName: string, calAngle: 0 | 90 | null = null) => ({
  fileName,
  parsed: {
    ok: true,
    points: [
      { freq: 20, db: -1 },
      { freq: 1000, db: 0 },
      { freq: 20000, db: 2 },
    ],
    calAngle,
  },
});
const putLocal = (micId: string, fileName: string, calAngle: 0 | 90 | null = null) =>
  localStorage.setItem(LOCAL_CAL_PREFIX + micId, JSON.stringify(legacyCal(fileName, calAngle)));
/** A felület `room.cal` értéke (a régi, böngészőben tárolt út). */
const roomCal = (fileName: string) => legacyCal(fileName) as never;

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

const setRoom = (patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) =>
  act(() => useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } })));

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ["mic_cal_store"] });
  useMicStore.getState().reset();
  setRoom({
    step: 1,
    selectedMicId: "default",
    micUserChose: false,
    micAutoSelected: false,
    cal: null,
    calError: null,
    inputs: [],
    devicesAvailable: true,
  });
});

afterEach(() => {
  vi.useRealTimers();
  act(() => root.unmount());
  container.remove();
  document.body.querySelectorAll('[role="alertdialog"]').forEach((e) => e.remove());
});

const renderDialog = () => {
  act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
  act(() => root.render(<RoomCorrectionDialog />));
};
const byText = (text: string) =>
  (Array.from(document.body.querySelectorAll("button")) as HTMLButtonElement[]).find((b) => b.textContent?.trim() === text) ?? null;

describe("K2: a kalibrációtár betöltése", () => {
  it("az első `state` a capekkel egyszer lekéri a listát; a cap nélküli motornál nem kér semmit", () => {
    ingestMic({ type: "state", caps: ["mic_cal_store"] });
    ingestMic({ type: "state", caps: ["mic_cal_store"] });
    expect(msgs("mic_cal_list")).toHaveLength(1);
    sent.length = 0;
    useMicStore.getState().reset();
    ingestMic({ type: "state", caps: ["remote_mic"] });
    expect(sent).toEqual([]);
  });

  it("a lista után a panel a mikrofon saját kötését mutatja (szög, pontok, sorozatszám)", () => {
    renderDialog();
    sendList(5, [CAL_A, CAL_B], { "pc:default": CAL_A.id });
    expect(q("mcal-current")!.textContent).toContain("Kötött kalibráció: umik1_90deg.txt, 90°");
    expect(q("mcal-current")!.textContent).toContain("40 pont");
    expect(q("mcal-serial")!.textContent).toContain("7001234");
    expect((q("mcal-select") as HTMLSelectElement).value).toBe(CAL_A.id);
  });

  it("öröklés nincs: másik mikrofon kötése nem jelenik meg, és nem kerül ki „átvéve” szöveg, sem mic_keys", () => {
    renderDialog();
    // a másik mikrofonhoz (nem a kiválasztotthoz) van kötve a kalibráció
    sendList(5, [CAL_A], { "pc:alsa_input.usb-umik": CAL_A.id });
    expect(q("mcal-current")!.textContent).toContain("nincs");
    expect((q("mcal-select") as HTMLSelectElement).value).toBe("");
    expect(document.body.textContent).not.toMatch(/Átvéve|átvéve/);
    // a mikrofonváltás nem másol kalibrációt a tár mellett
    setRoom({ cal: roomCal("regi.txt") });
    act(() => useToolsStore.getState().selectRoomMic(PC_MIC.id));
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + PC_MIC.id)).toBeNull();
    for (const m of sent) expect(JSON.stringify(m)).not.toContain("mic_keys");
  });
});

describe("K2: kötés, átnevezés, törlés, feltöltés", () => {
  it("a tárból választott kalibráció a mikrofon kulcsához kötődik, a legutóbbi rev-vel", () => {
    renderDialog();
    sendList(7, [CAL_A, CAL_B]);
    sent.length = 0;
    choose(q("mcal-select"), CAL_B.id);
    expect(sent).toEqual([{ type: "mic_cal_bind", mic_key: "pc:default", cal_id: CAL_B.id, base_rev: 7 }]);
    // a motor friss listát küld: a művelet kész, a panel az újat mutatja
    sendList(8, [CAL_A, CAL_B], { "pc:default": CAL_B.id });
    expect(useMicStore.getState().busy).toBe(false);
    expect(q("mcal-current")!.textContent).toContain("szoba.cal");
  });

  it("a kötés megszüntetése cal_id: null-t küld", () => {
    renderDialog();
    sendList(7, [CAL_A], { "pc:default": CAL_A.id });
    sent.length = 0;
    choose(q("mcal-select"), "");
    expect(last("mic_cal_bind")).toEqual({ type: "mic_cal_bind", mic_key: "pc:default", cal_id: null, base_rev: 7 });
  });

  it("telefonos mikrofonnál a kulcs a telefon mic_key-je", () => {
    renderDialog();
    act(() => useToolsStore.setState((p) => ({ room: { ...p.room, inputs: [PC_MIC, JACK], selectedMicId: JACK.id } })));
    sendList(3, [CAL_A]);
    sent.length = 0;
    choose(q("mcal-select"), CAL_A.id);
    expect(last("mic_cal_bind")).toEqual({ type: "mic_cal_bind", mic_key: "phone:dev1:jack", cal_id: CAL_A.id, base_rev: 3 });
  });

  it("átnevezés: a név a gépen tárolódik (mic_cal_rename, base_rev); üres vagy 60 karakternél hosszabb név nem megy el", () => {
    renderDialog();
    sendList(4, [CAL_A]);
    sent.length = 0;
    expect(useMicStore.getState().renameMic("pc:default", "   ")).toBe(false);
    expect(useMicStore.getState().renameMic("pc:default", "x".repeat(61))).toBe(false);
    expect(sent).toEqual([]);
    expect(useMicStore.getState().error?.code).toBe("invalid");
    act(() => useMicStore.getState().clearError());
    expect(useMicStore.getState().renameMic("pc:default", "  Szobamikrofon ")).toBe(true);
    expect(sent).toEqual([{ type: "mic_cal_rename", mic_key: "pc:default", name: "Szobamikrofon", base_rev: 4 }]);
    sendList(5, [CAL_A], {}, { "pc:default": "Szobamikrofon" });
    expect(useMicStore.getState().busy).toBe(false);
    expect(q("mcal-mic")!.textContent).toContain("Szobamikrofon");
  });

  it("törlés megerősítés után megy el; a megerősítés előtt semmi; a megerősítő szöveg a kötések számát mondja", () => {
    renderDialog();
    sendList(9, [CAL_A], { "pc:default": CAL_A.id, "phone:dev1:jack": CAL_A.id });
    sent.length = 0;
    click(q("mcal-delete"));
    expect(msgs("mic_cal_delete")).toHaveLength(0);
    expect(document.body.textContent).toContain("2");
    click(byText(translate("hu", "mcal.deleteConfirm")));
    expect(sent).toEqual([{ type: "mic_cal_delete", id: CAL_A.id, base_rev: 9 }]);
    sendList(10, []);
    expect(useMicStore.getState().busy).toBe(false);
    expect(q("mcal-current")!.textContent).toContain("nincs");
  });

  it("feltöltés: a fájl szövege megy (a motor olvassa be), a mikrofonhoz kötve, base_rev-vel; a válasz értesítést ad", async () => {
    renderDialog();
    sendList(2, []);
    sent.length = 0;
    await act(async () => {
      await useMicStore.getState().uploadCal("pc:default", { name: "umik.txt", size: 100, text: async () => "20 -1\n1000 0\n20000 2" });
    });
    expect(sent).toEqual([{ type: "mic_cal_put", file_name: "umik.txt", text: "20 -1\n1000 0\n20000 2", bind_mic_key: "pc:default", base_rev: 2 }]);
    ingestMic({ type: "mic_cal_saved", id: CAL_A.id, dup: false, rev: 3, file_name: "umik (2).txt", serial: "7001234", warnings: ["serial_mismatch"] });
    expect(q("mcal-notice")!.textContent).toContain("Mentve és kötve: umik (2).txt.");
    expect(q("mcal-notice")!.textContent).toContain("sorozatszáma (7001234) nem egyezik");
    // azonos tartalom: „már a tárban volt”
    sendList(3, [CAL_A], { "pc:default": CAL_A.id });
    await act(async () => {
      await useMicStore.getState().uploadCal("pc:default", { name: "umik.txt", size: 100, text: async () => "x" });
    });
    ingestMic({ type: "mic_cal_saved", id: CAL_A.id, dup: true, rev: 3, file_name: "umik.txt", serial: null, warnings: [] });
    expect(q("mcal-notice")!.textContent).toContain("már a tárban volt");
  });

  it("a 256 KB-nál nagyobb fájl el sem megy; a hibák érthető szöveget kapnak, a kalibrációs fájl hibái a meglévő szövegekkel", async () => {
    renderDialog();
    sendList(2, []);
    sent.length = 0;
    await act(async () => {
      await useMicStore.getState().uploadCal("pc:default", { name: "nagy.txt", size: 300 * 1024, text: async () => "" });
    });
    expect(sent).toEqual([]);
    expect(q("mcal-error")!.textContent).toContain("túl nagy");
    const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);
    expect(calErrorText(t, "invalid", "tooFewPoints: 2. sor")).toBe(t("rw.calErrFew"));
    expect(calErrorText(t, "invalid", "notIncreasing")).toBe(t("rw.calErrOrder"));
    expect(calErrorText(t, "unauthorized")).toBe(t("mcal.err.unauthorized"));
    expect(calErrorText(t, "valami_uj")).toContain("valami_uj");
  });

  it("válasz nélkül a művelet időtúllépéssel véget ér, és a felület újra használható", () => {
    vi.useFakeTimers();
    sendList(1, [CAL_A]);
    expect(useMicStore.getState().bindCal("pc:default", CAL_A.id)).toBe(true);
    expect(useMicStore.getState().busy).toBe(true);
    act(() => {
      vi.advanceTimersByTime(CAL_OP_TIMEOUT_MS + 100);
    });
    expect(useMicStore.getState().busy).toBe(false);
    expect(useMicStore.getState().error?.code).toBe("timeout");
  });

  it("amíg egy módosítás fut, a második nem megy el (nincs elcsúszott rev)", () => {
    sendList(1, [CAL_A, CAL_B]);
    expect(useMicStore.getState().bindCal("pc:default", CAL_A.id)).toBe(true);
    expect(useMicStore.getState().bindCal("pc:other", CAL_B.id)).toBe(false);
    expect(msgs("mic_cal_bind")).toHaveLength(1);
  });
});

describe("K2: ütközés (rev / base_rev)", () => {
  it("ha a mikrofon értékét senki nem módosította, a felület a friss rev-vel magától megismétli", () => {
    sendList(5, [CAL_A, CAL_B]);
    useMicStore.getState().bindCal("pc:default", CAL_A.id);
    sent.length = 0;
    // közben más mikrofon kötését módosították: rev 6, a mi mikrofonunk értéke nem változott
    ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_bind" });
    sendList(6, [CAL_A, CAL_B], { "pc:other": CAL_B.id });
    expect(sent).toEqual([{ type: "mic_cal_bind", mic_key: "pc:default", cal_id: CAL_A.id, base_rev: 6 }]);
    expect(useMicStore.getState().conflict).toBeNull();
  });

  it("ha a gépen közben a mikrofonhoz mást kötöttek, a felület megkérdezi, melyik maradjon; „Az enyém” újraküldi a friss rev-vel", () => {
    renderDialog();
    sendList(5, [CAL_A, CAL_B]);
    sent.length = 0;
    choose(q("mcal-select"), CAL_A.id);
    ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_bind" });
    sendList(6, [CAL_A, CAL_B], { "pc:default": CAL_B.id });
    // nincs önkényes írás: csak az eredeti kérés ment el
    expect(msgs("mic_cal_bind")).toHaveLength(1);
    expect(q("mcal-conflict")!.textContent).toContain("A gépen közben ezt választották: szoba.cal. Melyik maradjon?");
    expect(q("mcal-keep-theirs")!.textContent).toBe("Marad: szoba.cal");
    expect(q("mcal-keep-mine")!.textContent).toBe("Az enyém: umik1_90deg.txt");

    click(q("mcal-keep-mine"));
    expect(last("mic_cal_bind")).toEqual({ type: "mic_cal_bind", mic_key: "pc:default", cal_id: CAL_A.id, base_rev: 6 });
    expect(q("mcal-conflict")).toBeNull();
  });

  it("„Marad” esetén semmi nem megy el", () => {
    renderDialog();
    sendList(5, [CAL_A, CAL_B]);
    choose(q("mcal-select"), CAL_A.id);
    ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_bind" });
    sendList(6, [CAL_A, CAL_B], { "pc:default": CAL_B.id });
    sent.length = 0;
    click(q("mcal-keep-theirs"));
    expect(sent).toEqual([]);
    expect(q("mcal-conflict")).toBeNull();
    expect(useMicStore.getState().busy).toBe(false);
  });

  it("a törlést ütközésnél nem ismétli meg magától: értesítést ad", () => {
    sendList(5, [CAL_A]);
    useMicStore.getState().deleteCal(CAL_A.id);
    sent.length = 0;
    ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_delete" });
    sendList(6, [CAL_A], { "pc:default": CAL_A.id });
    expect(sent).toEqual([]);
    expect(useMicStore.getState().notice?.kind).toBe("deleteChanged");
  });

  it("az önismétlés korlátos: kétszer ismétel, utána hibát mutat", () => {
    sendList(5, [CAL_A]);
    useMicStore.getState().bindCal("pc:default", CAL_A.id);
    for (let i = 0; i < 3; i++) {
      ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_bind" });
      sendList(6 + i, [CAL_A], { [`pc:x${i}`]: CAL_A.id });
    }
    expect(msgs("mic_cal_bind")).toHaveLength(3); // az eredeti + 2 ismétlés
    expect(useMicStore.getState().error?.code).toBe("conflict");
  });
});

describe("K2: átköltöztetés a böngészőből a motorba", () => {
  it("a helyi kalibrációk felajánlása; a „Később” elrejti, a helyi adat megmarad", () => {
    putLocal("default", "regi1.txt", 90);
    putLocal("alsa_input.usb-umik", "regi2.txt");
    localStorage.setItem(LOCAL_CAL_PREFIX + "serult", "{nem json");
    renderDialog();
    sendList(1, []);
    expect(q("mcal-migration")!.dataset.phase).toBe("offer");
    expect(q("mcal-migration")!.textContent).toContain("2 korábbi mikrofon-kalibráció");
    click(q("mcal-mig-later"));
    expect(q("mcal-migration")).toBeNull();
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).not.toBeNull();
    expect(scanLocalCals().map((c) => c.micKey)).toEqual(["pc:alsa_input.usb-umik", "pc:default"]);
  });

  it("nincs adatvesztés: a helyi kulcs csak a mic_cal_saved után törlődik, sorban, source:\"migrated\"-del", () => {
    putLocal("default", "regi1.txt", 90);
    putLocal("alsa_input.usb-umik", "regi2.txt");
    renderDialog();
    sendList(1, []);
    sent.length = 0;
    click(q("mcal-mig-start"));
    const first = msgs("mic_cal_put")[0] as Extract<ClientMessage, { type: "mic_cal_put" }>;
    expect(first).toMatchObject({ file_name: "regi2.txt", source: "migrated", bind_mic_key: "pc:alsa_input.usb-umik", base_rev: 1 });
    expect(first.points).toHaveLength(3);
    expect("text" in first).toBe(false);
    // a mentés visszaigazolása előtt a helyi másolat még megvan
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "alsa_input.usb-umik")).not.toBeNull();
    expect(q("mcal-migration")!.dataset.phase).toBe("running");

    ingestMic({ type: "mic_cal_saved", id: "1".repeat(64), dup: false, rev: 2, file_name: "regi2.txt", serial: null, warnings: [] });
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "alsa_input.usb-umik")).toBeNull();
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).not.toBeNull();
    const second = last("mic_cal_put") as Extract<ClientMessage, { type: "mic_cal_put" }>;
    expect(second).toMatchObject({ file_name: "regi1.txt", angle: 90, source: "migrated", bind_mic_key: "pc:default", base_rev: 2 });
    ingestMic({ type: "mic_cal_saved", id: "2".repeat(64), dup: false, rev: 3, file_name: "regi1.txt", serial: null, warnings: [] });
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).toBeNull();
    expect(q("mcal-migration")!.dataset.phase).toBe("done");
    expect(q("mcal-migration")!.textContent).toContain("Átköltöztetve: 2 kalibráció.");
  });

  it("hiba esetén a helyi másolat megmarad, és a felület kimondja", () => {
    putLocal("default", "regi1.txt");
    renderDialog();
    sendList(1, []);
    click(q("mcal-mig-start"));
    ingestMic({ type: "mic_cal_error", error: "io", op: "mic_cal_put" });
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).not.toBeNull();
    expect(q("mcal-migration")!.dataset.phase).toBe("failed");
    expect(q("mcal-migration")!.textContent).toContain("1 kalibráció nem ment át, ezek megmaradtak a böngészőben");
  });

  it("a mikrofon meglévő kötését az átköltöztetés nem írja felül: a kalibráció csak eltárolódik (bind_mic_key nélkül)", () => {
    putLocal("default", "regi1.txt");
    renderDialog();
    sendList(1, [CAL_B], { "pc:default": CAL_B.id });
    sent.length = 0;
    click(q("mcal-mig-start"));
    const put = last("mic_cal_put") as Extract<ClientMessage, { type: "mic_cal_put" }>;
    expect(put.file_name).toBe("regi1.txt");
    expect("bind_mic_key" in put).toBe(false);
    expect("base_rev" in put).toBe(false);
  });

  it("ütközés közben az elemet a friss listából újraszámolja, és adat nem vész el", () => {
    putLocal("default", "regi1.txt");
    renderDialog();
    sendList(1, []);
    click(q("mcal-mig-start"));
    ingestMic({ type: "mic_cal_error", error: "conflict", op: "mic_cal_put" });
    sent.length = 0;
    // közben ehhez a mikrofonhoz kötöttek valamit: a migráció nem írja felül
    sendList(2, [CAL_B], { "pc:default": CAL_B.id });
    const put = last("mic_cal_put") as Extract<ClientMessage, { type: "mic_cal_put" }>;
    expect(put).toBeDefined();
    expect("bind_mic_key" in put).toBe(false);
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).not.toBeNull();
    ingestMic({ type: "mic_cal_saved", id: "1".repeat(64), dup: false, rev: 3, file_name: "regi1.txt", serial: null, warnings: [] });
    expect(localStorage.getItem(LOCAL_CAL_PREFIX + "default")).toBeNull();
  });
});

describe("K2: a kalibráció a mérésben; régi motor", () => {
  it("kötött kalibrációnál a mérés cal_id-t küld, cal_points nélkül; kötés nélkül és helyi másolat nélkül nem küld semmit", () => {
    sendList(3, [CAL_A], { "pc:default": CAL_A.id });
    act(() => useToolsStore.getState().startMeasurement());
    const m = last("start_measurement")!;
    expect(m.cal_id).toBe(CAL_A.id);
    expect("cal_points" in m).toBe(false);
    sent.length = 0;
    sendList(4, [CAL_A], {});
    act(() => useToolsStore.getState().startMeasurement());
    const m2 = last("start_measurement")!;
    expect("cal_id" in m2).toBe(false);
    expect("cal_points" in m2).toBe(false);
  });

  it("a még át nem költöztetett helyi kalibráció a mérésben a régi úton (cal_points) még használható", () => {
    sendList(3, [CAL_A], {});
    putLocal("default", "regi.txt");
    setRoom({ cal: roomCal("regi.txt") });
    const f = calFieldsForMeasurement(useToolsStore.getState().room);
    expect("cal_id" in f).toBe(false);
    expect(f.cal_points).toHaveLength(3);
  });

  it("régi motor (nincs mic_cal_store cap): a régi út marad, nincs cal_id, a tár panel és a lista nem jelenik meg, nincs mic_cal_* üzenet", () => {
    act(() => useDspStore.setState({ caps: [] }));
    renderDialog();
    expect(q("mcal-panel")).toBeNull();
    ingestMic({ type: "state", caps: [] });
    setRoom({ cal: roomCal("regi.txt") });
    act(() => useToolsStore.getState().startMeasurement());
    const m = last("start_measurement")!;
    expect(m.cal_points).toHaveLength(3);
    expect("cal_id" in m).toBe(false);
    expect(sent.filter((x) => x.type.startsWith("mic_cal_"))).toEqual([]);
    // a régi mikrofonváltás-út (F-063) megmarad: a kalibráció átmegy az új mikrofonhoz
    act(() => useToolsStore.getState().selectRoomMic("alsa_input.usb-umik"));
    expect(useToolsStore.getState().room.cal?.fileName).toBe("regi.txt");
  });
});

describe("K2: i18n", () => {
  it("minden új rmic.* és mcal.* kulcs megvan magyarul és angolul, és a két nyelv ugyanazokat a {változókat} használja", () => {
    const probe = ["rmic.title", "mcal.title", "mcal.mig.offer", "rmic.err.MIC_PATH_UNVERIFIED", "rmic.verdict.J8", "mcal.conflict.bind"];
    for (const k of probe) {
      const hu = translate("hu", k);
      const en = translate("en", k);
      expect(hu, k).not.toBe(k);
      expect(en, k).not.toBe(k);
      const vars = (s: string) => (s.match(/\{[a-zA-Z]+\}/g) ?? []).sort().join(",");
      expect(vars(hu), k).toBe(vars(en));
    }
  });
});
