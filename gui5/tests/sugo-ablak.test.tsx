// A Súgó ablaka a felhasználó útján: menüpont, nézetbeli hivatkozás, keresés, cikk, másolás.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { TopRightControls } from "@/components/TopRightControls";
import { HelpDialog } from "@/help/HelpDialog";
import { HelpLink } from "@/help/HelpLink";
import { useHelpStore } from "@/help/helpStore";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const q = <E extends HTMLElement>(id: string) => document.querySelector<E>(`[data-testid="${id}"]`);

describe("Súgó ablak", () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeAll(() => {
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    // Motor nélkül is működnie kell: épp akkor van rá szükség
    useAppStore.setState({ connectionPhase: "disconnected", lang: "hu", targets: [], activeTargetId: "local" });
    useSystemStore.setState({ activeModal: null, lastStatus: null });
    useHelpStore.setState({ articleId: null, query: "", mode: "read" });
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    vi.restoreAllMocks();
  });

  const click = (el: HTMLElement | null) => act(async () => void el!.click());
  const type = (el: HTMLInputElement | HTMLTextAreaElement, v: string) =>
    act(async () => {
      const proto = el instanceof HTMLTextAreaElement ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
      Object.getOwnPropertyDescriptor(proto, "value")!.set!.call(el, v);
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });

  it("a felső sáv „?” gombja motor nélkül is megnyitja, a tartalomjegyzékben 79 cikk van (a 80. csak caps.quietPlayback mellett)", async () => {
    act(() => root.render(<><TopRightControls /><HelpDialog /></>));
    // K2 (A terv): a Súgó a sávban áll, menünyitás nélkül; csak ikon, ezért a neve a buboréksúgóban és az aria-labelben van
    const item = q("btn-open-help");
    expect(item?.getAttribute("aria-label")).toBe("Súgó");
    expect(item?.getAttribute("title")).toBe("Súgó");
    expect((item as HTMLButtonElement).disabled).toBe(false);
    await click(item);
    expect(q("dialog-help")).not.toBeNull();
    expect(q("help-welcome")).not.toBeNull();
    expect(document.querySelectorAll('[data-testid^="help-item-"]')).toHaveLength(79);
  });

  it("a nézetbeli hivatkozás feliratos, és egy kattintással a témához illő cikket nyitja", async () => {
    act(() => root.render(<><HelpLink topic="module.crossfeed" /><HelpDialog /></>));
    const link = q("help-link-module.crossfeed")!;
    expect(link.textContent).toBe("Súgó: Crossfeed: természetesebb tér fejhallgatón");
    await click(link);
    expect(q("help-article")?.dataset.article).toBe("crossfeed");
    await click(q("help-related-stereo-tools"));
    expect(q("help-article")?.dataset.article).toBe("stereo-tools");
  });

  it("a mérés ablakából megnyitva bezáráskor oda tér vissza", async () => {
    act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
    act(() => root.render(<><HelpLink topic="tool.microphone" textKey="help.micLink" /><HelpDialog /></>));
    const link = q("help-link-tool.microphone")!;
    expect(link.textContent).toBe("Nincs mérőmikrofonod? Melyiket válaszd?");
    await click(link);
    expect(q("help-article")?.dataset.article).toBe("melyik-mikrofon");
    expect(q("help-article")?.querySelectorAll("tbody tr")).toHaveLength(5);
    await act(async () => void document.querySelector<HTMLElement>('[data-testid="dialog-help"] [aria-label="Bezárás"]')!.click());
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
  });

  it("a kereső beírásra talál, Enterre az elsőt nyitja; rossz szóra megmondja, hogy nincs találat", async () => {
    act(() => root.render(<HelpDialog />));
    act(() => useSystemStore.getState().openModal("help"));
    const input = q<HTMLInputElement>("help-search")!;
    await type(input, "nem szol a fules");
    expect(q("help-results")?.querySelector("button")?.dataset.testid).toBe("help-item-nem-szol-semmi");
    await act(async () => void input.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true })));
    expect(q("help-article")?.dataset.article).toBe("nem-szol-semmi");
    await type(input, "xqzw");
    expect(q("help-no-results")?.textContent).toContain("nincs találat");
  });

  it("nem fordított nyelven angol cikk jelenik meg, a képernyő saját felirataival, és ezt ki is mondja", async () => {
    useAppStore.setState({ lang: "fr" });
    act(() => root.render(<><HelpLink topic="settings.device" /><HelpDialog /></>));
    await click(q("help-link-settings.device"));
    const art = q("help-article")!;
    expect(art.lang).toBe("en");
    expect(art.textContent).toContain(window.AQ_I18N!.fr!["nav.settings"]);
    expect(art.parentElement!.textContent).toContain(window.AQ_I18N!.fr!["help.englishOnly"]);
  });

  it.each(["de", "es"] as const)("támogatott nyelven (%s) a fordított cikk saját nyelvű, a fejlécek a felület nyelvén", async (l) => {
    useAppStore.setState({ lang: l });
    act(() => root.render(<><HelpLink topic="settings.device" /><HelpDialog /></>));
    await click(q("help-link-settings.device"));
    const art = q("help-article")!;
    expect(art.lang).toBe(l);
    expect(art.textContent).toContain(window.AQ_I18N![l]!["nav.settings"]);
    expect(art.parentElement!.textContent).not.toContain(window.AQ_I18N![l]!["help.englishOnly"]);
  });

  it("a másolás pontosan az előnézet szövegét teszi a vágólapra, és a motornak semmit nem küld", async () => {
    const written: string[] = [];
    Object.defineProperty(navigator, "clipboard", {
      configurable: true,
      value: { writeText: async (s: string) => void written.push(s) },
    });
    const send = vi.spyOn(wsSession, "sendEngineMessage");
    act(() => root.render(<HelpDialog />));
    act(() => useSystemStore.getState().openModal("help"));
    await type(q<HTMLInputElement>("help-search")!, "halk a zene");
    await click(q("help-ai-open"));
    const preview = q<HTMLTextAreaElement>("help-ai-preview")!;
    expect(q<HTMLTextAreaElement>("help-ai-question")!.value).toBe("halk a zene");
    expect(preview.value).toContain("A KÉRDÉSEM:\nhalk a zene");
    expect(preview.value).toContain("## Preamp és túlvezérlés");
    expect(preview.value).toContain("Motor: nem érhető el");
    expect(written).toEqual([]);
    await click(q("help-ai-copy"));
    expect(written).toEqual([preview.value]);
    expect(q("help-ai-status")?.textContent).toContain("A vágólapra került");
    expect(send).not.toHaveBeenCalled();
    // A kérdés átírása után a régi visszajelzés eltűnik
    await type(q<HTMLTextAreaElement>("help-ai-question")!, "recseg a hang");
    expect(q("help-ai-status")?.textContent).toBe("");
  });

  it("ha a vágólap nem érhető el, nem állítja, hogy sikerült", async () => {
    Object.defineProperty(navigator, "clipboard", { configurable: true, value: undefined });
    (document as unknown as { execCommand: () => boolean }).execCommand = () => false;
    act(() => root.render(<HelpDialog />));
    act(() => useSystemStore.getState().openModal("help"));
    await click(q("help-ai-open"));
    await click(q("help-ai-copy"));
    expect(q("help-ai-status")?.textContent).toContain("nem sikerült");
  });
});
