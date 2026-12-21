import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { buildAudioOptsPayload, sanitizeUpsampleTaps, useSystemStore } from "@/store/systemStore";
import { OutputTab } from "@/views/settings/OutputTab";
import { RateTab } from "@/views/settings/RateTab";
import * as wsClient from "@/ws/session";

/**
 * Szűrőhossz (upsampleTaps) 3. lépés + „Forrást követi” érthetőség tesztjei:
 * - libsoxr vs FFT64 / FFT-DD motorfüggő tiltások és magyarázatok;
 * - R16 tartományhiba (100..30 000 egész) küldés nélkül;
 * - előbeállítás visszaállítja upsampleTaps = 0-ra;
 * - álló „Forrást követi” figyelmeztetés + gyorsgomb pontos feltétele (caps.rate, rule, rateMode, exclusive);
 * - OutputTab ao.rateHint és RateTab összecsukható súgó.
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
  useAppStore.setState({
    lang: "hu",
    connectionPhase: "connected",
    activeTargetId: "local",
  });
  useSystemStore.setState({
    audioOpts: {
      buffer: 0,
      rateMode: "system",
      fixedRate: 48000,
      resampleQuality: -1,
      upsampleRule: 2,
      upsampleEngine: 0,
      downsampleEngine: -1,
      upsamplePreset: 1,
      upsamplePassbandEnd: 0.95,
      upsampleStopbandBegin: 1.0,
      upsamplePrecision: 28,
      upsamplePhase: 25,
      upsampleHeadroomDb: -1,
      upsampleTaps: 0,
      upsampleCustom: {},
      upsampleThreads: 0,
      upsampleMaxRate: 384000,
      exclusive: false,
    },
    audioCaps: {
      buffer: true,
      rate: true,
      resample: true,
      keepAwake: true,
      player: true,
      upsample: true,
      systemUpsample: true,
      exclusive: true,
    },
    lastStatus: null,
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

function setInputValue(el: HTMLInputElement, value: string): void {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!;
  setter.call(el, value);
  el.dispatchEvent(new Event("input", { bubbles: true }));
}

function setSelectValue(el: HTMLSelectElement, value: string): void {
  const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")!.set!;
  setter.call(el, value);
  el.dispatchEvent(new Event("change", { bubbles: true }));
}

describe("Szűrőhossz (upsampleTaps) és Forrást követi – gui5", () => {
  it("sanitizeUpsampleTaps és buildAudioOptsPayload csak 0-t vagy 100..30000 egészet enged", () => {
    expect(sanitizeUpsampleTaps(0)).toBe(0);
    expect(sanitizeUpsampleTaps(100)).toBe(100);
    expect(sanitizeUpsampleTaps(4096)).toBe(4096);
    expect(sanitizeUpsampleTaps(30000)).toBe(30000);
    expect(sanitizeUpsampleTaps(-1)).toBe(0);
    expect(sanitizeUpsampleTaps(99)).toBe(0);
    expect(sanitizeUpsampleTaps(30001)).toBe(0);
    expect(sanitizeUpsampleTaps(123.5)).toBe(0);
    expect(sanitizeUpsampleTaps("abc")).toBe(0);

    const caps = { player: true, upsample: true };
    const pValid = buildAudioOptsPayload({ upsampleTaps: 4096, upsampleEngine: 1 }, caps, false);
    expect(pValid.upsampleTaps).toBe(4096);
    const pBad = buildAudioOptsPayload({ upsampleTaps: 999999, upsampleEngine: 1 }, caps, false);
    expect(pBad.upsampleTaps).toBe(0);
  });

  it("libsoxr mellett a Szűrőhossz tiltva, FFT64 mellett engedélyezve; stopband és precision motorfüggő", async () => {
    await act(async () => {
      root.render(<RateTab readOnly={false} />);
    });
    // Haladó szűrőbeállítások kinyitása
    await act(async () => {
      q<HTMLButtonElement>("btn-ups-advanced-toggle")!.click();
    });

    // libsoxr (engine = 0): taps tiltva, stopband és precision aktív
    expect(q<HTMLInputElement>("ups-taps-auto-chk")!.disabled).toBe(true);
    expect(q<HTMLInputElement>("ups-taps-input")!.disabled).toBe(true);
    expect(q("ups-taps-soxr-hint")).not.toBeNull();
    expect(q<HTMLInputElement>("ups-stopband-input")!.disabled).toBe(false);
    expect(q<HTMLSelectElement>("ups-precision-select")!.disabled).toBe(false);

    // Átváltás FFT64-re (engine = 1, taps = 0): taps aktív (auto pipa kattintható), stopband és precision tiltva
    await act(async () => {
      useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, upsampleEngine: 1, upsampleTaps: 0 } }));
    });
    expect(q<HTMLInputElement>("ups-taps-auto-chk")!.disabled).toBe(false);
    expect(q<HTMLInputElement>("ups-taps-auto-chk")!.checked).toBe(true);
    expect(q<HTMLInputElement>("ups-taps-input")!.disabled).toBe(true);
    expect(q("ups-taps-fft-hint")).not.toBeNull();
    expect(q<HTMLInputElement>("ups-stopband-input")!.disabled).toBe(true);
    expect(q("ups-stopband-fft-hint")).not.toBeNull();
    expect(q<HTMLSelectElement>("ups-precision-select")!.disabled).toBe(true);
    expect(q("ups-precision-fft-hint")).not.toBeNull();

    // Kézi taps (4096): precision aktívvá válik, stopband továbbra is tiltva
    await act(async () => {
      useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, upsampleTaps: 4096 } }));
    });
    expect(q<HTMLInputElement>("ups-taps-auto-chk")!.checked).toBe(false);
    expect(q<HTMLInputElement>("ups-taps-input")!.disabled).toBe(false);
    expect(q<HTMLInputElement>("ups-taps-input")!.value).toBe("4096");
    expect(q<HTMLSelectElement>("ups-precision-select")!.disabled).toBe(false);
    expect(q<HTMLInputElement>("ups-stopband-input")!.disabled).toBe(true);
  });

  it("tartományhiba megjelenik R16-ként és nem küld; érvényes érték és előbeállítás helyes set_audio_opts-ot küld", async () => {
    const sendSpy = vi.spyOn(wsClient, "sendEngineMessage").mockImplementation(() => true);
    useSystemStore.setState((s) => ({
      audioOpts: { ...s.audioOpts, upsampleEngine: 1, upsamplePreset: 3, upsampleTaps: 4096 },
    }));

    await act(async () => {
      root.render(<RateTab readOnly={false} />);
    });
    await act(async () => {
      q<HTMLButtonElement>("btn-ups-advanced-toggle")!.click();
    });

    const input = q<HTMLInputElement>("ups-taps-input")!;
    // Hibás érték: 50 (< 100) -> hibaüzenet, nincs küldés
    await act(async () => {
      setInputValue(input, "50");
    });
    await act(async () => {
      input.dispatchEvent(new FocusEvent("focusout", { bubbles: true }));
    });
    expect(q("ups-taps-error")).not.toBeNull();
    expect(input.getAttribute("aria-invalid")).toBe("true");
    expect(sendSpy).not.toHaveBeenCalled();

    // Hibás érték: 50000 (> 30000) -> hibaüzenet, nincs küldés
    await act(async () => {
      setInputValue(input, "50000");
    });
    await act(async () => {
      input.dispatchEvent(new FocusEvent("focusout", { bubbles: true }));
    });
    expect(q("ups-taps-error")).not.toBeNull();
    expect(sendSpy).not.toHaveBeenCalled();

    // Érvényes érték: 2048 -> hiba eltűnik, set_audio_opts elmegy upsamplePreset=3, upsampleTaps=2048-cal
    await act(async () => {
      setInputValue(input, "2048");
    });
    await act(async () => {
      input.dispatchEvent(new FocusEvent("focusout", { bubbles: true }));
    });
    expect(q("ups-taps-error")).toBeNull();
    expect(sendSpy).toHaveBeenCalledTimes(1);
    const firstMsg = sendSpy.mock.calls[0][0] as { type: string; opts: Record<string, unknown> };
    expect(firstMsg.type).toBe("set_audio_opts");
    expect(firstMsg.opts.upsamplePreset).toBe(3);
    expect(firstMsg.opts.upsampleTaps).toBe(2048);

    // Gyári előbeállítás (4 = Referencia) visszaállítja upsampleTaps = 0-ra
    sendSpy.mockClear();
    await act(async () => {
      setSelectValue(q<HTMLSelectElement>("ups-preset-select")!, "4");
    });
    expect(sendSpy).toHaveBeenCalledTimes(1);
    const presetMsg = sendSpy.mock.calls[0][0] as { type: string; opts: Record<string, unknown> };
    expect(presetMsg.type).toBe("set_audio_opts");
    expect(presetMsg.opts.upsamplePreset).toBe(4);
    expect(presetMsg.opts.upsampleTaps).toBe(0);
    expect(useSystemStore.getState().audioOpts.upsampleTaps).toBe(0);
  });

  it("álló „Forrást követi” figyelmeztetés és gyorsgomb pontosan a feltétel szerint jelenik meg", async () => {
    const sendSpy = vi.spyOn(wsClient, "sendEngineMessage").mockImplementation(() => true);

    await act(async () => {
      root.render(<RateTab readOnly={false} />);
    });
    // caps.rate=true, rule=2, rateMode=system, exclusive=false -> MEGJELENIK
    expect(q("ups-follow-rate-warn")).not.toBeNull();
    expect(q<HTMLButtonElement>("btn-ups-switch-follow")!.disabled).toBe(false);

    // Kizárólagos módnál ELMARAD
    await act(async () => {
      useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, exclusive: true } }));
    });
    expect(q("ups-follow-rate-warn")).toBeNull();

    // Windows/macOS (caps.rate=false) esetén ELMARAD
    await act(async () => {
      useSystemStore.setState((s) => ({
        audioOpts: { ...s.audioOpts, exclusive: false },
        audioCaps: { ...s.audioCaps, rate: false },
      }));
    });
    expect(q("ups-follow-rate-warn")).toBeNull();

    // Kikapcsolt felmintavételezésnél (rule=0) ELMARAD
    await act(async () => {
      useSystemStore.setState((s) => ({
        audioOpts: { ...s.audioOpts, upsampleRule: 0 },
        audioCaps: { ...s.audioCaps, rate: true },
      }));
    });
    expect(q("ups-follow-rate-warn")).toBeNull();

    // Vissza aktívra, majd gyorsgomb kattintás -> rateMode: "follow"
    await act(async () => {
      useSystemStore.setState((s) => ({ audioOpts: { ...s.audioOpts, upsampleRule: 2, rateMode: "system" } }));
    });
    expect(q("ups-follow-rate-warn")).not.toBeNull();
    await act(async () => {
      q<HTMLButtonElement>("btn-ups-switch-follow")!.click();
    });
    expect(sendSpy).toHaveBeenCalledTimes(1);
    const msg = sendSpy.mock.calls[0][0] as { type: string; opts: Record<string, unknown> };
    expect(msg.type).toBe("set_audio_opts");
    expect(msg.opts.rateMode).toBe("follow");
    expect(q("ups-follow-rate-warn")).toBeNull();
  });

  it("readOnly módban a gyorsgomb tiltva, súgó kinyitható, OutputTab mutatja az ao.rateHint-et", async () => {
    await act(async () => {
      root.render(<RateTab readOnly={true} />);
    });
    expect(q<HTMLButtonElement>("btn-ups-switch-follow")!.disabled).toBe(true);
    expect(q("ups-help-panel")).toBeNull();
    await act(async () => {
      q<HTMLButtonElement>("btn-ups-help-toggle")!.click();
    });
    expect(q("ups-help-panel")).not.toBeNull();

    await act(async () => {
      root.render(<OutputTab readOnly={false} />);
    });
    expect(q("ao-rate-hint")).not.toBeNull();
    expect(q("ao-rate-hint")!.textContent).toContain("forrást követi");
  });
});
