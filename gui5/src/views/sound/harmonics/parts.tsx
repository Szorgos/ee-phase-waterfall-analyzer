import { ChevronDown, ChevronLeft } from "lucide-react";
import { useEffect, useId, useRef, useState, type ReactNode } from "react";
import { AnalogFeedModel } from "@/analog/analogFeed";
import { NumberField } from "@/components/NumberField";
import { sliderReset } from "@/components/sliderReset";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { HelpLink } from "@/help/HelpLink";
import type { HelpTopic } from "@/help/topics";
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

/** Csúszka felirattal és beírható számmal a jobb szélén; a kitöltés színe a fajtáé. Natív range: billentyűvel is állítható. */
export function HarmSlider({
  label,
  ariaLabel,
  mark,
  value,
  def,
  max,
  step = 1,
  onChange,
  testId,
  kind,
  children,
}: {
  label: string;
  ariaLabel?: string;
  mark?: ReactNode;
  value: number;
  /** Az alapérték (dupla kattintás); hangulathoz kötött értéknél a hangulaté. */
  def: number;
  max: number;
  step?: number;
  onChange: (v: number) => void;
  testId: string;
  /** `both`, `flat`: egysoros, színátmenetes fő csúszka (Felharmonikusok, Kompresszor). */
  kind?: "even" | "odd" | "both" | "flat";
  children?: ReactNode;
}) {
  const id = useId();
  const t = useT();
  const { num } = useNumbers();
  return (
    <div className="aq-harm-slider" data-kind={kind}>
      <div className="aq-harm-slider-head">
        <label htmlFor={id}>
          {mark}
          {label}
        </label>
        <span className="aq-harm-num">
          {/* A szám egy tizedesre kerekül, ahogy a mező ki is írja */}
          <NumberField
            decimalText
            min={0}
            max={max}
            step={step}
            value={value}
            format={(v) => num(v)}
            onChange={(v) => onChange(Math.round(v * 10) / 10)}
            aria-label={`${ariaLabel ?? label} (%)`}
            data-testid={`${testId}-num`}
          />
          <span aria-hidden="true">%</span>
        </span>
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
        {...sliderReset(t, `${num(def)}%`, () => onChange(def))}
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

/** Kinyitható kártya: „További beállítások (n)”. */
export function MoreCard({ n, testId, children }: { n: number; testId: string; children: ReactNode }) {
  const t = useT();
  const [open, setOpen] = useState(false);
  return (
    <section className="aq-harm-card">
      <button type="button" className="aq-harm-more" aria-expanded={open} onClick={() => setOpen(!open)} data-testid={testId}>
        {t("harm.more", { n })}
        <ChevronDown size={14} aria-hidden="true" data-open={open} />
      </button>
      {open && children}
    </section>
  );
}

/** Sávfülek nyíllal is lapozva; a panel azonosítója `<id>-panel`, a füleké `<id>-tab-<i>`. */
export function BandTabs({ id, label, names, off, value, onChange }: { id: string; label: string; names: readonly string[]; off: (i: number) => boolean; value: number; onChange: (i: number) => void }) {
  return (
    <div className="aq-harm-tabs" role="tablist" aria-label={label}>
      {names.map((name, i) => (
        <button
          key={i}
          type="button"
          role="tab"
          id={`${id}-tab-${i}`}
          aria-selected={i === value}
          aria-controls={`${id}-panel`}
          tabIndex={i === value ? 0 : -1}
          data-off={off(i)}
          onClick={() => onChange(i)}
          onKeyDown={(ev) => {
            const step = { ArrowRight: 1, ArrowLeft: -1 }[ev.key];
            if (!step) return;
            ev.preventDefault();
            const next = (i + (document.documentElement.dir === "rtl" ? -step : step) + names.length) % names.length;
            onChange(next);
            document.getElementById(`${id}-tab-${next}`)?.focus();
          }}
          data-testid={`${id}-${i}`}
        >
          {name}
        </button>
      ))}
    </div>
  );
}

/** Egy saját nézetű modul első kártyája: vissza a lánchoz, be/ki, a modul neve (másik színpadnál csak innen látszik), „Hallod”, azonos hangerő. */
export function ModuleHead({ mod, prefix, header, compare, onCompare, match, onMatch, hint }: {
  mod: "harmonics" | "compressor";
  prefix: string;
  header: boolean;
  compare: boolean;
  onCompare: (v: boolean) => void;
  match: boolean;
  onMatch: (v: boolean) => void;
  hint: string;
}) {
  const t = useT();
  const on = useDspStore((s) => s.modules[mod]);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const toggleModuleParams = useDspStore((s) => s.toggleModuleParams);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  return (
    <section className="aq-harm-card" aria-label={t(`mod.${mod}`)} data-testid={`panel-${mod}`}>
      {header && (
        <div className="aq-harm-row">
          <button type="button" className="aq-harm-back" onClick={() => toggleModuleParams(mod)} data-testid={`btn-${prefix}-back`}>
            <ChevronLeft size={14} aria-hidden="true" className="rtl:-scale-x-100" /> {t("chain.title")}
          </button>
          <LedSwitch on={on} label={t(`mod.${mod}`)} onChange={(v) => setModuleEnabled(mod, v)} testId={`${prefix}-power`} />
        </div>
      )}
      {header && <h2 className="aq-harm-name" data-testid={`${prefix}-name`}>{t(`mod.${mod}`)}</h2>}
      <div className="aq-harm-row">
        <span>{t("ab.hear")}</span>
        <SegmentedControl
          ariaLabel={t("ab.hear")}
          value={compare ? "original" : "processed"}
          disabled={offline || !on}
          onChange={(v) => onCompare(v === "original")}
          options={[
            { value: "processed", label: t("ab.processed"), testId: `${prefix}-ab-processed` },
            { value: "original", label: t("ab.original"), testId: `${prefix}-ab-original` },
          ]}
        />
      </div>
      <div className="aq-harm-row aq-harm-split">
        <h3>{t("harm.match")}</h3>
        <LedSwitch on={match} label={t("harm.match")} onChange={onMatch} testId={`${prefix}-match`} />
      </div>
      <p className="aq-harm-hint">{hint}</p>
    </section>
  );
}

/** Az oldalsó panel egy saját nézetű modulnál: önálló kártyák, „‹ DSP-lánc” vezet vissza a listához. */
export function ModuleInspector({ topic, testId, children }: { topic: HelpTopic; testId: string; children: ReactNode }) {
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const box = useRef<HTMLFieldSetElement | null>(null);
  // A lánclista görgetési helye nem marad meg: a modul panelje a tetejéről indul
  useEffect(() => {
    if (box.current?.parentElement) box.current.parentElement.scrollTop = 0;
  }, []);
  return (
    <>
      <fieldset ref={box} disabled={offline} className="aq-harm-insp" data-testid={testId}>
        {children}
      </fieldset>
      <HelpLink topic={topic} />
    </>
  );
}

/** „A csúcsok elérhetik a határt. Kapcsold be a Limitert.”, gombbal. */
export function ClipWarning({ testId }: { testId: string }) {
  const t = useT();
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  return (
    <span className="aq-harm-warn" role="status" data-testid={testId}>
      {t("harm.clip")}
      <button type="button" className="aq-btn aq-eq-ctl-sm" onClick={() => setModuleEnabled("limiter", true)} data-testid={`${testId}-limiter`}>
        {t("harm.clipBtn")}
      </button>
    </span>
  );
}
