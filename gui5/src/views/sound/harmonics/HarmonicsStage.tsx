import { CircleHelp } from "lucide-react";
import { useState } from "react";
import { Card } from "@/components/ui/Card";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { DEFAULT_HARMONICS, easedNow, EVEN_AMOUNT, hasEffect, MAX_PCT, MOODS, moodOf, moodPatch, tubeLimit, type MoodId } from "@/dsp/harmonics";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { QuietNotice } from "../QuietNotice";
import { About } from "./About";
import { MoodStage } from "./MoodStage";
import { ClipWarning, HarmSlider, KindLegend, useClipping, useNumbers, useT } from "./parts";
import { TubeStage } from "./TubeStage";

const MOOD_PAGES = ["a1", "a2", "a3", "a4"] as const;
const TUBE_PAGES = ["t1", "t2", "t3"] as const;

/** Apró kép egy hangulat négy sávjáról: a páros és a páratlan rész aránya. */
function MiniBars({ pct }: { pct: readonly (readonly number[])[] }) {
  return (
    <span className="aq-harm-mini" aria-hidden="true">
      {pct.slice(0, 4).map((r, b) => {
        const share = (a: number, c: number) => Math.min(1, (r[a]! / MAX_PCT[a]! + r[c]! / MAX_PCT[c]!) / 1.1);
        return (
          <span key={b}>
            <i data-kind="even" style={{ height: `${8 + 92 * share(0, 2)}%` }} />
            <i data-kind="odd" style={{ height: `${8 + 92 * share(1, 3)}%` }} />
          </span>
        );
      })}
    </span>
  );
}

function Moods() {
  const t = useT();
  const p = useDspStore((s) => s.harmonics);
  const on = useDspStore((s) => s.modules.harmonics);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setBehaviour = useDspStore((s) => s.setHarmonicsBehaviour);
  const eased = useDspStore((s) => (easedNow(s.harmonics, s.harmonicsEased, s.presetsDoc.active) ? s.harmonicsEased : null));
  const mood = moodOf(p);
  const pick = (id: MoodId) => {
    // Az Egyenletes miatt levitt mérték a hangulattal visszaáll: a hangulat a saját viselkedését hozza
    const amount = p.amount === 0 ? 100 : (eased?.from ?? p.amount);
    setHarmonics({ ...moodPatch(id), ...(amount !== p.amount ? { amount } : {}) });
    if (!on) setModuleEnabled("harmonics", true);
  };
  return (
    <>
      <HarmSlider
        label={t("harm.amount")}
        value={p.amount}
        def={DEFAULT_HARMONICS.amount}
        max={100}
        kind="both"
        onChange={(amount) => setHarmonics({ amount })}
        testId="harm-amount"
      />
      {/* Az átállás ott látszik, ahol az érték megváltozott; a panel gombja ilyenkor a képernyőn kívül is lehet */}
      <div role="status" className="aq-harm-eased">
        {eased && (
          <>
            <p className="aq-harm-hint" data-testid="harm-eased">{t("harm.eased", { from: Math.round(eased.from), to: EVEN_AMOUNT })}</p>
            <button type="button" className="aq-btn aq-eq-ctl-sm" onClick={() => setBehaviour(1)} data-testid="btn-harm-eased-undo">
              {t("la.undo")}
            </button>
          </>
        )}
      </div>
      <div className="aq-harm-moods" role="group" aria-label={t("harm.tabMoods")}>
        {MOODS.map((m) => (
          <button key={m.id} type="button" aria-pressed={mood === m.id} onClick={() => pick(m.id)} data-testid={`harm-mood-${m.id}`}>
            <strong>{t(`harm.m.${m.id}`)}</strong>
            <MiniBars pct={m.pct} />
            <span>{t(`harm.m.${m.id}D`)}</span>
          </button>
        ))}
        <div className="aq-harm-own" data-active={mood === null} aria-current={mood === null ? "true" : undefined} data-testid="harm-mood-own">
          <strong>{t("harm.m.own")}</strong>
          <MiniBars pct={p.pct} />
          <span>{t("harm.m.ownD")}</span>
        </div>
      </div>
    </>
  );
}

function Topologies() {
  const t = useT();
  const tube = useDspStore((s) => s.harmonics.tube);
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  return (
    <>
      <div className="aq-harm-choice" role="group" aria-label={t("harm.tabTube")}>
        {(["single", "pp"] as const).map((id, topology) => (
          <button
            key={id}
            type="button"
            aria-pressed={tube.topology === topology}
            data-kind={topology === 0 ? "even" : "odd"}
            onClick={() => setHarmonics({ tube: { topology } })}
            data-testid={`harm-tube-${id}`}
          >
            <span>
              <strong>{t(`harm.${id}`)}</strong>
              <span>{t(`harm.${id}D`)}</span>
            </span>
            <svg viewBox="0 0 60 30" aria-hidden="true">
              <path d={topology === 0 ? "M6 26Q28 10 54 5" : "M6 27C20 25 24 15 30 15S40 5 54 3"} />
            </svg>
          </button>
        ))}
      </div>
      <HarmSlider label={t("harm.drive")} value={tube.drive} def={DEFAULT_HARMONICS.tube.drive} max={100} kind="odd" onChange={(drive) => setHarmonics({ tube: { drive } })} testId="harm-drive">
        <div className="aq-harm-scale" style={{ gridTemplateColumns: `${tubeLimit(tube.topology)}% 1fr` }}>
          <span>{t("harm.realistic")}</span>
          <span data-over="true">{t("harm.stronger")}</span>
        </div>
      </HarmSlider>
    </>
  );
}

/** A Felharmonikusok a Hangzás színpadán: fölül a kép, alatta a választás. A két kártya a színpad közös rácsában áll. */
export function HarmonicsStage() {
  const t = useT();
  const p = useDspStore((s) => s.harmonics);
  const on = useDspStore((s) => s.modules.harmonics);
  const limiter = useDspStore((s) => s.modules.limiter);
  const latency = useDspStore((s) => s.harmonicsLatencyMs);
  const { num } = useNumbers();
  const setHarmonics = useDspStore((s) => s.setHarmonics);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const clipping = useClipping();
  const [about, setAbout] = useState(false);
  const tube = p.mode !== 0;
  const warn = clipping && on && hasEffect(p) && !limiter;
  return (
    <div className="aq-harm" data-testid="harmonics-stage" data-mode={tube ? "tube" : "moods"}>
      <Card as="section" className="aq-harm-card aq-harm-top" aria-label={t("mod.harmonics")}>
        <header className="aq-harm-head">
          <h2>{t("mod.harmonics")}</h2>
          <SegmentedControl
            ariaLabel={t("harm.modeLabel")}
            value={tube ? "tube" : "moods"}
            disabled={offline}
            onChange={(v) => {
              setAbout(false);
              setHarmonics({ mode: v === "tube" ? 1 : 0 });
            }}
            options={[
              { value: "moods", label: t("harm.tabMoods"), testId: "harm-mode-moods" },
              { value: "tube", label: t("harm.tabTube"), testId: "harm-mode-tube" },
            ]}
          />
          <button type="button" className="aq-btn aq-eq-ctl-sm" aria-expanded={about} onClick={() => setAbout(!about)} data-testid="btn-harm-about">
            <CircleHelp size={13} aria-hidden="true" /> {t("harm.about")}
          </button>
          <KindLegend />
        </header>
        <div className="aq-harm-view">
          {about ? <About key={String(tube)} pages={tube ? TUBE_PAGES : MOOD_PAGES} onClose={() => setAbout(false)} /> : tube ? <TubeStage /> : <MoodStage />}
          <QuietNotice place="over" />
        </div>
        <footer className="aq-harm-foot">
          {warn ? (
            <ClipWarning testId="harm-clip" />
          ) : (
            <span>{t(tube ? "harm.tubeNote" : "harm.caption")}</span>
          )}
          {latency !== null && <span data-testid="harm-latency">{t("harm.latency", { ms: num(latency, true) })}</span>}
        </footer>
      </Card>
      <Card as="section" className="aq-harm-card" aria-label={t(tube ? "harm.tabTube" : "harm.tabMoods")}>
        <fieldset disabled={offline} className="aq-harm-fieldset">
          {tube ? <Topologies /> : <Moods />}
        </fieldset>
      </Card>
    </div>
  );
}
