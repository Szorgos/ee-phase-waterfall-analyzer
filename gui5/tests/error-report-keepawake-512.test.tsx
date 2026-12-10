/**
 * 5.1.2 felületi javítások (#106, #109):
 * - Hibajelentő: sikeres küldés után a megjegyzés és a tünet alaphelyzetbe áll, sikertelen küldésnél és mentés
 *   után minden marad; tünetváltáskor késleltetett előnézet-kérés.
 * - Hangkimenet fül: ha a motor caps.keepAwake === false, az ébren tartás letiltva, a tényleges állapotot mondó
 *   felirattal; ha a mező hiányzik, a régi viselkedés marad.
 * A valódi store-t és komponenseket hívja; csak a motor felé menő üzenetküldés van elkapva.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ErrorReportDialog } from "@/components/dialogs/ErrorReportDialog";
import { useAppStore } from "@/store/appStore";
import { ERR_REP_PREVIEW_DEBOUNCE_MS, useSystemStore } from "@/store/systemStore";
import { OutputTab } from "@/views/settings/OutputTab";
import type { EngineStatusMessage, ServerMessage } from "@/ws/protocol";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const repoFile = (rel: string) => fs.readFileSync(path.resolve(process.cwd(), "..", rel), "utf8");

let container: HTMLDivElement;
let root: Root;
let send: ReturnType<typeof vi.fn>;

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(repoFile("gui_i18n.js"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  send = vi.fn();
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(send as typeof wsSession.sendEngineMessage);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", activeTargetId: "local" });
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  vi.useRealTimers();
  vi.restoreAllMocks();
});

const ingest = (m: Record<string, unknown>) =>
  act(() => useSystemStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const sentOfType = (type: string) =>
  send.mock.calls.map((c) => c[0] as { type: string; symptom?: string; note?: string }).filter((m) => m.type === type);

describe("Hibajelentő: ürítés küldés után (#109)", () => {
  beforeEach(() => {
    useSystemStore.setState({ activeModal: null });
    useSystemStore.setState((s) => ({
      errorReport: { ...s.errorReport, mode: "manual", symptom: "", note: "", feedback: null, loading: false, preview: "" },
    }));
  });

  const fillAndSend = () => {
    act(() => useSystemStore.getState().openErrorReport("manual"));
    ingest({ type: "error_report_preview", configured: true, preview: "{}", bytes: 2 });
    act(() => useSystemStore.getState().setErrorReportDraft({ symptom: "crackle", note: "Néha recseg" }));
    act(() => useSystemStore.getState().sendErrorReportNow());
    const sent = sentOfType("error_report_send");
    expect(sent).toHaveLength(1);
    expect(sent[0]).toMatchObject({ symptom: "crackle", note: "Néha recseg" });
  };

  it("sikeres küldés → üres megjegyzés és tünet, a visszaigazolás megmarad", () => {
    fillAndSend();
    ingest({ type: "error_report_result", ok: true, id: "106" });
    const er = useSystemStore.getState().errorReport;
    expect(er.note).toBe("");
    expect(er.symptom).toBe("");
    expect(er.loading).toBe(false);
    expect(er.feedback).toMatchObject({ ok: true, id: "106" });
  });

  it("sikertelen küldés → minden marad", () => {
    fillAndSend();
    ingest({ type: "error_report_result", ok: false, error: "network" });
    const er = useSystemStore.getState().errorReport;
    expect(er.note).toBe("Néha recseg");
    expect(er.symptom).toBe("crackle");
    expect(er.feedback).toMatchObject({ ok: false, text: "network" });
  });

  it("mentés után minden marad", () => {
    act(() => useSystemStore.getState().openErrorReport("manual"));
    act(() => useSystemStore.getState().setErrorReportDraft({ symptom: "freeze", note: "elmentem" }));
    act(() => useSystemStore.getState().saveErrorReportNow());
    ingest({ type: "error_report_saved", ok: true, filename: "aqulify-report.json" });
    const er = useSystemStore.getState().errorReport;
    expect(er.note).toBe("elmentem");
    expect(er.symptom).toBe("freeze");
  });

  it("tünetváltás → egyetlen, késleltetett előnézet-kérés a végső tünettel", () => {
    vi.useFakeTimers();
    act(() => useSystemStore.getState().openErrorReport("manual"));
    ingest({ type: "error_report_preview", configured: true, preview: "{}", bytes: 2 });
    send.mockClear();
    act(() => useSystemStore.getState().setErrorReportDraft({ symptom: "noSound" }));
    act(() => useSystemStore.getState().setErrorReportDraft({ symptom: "crackle" }));
    act(() => {
      vi.advanceTimersByTime(ERR_REP_PREVIEW_DEBOUNCE_MS - 50);
    });
    expect(sentOfType("error_report_preview")).toHaveLength(0);
    act(() => {
      vi.advanceTimersByTime(100);
    });
    const prev = sentOfType("error_report_preview");
    expect(prev).toHaveLength(1);
    expect(prev[0]).toMatchObject({ symptom: "crackle" });
  });

  it("a megjegyzés gépelése nem kér előnézetet; bezárt ablaknál a függő kérés elmarad", () => {
    vi.useFakeTimers();
    act(() => useSystemStore.getState().openErrorReport("manual"));
    send.mockClear();
    act(() => useSystemStore.getState().setErrorReportDraft({ note: "a" }));
    act(() => useSystemStore.getState().setErrorReportDraft({ symptom: "other" }));
    act(() => useSystemStore.getState().closeModal());
    act(() => {
      vi.advanceTimersByTime(ERR_REP_PREVIEW_DEBOUNCE_MS * 3);
    });
    expect(sentOfType("error_report_preview")).toHaveLength(0);
  });

  it("az ablakban: a kiválasztott tünet lenyomva látszik, küldés után üres mező és nincs kiválasztott tünet", async () => {
    act(() => root.render(<ErrorReportDialog />));
    act(() => useSystemStore.getState().openErrorReport("manual"));
    ingest({ type: "error_report_preview", configured: true, preview: "{}", bytes: 2 });
    const symBtn = () => document.querySelector<HTMLButtonElement>('[data-testid="btn-er-sym-crackle"]');
    expect(symBtn()).toBeTruthy();
    expect(symBtn()!.getAttribute("aria-pressed")).toBe("false");
    await act(async () => symBtn()!.click());
    expect(symBtn()!.getAttribute("aria-pressed")).toBe("true");
    expect(symBtn()!.classList.contains("aq-er-symptom")).toBe(true);
    act(() => useSystemStore.getState().setErrorReportDraft({ note: "teszt" }));
    expect(document.querySelector("textarea")!.value).toBe("teszt");
    await act(async () => document.querySelector<HTMLButtonElement>('[data-testid="btn-er-send"]')!.click());
    expect(sentOfType("error_report_send")[0]).toMatchObject({ symptom: "crackle", note: "teszt" });
    ingest({ type: "error_report_result", ok: true, id: "109" });
    expect(document.querySelector("textarea")!.value).toBe("");
    expect(symBtn()!.getAttribute("aria-pressed")).toBe("false");
    // Az új jelentésnél egy kattintás kiválasztja a tünetet (nem kapcsolja ki a régit)
    await act(async () => symBtn()!.click());
    expect(useSystemStore.getState().errorReport.symptom).toBe("crackle");
  });

  it("a sima gombstílusban is van megjelenése a kiválasztott tünetnek", () => {
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8");
    expect(css).toMatch(/:root:not\(\[data-btn="metal"\]\) \.aq-er-symptom\[aria-pressed="true"\]/);
  });
});

describe("Hangkimenet: ébren tartás a caps szerint (#106)", () => {
  const setEngine = (caps: Record<string, unknown>, platform: string | undefined, keepAwake = false) =>
    act(() =>
      useSystemStore.setState((s) => ({
        audioCaps: caps,
        audioOpts: { ...s.audioOpts, keepAwake },
        lastStatus: (platform ? { type: "status", platform } : null) as EngineStatusMessage | null,
      }))
    );
  const chk = () => document.querySelector<HTMLInputElement>('[data-testid="ao-keepawake-chk"]');
  const missing = () => document.querySelector('[data-testid="ao-keepawake-missing"]');
  const render = () => act(() => root.render(<OutputTab readOnly={false} />));

  it("Windows, keepAwake:false → letiltva, kipipálatlan, „Windowson nincs megvalósítva”", () => {
    setEngine({ keepAwake: false, player: true }, "windows", true);
    render();
    expect(chk()!.disabled).toBe(true);
    expect(chk()!.checked).toBe(false);
    expect(missing()?.textContent).toBe("Windowson nincs megvalósítva");
  });

  it("macOS, keepAwake:false → letiltva, a macOS-t nevezi meg (nem a Windowst)", () => {
    setEngine({ keepAwake: false }, "macos");
    render();
    expect(chk()!.disabled).toBe(true);
    expect(missing()?.textContent).toBe("macOS-en nincs megvalósítva");
  });

  it("angolul a saját szöveg jön", () => {
    act(() => useAppStore.setState({ lang: "en" }));
    setEngine({ keepAwake: false }, "windows");
    render();
    expect(missing()?.textContent).toBe("Not implemented on Windows");
  });

  it("a mező hiányzik → a régi viselkedés: kattintható, és set_audio_opts-ot küld", async () => {
    setEngine({ player: true }, "linux");
    render();
    expect(chk()!.disabled).toBe(false);
    expect(missing()).toBeNull();
    send.mockClear();
    await act(async () => chk()!.click());
    const m = send.mock.calls.map((c) => c[0] as { type: string; opts?: { keepAwake?: boolean } });
    const set = m.filter((x) => x.type === "set_audio_opts");
    expect(set).toHaveLength(1);
    expect(set[0].opts?.keepAwake).toBe(true);
  });

  it("Linux, keepAwake:true → kattintható", () => {
    setEngine({ keepAwake: true }, "linux");
    render();
    expect(chk()!.disabled).toBe(false);
    expect(missing()).toBeNull();
  });
});
