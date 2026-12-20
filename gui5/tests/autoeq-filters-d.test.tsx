/**
 * Mérési források D lépés tesztjei:
 * - a valódi `autoeq_index.js`-en mind a 23 mérő megjelenik a szűrőben, a darabszámok egyeznek a terv 1. pontjával;
 * - a mérőfej-szűrő a `rigFromIndexItem` eredményét követi minden elemen;
 * - a crinacle-sorokon látszik a „csak kész EQ” jelölés, az igazítás gomb le van tiltva magyarázattal;
 * - minden sorban látszik a mérő, a mérőfej és a forma;
 * - ha ugyanaz a modell több mérőnél is megvan, a sorai egymás alatt jelennek meg.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { ImportAutoEqDialog } from "@/components/dialogs/ImportAutoEqDialog";
import { collectAutoEqOwners, filterAutoEqItems } from "@/dsp/importApply";
import {
  ownerFromIndexItem,
  rawMeasurementAvailable,
  RIG_FILTER_KEYS,
  rigFilterGroup,
  rigFromIndexItem,
} from "@/dsp/rigMap";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import type { AutoEqIndexItem } from "@/utils/sharedScripts";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

function loadRealIndex(): AutoEqIndexItem[] {
  const file = path.resolve(process.cwd(), "../autoeq_index.js");
  const txt = fs.readFileSync(file, "utf8");
  return JSON.parse(txt.slice(txt.indexOf("["), txt.lastIndexOf("]") + 1)) as AutoEqIndexItem[];
}

const realIndex = loadRealIndex();

/** A terv 1. pontjának mérőnkénti számai (terv-meresi-forrasok-2026-12-16.md). */
const PLAN_TOP_COUNTS: Record<string, number> = {
  crinacle: 2036,
  Innerfidelity: 933,
  "Super Review": 885,
  Rtings: 795,
  oratory1990: 736,
};

const ALL_23_OWNERS = [
  "crinacle",
  "Innerfidelity",
  "Super Review",
  "Rtings",
  "oratory1990",
  "ToneDeafMonk",
  "Jaytiss",
  "Headphone.com Legacy",
  "Hi End Portable",
  "Kuulokenurkka",
  "HypetheSonics",
  "RikudouGoku",
  "Regan Cipher",
  "Harpo",
  "Filk",
  "Fahryst",
  "kr0mka",
  "Kazi",
  "DHRME",
  "Auriculares Argentina",
  "freeryder05",
  "Bakkwatan",
  "Ted's Squig Hoard",
];

describe("AutoEq D lépés: szűrőlogika a valódi autoeq_index.js-en", () => {
  it("mind a 23 mérő megvan, és a darabszámok egyeznek a tervvel", () => {
    expect(realIndex).toHaveLength(8850);
    const owners = collectAutoEqOwners(realIndex);
    expect(owners).toHaveLength(23);
    expect(owners.map((o) => o.owner).sort()).toEqual([...ALL_23_OWNERS].sort());

    const total = owners.reduce((acc, o) => acc + o.count, 0);
    expect(total).toBe(8850);

    for (const [owner, expected] of Object.entries(PLAN_TOP_COUNTS)) {
      const found = owners.find((o) => o.owner === owner);
      expect(found?.count, owner).toBe(expected);
      const filtered = filterAutoEqItems(realIndex, "", owner, "all");
      expect(filtered, owner).toHaveLength(expected);
      for (const item of filtered) {
        expect(ownerFromIndexItem(item)).toBe(owner);
      }
    }

    // A többi 18 mérő is mind önállóan kiválasztható, pontosan saját elemszámmal
    for (const { owner, count } of owners) {
      expect(count, owner).toBeGreaterThanOrEqual(15);
      expect(filterAutoEqItems(realIndex, "", owner, "all"), owner).toHaveLength(count);
    }
  });

  it("a mérőfej-szűrő a rigFromIndexItem eredményét követi, kombinált szűréssel is", () => {
    let sum = 0;
    for (const key of RIG_FILTER_KEYS) {
      if (key === "all") continue;
      const expected = realIndex.filter((it) => rigFilterGroup(rigFromIndexItem(it)) === key);
      const actual = filterAutoEqItems(realIndex, "", "all", key);
      expect(actual, key).toHaveLength(expected.length);
      for (const it of actual) {
        expect(rigFilterGroup(rigFromIndexItem(it))).toBe(key);
      }
      sum += actual.length;
    }
    expect(sum).toBe(realIndex.length);

    // Terv 1. pontjának mérő × mérőfej számai
    expect(filterAutoEqItems(realIndex, "", "crinacle", "711")).toHaveLength(1457 + 180);
    expect(filterAutoEqItems(realIndex, "", "crinacle", "gras")).toHaveLength(334);
    expect(filterAutoEqItems(realIndex, "", "crinacle", "other")).toHaveLength(65);
    expect(filterAutoEqItems(realIndex, "", "Rtings", "hms")).toHaveLength(676);
    expect(filterAutoEqItems(realIndex, "", "Rtings", "5128")).toHaveLength(119);
    expect(filterAutoEqItems(realIndex, "", "oratory1990", "gras")).toHaveLength(736);
  });

  it("a több mérőnél is meglévő modellek sorai egymás alatt jelennek meg (szétszórt bemeneten is)", () => {
    const scattered: AutoEqIndexItem[] = [
      { name: "Alpha One", path: "oratory1990/over-ear/Alpha%20One", source: "oratory1990" },
      { name: "Beta Two", path: "Rtings/HMS%20II.3%20over-ear/Beta%20Two", source: "Rtings on HMS II.3" },
      { name: "Alpha One", path: "crinacle/711%20in-ear/Alpha%20One", source: "crinacle on 711" },
      { name: "Gamma Three", path: "Super%20Review/in-ear/Gamma%20Three", source: "Super Review" },
      { name: "Alpha One", path: "Rtings/Bruel%20&%20Kjaer%205128%20over-ear/Alpha%20One", source: "Rtings on Bruel & Kjaer 5128" },
    ];
    const res = filterAutoEqItems(scattered, "", "all", "all");
    expect(res.map((r) => r.name)).toEqual(["Alpha One", "Alpha One", "Alpha One", "Beta Two", "Gamma Three"]);
    expect(res.slice(0, 3).map((r) => ownerFromIndexItem(r))).toEqual(["oratory1990", "crinacle", "Rtings"]);

    // A valódi indexben a Truthear Hexa összes mérése egymás alatt van
    const hexa = filterAutoEqItems(realIndex, "Truthear Hexa", "all", "all").filter(
      (it) => it.name.toLowerCase() === "truthear hexa"
    );
    expect(hexa.length).toBeGreaterThanOrEqual(10);
    const full = filterAutoEqItems(realIndex, "", "all", "all");
    const idxs = full
      .map((it, i) => (it.name.toLowerCase() === "truthear hexa" ? i : -1))
      .filter((i) => i >= 0);
    expect(idxs[idxs.length - 1]! - idxs[0]!).toBe(idxs.length - 1);
  });
});

describe("AutoEq D lépés: ImportAutoEqDialog felület (valódi autoeq_index.js)", { timeout: 60000 }, () => {
  let container: HTMLDivElement;
  let root: Root;
  const q = <T extends Element = HTMLElement>(id: string) =>
    document.querySelector(`[data-testid="${id}"]`) as T | null;
  const qa = (id: string) => Array.from(document.querySelectorAll<HTMLElement>(`[data-testid="${id}"]`));

  async function waitFor(check: () => boolean, what: string, timeoutMs = 15000): Promise<void> {
    const start = Date.now();
    for (;;) {
      if (check()) return;
      if (Date.now() - start > timeoutMs) throw new Error(`Időtúllépés: ${what}`);
      await act(async () => {
        await new Promise((r) => setTimeout(r, 25));
      });
    }
  }

  async function setSelect(el: HTMLSelectElement | null, value: string): Promise<void> {
    expect(el).toBeTruthy();
    const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!;
    await act(async () => {
      setter.call(el, value);
      el!.dispatchEvent(new Event("change", { bubbles: true }));
    });
  }

  async function setInput(el: HTMLInputElement | null, value: string): Promise<void> {
    expect(el).toBeTruthy();
    const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
    await act(async () => {
      setter.call(el, value);
      el!.dispatchEvent(new Event("input", { bubbles: true }));
    });
  }

  beforeAll(() => {
    const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
    window.AqulifyImport = {} as NonNullable<Window["AqulifyImport"]>;
    window.AUTOEQ_GLOBAL_INDEX = realIndex;
  });

  beforeEach(() => {
    localStorage.clear();
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useSystemStore.setState({ activeModal: null, toasts: [], lastStatus: null });
  });

  afterEach(async () => {
    await act(async () => {
      root.unmount();
    });
    container.remove();
    document.body.innerHTML = "";
    vi.restoreAllMocks();
  });

  async function openDialog(): Promise<void> {
    await act(async () => {
      root.render(<ImportAutoEqDialog />);
    });
    await act(async () => {
      useSystemStore.setState({ activeModal: "importAutoEq" });
    });
    await waitFor(() => qa("autoeq-row").length > 0, "találatlista betöltése");
  }

  it("a mérő-szűrőben mind a 23 mérő választható, a mérőfej-szűrő pontos, minden sor mutatja a metaadatokat", async () => {
    await openDialog();

    const ownerSel = q<HTMLSelectElement>("autoeq-source-filter")!;
    expect(ownerSel).not.toBeNull();
    const ownerOpts = Array.from(ownerSel.options).map((o) => o.value);
    expect(ownerOpts).toHaveLength(24); // "all" + 23 mérő
    expect(ownerOpts[0]).toBe("all");
    expect(ownerOpts.slice(1).sort()).toEqual([...ALL_23_OWNERS].sort());

    const rigSel = q<HTMLSelectElement>("autoeq-rig-filter")!;
    expect(Array.from(rigSel.options).map((o) => o.value)).toEqual([...RIG_FILTER_KEYS]);

    // Szűrés Rtings + B&K 5128 kombinációra -> pontosan 119 találat
    await setSelect(ownerSel, "Rtings");
    await setSelect(rigSel, "5128");
    const countText = q("dialog-import-autoeq")!.textContent ?? "";
    expect(countText).toContain("119 találat");

    const rows = qa("autoeq-row");
    expect(rows.length).toBe(60); // lapozott/korlátozott nézet: max 60 sor
    for (const r of rows) {
      const meta = r.querySelector('[data-testid="autoeq-row-meta"]')?.textContent ?? "";
      expect(meta).toContain("Rtings");
      expect(meta).toContain("B&K 5128");
      // Forma mindig megjelenik (fejre vehető / fülbe dugható / fülhallgató)
      expect(/fejre vehető|fülbe dugható|fülhallgató/.test(meta), meta).toBe(true);
      const fitBtn = r.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-fit"]')!;
      expect(fitBtn.disabled).toBe(false);
    }

    // Szűrés crinacle + 711 -> 1637 találat, minden soron „csak kész EQ” és tiltott gomb
    await setSelect(ownerSel, "crinacle");
    await setSelect(rigSel, "711");
    expect(q("dialog-import-autoeq")!.textContent).toContain("1637 találat");
    for (const r of qa("autoeq-row").slice(0, 10)) {
      expect(r.querySelector('[data-testid="autoeq-eqonly-badge"]')?.textContent).toBe("csak kész EQ");
      const meta = r.querySelector('[data-testid="autoeq-row-meta"]')?.textContent ?? "";
      expect(meta).toContain("crinacle");
      expect(meta).toContain("IEC 60318-4 (711)");
      const fitBtn = r.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-fit"]')!;
      expect(fitBtn.disabled).toBe(true);
      expect(fitBtn.getAttribute("title")).toContain("nincs nyers adat");
      expect(fitBtn.getAttribute("aria-describedby")).toBeTruthy();
      expect(r.querySelector('[data-testid="autoeq-noraw-note"]')?.textContent).toContain("nincs nyers adat");
      expect(r.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-load"]')!.disabled).toBe(false);
    }
    expect(rawMeasurementAvailable({ name: "x", path: "crinacle/711%20in-ear/x", source: "crinacle on 711" })).toBe(
      false
    );

    // Keresés egy több mérőnél is meglévő modellre (Truthear Hexa) -> angol nyelven is jó felirat
    await setSelect(ownerSel, "all");
    await setSelect(rigSel, "all");
    await act(async () => {
      useAppStore.setState({ lang: "en" });
    });
    await setInput(q<HTMLInputElement>("autoeq-search-input"), "Truthear Hexa");
    const hexaRows = qa("autoeq-row").filter((r) => r.textContent?.includes("Truthear Hexa"));
    expect(hexaRows.length).toBeGreaterThanOrEqual(10);
    const crinHexa = hexaRows.find((r) =>
      r.querySelector('[data-testid="autoeq-row-meta"]')?.textContent?.includes("crinacle")
    );
    expect(crinHexa).toBeTruthy();
    expect(crinHexa!.querySelector('[data-testid="autoeq-eqonly-badge"]')?.textContent).toBe("EQ only");
    expect(crinHexa!.querySelector<HTMLButtonElement>('[data-testid="btn-autoeq-fit"]')!.disabled).toBe(true);
  });
});
