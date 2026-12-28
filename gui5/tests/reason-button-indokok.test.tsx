import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { PromptDialog } from "@/components/PromptDialog";
import { SuggestedFilters } from "@/views/measure/SuggestedFilters";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("Szürke gombok indoka (ReasonButton)", () => {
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
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  it.each([
    ["hu", "Előbb írj be egy értéket."],
    ["de", "Gib zuerst einen Wert ein."],
    ["el", "Εισαγάγετε πρώτα μια τιμή."],
  ] as const)("PromptDialog (%s): üres értéknél aria-disabled, aria-describedby és title mutatja az okot", (lang: LangCode, expected) => {
    useAppStore.setState({ lang });
    const onSubmit = vi.fn();
    act(() => {
      root.render(
        <PromptDialog
          open
          onOpenChange={() => {}}
          title="Teszt"
          initialValue=""
          onSubmit={onSubmit}
        />
      );
    });
    const okLabel = translate(lang, "lib.ok");
    const buttons = Array.from(document.querySelectorAll("button"));
    const btn = buttons.find((b) => b.textContent?.trim() === okLabel);
    expect(btn).toBeTruthy();
    expect(btn!.getAttribute("aria-disabled")).toBe("true");
    expect(btn!.getAttribute("title")).toBe(expected);
    const descId = btn!.getAttribute("aria-describedby");
    expect(descId).toBeTruthy();
    expect(document.getElementById(descId!)?.textContent).toBe(expected);
    act(() => {
      btn!.click();
    });
    expect(onSubmit).not.toHaveBeenCalled();
  });

  it("SuggestedFilters: ha minden szűrő be van kapcsolva, az indok elérhető és a kattintás nem fut le", () => {
    const onAllOn = vi.fn();
    const t = (k: string) => translate("hu", k);
    act(() => {
      root.render(
        <SuggestedFilters
          t={t}
          lang="hu"
          result={{
            type: "measurement_result",
            bands: [{ type: "peaking", freq: 60, gain: -4, q: 3 }],
          }}
          eqMode="common"
          off={{ common: [], left: [], right: [] }}
          boostDb={0}
          preampDb={0}
          onToggle={() => {}}
          onAllOn={onAllOn}
        />
      );
    });
    const toggle = container.querySelector('[data-testid="btn-room-filters-toggle"]') as HTMLButtonElement;
    expect(toggle).toBeTruthy();
    act(() => {
      toggle.click();
    });
    const btn = container.querySelector('[data-testid="btn-room-filters-all-on"]') as HTMLButtonElement;
    expect(btn).toBeTruthy();
    expect(btn.getAttribute("aria-disabled")).toBe("true");
    const descId = btn.getAttribute("aria-describedby");
    expect(descId).toBeTruthy();
    expect(document.getElementById(descId!)?.textContent).toBe(translate("hu", "why.allFiltersOn"));
    act(() => {
      btn.click();
    });
    expect(onAllOn).not.toHaveBeenCalled();
  });
});
