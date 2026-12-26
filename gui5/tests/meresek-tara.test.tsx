/**
 * Mérések tára: a valódi oldal, tároló és eszköztár; csak a motor van helyettesítve, a megbeszélt üzenetformákkal
 * (`_eszkozok/ATADO-MERESTAR-M1-2026-12-26.md`).
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ServerMessage } from "@/ws/protocol";

const sent: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: Record<string, unknown>) => (sent.push(msg), true),
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import { cleanName, compareMeasurements, curveText, matches, NAME_MAX_BYTES, type ArchiveCurve, type ArchiveItem } from "@/dsp/measurementArchive";
import { useAppStore } from "@/store/appStore";
import { useArchiveStore } from "@/store/archiveStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { loadMeasurementFile } from "@/views/measure/loadMeasurementFile";
import { effectivePage, useMeasureStore, visiblePages } from "@/views/measure/measureStore";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const freq = Array.from({ length: 241 }, (_, i) => 20 * 2 ** (i / 24));
const curve = (bump: number, t: number | null = 0.4): ArchiveCurve => ({
  freq,
  avg_db: freq.map((f) => bump * Math.exp(-((Math.log2(f / 160) / 0.2) ** 2))),
  left_db: null,
  right_db: null,
  decay: { bands_hz: [500, 1000, 2000], t_s: [0.5, t, 0.3] },
});
const item = (id: string, at: number, extra: Partial<ArchiveItem> = {}): ArchiveItem => ({ id, name: "", points: 3, channels: "both", measured_at: at, saved_at: at, bytes: 1000, ...extra });
const S = () => useArchiveStore.getState();
const from = (msg: Record<string, unknown>) => act(() => S().ingestServerMessage(msg as unknown as ServerMessage));
const list = (items: ArchiveItem[], current: string | null = null) => from({ type: "measurement_archive", items, total_bytes: 3 * 1024 * 1024, max_bytes: 1 << 30, current_id: current });
const ITEMS = [item("uj", 1798000000, { name: "Nappali, panellel" }), item("regi", 1797000000, { name: "Nappali", cal: true }), item("nevtelen", 1796000000, { auto: true }), item("rossz", 1795000000, { broken: true })];
/** A kért görbékre sorban válaszol, amíg van kérés. */
function answerCurves(by: Record<string, ArchiveCurve>) {
  for (let n = 0; n < 20; n++) {
    const last = sent.filter((m) => m.type === "measurement_archive_curve").at(-1);
    if (!last || (last.id as string) in S().curves) return;
    from({ type: "measurement_archive_curve", id: last.id, req: last.req, ...(by[last.id as string] ?? curve(0)) });
  }
}

let host: HTMLDivElement;
let root: Root;
beforeEach(() => {
  loadI18nAndRo();
  (globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;
  const ctx = new Proxy({} as Record<string, unknown>, { get: (o, k) => (k in o ? o[k as string] : k === "measureText" ? () => ({ width: 40 }) : () => undefined), set: (o, k, v) => ((o[k as string] = v), true) });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  sent.length = 0;
  resetMeasure();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["measurement_archive"], admin: true });
  S().onDisconnected();
  useArchiveStore.setState({ items: [], curves: {}, a: null, b: null, query: "", error: null, currentId: null });
  useMeasureStore.setState({ page: "archive" });
  host = document.createElement("div");
  document.body.append(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

describe("összevetés", () => {
  it("a legnagyobb változás helye és mértéke, a cél és a lecsengés", () => {
    const d = compareMeasurements(curve(6), curve(2, 0.3), { freqs: [20, 20000], dbs: [0, 0] });
    expect(d.biggest!.db).toBeCloseTo(-4, 1);
    expect(d.biggest!.hz / 160).toBeCloseTo(1, 1);
    expect(d.target!.b).toBeLessThan(d.target!.a);
    expect(d.decay).toEqual({ a: 0.4, b: 0.3 });
  });
  it("eltérő rácsnál is ugyanazon a frekvencián hasonlít; hiányzó adatból nem lesz szám", () => {
    const b = curve(6, null);
    const half: ArchiveCurve = { ...b, freq: b.freq.filter((_, i) => i % 2 === 0), avg_db: b.avg_db.filter((_, i) => i % 2 === 0) };
    const d = compareMeasurements(curve(6), half, null);
    expect(Math.max(...d.db.map(Math.abs))).toBeLessThan(0.3);
    expect(d.target).toBeNull();
    expect(d.decay).toBeNull();
  });
  it("név: vezérlőkarakter nélkül, legfeljebb 80 bájt, betű közepén nem vágva", () => {
    expect(cleanName("  a\nb\u0007 ")).toBe("a b");
    const long = cleanName("ő".repeat(100));
    expect(new TextEncoder().encode(long).length).toBeLessThanOrEqual(NAME_MAX_BYTES);
    expect(long).toBe("ő".repeat(40));
  });
  it("keresés ékezet nélkül is, több szóra; a fájl oszlopai a meglévő csatornák", () => {
    expect(matches("Hálószoba 2026. 12. 12.", "haloszoba 12")).toBe(true);
    expect(matches("Hálószoba", "nappali")).toBe(false);
    const text = curveText("Próba", { ...curve(1), left_db: freq.map(() => 1) }).split("\n");
    expect(text[1]).toBe("# Hz\tavg_dB\tleft_dB");
    expect(text[2]!.split("\t")).toHaveLength(3);
  });
});

describe("az oldal", () => {
  it("régi motornál nincs gomb és nincs oldal", () => {
    expect(visiblePages([])).not.toContain("archive");
    expect(effectivePage("archive", [])).toBe("analysis");
    useDspStore.setState({ caps: [] });
    renderMeasure(root);
    expect(q("btn-meas-archive")).toBeNull();
    expect(sent.filter((m) => String(m.type).startsWith("measurement_archive"))).toEqual([]);
  });
  it("a két legújabb áll szemben, a gombon a darabszám; a sérült nem választható", () => {
    renderMeasure(root);
    expect(sent.some((m) => m.type === "measurement_archive_list")).toBe(true);
    list(ITEMS, "uj");
    expect(q("btn-meas-archive")!.textContent).toContain("(4)");
    expect([S().a, S().b]).toEqual(["regi", "uj"]);
    answerCurves({ regi: curve(6), uj: curve(2, 0.3) });
    expect(Object.keys(S().curves).sort()).toEqual(["nevtelen", "regi", "uj"]);
    expect(q("arch-fact-change")!.textContent).toMatch(/[-−]4,0 dB/);
    expect(q("arch-fact-decay")!.textContent).toContain("0,40 → 0,30 s");
    expect(q("arch-fact-target")).toBeNull();
    expect((q("arch-pick-rossz") as HTMLButtonElement).disabled).toBe(true);
    expect(q("archive-page")!.textContent).not.toMatch(/arch\.|meas\./);
    click(q("arch-swap"));
    expect(q("arch-fact-change")!.textContent).toContain("+4,0 dB");
  });
  it("kijelölés: kettő után a harmadik a B helyére kerül", () => {
    renderMeasure(root);
    list(ITEMS);
    click(q("arch-pick-nevtelen"));
    expect([S().a, S().b]).toEqual(["regi", "nevtelen"]);
    click(q("arch-pick-regi"));
    expect([S().a, S().b]).toEqual(["nevtelen", null]);
    expect(q("arch-side-b")!.textContent).toContain("Válassz");
  });
  it("megnyitás, átnevezés, törlés: a motornak megy, a törlés előtt megerősítéssel", () => {
    renderMeasure(root);
    list(ITEMS, "uj");
    sent.length = 0;
    click(q("arch-open-regi"));
    expect(sent.at(-1)).toEqual({ type: "measurement_archive_open", id: "regi" });
    expect(q("arch-open-uj")).toBeNull();
    list(ITEMS, "regi");
    expect(S().opening).toBeNull();
    click(q("arch-rename-regi"));
    act(() => {
      const el = q("arch-name-regi") as HTMLInputElement;
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, " Új név ");
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });
    click(q("arch-name-ok-regi"));
    expect(sent.at(-1)).toEqual({ type: "measurement_archive_rename", id: "regi", name: "Új név" });
    sent.length = 0;
    click(q("arch-delete-regi"));
    expect(sent.filter((m) => m.type === "measurement_archive_delete")).toEqual([]);
    const ok = [...document.querySelectorAll("button")].find((b) => b.textContent === "Végleges törlés")!;
    click(ok);
    expect(sent.at(-1)).toEqual({ type: "measurement_archive_delete", id: "regi" });
  });
  it("jog nélkül nincs átnevezés és törlés; a hiba szövege érthető", () => {
    useDspStore.setState({ admin: false });
    renderMeasure(root);
    list(ITEMS);
    expect(q("arch-delete-regi")).toBeNull();
    expect(q("arch-rename-regi")).toBeNull();
    expect(q("arch-open-regi")).not.toBeNull();
    from({ type: "measurement_archive_error", op: "open", id: "regi", error: "ARCHIVE_FULL" });
    expect(q("arch-error")!.textContent).toContain("betelt");
  });
  it("frissült mérés görbéjét újra kéri, a változatlanét nem", () => {
    renderMeasure(root);
    list(ITEMS);
    answerCurves({});
    sent.length = 0;
    list([{ ...ITEMS[0]!, points: 4, bytes: 2000 }, ...ITEMS.slice(1)]);
    expect(sent.filter((m) => m.type === "measurement_archive_curve").map((m) => m.id)).toEqual(["uj"]);
  });
  it("fájlból: az érvényes mérés megnyílik, a hibás fájlra szól", async () => {
    const load = vi.fn();
    // A tesztkörnyezet File-jának nincs text() metódusa
    const file = (text: string) => ({ text: () => Promise.resolve(text) }) as unknown as File;
    useToolsStore.setState({ loadSavedMeasurement: load });
    expect(await loadMeasurementFile(file("{}"))).toBe(false);
    expect(await loadMeasurementFile(file("nem json"))).toBe(false);
    expect(load).not.toHaveBeenCalled();
    expect(await loadMeasurementFile(file(JSON.stringify({ freqs: [20, 40], measured_dbs: [0, 1] })))).toBe(true);
    expect(load).toHaveBeenCalledTimes(1);
    expect(useMeasureStore.getState().page).toBe("result");
  });
  it("a most látható mérés is bekerül: egyszer kéri a mentését, ha a tárban még nincs ott", () => {
    const saves = () => sent.filter((m) => m.type === "measurement_archive_save").length;
    const room = useToolsStore.getState().room;
    useToolsStore.setState({ room: { ...room, result: { ...room.result, points: [{ id: 1 }] } as unknown as typeof room.result } });
    renderMeasure(root);
    expect(saves()).toBe(0);
    list([]);
    expect(saves()).toBe(1);
    list([item("mostani", 1798000000)], "mostani");
    list([{ ...item("mostani", 1798000000), name: "Név" }], "mostani");
    expect(saves()).toBe(1);
    // Az első és a második mérés magától ki van jelölve; a későbbiek a felhasználó választását nem írják felül
    expect([S().a, S().b]).toEqual(["mostani", null]);
    // Nyitott oldalnál érkező új mérés: a motor még a régit tudta megnyitottnak, ezért újra menteni kell
    from({ type: "measurement_result", points: [{ id: 2 }] });
    expect(saves()).toBe(2);
    list([item("uj", 1798000100), item("mostani", 1798000000)], "uj");
    from({ type: "measurement_result", points: [{ id: 2 }], archive_id: "uj" });
    expect(saves()).toBe(2);
    expect([S().a, S().b]).toEqual(["mostani", "uj"]);
    list([item("harmadik", 1798000200), item("uj", 1798000100), item("mostani", 1798000000)], "harmadik");
    expect([S().a, S().b]).toEqual(["mostani", "uj"]);
  });
  it("üres tárnál megmondja, mikor jelenik meg az első", () => {
    renderMeasure(root);
    list([]);
    expect(q("arch-empty")).not.toBeNull();
    expect(q("arch-total")).toBeNull();
  });
});
