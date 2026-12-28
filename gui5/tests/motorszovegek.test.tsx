/**
 * A motor beégetett (magyar vagy angol) szövegei a felületen minden nyelven lefordítva jelennek meg. A listák a motor
 * FORRÁSÁBÓL jönnek: új `source` vagy `way_eq_error` szöveg fordítás nélkül elbuktatja a tesztet.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { useSignalPath } from "@/components/SignalPathCard";
import { ErrorReportDialog } from "@/components/dialogs/ErrorReportDialog";
import { LANG_CODES, translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { engineSourceText, relayErrorText, reportErrorText, wayEqErrorText } from "@/utils/engineTexts";
import type { EngineStatusMessage, ServerMessage } from "@/ws/protocol";

const repo = (p: string) => fs.readFileSync(path.resolve(__dirname, "../..", p), "utf8");

/** Nevek: minden nyelven azonosak, nem kell őket fordítani. */
const NAMES = ["ASIO", "ASIO (DSD)", "EQ APO plugin", "PipeWire – Aqulify", "Core Audio"];

const SOURCES = (() => {
  const win = repo("windows/engine/aether_engine.cpp");
  const mac = repo("macos/app/main.mm");
  const all = [win, repo("src/pipewire_plugin.cpp"), mac].join("\n");
  const found = [...all.matchAll(/\\"source\\":\\"([^"%\\]+)\\"/g)].map((m) => m[1]!);
  // A Windows-motor két ága %s-sel írja ki a nevet
  const from = win.indexOf("std::string statusFields()");
  const block = win.slice(from, win.indexOf("WASAPI loopback", from));
  for (const m of block.matchAll(/[^\\]"((?:ASIO|WASAPI|System audio)[^"\\]*)"/g)) found.push(m[1]!);
  // A macOS-motor sourceName() értékei
  if (mac.includes('"Core Audio" : src')) found.push("Core Audio");
  const tap = repo("macos/engine/mac_engine.mm").match(/tapOk \? "([^"]+)"/);
  if (tap) found.push(tap[1]!);
  return [...new Set(found)];
})();

const WAY_ERRORS = (() => {
  const src = repo("include/ws_bridge.hpp");
  const block = src.slice(src.indexOf("static bool parseWayEq("), src.indexOf("cb_.setWayEq(outIdx, w);"));
  return [
    ...[...block.matchAll(/errOut = "([^"]+)"/g)].map((m) => (m[1]!.endsWith(": ") ? `${m[1]}notch` : m[1]!)),
    ...[...block.matchAll(/\\"message\\":\\"([^"\\]+)\\"/g)].map((m) => m[1]!),
  ];
})();

const ingest = (m: Record<string, unknown>) =>
  act(() => useSystemStore.getState().ingestServerMessage(m as unknown as ServerMessage));
const lastToast = () => useSystemStore.getState().toasts.at(-1)?.text ?? "";

let host: HTMLDivElement;
let root: Root;

beforeAll(() => {
  const sandbox: Record<string, unknown> = {};
  sandbox.window = sandbox;
  vm.runInNewContext(repo("gui_i18n.js"), sandbox);
  Object.assign(window, { AQ_I18N: sandbox.AQ_I18N });
});

beforeEach(() => {
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  useSystemStore.setState({
    toasts: [],
    lastStatus: null,
    pairRequest: null,
    activeModal: null,
    updateResultError: null,
  });
});

describe("a motor ismert szövegei minden nyelven lefordítva", () => {
  it("a listák a motor forrásából valóban megvannak", () => {
    expect(SOURCES).toEqual(
      expect.arrayContaining([
        ...NAMES,
        "System audio bridge",
        "WASAPI loopback",
        "WASAPI exclusive",
        "WASAPI exclusive (DoP)",
        "ALSA (kizárólagos)",
        "ALSA exclusive (DoP)",
        "Core Audio (hog mode)",
        "Core Audio Tap",
      ])
    );
    expect(WAY_ERRORS).toHaveLength(9);
  });

  it.each(LANG_CODES)("%s: egyik sem marad magyarul vagy angolul", (lang) => {
    const system = translate(lang, "analog.src.system");
    const exclusive = translate(lang, "engine.exclusive");
    for (const s of SOURCES) {
      const text = engineSourceText(lang, s);
      if (NAMES.includes(s)) {
        expect(text).toBe(s);
      } else {
        expect(text, s).not.toBe(s);
        expect(text.includes(system) || text.includes(exclusive), `${s} -> ${text}`).toBe(true);
        // 1366 képpontos ablakban a jelút-kártya forrásdoboza 38 karakteres; a végén a mintavétel áll, az nem vágódhat le
        expect(`${text} · 352.8 kHz`.length, text).toBeLessThanOrEqual(38);
      }
    }
    const texts = [
      ...WAY_ERRORS.map((e) => [e, wayEqErrorText(lang, e)] as const),
      ...["remote", "invalid_output", "invalid_params"].map((e) => [e, wayEqErrorText(lang, e)] as const),
      ...["not_found", "unauthorized", "failed"].map((e) => [e, relayErrorText(lang, e)] as const),
      ...["network", "not_configured", "rate_limited", "too_large", "save_failed"].map(
        (e) => [e, reportErrorText(lang, e)] as const
      ),
    ];
    for (const [raw, text] of texts) {
      expect(text, raw).not.toBe(raw);
      expect(text, raw).not.toMatch(/(rmic|way|subalign|target|er)\.\w/);
    }
    for (const key of ["engine.exclusive", "target.errRemoteConnect", "target.errRemoteUnpaired"]) {
      if (lang !== "en") expect(translate(lang, key), key).not.toBe(translate("en", key));
      if (lang !== "hu") expect(translate(lang, key), key).not.toBe(translate("hu", key));
    }
  });

  it("az ismeretlen szöveg az eredeti marad", () => {
    expect(engineSourceText("de", "BlackHole 2ch")).toBe("BlackHole 2ch");
    expect(engineSourceText("de", "toString")).toBe("toString");
    expect(wayEqErrorText("de", "új motorhiba")).toBe("új motorhiba");
    expect(relayErrorText("de", "http_502")).toContain("http_502");
    expect(reportErrorText("de", "http_502")).toContain("http_502");
  });
});

describe("a felületen, németül", () => {
  beforeEach(() => act(() => useAppStore.setState({ lang: "de" })));

  it("üzenetek: távoli tiltás, távoli kapcsolat, távirányító neve", () => {
    ingest({ type: "error", error: "remote" });
    expect(lastToast()).toBe(translate("de", "target.remoteForbiddenToast"));
    ingest({ type: "relay_error", reason: "unauthorized" });
    expect(lastToast()).toBe(translate("de", "target.errRemoteUnpaired"));
    ingest({ type: "remote_opened_url", host: "example.org" });
    expect(lastToast()).toBe(`${translate("de", "remote.btn")}: example.org`);
  });

  it("név nélküli párosítás és ismeretlen frissítési hiba: az ablak lefordított tartaléka lép be", () => {
    ingest({ type: "pair_request", requestId: "1" });
    expect(useSystemStore.getState().pairRequest?.name).toBe("");
    ingest({ type: "update_result", ok: false });
    expect(useSystemStore.getState().updateResultError).toBe("other");
  });

  it("a jelút forrása lefordítva jelenik meg", () => {
    act(() => useSystemStore.setState({ lastStatus: { source: "System audio bridge" } as EngineStatusMessage }));
    const Probe = () => <p>{JSON.stringify(useSignalPath())}</p>;
    act(() => root.render(<Probe />));
    expect(host.textContent).toContain("Systemaudio");
    expect(host.textContent).not.toContain("System audio bridge");
  });

  it("a hibajelentő ablak a mentés és a küldés hibáját is lefordítva írja ki", () => {
    act(() => useSystemStore.setState({ activeModal: "errorReport" }));
    act(() => root.render(<ErrorReportDialog />));
    ingest({ type: "error_report_saved", ok: false });
    expect(document.body.textContent).toContain(translate("de", "er.saveFailed"));
    ingest({ type: "error_report_result", ok: false, error: "network" });
    expect(document.body.textContent).toContain(translate("de", "er.err_network"));
  });

  it("kimenetenkénti EQ: üres motorhibánál is van lefordítható szöveg", () => {
    act(() => useDspStore.getState().ingestServerMessage({ type: "way_eq_error" } as unknown as ServerMessage));
    expect(wayEqErrorText("de", useDspStore.getState().wayEqError!)).toBe(translate("de", "subalign.err.badParams"));
  });
});
