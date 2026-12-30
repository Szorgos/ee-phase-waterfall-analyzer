// Zene- és filmmappák ablak + hálózati mappa + elírások + el nem mentett változások + üres Filmek fül (5.8.0)
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { LibraryRootsDialog } from "@/components/dialogs/LibraryRootsDialog";
import { LANG_CODES } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { dropFilmPaging, FILMS_CAP, useFilmStore } from "@/store/filmStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { normalizeLibraryRootPath } from "@/utils/libraryRootPath";
import { buildLibraryViewSlots } from "@/views/LibraryView";
import * as session from "@/ws/session";
import { loadI18nAndRo } from "./measureHarness";

const INITIAL_PLAYER = usePlayerStore.getState();
const INITIAL_FILMS = useFilmStore.getState();
const INITIAL_SYSTEM = useSystemStore.getState();
const sent: Array<Record<string, unknown>> = [];

let host: HTMLDivElement;
let root: Root;

const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const settle = () => act(async () => { await new Promise((r) => setTimeout(r, 25)); });
const click = async (el: Element | null | undefined) => {
  expect(el ?? null).not.toBeNull();
  act(() => { (el as HTMLElement).click(); });
  await settle();
};
const typeInput = async (input: HTMLInputElement, value: string) => {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
  act(() => {
    setter.call(input, value);
    input.dispatchEvent(new Event("input", { bubbles: true }));
    input.dispatchEvent(new Event("change", { bubbles: true }));
  });
  await settle();
};
const buttonByText = (text: string, scope: ParentNode = document) =>
  Array.from(scope.querySelectorAll("button")).find((b) => b.textContent?.trim() === text) ?? null;

beforeAll(() => {
  loadI18nAndRo();
  // A friss 23 nyelvi JSON betöltése a teszt szótárába (a gui_i18n.js generálás előtt is pontos legyen)
  const i18nDir = path.resolve(process.cwd(), "..", "i18n", "gui");
  const dicts: Record<string, Record<string, string>> = {};
  for (const code of LANG_CODES) {
    dicts[code] = JSON.parse(fs.readFileSync(path.join(i18nDir, `${code}.json`), "utf8"));
  }
  window.AQ_I18N = dicts;
});

beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  dropFilmPaging();
  vi.spyOn(session, "sendEngineMessage").mockImplementation((m) => {
    sent.push(m as unknown as Record<string, unknown>);
    return true;
  });
  usePlayerStore.setState(INITIAL_PLAYER, true);
  useFilmStore.setState(INITIAL_FILMS, true);
  useSystemStore.setState(INITIAL_SYSTEM, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "library", activeTargetId: "local" });
  useDspStore.setState({ admin: true, caps: [FILMS_CAP] });
  host = document.body.appendChild(document.createElement("div"));
  root = createRoot(host);
});

afterEach(async () => {
  act(() => root.unmount());
  await settle();
  host.remove();
  vi.restoreAllMocks();
});

describe("3. pont: normalizeLibraryRootPath segédfüggvény", () => {
  it("levágja a szóközöket és az idézőjeleket", () => {
    expect(normalizeLibraryRootPath('  "D:\\Zene"  ', "windows")).toEqual({ ok: true, path: "D:\\Zene" });
    expect(normalizeLibraryRootPath("  '/mnt/Filmek'  ", "linux")).toEqual({ ok: true, path: "/mnt/Filmek" });
    expect(normalizeLibraryRootPath('   ""   ', "windows")).toEqual({ ok: false, error: "empty" });
  });

  it("Windowson a //GÉP/Mappa alakot \\\\GÉP\\Mappa alakra alakítja", () => {
    expect(normalizeLibraryRootPath("//GÉPNÉV/Filmek", "windows")).toEqual({
      ok: true,
      path: "\\\\GÉPNÉV\\Filmek",
    });
    expect(normalizeLibraryRootPath('  "//GÉPNÉV/Filmek/Sorozatok"  ', "windows")).toEqual({
      ok: true,
      path: "\\\\GÉPNÉV\\Filmek\\Sorozatok",
    });
    // Linuxon nem írja át backslash-re a normál utat
    expect(normalizeLibraryRootPath("/mnt/Filmek", "linux")).toEqual({ ok: true, path: "/mnt/Filmek" });
  });

  it("a csak gépnévből álló \\\\GÉPNÉV útvonalat elutasítja", () => {
    expect(normalizeLibraryRootPath("\\\\GÉPNÉV", "windows")).toEqual({ ok: false, error: "uncShareMissing" });
    expect(normalizeLibraryRootPath("\\\\GÉPNÉV\\", "windows")).toEqual({ ok: false, error: "uncShareMissing" });
    expect(normalizeLibraryRootPath("//GÉPNÉV", "windows")).toEqual({ ok: false, error: "uncShareMissing" });
    expect(normalizeLibraryRootPath("\\\\GÉPNÉV", "linux")).toEqual({ ok: false, error: "uncShareMissing" });
  });
});

describe("1–2. pont: Név és Hálózati mappa útmutató platform szerint", () => {
  it("az ablak címe és a 23 nyelv kulcsai megvannak", () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    act(() => root.render(<LibraryRootsDialog />));
    expect(q("dialog-library-roots")!.textContent).toContain("Zene- és filmmappák");
    expect(q("dialog-library-roots")!.textContent).toContain("filmet");

    for (const code of LANG_CODES) {
      const d = window.AQ_I18N![code]!;
      expect(d["lib.roots"], code).toBeTruthy();
      expect(d["library.modalTitle"], code).toBeTruthy();
      expect(d["library.btnNetwork"], code).toBeTruthy();
      expect(d["library.unsavedChanges"], code).toBeTruthy();
      expect(d["library.errUncShareMissing"], code).toBeTruthy();
    }
  });

  it("Windowson a Hálózati mappa… fókuszálja a mezőt, és UNC példát + Fájlkezelő tanácsot mutat", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    act(() => root.render(<LibraryRootsDialog />));
    await settle();   // az ablak a kezdő fókuszát megnyitás után állítja be
    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    expect(input.placeholder).toContain("\\\\GÉPNÉV\\Mappa");
    expect(q("library-network-hint")).toBeNull();

    await click(q("btn-library-network-folder"));
    expect(document.activeElement).toBe(input);
    const hint = q("library-network-hint")!;
    expect(hint).not.toBeNull();
    expect(hint.textContent).toContain("\\\\GÉPNÉV\\Mappa");
    expect(hint.textContent).toContain("Fájlkezelőben");
  });

  it("Linuxon és macOS-en a motor platformja szerinti csatolt útvonalat és példaszöveget mutatja", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "linux" } as never });
    act(() => root.render(<LibraryRootsDialog />));
    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    expect(input.placeholder).toContain("/mnt/");
    await click(q("btn-library-network-folder"));
    expect(q("library-network-hint")!.textContent).toContain("/run/media/…");
    expect(q("library-network-hint")!.textContent).toContain("/mnt/…");

    act(() => useSystemStore.setState({ lastStatus: { platform: "macos" } as never }));
    await settle();
    expect(input.placeholder).toContain("/Volumes/");
    expect(q("library-network-hint")!.textContent).toContain("/Volumes/…");
  });
});

describe("3–4. pont: Elírások kezelése az ablakban és el nem mentett változások", () => {
  it("csak gépnév (\\\\GÉPNÉV) nem adható hozzá és hibaüzenet jelenik meg; //GÉPNÉV/Filmek normalizálva kerül be", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input, "\\\\GÉPNÉV");
    expect(q("library-path-error")).not.toBeNull();
    expect(q("library-path-error")!.textContent).toContain("mappa");

    // Enterrel sem adódik hozzá
    act(() => {
      input.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true, cancelable: true }));
    });
    await settle();
    expect(q("library-unsaved-badge")).toBeNull();

    // Idézőjelek és perjelek normalizálása hozzáadáskor
    await typeInput(input, '  "//GÉPNÉV/Filmek"  ');
    expect(q("library-path-error")).toBeNull();
    await click(buttonByText("Hozzáadás", q("dialog-library-roots")!));
    expect(q("dialog-library-roots")!.textContent).toContain("\\\\GÉPNÉV\\Filmek");
    expect(q("library-unsaved-badge")!.textContent).toContain("Még nincs elmentve");
  });

  it("el nem mentett változásnál bezáráskor rákérdez (Mentés / Elvetés)", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input, "\\\\GÉPNÉV\\Filmek");
    await click(buttonByText("Hozzáadás", q("dialog-library-roots")!));
    expect(q("library-unsaved-badge")).not.toBeNull();

    // Mégse -> nem zár be rögtön, hanem ConfirmDialog nyílik
    await click(buttonByText("Mégse", q("dialog-library-roots")!));
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
    const discardBtn = buttonByText("Elvetés");
    expect(discardBtn).not.toBeNull();

    // Elvetés -> bezár mentés nélkül
    await click(discardBtn);
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(sent.filter((m) => m.type === "library_set_roots")).toHaveLength(0);

    // Újranyitás, módosítás, bezárás -> Mentés a megerősítőben
    act(() => useSystemStore.setState({ activeModal: "libraryRoots" }));
    await settle();
    const input2 = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input2, "\\\\GÉPNÉV\\Filmek");
    await click(buttonByText("Hozzáadás", q("dialog-library-roots")!));
    await click(buttonByText("Mégse", q("dialog-library-roots")!));

    // A ConfirmDialog Mentés gombja az utolsó „Mentés” gomb a DOM-ban
    const saveBtns = Array.from(document.querySelectorAll("button")).filter((b) => b.textContent?.trim() === "Mentés");
    await click(saveBtns.at(-1));
    expect(useSystemStore.getState().activeModal).toBeNull();
    const saved = sent.filter((m) => m.type === "library_set_roots").at(-1);
    expect(saved).toMatchObject({ type: "library_set_roots", roots: ["D:\\Zene", "\\\\GÉPNÉV\\Filmek"] });
  });
});

describe("5. pont: Filmek fül üres állapota", () => {
  it("ha nincs film, az üres szöveg mellett gomb nyitja a mappaablakot, és a fejléc gombja is megmarad", async () => {
    usePlayerStore.setState({ libTab: "films" });
    useFilmStore.setState({ loaded: true, films: [], series: [], folders: [], error: null });
    const slots = buildLibraryViewSlots();
    act(() => root.render(<>{slots.toolbar}{slots.stage}</>));

    expect(q("btn-open-library-roots")).not.toBeNull();
    expect(q("btn-open-library-roots")!.textContent).toContain("Zene- és filmmappák");
    expect(q("films-empty")!.textContent).toContain("Nincs film");
    expect(q("btn-films-empty-roots")).not.toBeNull();

    await click(q("btn-films-empty-roots"));
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
  });
});

describe("2. rész / 1. pont: beírt, de hozzá nem adott útvonal", () => {
  it("érvényes beírt útvonalnál megjelenik a Még nincs elmentve, és a Mentés Hozzáadás nélkül is felveszi", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input, '  "//GÉPNÉV/Filmek"  ');
    expect(q("library-unsaved-badge")).not.toBeNull();

    await click(q("btn-library-roots-save"));
    expect(useSystemStore.getState().activeModal).toBeNull();
    const saved = sent.filter((m) => m.type === "library_set_roots").at(-1);
    expect(saved).toMatchObject({ type: "library_set_roots", roots: ["D:\\Zene", "\\\\GÉPNÉV\\Filmek"] });
  });

  it("beírt útvonalnál bezáráskor rákérdez, és hibás útvonalnál a Mentés nem zárja be az ablakot, a mező fókuszt kap", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input, "\\\\GÉPNÉV\\Filmek");
    // Bezáráskor rákérdez
    await click(buttonByText("Mégse", q("dialog-library-roots")!));
    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
    expect(buttonByText("Elvetés")).not.toBeNull();
    await click(buttonByText("Elvetés"));
    expect(useSystemStore.getState().activeModal).toBeNull();

    // Újranyitás, hibás (csak gépnév) útvonal beírása, Mentés -> nyitva marad, hiba látszik, input fókuszban
    act(() => useSystemStore.setState({ activeModal: "libraryRoots" }));
    await settle();
    const input2 = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input2, "\\\\GÉPNÉV");
    input2.blur();
    await click(q("btn-library-roots-save"));

    expect(useSystemStore.getState().activeModal).toBe("libraryRoots");
    expect(q("library-path-error")).not.toBeNull();
    expect(document.activeElement).toBe(input2);
    expect(sent.filter((m) => m.type === "library_set_roots")).toHaveLength(0);
  });
});

describe("2. rész / 2. pont: a szerkesztett lista nem vész el bejövő motorüzenetnél", () => {
  it("szerkesztés közben érkező új libraryInfo.roots tömb nem törli a módosításokat és a beírt mezőt", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    const input = q("dialog-library-roots")!.querySelector<HTMLInputElement>('input[type="text"]')!;
    await typeInput(input, "\\\\GÉPNÉV\\Filmek");
    await click(buttonByText("Hozzáadás", q("dialog-library-roots")!));
    await typeInput(input, "\\\\GÉPNÉV\\Sorozatok");

    // A motor új tömbreferenciával küldi újra a mappákat (azonos, majd eltérő tartalommal is)
    act(() => {
      usePlayerStore.setState({ libraryInfo: { ...usePlayerStore.getState().libraryInfo, roots: ["D:\\Zene"] } });
    });
    await settle();
    expect(q("dialog-library-roots")!.textContent).toContain("\\\\GÉPNÉV\\Filmek");
    expect(input.value).toBe("\\\\GÉPNÉV\\Sorozatok");

    act(() => {
      usePlayerStore.setState({ libraryInfo: { ...usePlayerStore.getState().libraryInfo, roots: ["D:\\Zene", "E:\\Koncert"] } });
    });
    await settle();
    expect(q("dialog-library-roots")!.textContent).toContain("\\\\GÉPNÉV\\Filmek");
    expect(input.value).toBe("\\\\GÉPNÉV\\Sorozatok");
  });

  it("ha nincs el nem mentett változás és a motorról tényleg más lista érkezik, frissíti a nézetet", async () => {
    useSystemStore.setState({ activeModal: "libraryRoots", lastStatus: { platform: "windows" } as never });
    usePlayerStore.setState({ libraryInfo: { ...INITIAL_PLAYER.libraryInfo, roots: ["D:\\Zene"] } });
    act(() => root.render(<LibraryRootsDialog />));

    act(() => {
      usePlayerStore.setState({ libraryInfo: { ...usePlayerStore.getState().libraryInfo, roots: ["D:\\Zene", "E:\\Koncert"] } });
    });
    await settle();
    expect(q("dialog-library-roots")!.textContent).toContain("E:\\Koncert");
    expect(q("library-unsaved-badge")).toBeNull();
  });
});
