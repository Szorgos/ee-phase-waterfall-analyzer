import { Card } from "@/components/ui/Card";
import { COMP_PRESETS, compDefaults, compHasEffect, compPresetOf, compPresetPatch, type CompPresetId } from "@/dsp/compressor";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { QuietNotice } from "../QuietNotice";
import { ClipWarning, HarmSlider, useClipping, useNumbers, useT } from "../harmonics/parts";
import { TimeStage } from "./TimeStage";

/** Kis jelkép egy módhoz: halványan az eredeti hullámzás, fölötte a kiegyenlített; `flat`: mennyire simít (0 … 1). */
function MiniWave({ flat }: { flat: number }) {
  const wave = (k: number) => {
    const a = 9 * k;
    return `M2 ${13 + a * 0.5}C10 ${13 + a} 14 ${13 + a} 20 13S32 ${13 - a * 1.1} 40 ${13 - a * 0.2}S50 ${13 + a * 0.5} 54 13`;
  };
  return (
    <svg className="aq-comp-mini" viewBox="0 0 56 26" aria-hidden="true">
      <path d={wave(1)} data-kind="in" />
      <path d={wave(1 - flat)} data-kind="out" />
    </svg>
  );
}

function Presets() {
  const t = useT();
  const p = useDspStore((s) => s.compressor);
  const on = useDspStore((s) => s.modules.compressor);
  const setCompressor = useDspStore((s) => s.setCompressor);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const cur = compPresetOf(p);
  const pick = (id: CompPresetId) => {
    setCompressor(compPresetPatch(id));
    if (!on) setModuleEnabled("compressor", true);
  };
  return (
    <>
      <HarmSlider label={t("comp.amount")} value={p.amount} def={compDefaults(p).amount} max={100} kind="flat" onChange={(amount) => setCompressor({ amount })} testId="comp-amount" />
      <div className="aq-harm-moods" role="group" aria-label={t("comp.modes")}>
        {COMP_PRESETS.map((m) => (
          <button key={m.id} type="button" aria-pressed={cur === m.id} onClick={() => pick(m.id)} data-testid={`comp-preset-${m.id}`}>
            <strong>{t(`comp.p.${m.id}`)}</strong>
            <MiniWave flat={m.amount / 100} />
            <span>{t(`comp.p.${m.id}D`)}</span>
          </button>
        ))}
        <div className="aq-harm-own" data-active={cur === null} aria-current={cur === null ? "true" : undefined} data-testid="comp-preset-own">
          <strong>{t("harm.m.own")}</strong>
          <MiniWave flat={p.amount / 100} />
          <span>{t("harm.m.ownD")}</span>
        </div>
      </div>
    </>
  );
}

/** A Kompresszor a Hangzás színpadán: fölül a gördülő időkép, alatta a mérték és a kész módok. */
export function CompressorStage() {
  const t = useT();
  const { num } = useNumbers();
  const p = useDspStore((s) => s.compressor);
  const on = useDspStore((s) => s.modules.compressor);
  const limiter = useDspStore((s) => s.modules.limiter);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const warn = useClipping() && on && compHasEffect(p) && !limiter;
  return (
    <div className="aq-harm" data-testid="compressor-stage">
      <Card as="section" className="aq-harm-card aq-harm-top" aria-label={t("mod.compressor")}>
        <header className="aq-harm-head">
          <h2>{t("mod.compressor")}</h2>
          <p className="aq-comp-lead">{t("comp.lead")}</p>
          <span className="aq-harm-legend">
            <span>
              <i className="aq-comp-mark" data-dir="1" aria-hidden="true" /> {t("comp.up")}
            </span>
            <span>
              <i className="aq-comp-mark" data-dir="-1" aria-hidden="true" /> {t("comp.down")}
            </span>
          </span>
        </header>
        <div className="aq-harm-view">
          <TimeStage />
          <QuietNotice place="over" />
        </div>
        <footer className="aq-harm-foot">
          {warn ? <ClipWarning testId="comp-clip" /> : <span>{t("comp.note")}</span>}
          {on && <span data-testid="comp-latency">{t("harm.latency", { ms: num(0) })}</span>}
        </footer>
      </Card>
      <Card as="section" className="aq-harm-card" aria-label={t("comp.modes")}>
        <fieldset disabled={offline} className="aq-harm-fieldset">
          <Presets />
        </fieldset>
      </Card>
    </div>
  );
}
