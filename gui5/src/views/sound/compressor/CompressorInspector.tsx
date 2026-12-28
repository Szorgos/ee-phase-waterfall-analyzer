import { useEffect, useState } from "react";
import { ParamSlider } from "@/components/ParamControls";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { compBandsPatch, compDefaults, readCompressorLive, type CompressorLive } from "@/dsp/compressor";
import { bandEdges } from "@/dsp/harmonics";
import { useDspStore } from "@/store/dspStore";
import { subscribeSpectrum } from "@/ws/session";
import { bandKey, BandTabs, HarmSlider, LedSwitch, ModuleHead, ModuleInspector, MoreCard, useNumbers, useT } from "../harmonics/parts";

/** A motor élő értékei, legfeljebb másodpercenként tízszer; `null`: a modul nem fut, vagy 0,5 s óta nem jött adat. */
function useCompressorLive(): CompressorLive | null {
  const [live, setLive] = useState<CompressorLive | null>(null);
  useEffect(() => {
    let last = 0, timer: ReturnType<typeof setTimeout> | null = null;
    const unsub = subscribeSpectrum((m) => {
      const now = performance.now();
      if (now - last < 100) return;
      last = now;
      setLive(readCompressorLive(m.cx));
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

/** Élő jelző: középen a semleges, jobbra emel, balra visszavesz. */
function LiveBar({ gain }: { gain: number | null }) {
  const t = useT();
  const { num } = useNumbers();
  const v = gain ?? 0, dir = Math.abs(v) < 0.5 ? 0 : Math.sign(v), w = Math.min(50, (Math.abs(v) / 18) * 50);
  return (
    <div className="aq-comp-live" data-testid="comp-live">
      <div className="aq-harm-row">
        <span>{t("comp.live")}</span>
        <output>{gain === null ? "–" : dir === 0 ? t("comp.nowZero") : t(dir > 0 ? "comp.nowUp" : "comp.nowDown", { v: `${dir > 0 ? "+" : "−"}${num(Math.round(Math.abs(v)))}` })}</output>
      </div>
      <div className="aq-comp-bar" dir="ltr" aria-hidden="true">
        {dir !== 0 && <i data-dir={dir} style={{ width: `${w}%`, left: dir > 0 ? "50%" : `${50 - w}%` }} />}
      </div>
    </div>
  );
}

function BandsCard() {
  const t = useT();
  const { hz } = useNumbers();
  const p = useDspStore((s) => s.compressor);
  const on = useDspStore((s) => s.modules.compressor);
  const setCompressor = useDspStore((s) => s.setCompressor);
  const live = useCompressorLive();
  const [picked, setPicked] = useState(0);
  const b = Math.min(picked, p.bands - 1), e = bandEdges(p);
  const name = (i: number) => t(bandKey(p.bands, i));
  const gain = on && live && live.gain.length === p.bands ? live.gain[b]! : null;
  return (
    <section className="aq-harm-card" aria-label={t("comp.bands")}>
      <div className="aq-harm-row">
        <h3>{t("comp.bands")}</h3>
        <SegmentedControl
          ariaLabel={t("comp.bands")}
          value={String(p.bands)}
          onChange={(v) => {
            setPicked(0);
            setCompressor(compBandsPatch(Number(v)));
          }}
          options={[1, 3, 4].map((v) => ({ value: String(v), label: v === 1 ? t("comp.bandsOne") : String(v), testId: `comp-bands-${v}` }))}
        />
      </div>
      {p.bands === 1 ? (
        <>
          <p className="aq-harm-hint">{t("comp.oneHint")}</p>
          <LiveBar gain={gain} />
        </>
      ) : (
        <>
          <BandTabs id="comp-band" label={t("comp.bands")} names={Array.from({ length: p.bands }, (_, i) => name(i))} off={(i) => !p.on[i]} value={b} onChange={setPicked} />
          <div id="comp-band-panel" role="tabpanel" aria-labelledby={`comp-band-tab-${b}`} className="aq-harm-band-panel">
            <div className="aq-harm-row">
              <span className="aq-harm-range">
                {b === 0 ? t("harm.below", { f: hz(e[1]!) }) : b === p.bands - 1 ? t("harm.above", { f: hz(e[b]!) }) : `${hz(e[b]!)} – ${hz(e[b + 1]!)}`}
              </span>
              <LedSwitch on={p.on[b]!} label={name(b)} onChange={(v) => setCompressor({ on: p.on.map((x, i) => (i === b ? v : x)) })} testId="comp-band-on" />
            </div>
            <HarmSlider
              label={t("comp.bandAmount")}
              ariaLabel={`${name(b)}: ${t("comp.bandAmount")}`}
              value={p.pct[b]!}
              def={compDefaults(p).pct[b]!}
              max={100}
              onChange={(v) => setCompressor({ pct: p.pct.map((x, i) => (i === b ? v : x)) })}
              testId="comp-band-pct"
            />
            <LiveBar gain={gain} />
          </div>
        </>
      )}
    </section>
  );
}

/** A modul kártyái; a fejléc nélkül is használható (alsó panel részlete). */
export function CompressorCards({ header = true }: { header?: boolean }) {
  const t = useT();
  const p = useDspStore((s) => s.compressor);
  const setCompressor = useDspStore((s) => s.setCompressor);
  const setCompare = useDspStore((s) => s.setCompressorCompare);
  const def = compDefaults(p);
  return (
    <>
      <ModuleHead
        mod="compressor"
        prefix="comp"
        header={header}
        compare={p.compare}
        onCompare={setCompare}
        match={p.match}
        onMatch={(match) => setCompressor({ match })}
        hint={t("comp.matchHint")}
      />
      <div className="aq-harm-rest">
        <BandsCard />
        <MoreCard n={4} testId="btn-comp-more">
          <ParamSlider label={t("comp.attack")} value={p.attack} def={def.attack} min={1} max={200} step={1} unit="ms" onChange={(attack) => setCompressor({ attack })} testId="input-comp-attack" />
          <ParamSlider label={t("comp.release")} value={p.release} def={def.release} min={50} max={3000} step={10} unit="ms" onChange={(release) => setCompressor({ release })} testId="input-comp-release" />
          <ParamSlider label={t("comp.maxUp")} value={p.maxUp} def={def.maxUp} min={0} max={24} step={1} unit="dB" onChange={(maxUp) => setCompressor({ maxUp })} testId="input-comp-maxup" />
          <ParamSlider label={t("comp.floor")} value={-p.floor} def={-def.floor} min={-80} max={-20} step={1} unit="dB" onChange={(v) => setCompressor({ floor: -v })} testId="input-comp-floor" />
          <p className="aq-harm-hint">{t("comp.floorHint")}</p>
        </MoreCard>
      </div>
    </>
  );
}

/** Az oldalsó panel a kijelölt Kompresszornál. */
export function CompressorInspector() {
  return (
    <ModuleInspector topic="module.compressor" testId="compressor-inspector">
      <CompressorCards />
    </ModuleInspector>
  );
}
