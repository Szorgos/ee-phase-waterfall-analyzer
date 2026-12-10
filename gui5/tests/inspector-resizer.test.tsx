import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { InspektorShell } from "@/shell/inspektor/Shell";
import { INSPECTOR_W_KEY } from "@/shell/inspektor/InspectorResizer";
import type { ShellNavItem } from "@/shell/types";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const NAV: readonly ShellNavItem[] = [{ id: "sound", label: "Hangzás", shortcut: "Alt+1", icon: null }];

/**
 * 5.1.1: az inspektor szélessége egérrel és billentyűzettel állítható (a valódi InspektorShell-lel).
 * jsdom: window.innerWidth = 1024, matchMedia nincs → széles elrendezés, felső határ az ablak fele (512 px).
 */
describe("Inspektor szélességállító fogantyú (5.1.1)", () => {
  let container: HTMLDivElement;
  let root: Root;

  const render = (resizeLabel = "Sáv szélessége") => {
    act(() => {
      root.render(
        <InspektorShell
          navItems={NAV}
          activeView="sound"
          onSelectView={() => {}}
          slots={{ stage: <div />, inspector: <div>lánc</div> }}
          topRight={null}
          playerBar={null}
          inspectorOpen={false}
          onToggleInspector={() => {}}
          onCloseInspector={() => {}}
          inspectorToggleLabel="Inspektor"
          mainNavAriaLabel="Fő navigáció"
          closeLabel="Bezárás"
          inspectorResizeLabel={resizeLabel || undefined}
        />
      );
    });
  };
  const sep = () => container.querySelector<HTMLElement>('[data-testid="inspector-resizer"]')!;
  const shellVar = () =>
    container.querySelector<HTMLElement>('[data-shell="inspektor"]')!.style.getPropertyValue("--inspector-w-user");
  const key = (k: string, shiftKey = false) =>
    act(() => {
      sep().dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true }));
    });

  beforeEach(() => {
    localStorage.removeItem(INSPECTOR_W_KEY);
    document.documentElement.dir = "ltr";
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    document.documentElement.dir = "ltr";
  });

  it("alapállapotban 340 px, szeparátorként elérhető, nincs mentett érték", () => {
    render();
    const s = sep();
    expect(s.getAttribute("role")).toBe("separator");
    expect(s.getAttribute("aria-orientation")).toBe("vertical");
    expect(s.getAttribute("aria-controls")).toBe("e2-inspector-pane");
    expect(s.getAttribute("aria-label")).toBe("Sáv szélessége");
    expect(s.tabIndex).toBe(0);
    expect(s.getAttribute("aria-valuenow")).toBe("340");
    expect(s.getAttribute("aria-valuemin")).toBe("300");
    expect(s.getAttribute("aria-valuemax")).toBe("512");
    expect(shellVar()).toBe("");
  });

  it("← szélesít, → keskenyít (Shift: nagyobb lépés), az érték mentődik", () => {
    render();
    key("ArrowLeft");
    expect(shellVar()).toBe("356px");
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBe("356");
    key("ArrowLeft", true);
    expect(shellVar()).toBe("420px");
    key("ArrowRight");
    expect(shellVar()).toBe("404px");
    expect(sep().getAttribute("aria-valuenow")).toBe("404");
  });

  it("a határokat nem lépi át: Home 300 px, End az ablak fele", () => {
    render();
    key("End");
    expect(shellVar()).toBe("512px");
    key("ArrowLeft");
    expect(shellVar()).toBe("512px");
    key("Home");
    expect(shellVar()).toBe("300px");
    key("ArrowRight");
    expect(shellVar()).toBe("300px");
  });

  it("dupla kattintás és Enter visszaállítja az alapméretet, és törli a mentett értéket", () => {
    render();
    key("ArrowLeft");
    act(() => {
      sep().dispatchEvent(new MouseEvent("dblclick", { bubbles: true }));
    });
    expect(shellVar()).toBe("");
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
    key("ArrowLeft");
    key("Enter");
    expect(shellVar()).toBe("");
    expect(localStorage.getItem(INSPECTOR_W_KEY)).toBeNull();
  });

  it("induláskor a mentett szélességgel indul; a hibás mentett értéket figyelmen kívül hagyja", () => {
    localStorage.setItem(INSPECTOR_W_KEY, "420");
    render();
    expect(shellVar()).toBe("420px");
    act(() => root.unmount());
    root = createRoot(container);
    localStorage.setItem(INSPECTOR_W_KEY, "abc");
    render();
    expect(shellVar()).toBe("");
  });

  it("jobbról balra író nyelvnél a nyilak iránya megfordul", () => {
    document.documentElement.dir = "rtl";
    render();
    key("ArrowLeft");
    expect(shellVar()).toBe("324px");
    key("ArrowRight", true);
    expect(shellVar()).toBe("388px");
  });

  it("felirat nélkül a keret nem ad fogantyút", () => {
    render("");
    expect(container.querySelector('[data-testid="inspector-resizer"]')).toBeNull();
  });
});
