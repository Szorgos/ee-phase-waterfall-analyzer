/**
 * A „Következő szám átmásolása előre” kapcsoló állapotsora (`status.preload`). A valódi üzenetfeldolgozás, tároló és
 * PlayerTab fut; az üzenetek alakja a motor `FilePlayer::preloadJson()` kimenete.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { PlayerTab } from "@/views/settings/PlayerTab";
import type { EngineStatusMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let container: HTMLDivElement;
let root: Root;
const INITIAL = useSystemStore.getState();

/** Az állapotsor szövege a kapott `preload` mezővel (undefined: a motor nem küldi); null: nincs sor. */
const row = (preload: unknown): string | null => {
  const msg = JSON.parse(JSON.stringify({ type: "status", platform: "linux", preload })) as EngineStatusMessage;
  act(() => {
    useSystemStore.setState({ lastStatus: msg, audioCaps: { player: true } });
    root.render(<PlayerTab readOnly={false} isRemote={false} />);
  });
  return container.querySelector('[data-testid="ao-preload-status"]')?.textContent ?? null;
};
const skipped = (reason: string, mb = 0) => ({ state: "skipped", reason, pct: 0, mb });

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  useSystemStore.setState(INITIAL, true);
  useAppStore.setState({ lang: "hu", activeTargetId: "local", connectionPhase: "connected" });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("status.preload állapotsor", () => {
  it("átmásolt szám: a méret MB-ban", () => {
    expect(row({ state: "copied", reason: "", pct: 100, mb: 63.4 })).toBe("Ez a szám átmásolva: 63 MB.");
    expect(row({ state: "copied", reason: "", pct: 100, mb: 1.3 })).toBe("Ez a szám átmásolva: 1,3 MB.");
  });

  it("kimaradt másolat: minden ok saját szöveget kap, a nagy fájlé a méretet is", () => {
    const reasons = ["direct", "late", "too_big", "no_space", "read_error", "write_error", "sacd", "live"];
    const texts = reasons.map((r) => row(skipped(r, 512)));
    expect(new Set(texts).size).toBe(reasons.length);
    for (const s of texts) expect(s).not.toMatch(/ao\.|\{mb\}/);
    expect(texts[2]).toContain("a fájl (512 MB) nem fér");
  });

  it("új motor: a betöltés állása, majd a memóriában lévő szám mérete", () => {
    expect(row({ state: "loading", reason: "", pct: 41, mb: 212 })).toBe("Betöltés a RAM-ba: 41%");
    expect(row({ state: "memory", reason: "", pct: 100, mb: 212 })).toBe("RAM-ban: 212 MB");
  });

  it("régi motor, kikapcsolt állapot, ismeretlen állapot vagy ok: nincs sor", () => {
    expect(row(undefined)).toBeNull();
    expect(row({ state: "off", reason: "", pct: 0, mb: 0 })).toBeNull();
    expect(row({ state: "valami_uj", reason: "direct" })).toBeNull();
    expect(row(skipped("valami_uj"))).toBeNull();
    expect(row(null)).toBeNull();
  });
});
