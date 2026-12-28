import {
  ModulePanelHeader,
  ParamGroup,
  ParamSelect,
  ParamSlider,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_MAGIC, useDspStore } from "@/store/dspStore";

const CHAR_KEYS = [
  "mt.charNatural",
  "mt.charWarm",
  "mt.charBright",
  "mt.charSpacious",
] as const;

const CONTENT_KEYS = [
  "mt.contentAuto",
  "mt.contentMusic",
  "mt.contentSpeech",
  "mt.contentArchive",
] as const;

const CONTENT_PROF_KEYS = [
  "mt.profMusic",
  "mt.profDense",
  "mt.profDynamic",
  "mt.profSpeech",
  "mt.profArchive",
] as const;

function n(v: number | undefined, dec = 1): string {
  return typeof v === "number" && Number.isFinite(v) ? v.toFixed(dec) : "—";
}

/**
 * Magic Touch paraméterpanel (F-043): A/B (csak bekapcsolva), 3 paraméter, Bátor jelvény (>100%),
 * és összecsukható élő diagnosztikai tábla (status.magic).
 */
export function MagicPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.magic);
  const magic = useDspStore((s) => s.magic);
  const diag = useDspStore((s) => s.magicDiag);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setMagic = useDspStore((s) => s.setMagic);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const diagStatusText = !diag
    ? t("mt.noData")
    : !enabled
      ? t("mt.offLast")
      : !diag.valid
        ? t("mt.collecting")
        : diag.silent
          ? t("mt.silent")
          : t("mt.running");

  const humText =
    diag && diag.humHz && diag.humHz > 0
      ? t("mt.humVal", {
          hz: n(diag.humHz, 0),
          n: diag.humCount ?? 1,
          cut: n(Math.abs(diag.humCut ?? 0), 1),
        })
      : t("mt.humNone");

  const nrText =
    diag?.nrMode === 2
      ? t("mt.nrRnn", { db: n(diag.nr, 1) })
      : diag?.nrMode === 1
        ? t("mt.nrBand", { db: n(diag.nr, 1), now: n(diag.nrNow, 1) })
        : t("mt.nrNone");

  return (
    <section className="flex flex-col gap-3" data-testid="panel-magic">
      <ModulePanelHeader
        title={t("mod.magic")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("magic", next)}
        compare={magic.compare}
        onCompareChange={(compare) => setMagic({ compare })}
        hideCompareWhenOff
        testIdPrefix="magic"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("mt.desc")}</p>

      <div className="flex flex-col gap-2.5">
        <ParamSlider
          label={t("ctl.magicAmount")}
          value={magic.amount}
          def={DEFAULT_MAGIC.amount}
          min={0}
          max={200}
          step={1}
          unit="%"
          badge={magic.amount > 100 ? t("mt.bold") : undefined}
          hint={t("ctl.magicAmountHint")}
          onChange={(amount) => setMagic({ amount })}
          testId="input-magic-amount"
        />
        <ParamSelect
          label={t("ctl.magicCharacter")}
          value={magic.character}
          options={CHAR_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(character) => setMagic({ character })}
          testId="select-magic-character"
        />
        <ParamSelect
          label={t("ctl.magicContent")}
          value={magic.content}
          options={CONTENT_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(content) => setMagic({ content })}
          testId="select-magic-content"
        />
      </div>

      {/* Összecsukható élő diagnosztika */}
      <ParamGroup title={t("mt.diagTitle")} defaultOpen={false}>
        <div className="text-[11px] font-medium text-accent-text">{diagStatusText}</div>

        {diag && (
          <dl className="m-0 flex flex-col gap-1.5 text-[11px]">
            <div>
              <dt className="text-ink-subtle">{t("mt.rowLoud")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valLoud", { lufs: n(diag.lufs), lra: n(diag.lra), crest: n(diag.crest) })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowLowMid")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valLowMid", { ex: n(diag.lowMid), cut: n(diag.cut), hz: n(diag.lowMidHz, 0) })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowAir")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valAir", { ratio: n(diag.air), gain: n(diag.airGain) })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowDeess")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valDeess", {
                  harsh: n(diag.harsh, 0),
                  sib: n(diag.sib, 0),
                  depth: n(diag.deess),
                  now: n(diag.deessNow),
                })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowHiss")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">{n(diag.hiss)} dB</dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowBass")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valBass", { corr: n(diag.lfCorr, 2), mono: n(diag.mono, 0) })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowWidth")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">
                {t("mt.valWidth", { sm: n(diag.sideMid), w: n(diag.width) })}
              </dd>
            </div>
            <div>
              <dt className="text-ink-subtle">{t("mt.rowMakeup")}</dt>
              <dd className="m-0 font-mono text-ink tabular-nums">{n(diag.makeup)} dB</dd>
            </div>

            {typeof diag.content === "number" && (
              <>
                <div>
                  <dt className="text-ink-subtle">{t("mt.rowContent")}</dt>
                  <dd className="m-0 font-mono text-ink tabular-nums">
                    {t("mt.valContent", {
                      name: t(CONTENT_PROF_KEYS[diag.content] ?? "mt.profMusic"),
                      mode: diag.contentAuto ? t("mt.modeAuto") : t("mt.modeManual"),
                      sp: n(diag.speech, 0),
                      bw: n(diag.bw, 1),
                    })}
                  </dd>
                </div>
                <div>
                  <dt className="text-ink-subtle">{t("mt.rowMicro")}</dt>
                  <dd className="m-0 font-mono text-ink tabular-nums">
                    {t("mt.valMicro", {
                      t: n(diag.trans),
                      tn: n(diag.transNow),
                      u: n(diag.up),
                      un: n(diag.upNow),
                    })}
                  </dd>
                </div>
                <div>
                  <dt className="text-ink-subtle">{t("mt.rowExciter")}</dt>
                  <dd className="m-0 font-mono text-ink tabular-nums">
                    {t("mt.valExciter", {
                      ex: n(diag.exciter, 0),
                      wm: n(diag.warmth, 0),
                      body: n(diag.body),
                    })}
                  </dd>
                </div>
                <div>
                  <dt className="text-ink-subtle">{t("mt.rowSpeech")}</dt>
                  <dd className="m-0 font-mono text-ink tabular-nums">
                    {t("mt.valSpeech", {
                      lc: n(diag.lowCut, 0),
                      pr: n(diag.presence),
                      lvl: n(diag.level),
                    })}
                  </dd>
                </div>
              </>
            )}

            {typeof diag.nrMode === "number" && (
              <div>
                <dt className="text-ink-subtle">{t("mt.rowRestore")}</dt>
                <dd className="m-0 font-mono text-ink tabular-nums">
                  {t("mt.valRestore", {
                    hum: humText,
                    nr: nrText,
                    rate: n(diag.clickRate, 1),
                    fixed: n(diag.clicks, 1),
                    lat: n(diag.latency, 1),
                  })}
                </dd>
              </div>
            )}
          </dl>
        )}
      </ParamGroup>
    </section>
  );
}
