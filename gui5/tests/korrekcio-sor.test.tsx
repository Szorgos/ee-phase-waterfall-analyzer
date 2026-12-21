// A Korrekció módja sora az inspektorban (2026-12-20): a felirat külön sorban, a kapcsoló tördelhető és kitölti a
// sort, a „?” gomb nem zsugorodik (`shrink-0`). A jsdom nem számol elrendezést: itt a szerkezetet és a CSS-szabályt
// ellenőrizzük a valódi komponensen és az app.css-en; a tényleges méreteket az élő próba mérte (jelentés).
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { useT } from "@/views/measure/useMeasureModel";
import type { MeasurementResultMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

vi.mock("@/ws/session", () => ({
  sendEngineMessage: () => true,
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

function Wrapper() {
  const t = useT();
  return <CorrectionPanel t={t} />;
}

const band = { freq: 1000, gainDb: -3, q: 2, type: "peaking" as const };
const result = {
  type: "measurement_result",
  channel: "both",
  bands: [band],
  bands_left: [band],
  bands_right: [band],
} as unknown as MeasurementResultMessage;

let host: HTMLDivElement;
let root: Root;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  useAppStore.setState({ lang: "hu" });
  useToolsStore.setState((s) => ({ room: { ...s.room, result, eqMode: "split" } }));
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(<Wrapper />));
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

const q = (id: string) => host.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");

describe("Korrekció módja sor (inspektor)", () => {
  it("a felirat külön sorban van, a kapcsoló és a „?” gomb a saját sorukban", () => {
    const label = q("room-mode-label")!;
    const row = q("room-mode-row")!;
    expect(label).not.toBeNull();
    expect(row).not.toBeNull();
    // a felirat nem a kapcsolósorban van, hanem fölötte
    expect(row.contains(label)).toBe(false);
    expect(label.compareDocumentPosition(row) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(label.textContent).toContain("Korrekció módja");
    // a sorban a kapcsoló és a „?” van
    const seg = row.querySelector(".aq-seg")!;
    expect(seg.classList.contains("aq-seg-wrap")).toBe(true);
    expect(seg.classList.contains("flex-1")).toBe(true);
    expect(row.querySelectorAll("button").length).toBe(3);
  });

  it("a „?” gomb 24 px és nem zsugorodik (`shrink-0`), a kapcsoló viszont igen (`min-width: 0`)", () => {
    const help = [...q("room-mode-row")!.querySelectorAll("button")].find((b) => b.getAttribute("aria-expanded") !== null)!;
    expect(help).toBeTruthy();
    for (const c of ["w-6", "h-6", "shrink-0"]) expect(help.classList.contains(c), c).toBe(true);
    expect(css).toMatch(/:root \.aq-seg\.aq-seg-wrap\s*\{[^}]*min-width:\s*0/);
  });

  it("a tördelést csak a `.aq-seg-wrap` kapja: a gombok szövege törhet, az alap `.aq-seg` változatlanul egysoros", () => {
    const wrap = css.match(/:root \.aq-seg\.aq-seg-wrap > button\s*\{([^}]*)\}/);
    expect(wrap).not.toBeNull();
    expect(wrap![1]).toMatch(/white-space:\s*normal/);
    expect(wrap![1]).toMatch(/height:\s*auto/);
    // az alap szabály nem változott
    expect(css).toMatch(/\.aq-seg > button\s*\{[^}]*white-space:\s*nowrap/);
    expect(css).not.toMatch(/(^|\n)\.aq-seg > button\s*\{[^}]*white-space:\s*normal/);
    // a közös váltók közül más nem kapta meg az osztályt (a kis kijelzős elrendezésválasztó szándékosan törhet)
    const used: string[] = [];
    const walk = (d: string) => {
      for (const e of fs.readdirSync(d, { withFileTypes: true })) {
        const p = path.join(d, e.name);
        if (e.isDirectory()) walk(p);
        else if (/\.tsx$/.test(e.name) && !/\.test\./.test(e.name) && fs.readFileSync(p, "utf8").includes("aq-seg-wrap")) used.push(e.name);
      }
    };
    walk(path.resolve(process.cwd(), "src"));
    expect(used.sort()).toEqual(["CorrectionPanel.tsx", "PiLayoutSettings.tsx"]);
  });
});
