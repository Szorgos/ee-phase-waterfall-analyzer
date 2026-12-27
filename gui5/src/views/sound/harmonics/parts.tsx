import { useEffect, useId, useState, type ReactNode } from "react";
import { AnalogFeedModel } from "@/analog/analogFeed";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { HarmonicsLive } from "@/dsp/harmonics";
import { getLastSpectrum, sendEngineMessage, subscribeSpectrum } from "@/ws/session";

export type T = (key: string, vars?: Record<string, string | number>) => string;

export function useT(): T {
  const lang = useAppStore((s) => s.lang);
  return (key, vars) => translate(lang, key, vars);
}

/** A 2.–5. felharmonikus feliratkulcsa, és hogy páros-e. */
export const ORDERS = [
  { k: 2, key: "harm.h2", even: true },
  { k: 3, key: "harm.h3", even: false },
  { k: 4, key: "harm.h4", even: true },
  { k: 5, key: "harm.h5", even: false },
] as const;

export const kindKey = (even: boolean) => (even ? "harm.even" : "harm.odd");

const BAND_KEYS: Readonly<Record<number, readonly string[]>> = {
  3: ["harm.bLow", "harm.bMid", "harm.bHigh"],
  4: ["harm.bLow", "harm.bLowMid", "harm.bHighMid", "harm.bHigh"],
  5: ["harm.bLow", "harm.bLowMid", "harm.bMid", "harm.bPresence", "harm.bHigh"],
};
export const bandKey = (bands: number, b: number) => (BAND_KEYS[bands] ?? BAND_KEYS[4]!)[b] ?? "harm.bHigh";

/** Számok a felület nyelvének tizedesjelével: `num` legfeljebb egy (vagy `fixed`: pontosan egy) tizedes, `hz` „825 Hz” / „1,6 kHz”. */
export function useNumbers() {
  const lang = useAppStore((s) => s.lang);
  const num = (v: number, fixed = false) => v.toLocaleString(lang, { minimumFractionDigits: fixed ? 1 : 0, maximumFractionDigits: 1 });
  const hz = (f: number) => (f >= 1000 ? `${num(f >= 9950 ? Math.round(f / 1000) : f / 1000)} kHz` : `${Math.round(f)} Hz`);
  return { num, hz };
}

/** Jel a szín mellé: a párosé kör, a páratlané rombusz. */
export function KindMark({ even }: { even: boolean }) {
  return <i className="aq-harm-mark" data-kind={even ? "even" : "odd"} aria-hidden="true" />;
}

export function KindLegend() {
  const t = useT();
  return (
    <span className="aq-harm-legend" data-testid="harm-legend">
      <span>
        <KindMark even /> {t("harm.legEven")}
      </span>
      <span>
        <KindMark even={false} /> {t("harm.legOdd")}
      </span>
    </span>
  );
}

/** A futó végfok-modell élő értékei; `null`: nem az fut, vagy 0,5 s óta nem jött adat. */
export function useHarmonicsLive(): HarmonicsLive | null {
  const [live, setLive] = useState<HarmonicsLive | null>(() => getLastSpectrum()?.hx ?? null);
  useEffect(() => {
    let timer: ReturnType<typeof setTimeout> | null = null;
    const unsub = subscribeSpectrum((m) => {
      const next = m.hx && Array.isArray(m.hx.db) && m.hx.db.length === 4 ? m.hx : null;
      setLive((prev) => (prev && next && prev.in === next.in && prev.db.every((v, i) => v === next.db[i]) ? prev : next));
      if (timer) clearTimeout(timer);
      timer = setTimeout(() => setLive(null), 500);
    });
    return () => {
      unsub();
      if (timer) clearTimeout(timer);
    };
  }, []);
  return live;
}

/** A meglévő túlvezérlés-jelzés (0 dBFS, 1,5 s-ig tartva), ugyanabból a modellből, mint a szintmérőé. */
export function useClipping(): boolean {
  const [clip, setClip] = useState(false);
  useEffect(() => {
    const model = new AnalogFeedModel();
    return subscribeSpectrum((m) => {
      const now = performance.now();
      model.ingestSpectrum(m, now);
      const lv = model.levelsAt(now);
      setClip(lv.clipL || lv.clipR);
    });
  }, []);
  return clip;
}

/** A jelleggörbe lekérése a motortól, valahányszor a beállítása változik (saját vagy más kliens módosításakor is). */
export function useHarmonicsModel(): void {
  const online = useAppStore((s) => s.connectionPhase === "connected");
  const tube = useDspStore((s) => s.harmonics.tube);
  const zone = useDspStore((s) => s.editZone);
  useEffect(() => {
    if (online) sendEngineMessage({ type: "get_harmonics_model" });
  }, [online, zone, tube.topology, tube.drive, tube.mismatch, tube.load]);
}

/** Csúszka felirattal és értékkel a jobb szélén; a kitöltés színe a fajtáé. Natív range: billentyűvel is állítható. */
export function HarmSlider({
  label,
  ariaLabel,
  mark,
  value,
  max,
  step = 1,
  onChange,
  testId,
  kind,
  children,
}: {
  label: ReactNode;
  ariaLabel?: string;
  mark?: ReactNode;
  value: number;
  max: number;
  step?: number;
  onChange: (v: number) => void;
  testId: string;
  kind?: "even" | "odd" | "both";
  children?: ReactNode;
}) {
  const id = useId();
  const { num } = useNumbers();
  return (
    <div className="aq-harm-slider" data-kind={kind}>
      <div className="aq-harm-slider-head">
        <label htmlFor={id}>
          {mark}
          {label}
        </label>
        <output htmlFor={id} data-testid={`${testId}-value`}>
          {num(value)}%
        </output>
      </div>
      <input
        id={id}
        type="range"
        className="aq-range"
        min={0}
        max={max}
        step={step}
        value={value}
        aria-label={ariaLabel}
        aria-valuetext={`${num(value)}%`}
        onChange={(e) => onChange(Number(e.target.value))}
        data-testid={testId}
      />
      {children}
    </div>
  );
}

/** BE / KI kapcsoló, a DSP-láncéval azonos megjelenéssel. */
export function LedSwitch({ on, label, onChange, testId }: { on: boolean; label: string; onChange: (on: boolean) => void; testId: string }) {
  const t = useT();
  return (
    <button
      type="button"
      role="switch"
      aria-checked={on}
      aria-label={`${label} – ${t(on ? "mod.on" : "mod.off")}`}
      className="aq-led-switch"
      onClick={() => onChange(!on)}
      data-testid={testId}
    >
      <span className="aq-led-dot" aria-hidden="true" />
      <span>{t(on ? "mod.btnOn" : "mod.btnOff")}</span>
    </button>
  );
}
