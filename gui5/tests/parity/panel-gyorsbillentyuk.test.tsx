import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { INSPECTOR_W_DEFAULT, INSPECTOR_W_KEY, useInspectorDockStore } from "@/shell/inspektor/useInspectorDock";
import type { ShellNavItem } from "@/shell/types";

/**
 * Gyorsbillentyűk és oldalsó panel (paritas-szabaly.md 2. pont és 3/4): a szabály minden sorához tartozik teszt.
 * Ami már le van fedve, azt itt nem írjuk meg újra: az első rész a meglévő tesztre hivatkozik, és azt ellenőrzi,
 * hogy a hivatkozott teszt ma is megvan (átnevezve vagy törölve ez a teszt bukik). A második rész a hiányzókat pótolja:
 * a keret gyorsbillentyűit (Alt+1…5, szóköz, Escape) és a fiókként nyíló panel méretezését.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const HIVATKOZASOK: ReadonlyArray<{ sor: string; fajl: string; tesztek: string[] }> = [
  {
    sor: "Áthelyezés a panel saját menüjéből, alaphelyzet visszaállítása",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["menü nyitás, rádiógombok (aria-checked), Escape változtatás nélkül zár, választás áthelyez és bejelent", 'data-testid="inspector-dock-reset"'],
  },
  {
    sor: "Áthelyezés a Beállítások Általános lapján",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["a Beállítások „Oldalsó panel helye” váltója szinkronban van a közös állapottal és mutatja a keskeny ablak megjegyzést"],
  },
  {
    sor: "Áthelyezés Alt + Shift + nyíl billentyűvel",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["Alt+Shift+nyíl működik a menügombon és a fogantyún, de szövegmezőben nem hat"],
  },
  {
    sor: "Jobbra vagy balra téve a szélesség húzható: 300 px – az ablak 50%-a, alap 340 px",
    fajl: "inspector-resizer.test.tsx",
    tesztek: ["alapállapotban 340 px, szeparátorként elérhető, nincs mentett érték", "a határokat nem lépi át: Home 300 px, End az ablak fele"],
  },
  {
    sor: "Balra téve a fogantyú fordított irányba méretez",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["balra helyezve a fogantyú fordított irányba méretez (nyilak és pointer)"],
  },
  {
    sor: "Alulra téve a magasság húzható: 160 px – a törzsterület 50%-a, alap 280 px",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["magasság: 160 px – törzsterület 50%-a, de a színpad legalább 240 px marad", "alul vízszintes elválasztó: ↑/↓ 16/64 px, Home/End, Enter és dupla kattintás"],
  },
  {
    sor: "Keskeny ablakban fiókként nyílik (a méretezése: lásd lent, ebben a fájlban)",
    fajl: "inspector-dock.test.tsx",
    tesztek: [
      "szélesség: 300 px – 50 % széles ablakban, 90 % fiókban",
      "1180 px alatt fiók, a mentett hely megmarad de nem hat",
      "560 px alatti törzsterületen a ResizeObserver hiszterézissel vált fiókba a .e2-body-t figyelve",
    ],
  },
  {
    sor: "Billentyűzettel is állítható (nyilak, Shift + nyíl, Home / End), Enter vagy dupla kattintás visszaállítja az alapot",
    fajl: "inspector-resizer.test.tsx",
    tesztek: ["← szélesít, → keskenyít (Shift: nagyobb lépés), az érték mentődik", "dupla kattintás és Enter visszaállítja az alapméretet, és törli a mentett értéket"],
  },
  {
    sor: "A beállított méret és hely újraindítás után megmarad",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["érvénytelen vagy hiányzó dokk-értéknél end lesz; mentés és visszatöltés működik"],
  },
  {
    sor: "A beállított méret újraindítás után megmarad (szélesség)",
    fajl: "inspector-resizer.test.tsx",
    tesztek: ["induláskor a mentett szélességgel indul; a hibás mentett értéket figyelmen kívül hagyja"],
  },
  {
    sor: "Jobbról balra író nyelven is működik",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["RTL-ben a Jobbra és Balra felirat a tényleges oldalt mondja és a megfelelő logikai értékre vált"],
  },
  {
    sor: "Jobbról balra író nyelven a méretezés iránya megfordul",
    fajl: "inspector-resizer.test.tsx",
    tesztek: ["jobbról balra író nyelvnél a nyilak iránya megfordul"],
  },
  {
    sor: "A panel minden nézetben húzható marad, ahol ma az; mindhárom panelhellyel",
    fajl: "parity/render-parity.test.tsx",
    tesztek: ["a nézet, a fülsor, a felső sáv és a lejátszósáv elemei megjelennek", 'expect(has("inspector-resizer")).toBe(v.inspector)', 'expect(has("btn-inspector-dock")).toBe(v.inspector)'],
  },
  {
    sor: "A panel helyváltáskor megtartja a megnyitott modult; alul is teljes szerkezet",
    fajl: "inspector-dock.test.tsx",
    tesztek: ["helyváltáskor a megnyitott modul állapota megmarad: alul (részletpanel) ↔ jobbra (harmonika) és vissza"],
  },
];

describe("Paritás-szabály 2. pont: a már meglévő tesztek megvannak", () => {
  for (const h of HIVATKOZASOK) {
    it(`${h.sor} → ${h.fajl}`, () => {
      const src = fs.readFileSync(path.resolve(process.cwd(), "tests", h.fajl), "utf8");
      for (const t of h.tesztek) expect(src.includes(t), t).toBe(true);
    });
  }
});

const NAV: readonly ShellNavItem[] = [
  { id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null },
  { id: "library", label: "Zenetár", shortcut: "Alt+2", icon: null },
  { id: "cover", label: "Most szól", shortcut: "Alt+3", icon: null },
  { id: "tools", label: "Eszközök", shortcut: "Alt+4", icon: null },
  { id: "settings", label: "Beállítások", shortcut: "Alt+5", icon: null },
];

let container: HTMLDivElement;
let root: Root;
const origMatchMedia = window.matchMedia;
const origRO = globalThis.ResizeObserver;

function mockMatchMedia(narrow: boolean) {
  window.matchMedia = vi.fn().mockImplementation((q: string) => ({
    matches: narrow && q.includes("max-width: 1179px"),
    media: q,
    addEventListener() {},
    removeEventListener() {},
    addListener() {},
    removeListener() {},
  })) as unknown as typeof window.matchMedia;
}

beforeEach(() => {
  localStorage.clear();
  document.documentElement.dir = "ltr";
  mockMatchMedia(false);
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
    observe() {}
    unobserve() {}
    disconnect() {}
  };
  useInspectorDockStore.getState().reloadFromStorage();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  document.body.querySelectorAll("[data-proba]").forEach((e) => e.remove());
  window.matchMedia = origMatchMedia;
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = origRO;
});

interface Figyelok {
  onSelectView: ReturnType<typeof vi.fn>;
  onCloseInspector: ReturnType<typeof vi.fn>;
  onSpacePlayPause: ReturnType<typeof vi.fn>;
}

async function rajzol(inspectorOpen: boolean): Promise<Figyelok> {
  const f: Figyelok = { onSelectView: vi.fn(), onCloseInspector: vi.fn(), onSpacePlayPause: vi.fn() };
  await act(async () =>
    root.render(
      <InspektorShell
        navItems={NAV}
        activeView="sound"
        onSelectView={f.onSelectView}
        slots={{ stage: <div>Színpad</div>, inspector: <div>Panel</div> }}
        topRight={<div />}
        playerBar={<div />}
        inspectorOpen={inspectorOpen}
        onToggleInspector={() => {}}
        onCloseInspector={f.onCloseInspector}
        onSpacePlayPause={f.onSpacePlayPause}
        inspectorToggleLabel="Inspektor"
        mainNavAriaLabel="Fő navigáció"
        closeLabel="Bezárás"
        inspectorResizeLabel="Sáv szélessége"
        inspectorResizeHeightLabel="Sáv magassága"
      />,
    ),
  );
  return f;
}

async function billentyu(cel: EventTarget, init: KeyboardEventInit) {
  await act(async () => {
    cel.dispatchEvent(new KeyboardEvent("keydown", { bubbles: true, cancelable: true, ...init }));
  });
}

function probaElem(html: string): HTMLElement {
  const tarto = document.createElement("div");
  tarto.setAttribute("data-proba", "1");
  tarto.innerHTML = html;
  document.body.appendChild(tarto);
  return tarto.firstElementChild as HTMLElement;
}

describe("A keret gyorsbillentyűi (F-019)", () => {
  it("Alt+1…5 a megfelelő nézetre vált; más módosítóval együtt nem", async () => {
    const f = await rajzol(false);
    for (const [i, n] of NAV.entries()) {
      await billentyu(window, { key: String(i + 1), altKey: true });
      expect(f.onSelectView).toHaveBeenLastCalledWith(n.id);
    }
    expect(f.onSelectView).toHaveBeenCalledTimes(5);
    await billentyu(window, { key: "1", altKey: true, shiftKey: true });
    await billentyu(window, { key: "1", altKey: true, ctrlKey: true });
    await billentyu(window, { key: "6", altKey: true });
    await billentyu(window, { key: "1" });
    expect(f.onSelectView).toHaveBeenCalledTimes(5);
  });

  it("a szóköz lejátszik vagy szüneteltet, de beviteli mezőben, gombon és nyitott párbeszédablak mellett nem", async () => {
    const f = await rajzol(false);
    await billentyu(document.body, { code: "Space", key: " " });
    expect(f.onSpacePlayPause).toHaveBeenCalledTimes(1);
    for (const html of ['<input type="text" />', "<textarea></textarea>", "<select></select>", '<button type="button">x</button>', '<div role="slider" tabindex="0"></div>']) {
      await billentyu(probaElem(html), { code: "Space", key: " " });
    }
    await billentyu(document.body, { code: "Space", key: " ", shiftKey: true });
    expect(f.onSpacePlayPause).toHaveBeenCalledTimes(1);
    probaElem('<div role="dialog"></div>');
    await billentyu(document.body, { code: "Space", key: " " });
    expect(f.onSpacePlayPause).toHaveBeenCalledTimes(1);
  });

  it("az Escape bezárja a nyitott panelfiókot; csukott panelnél és nyitott menü mellett nem tesz semmit", async () => {
    const csukott = await rajzol(false);
    await billentyu(window, { key: "Escape" });
    expect(csukott.onCloseInspector).not.toHaveBeenCalled();
    const nyitott = await rajzol(true);
    await billentyu(window, { key: "Escape" });
    expect(nyitott.onCloseInspector).toHaveBeenCalledTimes(1);
    probaElem('<div role="menu"></div>');
    await billentyu(window, { key: "Escape" });
    expect(nyitott.onCloseInspector).toHaveBeenCalledTimes(1);
  });
});

describe("A fiókként nyíló panel is méretezhető (keskeny ablak)", () => {
  it("1180 px alatt a nyitott fiók fogantyúja billentyűvel állítja és menti a szélességet, Enter visszaállítja", async () => {
    mockMatchMedia(true);
    Object.defineProperty(window, "innerWidth", { value: 1000, configurable: true, writable: true });
    try {
      await rajzol(true);
      expect(container.querySelector(".e2-shell")!.getAttribute("data-drawer")).toBe("true");
      const fogantyu = container.querySelector<HTMLElement>('[data-testid="inspector-resizer"]')!;
      expect(fogantyu).not.toBeNull();
      expect(fogantyu.getAttribute("role")).toBe("separator");
      await billentyu(fogantyu, { key: "ArrowLeft" });
      const mentett = Number(localStorage.getItem(INSPECTOR_W_KEY));
      expect(mentett).toBeGreaterThan(INSPECTOR_W_DEFAULT);
      expect(mentett).toBeLessThanOrEqual(900);
      await billentyu(fogantyu, { key: "Enter" });
      expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
    } finally {
      Object.defineProperty(window, "innerWidth", { value: 1024, configurable: true, writable: true });
    }
  });
});
