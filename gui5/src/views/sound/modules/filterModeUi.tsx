import { useEffect } from "react";
import { useSystemStore } from "@/store/systemStore";
import { sendEngineMessage } from "@/ws/session";

/** A Mono és a Mélyvágás paneljének közös részei: szűrőmód, futó mód és késleltetés. */
export const MODE_IIR = 0;
export const MODE_FIR = 1;

/**
 * A motor a `set_mono` után a küldőnek nem küld új állapotot, ezért a futó módot és a késleltetést a panel kéri le
 * (`get_state`): egyszer a változás után, amíg nincs adat 2 s-onként, FIR mellett 10 s-onként (a menet közbeni
 * FIR-leállás észlelése).
 * Lenyomott egérgomb (húzás) közben nem kér, hogy a válasz ne írja felül a félkész állítást.
 */
export function useRuntimeRefresh(needed: boolean, unknown: boolean, fir: boolean, settings: string) {
  useEffect(() => {
    if (!needed) return;
    let pressed = false;
    const down = () => (pressed = true);
    const up = () => (pressed = false);
    window.addEventListener("pointerdown", down);
    window.addEventListener("pointerup", up);
    window.addEventListener("pointercancel", up);
    const request = () => {
      if (!pressed) sendEngineMessage({ type: "get_state" });
    };
    const first = setTimeout(request, 600);
    const repeat = unknown || fir ? setInterval(request, unknown ? 2000 : 10000) : undefined;
    return () => {
      clearTimeout(first);
      clearInterval(repeat);
      window.removeEventListener("pointerdown", down);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", up);
    };
  }, [needed, unknown, fir, settings]);
}

/** 384 kHz fölött (vagy tehermentesítéskor) a DSP kimarad, a szűrő nem dolgozik. */
export function useDspRateBypassed(): boolean {
  return useSystemStore(
    (s) => (s.lastStatus?.sr ?? 0) > 384000 || Boolean(s.lastStatus?.loadAdvisor?.dspBypassed)
  );
}

export type T = (key: string, vars?: Record<string, string | number>) => string;

export function ModeSelect({ t, value, onChange, testId }: { t: T; value: number; onChange: (m: number) => void; testId: string }) {
  return (
    <div className="flex flex-col gap-1">
      <span className="text-[12px] text-ink-muted leading-tight">{t("mono.mode")}</span>
      <div className="aq-seg" role="group" aria-label={t("mono.mode")} data-testid={testId}>
        {[MODE_IIR, MODE_FIR].map((m) => (
          <button
            key={m}
            type="button"
            aria-pressed={value === m}
            onClick={() => onChange(m)}
            data-testid={`${testId}-${m === MODE_FIR ? "fir" : "iir"}`}
          >
            {t(m === MODE_FIR ? "mono.modeFir" : "mono.modeIir")}
          </button>
        ))}
      </div>
    </div>
  );
}

/** A ténylegesen futó mód és késleltetés. `active` / `latencyMs` hiányzik: a motor még nem jelentette. */
export function RunningStatus({
  t,
  selected,
  active,
  latencyMs,
  bypassed,
  testId,
}: {
  t: T;
  selected: number;
  active: number | undefined;
  latencyMs: number | undefined;
  bypassed: boolean;
  testId: string;
}) {
  let text: string;
  let warn = "";
  if (bypassed) {
    text = t("mono.rateBypass");
  } else if (active === undefined || latencyMs === undefined) {
    text = t("mono.waiting");
  } else {
    text = t("mono.running", {
      mode: t(active === MODE_FIR ? "mono.modeFir" : "mono.modeIir"),
      ms: Math.round(latencyMs),
    });
    // Átvett beállításnál FIR helyett IIR akkor fut, ha a FIR-példány nem indult el vagy leállt (nem CPU-terhelés miatt)
    if (selected === MODE_FIR && active === MODE_IIR) warn = t("mono.firFallback");
    else if (selected !== active) warn = t("mono.runningDiffers");
  }
  return (
    <div className="flex flex-col gap-1 text-[11px] leading-snug" role="status" data-testid={testId}>
      <p className="m-0 tabular-nums text-ink-muted">{text}</p>
      {warn && <p className="m-0 font-medium text-ink">{warn}</p>}
      {!bypassed && !!latencyMs && <p className="m-0 text-ink-subtle">{t("mono.latencyVideoHint")}</p>}
    </div>
  );
}
