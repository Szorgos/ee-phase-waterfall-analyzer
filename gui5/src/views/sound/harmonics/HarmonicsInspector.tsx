import { ChevronDown, ChevronLeft } from "lucide-react";
import { useEffect, useRef, useState, type ReactNode } from "react";
import { ParamSlider } from "@/components/ParamControls";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { bandEdges, DEFAULT_HARMONICS, MAX_PCT, moodOf, moodPatch, moveXover, rebandPatch, strongestBand, TUBE_MISMATCH_PCT } from "@/dsp/harmonics";
import { HelpLink } from "@/help/HelpLink";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { bandKey, HarmSlider, kindKey, KindMark, LedSwitch, ORDERS, useHarmonicsModel, useNumbers, useT } from "./parts";

/** Kinyitható kártya: „További beállítások (n)”. */
function More({ n, children }: { n: number; children: ReactNode }) {
  const t = useT();
  const [open, setOpen] = useState(false);
  return (
    <section className="aq-harm-card">
      <button type="button" className="aq-harm-more" aria-expanded={open} onClick={() => setOpen(!open)} data-testid="btn-harm-more">
        {t("harm.more", { n })}
        <ChevronDown size={14} aria-hidden="true" data-open={open} />
      </button>
      {open && children}
    </section>
  );
}

function BandCard() {
  const t = useT();
  const p = useDspStore((s) => s.harmonics);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const { hz } = useNumbers();
  const mood = moodOf(p);
  // Új hangulatnál a legtöbbet hozzáadó sáv nyílik ki; a kézzel választott sáv a következő hangulatig marad
  const [sel, setSel] = useState(() => ({ mood, band: strongestBand(p) }));
  if (mood && mood !== sel.mood) setSel({ mood, band: strongestBand(p) });
  const setPicked = (band: number) => setSel((s) => ({ ...s, band }));
  const b = Math.min(sel.band, p.bands - 1);
  const e = bandEdges(p);
  const name = (i: number) => t(bandKey(p.bands, i));
  const range = b === 0 ? t("harm.below", { f: hz(e[1]!) }) : b === p.bands - 1 ? t("harm.above", { f: hz(e[b]!) }) : `${hz(e[b]!)} – ${hz(e[b + 1]!)}`;
  return (
    <section className="aq-harm-card" aria-label={t("harm.bands")}>
      <div className="aq-harm-tabs" role="tablist" aria-label={t("harm.bands")}>
        {Array.from({ length: p.bands }, (_, i) => (
          <button
            key={i}
            type="button"
            role="tab"
            id={`harm-band-tab-${i}`}
            aria-selected={i === b}
            aria-controls="harm-band-panel"
            tabIndex={i === b ? 0 : -1}
            data-off={!p.on[i]}
            onClick={() => setPicked(i)}
            onKeyDown={(ev) => {
              const step = { ArrowRight: 1, ArrowLeft: -1 }[ev.key];
              if (!step) return;
              ev.preventDefault();
              const dir = document.documentElement.dir === "rtl" ? -step : step;
              const next = (i + dir + p.bands) % p.bands;
              setPicked(next);
              document.getElementById(`harm-band-tab-${next}`)?.focus();
            }}
            data-testid={`harm-band-${i}`}
          >
            {name(i)}
          </button>
        ))}
      </div>
      <div id="harm-band-panel" role="tabpanel" aria-labelledby={`harm-band-tab-${b}`} className="aq-harm-band-panel">
        <div className="aq-harm-row">
          <span className="aq-harm-range">{range}</span>
          <button
            type="button"
            className="aq-btn aq-eq-ctl-sm"
            aria-pressed={p.solo === b + 1}
            onClick={() => setHarmonics({ solo: p.solo === b + 1 ? 0 : b + 1 })}
            data-testid="btn-harm-solo"
          >
            {t("harm.solo")}
          </button>
          <LedSwitch on={p.on[b]!} label={name(b)} onChange={(v) => setHarmonics({ on: p.on.map((x, i) => (i === b ? v : x)) })} testId="harm-band-on" />
        </div>
        {ORDERS.map((o, k) => (
          <HarmSlider
            key={o.k}
            label={`${t(o.key)} · ${t(kindKey(o.even))}`}
            ariaLabel={`${name(b)}: ${t(o.key)}, ${t(kindKey(o.even))}`}
            mark={<KindMark even={o.even} />}
            kind={o.even ? "even" : "odd"}
            value={p.pct[b]![k]!}
            max={MAX_PCT[k]!}
            step={0.5}
            onChange={(v) => setHarmonics({ pct: p.pct.map((r, i) => (i === b ? r.map((x, j) => (j === k ? v : x)) : r)) })}
            testId={`harm-pct-${o.k}`}
          />
        ))}
      </div>
    </section>
  );
}

function MoodCards() {
  const t = useT();
  const p = useDspStore((s) => s.harmonics);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  return (
    <>
      <BandCard />
      <section className="aq-harm-card" aria-label={t("harm.behave")}>
        <h3>{t("harm.behave")}</h3>
        <div className="aq-harm-behave" role="group" aria-label={t("harm.behave")}>
          {(["dynEven", "dynLoud"] as const).map((id, v) => (
            <button key={id} type="button" aria-pressed={p.dynamics === v} onClick={() => setHarmonics({ dynamics: v })} data-testid={`harm-${id}`}>
              <svg viewBox="0 0 40 20" aria-hidden="true">
                <path d={v === 0 ? "M2 10H38" : "M2 17Q26 16 38 3"} />
              </svg>
              <span>
                <strong>{t(`harm.${id}`)}</strong>
                <span>{t(`harm.${id}D`)}</span>
              </span>
            </button>
          ))}
        </div>
      </section>
      <More n={3}>
        <div className="aq-harm-row">
          <span>{t("harm.bandCount")}</span>
          <SegmentedControl
            ariaLabel={t("harm.bandCount")}
            value={String(p.bands)}
            onChange={(v) => setHarmonics(rebandPatch(p, Number(v)))}
            options={["3", "4", "5"].map((v) => ({ value: v, label: v, testId: `harm-bands-${v}` }))}
          />
        </div>
        {p.xover.slice(0, p.bands - 1).map((f, i) => (
          <ParamSlider
            key={i}
            label={t("harm.xoverBetween", { a: t(bandKey(p.bands, i)), b: t(bandKey(p.bands, i + 1)) })}
            value={Math.round(f)}
            min={40}
            max={14000}
            step={1}
            unit="Hz"
            onChange={(hz) => setHarmonics({ xover: moveXover(p, i, hz) })}
            testId={`input-harm-xover-${i}`}
          />
        ))}
        <button
          type="button"
          className="aq-btn"
          onClick={() => setHarmonics({ ...moodPatch("warmth"), amount: DEFAULT_HARMONICS.amount, dynamics: DEFAULT_HARMONICS.dynamics })}
          data-testid="btn-harm-reset"
        >
          {t("harm.reset")}
        </button>
      </More>
    </>
  );
}

function TubeCards() {
  const t = useT();
  const tube = useDspStore((s) => s.harmonics.tube);
  const load = useDspStore((s) => s.harmonicsModel?.load ?? null);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  useHarmonicsModel();
  const x = (f: number) => (Math.log(f / 20) / Math.log(1000)) * 200;
  return (
    <>
      <section className="aq-harm-card" aria-label={t("harm.load")}>
        <div className="aq-harm-row">
          <h3>{t("harm.load")}</h3>
          <LedSwitch on={tube.load > 0} label={t("harm.load")} onChange={(v) => setHarmonics({ tube: { load: v ? 2 : 0 } })} testId="harm-load" />
        </div>
        {tube.load > 0 && (
          <>
            <SegmentedControl
              ariaLabel={t("harm.load")}
              value={String(tube.load)}
              onChange={(v) => setHarmonics({ tube: { load: Number(v) } })}
              options={["harm.loadLow", "harm.loadMid", "harm.loadHigh"].map((k, i) => ({ value: String(i + 1), label: t(k), testId: `harm-load-${i + 1}` }))}
            />
            {load && (
              <svg className="aq-harm-load" viewBox="0 0 200 50" preserveAspectRatio="none" role="img" aria-label={t("harm.loadCurve")} data-testid="harm-load-curve">
                <path className="aq-harm-grid" d="M0 30H200" />
                <path className="aq-harm-line" d={`M${load.freq.map((f, i) => `${x(f)} ${30 - load.db[i]! * 9}`).join("L")}`} />
              </svg>
            )}
          </>
        )}
        <p className="aq-harm-hint">{t("harm.loadHint")}</p>
      </section>
      {tube.topology === 1 && (
        <More n={1}>
          <div className="aq-harm-row">
            <span>{t("harm.mismatch")}</span>
            <SegmentedControl
              ariaLabel={t("harm.mismatch")}
              value={String(tube.mismatch)}
              onChange={(v) => setHarmonics({ tube: { mismatch: Number(v) } })}
              options={TUBE_MISMATCH_PCT.map((pct, i) => ({ value: String(i), label: `${pct}%`, testId: `harm-mismatch-${i}` }))}
            />
          </div>
        </More>
      )}
    </>
  );
}

/** A modul kártyái; a fejléc nélkül is használható (alsó panel részlete). */
export function HarmonicsCards({ header = true }: { header?: boolean }) {
  const t = useT();
  const on = useDspStore((s) => s.modules.harmonics);
  const p = useDspStore((s) => s.harmonics);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const setCompare = useDspStore((s) => s.setHarmonicsCompare);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const toggleModuleParams = useDspStore((s) => s.toggleModuleParams);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  return (
    <>
      <section className="aq-harm-card" aria-label={t("mod.harmonics")} data-testid="panel-harmonics">
        {header && (
          <div className="aq-harm-row">
            <button type="button" className="aq-harm-back" onClick={() => toggleModuleParams("harmonics")} data-testid="btn-harm-back">
              <ChevronLeft size={14} aria-hidden="true" className="rtl:-scale-x-100" /> {t("chain.title")}
            </button>
            <LedSwitch on={on} label={t("mod.harmonics")} onChange={(v) => setModuleEnabled("harmonics", v)} testId="harm-power" />
          </div>
        )}
        <div className="aq-harm-row">
          <span>{t("ab.hear")}</span>
          <SegmentedControl
            ariaLabel={t("ab.hear")}
            value={p.compare ? "original" : "processed"}
            disabled={offline || !on}
            onChange={(v) => setCompare(v === "original")}
            options={[
              { value: "processed", label: t("ab.processed"), testId: "harm-ab-processed" },
              { value: "original", label: t("ab.original"), testId: "harm-ab-original" },
            ]}
          />
        </div>
        <div className="aq-harm-row aq-harm-split">
          <h3>{t("harm.match")}</h3>
          <LedSwitch on={p.match} label={t("harm.match")} onChange={(match) => setHarmonics({ match })} testId="harm-match" />
        </div>
        <p className="aq-harm-hint">{t("harm.matchHint")}</p>
      </section>
      <div className="aq-harm-rest">{p.mode === 0 ? <MoodCards /> : <TubeCards />}</div>
    </>
  );
}

/** Az oldalsó panel a kijelölt modulnál: önálló kártyák, „‹ DSP-lánc” vezet vissza a listához. */
export function HarmonicsInspector() {
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const box = useRef<HTMLFieldSetElement | null>(null);
  // A lánclista görgetési helye nem marad meg: a modul panelje a tetejéről indul
  useEffect(() => {
    if (box.current?.parentElement) box.current.parentElement.scrollTop = 0;
  }, []);
  return (
    <>
      <fieldset ref={box} disabled={offline} className="aq-harm-insp" data-testid="harmonics-inspector">
        <HarmonicsCards />
      </fieldset>
      <HelpLink topic="module.harmonics" />
    </>
  );
}
