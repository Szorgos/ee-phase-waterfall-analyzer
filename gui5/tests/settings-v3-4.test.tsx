import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { THEME_OPTIONS, type ConcreteThemeId } from "@/theme/themes";
import { buildSettingsViewSlots } from "@/views/SettingsView";
import { GeneralTab } from "@/views/settings/GeneralTab";

/**
 * V3 4. lépés tesztjei (terv-v3-megvalositas.md 2.4, 2.6, 3.4, 5. pont; DESIGN.md 2.0, 8. pont):
 * - Mind a 18 téma (9 család × sötét/világos) a témaválasztóban és az index.html induló szkriptjében;
 * - Ismeretlen mentett téma visszaesése érvényes témára;
 * - Mind a 18 téma teljes kontrasztmérése a tényleges tokens.css-ből (szöveg ≥ 4,5:1, elem ≥ 3:1, fém gomb ≥ 4,5:1);
 * - Beállítások / Megjelenés kártyás elrendezése (`.aq-card`), 3.4 paritási lista, Mozgás csökkentése rendszerállapot.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let container: HTMLDivElement;
let root: Root;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  document.documentElement.removeAttribute("data-theme");
  document.documentElement.removeAttribute("data-btn");
  document.documentElement.setAttribute("data-gfx", "full");
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeTargetId: "local",
    themePref: "studio-dark",
    buttonStyle: "metal",
    gfxMode: "full",
    gfxSource: "default",
    playerLevelMeter: false,
  });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  vi.restoreAllMocks();
});

const q = <T extends HTMLElement = HTMLElement>(id: string) =>
  container.querySelector<T>(`[data-testid="${id}"]`);

function setSelectValue(el: HTMLSelectElement, value: string): void {
  const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!;
  setter.call(el, value);
  el.dispatchEvent(new Event("change", { bubbles: true }));
}

function mockMatchMedia(opts: { reducedMotion?: boolean; prefersLight?: boolean }) {
  return vi.fn().mockImplementation((query: string) => ({
    matches:
      (Boolean(opts.reducedMotion) && query.includes("prefers-reduced-motion")) ||
      (Boolean(opts.prefersLight) && query.includes("prefers-color-scheme: light")),
    media: query,
    addEventListener() {},
    removeEventListener() {},
  })) as unknown as typeof window.matchMedia;
}

/** A gui5/index.html induló inline szkriptjének tényleges futtatása elszigetelt környezetben. */
function runIndexHtmlBootScript(opts: {
  storage?: Record<string, string>;
  prefersLight?: boolean;
}): Record<string, string> {
  const html = fs.readFileSync(path.resolve(process.cwd(), "index.html"), "utf8");
  const match = html.match(/<script>([\s\S]*?)<\/script>/);
  if (!match) throw new Error("Nem található az index.html induló szkriptje");
  const scriptSrc = match[1]!;

  const attrs: Record<string, string> = {};
  const store = new Map<string, string>(Object.entries(opts.storage ?? {}));
  const winObj: Record<string, unknown> = {
    location: { search: "", replace: () => {} },
    setTimeout: () => 1,
    clearTimeout: () => {},
    addEventListener: () => {},
    matchMedia: (query: string) => ({
      matches: Boolean(opts.prefersLight) && query.includes("prefers-color-scheme: light"),
    }),
  };

  const sandbox = {
    window: winObj,
    document: {
      documentElement: {
        setAttribute: (k: string, v: string) => {
          attrs[k] = String(v);
        },
        getAttribute: (k: string) => attrs[k] ?? null,
      },
    },
    localStorage: {
      getItem: (k: string) => (store.has(k) ? store.get(k)! : null),
      setItem: (k: string, v: string) => {
        store.set(k, String(v));
      },
    },
    navigator: { language: "hu-HU" },
    URLSearchParams,
  };

  vm.runInNewContext(scriptSrc, sandbox);
  return attrs;
}

describe("18 téma a témaválasztóban és az index.html induló szkriptjében", () => {
  it("mind a 18 téma (+ Rendszer) megjelenik, és a választás valóban átállítja a data-theme-et", async () => {
    await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));
    const sel = q<HTMLSelectElement>("settings-theme-select")!;
    expect(sel).not.toBeNull();
    expect(sel.id).toBe("ui5-theme-select");

    const values = Array.from(sel.options).map((o) => o.value);
    expect(values).toHaveLength(19);
    expect(values[0]).toBe("system");

    for (const theme of THEME_OPTIONS) {
      expect(values).toContain(theme.id);
      await act(async () => setSelectValue(sel, theme.id));
      expect(useAppStore.getState().themePref).toBe(theme.id);
      expect(document.documentElement.getAttribute("data-theme")).toBe(theme.id);
    }
  });

  it("az index.html induló szkriptje mind a 18 témát elfogadja, ismeretlen értéknél érvényesre esik vissza", () => {
    for (const theme of THEME_OPTIONS) {
      const attrs = runIndexHtmlBootScript({ storage: { aqulify_theme: theme.id } });
      expect(attrs["data-theme"], theme.id).toBe(theme.id);
    }

    // 4.0 rams-* kompatibilitás
    expect(runIndexHtmlBootScript({ storage: { aqulify_theme: "rams-dark" } })["data-theme"]).toBe("precizio-dark");
    expect(runIndexHtmlBootScript({ storage: { aqulify_theme: "rams-light" } })["data-theme"]).toBe("precizio-light");

    // Rendszer a családon belül (új családdal is)
    expect(
      runIndexHtmlBootScript({
        storage: { aqulify_theme: "system", aqulify_theme_family: "moha" },
        prefersLight: true,
      })["data-theme"],
    ).toBe("moha-light");
    expect(
      runIndexHtmlBootScript({
        storage: { aqulify_theme: "system", aqulify_theme_family: "ametiszt" },
        prefersLight: false,
      })["data-theme"],
    ).toBe("ametiszt-dark");

    // Ismeretlen mentett téma → érvényes Stúdió visszaesés (sötét és világos rendszeren is)
    expect(
      runIndexHtmlBootScript({
        storage: { aqulify_theme: "nem-letezo-tema" },
        prefersLight: false,
      })["data-theme"],
    ).toBe("studio-dark");
    expect(
      runIndexHtmlBootScript({
        storage: { aqulify_theme: "nem-letezo-tema" },
        prefersLight: true,
      })["data-theme"],
    ).toBe("studio-light");
  });
});

describe("Kontrasztmérés mind a 18 témán a tényleges tokens.css-ből (DESIGN.md 8. pont)", () => {
  const css = fs
    .readFileSync(path.resolve(process.cwd(), "src/styles/tokens.css"), "utf8")
    .replace(/\/\*[\s\S]*?\*\//g, "");

  function tokensFor(theme: ConcreteThemeId): Record<string, string> {
    const mode = theme.endsWith("-light") ? "light" : "dark";
    const vars: Record<string, string> = {};
    for (const m of css.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
      const sels = m[1]!.split(",").map((s) => s.trim());
      const applies = sels.some(
        (s) =>
          s === ":root" ||
          s === `:root[data-theme="${theme}"]` ||
          s === `:root[data-theme$="-${mode}"]`,
      );
      if (!applies) continue;
      for (const d of m[2]!.matchAll(/(--[\w-]+)\s*:\s*([^;]+);/g)) {
        vars[d[1]!] = d[2]!.trim();
      }
    }
    return vars;
  }

  type Rgb = [number, number, number];
  const hexToRgb = (hex: string): Rgb => {
    const h = hex.trim().replace("#", "");
    return [parseInt(h.slice(0, 2), 16), parseInt(h.slice(2, 4), 16), parseInt(h.slice(4, 6), 16)];
  };
  const srgbMix = (a: Rgb, b: Rgb, pB: number): Rgb => [
    Math.round(a[0] * (1 - pB) + b[0] * pB),
    Math.round(a[1] * (1 - pB) + b[1] * pB),
    Math.round(a[2] * (1 - pB) + b[2] * pB),
  ];
  const lin = (c: number) => {
    const x = c / 255;
    return x <= 0.04045 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4;
  };
  const lum = ([r, g, b]: Rgb) => 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
  const contrast = (a: Rgb, b: Rgb) => {
    const [hi, lo] = [lum(a), lum(b)].sort((x, y) => y - x) as [number, number];
    return (hi + 0.05) / (lo + 0.05);
  };
  const pct = (s: string) => parseFloat(s.trim().replace("%", "")) / 100;

  const TEXT_PAIRS: ReadonlyArray<[string, string]> = [
    ["ink", "bg"], ["ink", "surface-0"], ["ink", "surface-1"], ["ink", "surface-2"], ["ink", "surface-3"],
    ["ink", "card-bg"],
    ["ink-muted", "bg"], ["ink-muted", "surface-0"], ["ink-muted", "surface-1"], ["ink-muted", "surface-2"], ["ink-muted", "card-bg"],
    ["ink-subtle", "bg"], ["ink-subtle", "surface-1"], ["ink-subtle", "card-bg"],
    ["accent-text", "bg"], ["accent-text", "surface-0"], ["accent-text", "surface-1"], ["accent-text", "surface-2"], ["accent-text", "card-bg"],
    ["accent-ink", "accent"], ["accent-ink", "accent-hover"],
    ["ok-text", "surface-1"], ["ok-text", "card-bg"],
    ["danger-text", "surface-1"], ["danger-text", "card-bg"],
    ["warn-text", "surface-1"], ["warn-text", "card-bg"],
    ["hero-text", "hero-bg"], ["hero-text-2", "hero-bg"], ["hero-accent", "hero-bg"],
    ["pill-ink", "pill-bg"],
    ["toast-ink", "toast-bg"],
    ["grad-on-ink", "grad-on-1"], ["grad-on-ink", "grad-on-2"],
    ["grad-on-ink-2", "grad-on-1"], ["grad-on-ink-2", "grad-on-2"],
  ];

  const UI_PAIRS: ReadonlyArray<[string, string]> = [
    ["border-strong", "bg"], ["border-strong", "surface-1"], ["border-strong", "card-bg"],
    ["pill-edge", "tabs-bg"], ["pill-edge", "pill-bg"],
    ["prog-fill", "prog-track"],
    ["accent", "bg"], ["accent", "surface-1"], ["accent", "card-bg"],
    ["toast-icon", "toast-bg"],
  ];

  it("0 hiba a 18 téma szöveg- (≥ 4,5:1), elem- (≥ 3:1) és fém gomb (≥ 4,5:1) párjain", () => {
    const failures: string[] = [];
    for (const theme of THEME_OPTIONS) {
      const v = tokensFor(theme.id);
      for (const [fg, bg] of TEXT_PAIRS) {
        const r = contrast(hexToRgb(v[`--${fg}`]!), hexToRgb(v[`--${bg}`]!));
        if (r < 4.5) failures.push(`${theme.id} ${fg}/${bg}: ${r.toFixed(2)} < 4.5`);
      }
      for (const [fg, bg] of UI_PAIRS) {
        const r = contrast(hexToRgb(v[`--${fg}`]!), hexToRgb(v[`--${bg}`]!));
        if (r < 3.0) failures.push(`${theme.id} ${fg}/${bg}: ${r.toFixed(2)} < 3.0`);
      }

      // Fém gombok: normál gomb (app.css: face-hi, face, face-lo) és kiemelt gomb (.aq-btn-primary)
      const face = srgbMix(hexToRgb(v["--metal-alu"]!), hexToRgb(v["--accent"]!), pct(v["--metal-tint"]!));
      const faceHi = srgbMix(face, [255, 255, 255], pct(v["--metal-hi-p"]!));
      const faceLo = srgbMix(face, [0, 0, 0], pct(v["--metal-lo-p"]!));
      const ink = hexToRgb(v["--ink"]!);
      const accInk = hexToRgb(v["--accent-ink"]!);
      const priTop = srgbMix(hexToRgb(v["--accent-metal-top"]!), [0, 0, 0], 0.09);
      const priMid = srgbMix(hexToRgb(v["--accent-metal-mid"]!), [0, 0, 0], 0.06);
      const priBot = hexToRgb(v["--accent-metal-bot"]!);

      for (const [label, fg, bg] of [
        ["metal-ink/face-hi", ink, faceHi],
        ["metal-ink/face", ink, face],
        ["metal-ink/face-lo", ink, faceLo],
        ["metal-pri/top", accInk, priTop],
        ["metal-pri/mid", accInk, priMid],
        ["metal-pri/bot", accInk, priBot],
      ] as ReadonlyArray<[string, Rgb, Rgb]>) {
        const r = contrast(fg, bg);
        if (r < 4.5) failures.push(`${theme.id} ${label}: ${r.toFixed(2)} < 4.5`);
      }
    }
    expect(failures).toEqual([]);
  });
});

describe("Beállítások / Megjelenés kártyás elrendezése és paritás (terv 2.4 és 3.4)", () => {
  it("a Megjelenés bento-kártyái és a 3.4 paritási lista minden eleme megjelenik", async () => {
    const origMM = window.matchMedia;
    window.matchMedia = mockMatchMedia({ reducedMotion: false });
    try {
      await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));

      // Kártyás elrendezés (.aq-card) az elfogadott terv szerint: Megjelenés, Frissítések, Hibajelentés, és a ritkán
      // kellő sorok kártyája; a beállítások a kártyákon sorokban állnak
      expect(q("settings-appearance-grid")).not.toBeNull();
      expect(q("settings-appearance-grid")!.classList.contains("aq-card")).toBe(true);
      expect(container.querySelectorAll(".aq-card").length).toBe(4);
      expect(container.querySelectorAll(".aq-card .aq-set-row").length).toBeGreaterThanOrEqual(16);

      for (const id of [
        "settings-theme-select",
        "settings-btn-style",
        "settings-lang-select",
        "settings-gfx",
        "settings-gfx-full",
        "settings-gfx-low",
        "settings-gfx-now",
        "settings-motion-now",
        "settings-inspector-dock",
        "settings-player-level-meter",
        "settings-cover-online",
        "settings-restore-mode",
        "settings-close-action",
        "settings-update-auto",
        "btn-update-check",
        "settings-er-toggle",
        "btn-settings-report-bug",
        "btn-settings-error-log",
      ]) {
        expect(q(id), id).not.toBeNull();
      }

      // Mozgás csökkentése: nem interaktív elem, a rendszer állapotát írja ki
      const motionEl = q("settings-motion-now")!;
      expect(["BUTTON", "INPUT", "SELECT", "A"]).not.toContain(motionEl.tagName);
      expect(motionEl.textContent).toBe("Most: Kikapcsolva (a rendszer beállítása)");
    } finally {
      window.matchMedia = origMM;
    }
  });

  it("a Mozgás csökkentése állapotsor bekapcsolt rendszerpreferenciánál is pontos (hu és en)", async () => {
    const origMM = window.matchMedia;
    window.matchMedia = mockMatchMedia({ reducedMotion: true });
    try {
      await act(async () => root.render(<GeneralTab readOnly={false} isRemote={false} />));
      expect(q("settings-motion-now")!.textContent).toBe("Most: Bekapcsolva (a rendszer beállítása)");

      await act(async () => useAppStore.setState({ lang: "en" }));
      expect(q("settings-motion-now")!.textContent).toBe("Now: On (system setting)");
    } finally {
      window.matchMedia = origMM;
    }
  });

  it("mind az 5 Beállítások fül megnyílik, tömör .aq-card kártyákat használ, és az élő tesztek szelektorai megvannak", async () => {
    useSystemStore.setState({
      audioCaps: { player: true, exclusive: true, netRecv: true, upnp: true, systemUpsample: true },
    });
    const slots = buildSettingsViewSlots();
    await act(async () => root.render(<>{slots.stage}</>));

    for (const tab of ["device", "output", "player", "rate", "general"] as const) {
      const btn = q(`settings-subtab-${tab}`)!;
      expect(btn, tab).not.toBeNull();
      await act(async () => btn.click());
      expect(q(`settings-tab-${tab}`), `tab-${tab}`).not.toBeNull();
      expect(container.querySelectorAll(".aq-card").length, `cards-${tab}`).toBeGreaterThanOrEqual(2);
    }

    // Élő tesztek kulcsszelektorai (ao-*, ups-*)
    await act(async () => q("settings-subtab-output")!.click());
    expect(q("ao-buffer-select")).not.toBeNull();
    expect(q("ao-keepawake-chk")).not.toBeNull();

    await act(async () => q("settings-subtab-rate")!.click());
    expect(q("ups-rule-select")).not.toBeNull();
    expect(q("ups-engine-select")).not.toBeNull();
  });
});
