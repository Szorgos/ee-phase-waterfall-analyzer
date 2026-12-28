import { useState } from "react";
import { ParamSlider } from "@/components/ParamControls";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { bandEdges, DEFAULT_HARMONICS, DEFAULT_XOVER, defaultPct, MAX_PCT, moodOf, moodPatch, moveXover, rebandPatch, strongestBand, TUBE_MISMATCH_PCT } from "@/dsp/harmonics";
import { useDspStore } from "@/store/dspStore";
import { bandKey, BandTabs, HarmSlider, kindKey, KindMark, LedSwitch, ModuleHead, ModuleInspector, MoreCard, ORDERS, useHarmonicsModel, useNumbers, useT } from "./parts";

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
  const def = defaultPct(p);
  const name = (i: number) => t(bandKey(p.bands, i));
  const range = b === 0 ? t("harm.below", { f: hz(e[1]!) }) : b === p.bands - 1 ? t("harm.above", { f: hz(e[b]!) }) : `${hz(e[b]!)} – ${hz(e[b + 1]!)}`;
  return (
    <section className="aq-harm-card" aria-label={t("harm.bands")}>
      <BandTabs id="harm-band" label={t("harm.bands")} names={Array.from({ length: p.bands }, (_, i) => name(i))} off={(i) => !p.on[i]} value={b} onChange={setPicked} />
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
            def={def[b]![k]!}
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
  const setBehaviour = useDspStore((s) => s.setHarmonicsBehaviour);
  return (
    <>
      <BandCard />
      <section className="aq-harm-card" aria-label={t("harm.behave")}>
        <h3>{t("harm.behave")}</h3>
        <div className="aq-harm-behave" role="group" aria-label={t("harm.behave")}>
          {(["dynEven", "dynLoud"] as const).map((id, v) => (
            <button key={id} type="button" aria-pressed={p.dynamics === v} onClick={() => setBehaviour(v as 0 | 1)} data-testid={`harm-${id}`}>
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
      <MoreCard n={3} testId="btn-harm-more">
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
            def={DEFAULT_XOVER[p.bands]![i]!}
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
          onClick={() => setHarmonics({ ...moodPatch("warmth"), amount: DEFAULT_HARMONICS.amount })}
          data-testid="btn-harm-reset"
        >
          {t("harm.reset")}
        </button>
        <p className="aq-harm-hint" data-testid="harm-peak-hint">{t("harm.peakHint")}</p>
      </MoreCard>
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
        <MoreCard n={1} testId="btn-harm-more">
          <div className="aq-harm-row">
            <span>{t("harm.mismatch")}</span>
            <SegmentedControl
              ariaLabel={t("harm.mismatch")}
              value={String(tube.mismatch)}
              onChange={(v) => setHarmonics({ tube: { mismatch: Number(v) } })}
              options={TUBE_MISMATCH_PCT.map((pct, i) => ({ value: String(i), label: `${pct}%`, testId: `harm-mismatch-${i}` }))}
            />
          </div>
        </MoreCard>
      )}
    </>
  );
}

/** A modul kártyái; a fejléc nélkül is használható (alsó panel részlete). */
export function HarmonicsCards({ header = true }: { header?: boolean }) {
  const t = useT();
  const p = useDspStore((s) => s.harmonics);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const setCompare = useDspStore((s) => s.setHarmonicsCompare);
  return (
    <>
      <ModuleHead
        mod="harmonics"
        prefix="harm"
        header={header}
        compare={p.compare}
        onCompare={setCompare}
        match={p.match}
        onMatch={(match) => setHarmonics({ match })}
        hint={t("harm.matchHint")}
      />
      <div className="aq-harm-rest">{p.mode === 0 ? <MoodCards /> : <TubeCards />}</div>
    </>
  );
}

/** Az oldalsó panel a kijelölt Felharmonikusoknál. */
export function HarmonicsInspector() {
  return (
    <ModuleInspector topic="module.harmonics" testId="harmonics-inspector">
      <HarmonicsCards />
    </ModuleInspector>
  );
}
