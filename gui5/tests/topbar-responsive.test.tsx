// @vitest-environment jsdom
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { Disc3, Library, Settings, SlidersHorizontal, Wrench } from "lucide-react";
import { TopRightControls } from "@/components/TopRightControls";
import { translate, type LangCode } from "@/i18n";
import { InspektorShell } from "@/shell/inspektor/Shell";
import type { ShellNavItem } from "@/shell/types";
import { useAppStore, type WorkspaceId } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import {
  TOPBAR_FIT_MARGIN_PX,
  TOPBAR_HYSTERESIS_PX,
  normalizeTierWidths,
  pickTopbarTier,
  useTopbarStore,
  type TopbarTier,
  type TopbarTierWidths,
} from "@/store/topbarStore";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

function buildNav(lang: LangCode): readonly ShellNavItem[] {
  return [
    { id: "sound", label: translate(lang, "view.sound"), shortcut: "Alt+1", icon: <SlidersHorizontal size={14} /> },
    { id: "library", label: translate(lang, "view.library"), shortcut: "Alt+2", icon: <Library size={14} /> },
    { id: "cover", label: translate(lang, "nav.cover"), shortcut: "Alt+3", icon: <Disc3 size={14} /> },
    { id: "tools", label: translate(lang, "nav.tools"), shortcut: "Alt+4", icon: <Wrench size={14} /> },
    { id: "settings", label: translate(lang, "nav.settings"), shortcut: "Alt+5", icon: <Settings size={14} /> },
  ];
}

/**
 * Karakterhossz alapján konzervatív felső becslés a felső sáv max-content szélességére minden fokozatban,
 * a valódi fordítási fájlokból olvasott 5 fülfelirat alapján (pl. nl, de, ru, fi, hu, he).
 */
function estimateLangTierWidths(lang: LangCode, drawerBtnVisible: boolean): TopbarTierWidths {
  const nav = buildNav(lang);
  const chars = nav.reduce((s, it) => s + it.label.length, 0);
  // 5 fül: ikon (14) + gap + padding + ~7.6 px/karakter felső becslés (fém/sima + félkövér tartalék)
  const navTier0 = Math.ceil(chars * 7.6 + 5 * (14 + 6 + 28) + 14);
  const navTier1 = Math.ceil(chars * 7.6 + 5 * (14 + 4 + 22) + 12);
  const navTier2 = Math.ceil(chars * 7.6 + 5 * (14 + 4 + 18) + 10);
  const navTier3 = 5 * 38 + 16; // 5 ikon-fül (fém LED-tartalékkal is)
  const navTier4 = 5 * 34 + 16;

  const brandFull = 132;
  const brandNoBeta = 86;
  const brandIcon = 26;

  const drawerFull = drawerBtnVisible ? 98 : 0;
  const drawerIcon = drawerBtnVisible ? 34 : 0;

  const rightFull = 590 + drawerFull;
  const rightTight = 568 + drawerFull;
  const rightCompact = 382 + drawerIcon;
  const rightMinimal = 236 + drawerIcon;

  return normalizeTierWidths([
    brandFull + navTier0 + rightFull + 52,
    brandFull + navTier1 + rightTight + 36,
    brandNoBeta + navTier2 + rightCompact + 32,
    brandIcon + navTier3 + rightCompact + 28,
    brandIcon + navTier4 + rightMinimal + 28,
  ]);
}

describe("Felső sáv fokozatválasztás (V3 1d): max-content + hiszterézis", () => {
  const testLangs: LangCode[] = ["nl", "de", "ru", "fi", "hu", "he"];

  it("1300 → 880 → 1300 px 1 px-es húzásnál szigorúan monoton vált, oda-vissza ugrálás nélkül", () => {
    for (const lang of testLangs) {
      const reqs = estimateLangTierWidths(lang, false);
      let tier: TopbarTier = 0;

      // Lefelé 1300 → 880 px
      for (let w = 1300; w >= 880; w--) {
        const next = pickTopbarTier(w, reqs, tier);
        expect(next, `${lang} lefelé w=${w}`).toBeGreaterThanOrEqual(tier);
        expect(reqs[next] + TOPBAR_FIT_MARGIN_PX, `${lang} w=${w} kifutás`).toBeLessThanOrEqual(w);
        tier = next;
      }

      // Felfelé 880 → 1300 px
      for (let w = 880; w <= 1300; w++) {
        const next = pickTopbarTier(w, reqs, tier);
        expect(next, `${lang} felfelé w=${w}`).toBeLessThanOrEqual(tier);
        expect(reqs[next] + TOPBAR_FIT_MARGIN_PX, `${lang} felfelé w=${w} kifutás`).toBeLessThanOrEqual(w);
        tier = next;
      }
    }
  });

  it("hiszterézis-sávban (1 px-es oda-vissza rezgésnél) stabil marad a fokozat", () => {
    const reqs: TopbarTierWidths = [1200, 1100, 920, 620, 440];
    // Lefelé átlépjük a 1100+4=1104 határt → 1103-nál tier 2-be lép
    let tier = pickTopbarTier(1105, reqs, 1);
    expect(tier).toBe(1);
    tier = pickTopbarTier(1103, reqs, tier);
    expect(tier).toBe(2);
    // Visszafelé 1104..1111 között (hiszterézis: +8 px → 1112 kell) marad 2-es!
    for (let w = 1104; w < 1100 + TOPBAR_FIT_MARGIN_PX + TOPBAR_HYSTERESIS_PX; w++) {
      expect(pickTopbarTier(w, reqs, tier)).toBe(2);
    }
    // 1112-nél visszalép 1-be
    expect(pickTopbarTier(1100 + TOPBAR_FIT_MARGIN_PX + TOPBAR_HYSTERESIS_PX, reqs, tier)).toBe(1);
  });

  it("telefonon (360–414 px) kétsoros 5. fokozat, 768 px-en és fölötte egysoros; az 5. fokozatból hiszterézissel lép vissza", () => {
    for (const lang of testLangs) {
      const phone = estimateLangTierWidths(lang, true);
      for (const w of [360, 375, 390, 414]) {
        expect(pickTopbarTier(w, phone, 0), `${lang} @ ${w}px`).toBe(5);
      }
      for (const w of [768, 1024]) {
        expect(pickTopbarTier(w, phone, 0), `${lang} @ ${w}px`).toBeLessThanOrEqual(4);
      }
    }
    const reqs: TopbarTierWidths = [1200, 1100, 920, 620, 440];
    expect(pickTopbarTier(443, reqs, 4)).toBe(5);
    // 444..451 között az 5. marad (hiszterézis), 452-nél visszalép a 4.-be
    for (let w = 444; w < 440 + TOPBAR_FIT_MARGIN_PX + TOPBAR_HYSTERESIS_PX; w++) {
      expect(pickTopbarTier(w, reqs, 5)).toBe(5);
    }
    expect(pickTopbarTier(440 + TOPBAR_FIT_MARGIN_PX + TOPBAR_HYSTERESIS_PX, reqs, 5)).toBe(4);
  });

  it("900 és 1440 px között (és 660 px-en is) a leghosszabb nyelveken sem lóg ki egyetlen fül sem", () => {
    const widthsToCheck = [1440, 1280, 1180, 1024, 900, 660];
    for (const lang of testLangs) {
      for (const w of widthsToCheck) {
        const isDrawer = w < 1180;
        const reqs = estimateLangTierWidths(lang, isDrawer);
        const tier = pickTopbarTier(w, reqs, 0);
        expect(reqs[tier] + TOPBAR_FIT_MARGIN_PX, `${lang} @ ${w}px (tier=${tier})`).toBeLessThanOrEqual(w);
        // 1180 px-en minden nyelven szöveges marad (tier <= 2)
        if (w >= 1180) {
          expect(tier, `${lang} @ ${w}px legyen szöveges`).toBeLessThanOrEqual(2);
        }
      }
    }
  });
});

describe("Felső sáv DOM, paritás és akadálymentesség (V3 1d)", () => {
  let host: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
    useAppStore.setState({
      lang: "hu",
      connectionPhase: "connected",
      engineVersion: "5.1.2",
      sampleRate: 48000,
      outputRate: 48000,
      activeTargetId: "local",
      targets: [{ id: "pi", name: "Raspberry Pi" } as never],
    });
    useSystemStore.setState({
      lastStatus: {
        sr: 48000,
        platform: "linux",
        source: "PipeWire",
        dspActive: true,
      } as never,
    });
    useTopbarStore.setState({ tier: 0 });
  });

  afterEach(async () => {
    await act(async () => root.unmount());
    host.remove();
    useTopbarStore.setState({ tier: 0 });
  });

  it("a 2. fokozatban nem vész el információ: a 48 kHz és a motorverzió a motorjelző title/aria-label szövegében és a „…” menüben is megvan, béta jelzés nélkül", async () => {
    useTopbarStore.setState({ tier: 2 });
    const onSelect = vi.fn();

    await act(async () => {
      root.render(
        <InspektorShell
          navItems={buildNav("hu")}
          activeView="sound"
          onSelectView={onSelect}
          slots={{ stage: <div />, inspector: <div /> }}
          topRight={<TopRightControls />}
          playerBar={null}
          inspectorOpen={false}
          onToggleInspector={() => {}}
          onCloseInspector={() => {}}
          inspectorToggleLabel="Inspektor"
          mainNavAriaLabel="Fő navigáció"
          closeLabel="Bezárás"
        />
      );
    });

    // Mind az 5 fül megvan, aria-label és title teljes, Alt+5 működik
    for (const id of ["sound", "library", "cover", "tools", "settings"] as WorkspaceId[]) {
      const tab = host.querySelector<HTMLButtonElement>(`[data-testid="tab-${id}"]`);
      expect(tab).not.toBeNull();
      expect(tab!.getAttribute("aria-label")).toBeTruthy();
      expect(tab!.getAttribute("title")).toBeTruthy();
    }

    await act(async () => {
      window.dispatchEvent(new KeyboardEvent("keydown", { key: "5", altKey: true, bubbles: true }));
    });
    expect(onSelect).toHaveBeenCalledWith("settings");

    // Motorjelző: 48 kHz és a valódi motorverzió a title-ben és az aria-label-ben is benne van, „β” nincs
    const status = host.querySelector<HTMLElement>('[data-testid="engine-status"]')!;
    expect(status.getAttribute("title")).toContain("48 kHz");
    expect(status.getAttribute("title")).toContain("Engine v5.1.2");
    expect(status.getAttribute("aria-label")).toContain("48 kHz");
    expect(status.getAttribute("aria-label")).toContain("Engine v5.1.2");

    // „…” menü megnyitása: 2. fokozatban benne van a Nyelv almenü és a motorverzió-sor
    const moreBtn = host.querySelector<HTMLButtonElement>('[data-testid="btn-top-more"]')!;
    await act(async () => moreBtn.click());
    expect(document.querySelector('[data-testid="menu-language-trigger"]')).not.toBeNull();
    const verRow = document.querySelector('[data-testid="top-more-version"]');
    expect(verRow).not.toBeNull();
    expect(verRow!.textContent).toContain("Engine v5.1.2");
    expect(verRow!.textContent).toContain("48 kHz");
  });

  it("4. fokozatban a gépválasztó és „+ Gép hozzáadása…” is elérhető a „…” menüből", async () => {
    useTopbarStore.setState({ tier: 4 });

    await act(async () => {
      root.render(
        <InspektorShell
          navItems={buildNav("de")}
          activeView="sound"
          onSelectView={() => {}}
          slots={{ stage: <div />, inspector: <div /> }}
          topRight={<TopRightControls />}
          playerBar={null}
          inspectorOpen={false}
          onToggleInspector={() => {}}
          onCloseInspector={() => {}}
          inspectorToggleLabel="Inspektor"
          mainNavAriaLabel="Hauptnavigation"
          closeLabel="Schließen"
        />
      );
    });

    const moreBtn = host.querySelector<HTMLButtonElement>('[data-testid="btn-top-more"]')!;
    await act(async () => moreBtn.click());
    expect(document.querySelector('[data-testid="menu-language-trigger"]')).not.toBeNull();
    expect(document.querySelector('[data-testid="menu-target-trigger"]')).not.toBeNull();
  });

  it("telefonméretben (375 px) a valódi Shell mérése az 5. (kétsoros) fokozatot választja, és minden gomb a DOM-ban marad", async () => {
    // A jsdom nem számol elrendezést, ezért a szélességeket a 2026-12-21-i böngészős mérésből adjuk meg
    // (375 px-es nézet, 4. fokozat: márka 24, fülsor 211, jobb oldal 276 px); a fokozatválasztás a valódi kódé.
    const widths: Record<string, number> = { "e2-topbar": 375, "e2-brand": 24, "e2-nav": 211, "e2-topright": 276 };
    const rectSpy = vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockImplementation(function (this: HTMLElement) {
      const key = Object.keys(widths).find((k) => this.classList.contains(k));
      const w = key ? widths[key]! : 0;
      return { x: 0, y: 0, top: 0, left: 0, bottom: 48, right: w, width: w, height: 48, toJSON: () => ({}) } as DOMRect;
    });
    try {
      await act(async () => {
        root.render(
          <InspektorShell
            navItems={buildNav("hu")}
            activeView="sound"
            onSelectView={() => {}}
            slots={{ stage: <div />, inspector: <div /> }}
            topRight={<TopRightControls />}
            playerBar={null}
            inspectorOpen={false}
            onToggleInspector={() => {}}
            onCloseInspector={() => {}}
            inspectorToggleLabel="Inspektor"
            mainNavAriaLabel="Fő navigáció"
            closeLabel="Bezárás"
          />
        );
      });

      const header = host.querySelector<HTMLElement>(".e2-topbar")!;
      expect(header.getAttribute("data-topbar-tier")).toBe("5");
      expect(useTopbarStore.getState().tier).toBe(5);

      // Témagomb, Súgó, „…” és mind az 5 fül megvan; a gépválasztó és a Támogatás a „…” menüből érhető el
      for (const id of ["btn-theme-toggle", "btn-open-help", "btn-top-more", "engine-status"]) {
        expect(header.querySelector(`[data-testid="${id}"]`), id).not.toBeNull();
      }
      expect(header.querySelectorAll(".e2-tab")).toHaveLength(5);
      const moreBtn = header.querySelector<HTMLButtonElement>('[data-testid="btn-top-more"]')!;
      await act(async () => moreBtn.click());
      expect(document.querySelector('[data-testid="menu-target-trigger"]')).not.toBeNull();
      expect(document.querySelector('[data-testid="btn-open-support"]')).not.toBeNull();
    } finally {
      rectSpy.mockRestore();
    }
  });

  it("CSS-szerződés (telefon): az 5. fokozat kétsoros, a vezérlők saját sorba törnek, és örökli a 4. fokozat minden tömörítését", () => {
    const shellCss = fs.readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8");
    expect(shellCss).toMatch(/\.e2-topbar\[data-topbar-tier="5"\]\s*\{[^}]*flex-wrap:\s*wrap[^}]*height:\s*auto/s);
    expect(shellCss).toMatch(/\.e2-topbar\[data-topbar-tier="5"\]\s+\.e2-topright\s*\{[^}]*flex:\s*1 0 100%/s);
    // Minden 4. fokozatú szabálynak van 5. fokozatú párja (különben a telefonon visszajönne a gépválasztó stb.)
    const t4 = (shellCss.match(/\[data-topbar-tier="4"\][^,{]*/g) ?? []).map((s) => s.trim());
    const t5 = new Set((shellCss.match(/\[data-topbar-tier="5"\][^,{]*/g) ?? []).map((s) => s.trim()));
    expect(t4.length).toBeGreaterThan(10);
    for (const sel of t4) {
      expect(t5.has(sel.replace('"4"', '"5"')), sel).toBe(true);
    }
  });

  it("CSS-szerződés: könnyített grafikán (low/lite) és prefers-reduced-motion mellett a pirula nem animál, a mintavétel sr-only marad, és nincs béta jelvény", () => {
    const appCss = fs.readFileSync(path.resolve(process.cwd(), "src/styles/app.css"), "utf8");
    const tokensCss = fs.readFileSync(path.resolve(process.cwd(), "src/styles/tokens.css"), "utf8");
    const shellCss = fs.readFileSync(path.resolve(process.cwd(), "src/shell/inspektor/shell.css"), "utf8");

    // Tartalom-szélességű fülsor (nincs 1fr) és mért RTL-kompatibilis pirula
    expect(appCss).toMatch(/\.aq-tabs\s*\{[^}]*display:\s*inline-flex/s);
    expect(appCss).not.toMatch(/\.aq-tabs\s*\{[^}]*grid-auto-columns:\s*1fr/s);
    expect(appCss).toMatch(/\.aq-tabs\[data-pill-measured="true"\]\s+\.aq-pill/);

    // Könnyített megjelenés (low és lite) + reduced-motion: azonnal ugrik a pirula
    expect(appCss).toMatch(/:root\[data-gfx="low"\]\s+\.aq-pill[\s\S]*:root\[data-gfx="lite"\]\s+\.aq-pill[\s\S]*transition:\s*none\s*!important/);
    expect(appCss).toMatch(/@media\s*\(prefers-reduced-motion:\s*reduce\)[\s\S]*\.aq-pill\s*\{\s*transition:\s*none\s*!important;/);
    expect(tokensCss).toMatch(/:root\[data-gfx="low"\],\s*:root\[data-gfx="lite"\][\s\S]*--dur-pill:\s*0ms/);

    // sr-only elrejtés a mintavétel elemre (képernyőolvasó elől nem tűnik el); béta jelvény stílus már nincs
    expect(shellCss).toMatch(/\.e2-compact-rate[\s\S]*clip-path:\s*inset\(50%\)/);
  });
});
