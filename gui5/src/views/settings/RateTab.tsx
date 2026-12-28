import { useEffect, useState } from "react";
import { AlertTriangle } from "lucide-react";
import { LoadAdvisorCard } from "./LoadAdvisorCard";
import { SetCard, SetMore, SetRow, SetSwitch } from "./SettingsRows";
import { EQ_DECRAMP_MODES } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { DEFAULT_AUDIO_OPTS, UPSAMPLE_TAPS_MAX, UPSAMPLE_TAPS_MIN, useSystemStore } from "@/store/systemStore";
import { formatKhz as fmtKhz, liveUsesLinearFilter, rateRatioText, upsampleChainLines, upsampleStatusLines } from "@/utils/upsampleStatus";

const CUSTOM_SRC_RATES = [44100, 48000, 88200, 96000, 176400, 192000] as const;
const CUSTOM_TGT_RATES = [88200, 96000, 176400, 192000, 352800, 384000] as const;
const MAX_RATES = [0, 88200, 96000, 176400, 192000, 352800, 384000] as const;
const CABLE_RATES = [44100, 48000, 88200, 96000, 176400, 192000] as const;

function isSyncRatio(src: number, dst: number): boolean {
  if (dst <= src) return true;
  return dst % src === 0;
}

/**
 * Beállítások → Mintavételezés fül (F-077):
 * - Felmintavételezés szabály (0..4), felső korlát, egyéni táblázat
 * - Motor (libsoxr / FFT64 / FFT-DD) és lefelé alakítás
 * - Szűrő előbeállítás (0/1/2/4) + haladó szűrőbeállítások inline R16 validációval (`pb < sb`)
 * - Minden hang (rendszerhang felmintavételezés + virtuális kábel)
 * - EQ Decramp, számítási szálak, dedikált CPU mag
 */
export function RateTab({ readOnly }: { readOnly: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const decramp = useDspStore((s) => s.decramp);
  const setDecramp = useDspStore((s) => s.setDecramp);
  const quality = useDspStore((s) => s.quality);

  const opts = useSystemStore((s) => s.audioOpts);
  const caps = useSystemStore((s) => s.audioCaps);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const updateAudioOpts = useSystemStore((s) => s.updateAudioOpts);
  const applyUpsamplePreset = useSystemStore((s) => s.applyUpsamplePreset);

  const [advOpen, setAdvOpen] = useState(false);
  const [helpOpen, setHelpOpen] = useState(false);
  const [pbStr, setPbStr] = useState(String(Number(((opts.upsamplePassbandEnd ?? 0.95) * 100).toFixed(1))));
  const [sbStr, setSbStr] = useState(String(Number(((opts.upsampleStopbandBegin ?? 1.0) * 100).toFixed(1))));
  const [filterErr, setFilterErr] = useState<string | null>(null);
  const tapsVal = opts.upsampleTaps ?? 0;
  const [tapsAuto, setTapsAuto] = useState(tapsVal === 0);
  const [tapsStr, setTapsStr] = useState(tapsVal > 0 ? String(tapsVal) : "4096");
  const [tapsErr, setTapsErr] = useState<string | null>(null);

  useEffect(() => {
    setPbStr(String(Number(((opts.upsamplePassbandEnd ?? 0.95) * 100).toFixed(1))));
  }, [opts.upsamplePassbandEnd]);

  useEffect(() => {
    setSbStr(String(Number(((opts.upsampleStopbandBegin ?? 1.0) * 100).toFixed(1))));
  }, [opts.upsampleStopbandBegin]);

  useEffect(() => {
    const cur = opts.upsampleTaps ?? 0;
    setTapsAuto(cur === 0);
    if (cur > 0) setTapsStr(String(cur));
    setTapsErr(null);
  }, [opts.upsampleTaps]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const pbNum = Number(pbStr);
  const sbNum = Number(sbStr);

  const commitPassbandStopband = (nextPbStr: string, nextSbStr: string) => {
    const pb = Number(nextPbStr);
    const sb = Number(nextSbStr);
    if (!Number.isFinite(pb) || pb < 80 || pb > 99.7) {
      setFilterErr(t("ups.errPassbandRange"));
      return;
    }
    if (!Number.isFinite(sb) || sb < 100 || sb > 150) {
      setFilterErr(t("ups.errStopbandRange"));
      return;
    }
    if (pb >= sb) {
      setFilterErr(t("ups.errOrder"));
      return;
    }
    setFilterErr(null);
    updateAudioOpts({
      upsamplePreset: 3, // Egyéni szűrő
      upsamplePassbandEnd: Number((pb / 100).toFixed(4)),
      upsampleStopbandBegin: Number((sb / 100).toFixed(4)),
    });
  };

  const commitTaps = (raw: string) => {
    const trimmed = raw.trim();
    const n = Number(trimmed);
    if (!trimmed || !Number.isFinite(n) || !Number.isInteger(n) || n < UPSAMPLE_TAPS_MIN || n > UPSAMPLE_TAPS_MAX) {
      setTapsErr(t("ups.tapsErrRange"));
      return;
    }
    setTapsErr(null);
    updateAudioOpts({
      upsamplePreset: 3, // kézi szűrőhossznál Egyéni szűrő
      upsampleTaps: n,
    });
  };

  const rule = opts.upsampleRule ?? 0;
  const engine = opts.upsampleEngine ?? 0;
  const isFftEngine = engine === 1 || engine === 2;
  const isManualTaps = tapsVal > 0;
  // Csak olyan motoron jelenik meg, ahol a rateMode létezik és aktív (Linux/PipeWire: caps.rate === true)
  const showFollowRateWarn =
    caps.rate === true &&
    rule !== 0 &&
    (opts.rateMode ?? "system") === "system" &&
    !opts.exclusive;
  const customMap = opts.upsampleCustom ?? {};
  const hasAsyncCustom = Object.entries(customMap).some(
    ([s, d]) => d > Number(s) && !isSyncRatio(Number(s), d)
  );
  const virtualCables = Array.isArray(caps.virtualCables) ? caps.virtualCables : null;
  const affinity = Boolean(lastStatus?.loadAdvisor?.affinity);
  const cores = lastStatus?.loadAdvisor?.cores ?? 0;
  const statusLines = upsampleStatusLines(lastStatus, liveUsesLinearFilter(opts, quality));
  const chainLines = upsampleChainLines(lastStatus, decramp);
  const hasSystem = caps.systemUpsample === true;
  const hasCore = affinity && cores > 0;
  const moreCount = 7 + (hasSystem && virtualCables !== null ? 2 : 0) + (hasCore ? 1 : 0);

  return (
    <div className="aq-set-page" data-testid="settings-tab-rate">
      {/* Felmintavételezés a kimeneten: a hang útja, a szabály, a szűrő és a „Minden hang” */}
      <SetCard title={t("ups.outTitle")}>
        <p className="aq-set-note">{t("ups.outHint")}</p>

        {/* A hang útja: forrás → [szűrő] → DSP → DAC, egy sor a lejátszónak és egy a rendszerhangnak (L11) */}
        <div className="aq-set-path" data-testid="ups-chain">
          <span className="aq-set-path-title">{t("ups.chainTitle")}</span>
          {chainLines.length === 0 ? (
            <span className="aq-set-path-idle" data-testid="ups-chain-idle">
              {t("ups.chainIdle")}
            </span>
          ) : (
            chainLines.map((c) => (
              <div key={c.kind} className="aq-set-path-line" data-testid={`ups-chain-${c.kind}`}>
                {c.kind === "player" ? t("dev.tabPlayer") : t("ups.chainLive")}: {t("ups.chainSrc")} {fmtKhz(c.src)}
                {c.mid > 0 ? ` → ${t("ups.chainFilter")} ${fmtKhz(c.mid)}` : ""}
                {` → ${t("ups.chainDsp")} ${fmtKhz(c.out)}`}
                {c.eqFactor > 1 ? ` (${t("ups.chainEq", { n: c.eqFactor })})` : ""}
                {` → ${t("ups.chainDac")} `}
                <span className={c.dac !== c.out ? "text-warn" : undefined} data-testid={`ups-chain-${c.kind}-dac`}>
                  {fmtKhz(c.dac)}
                </span>
                {c.relation === "same" && ` · ${t("ups.chainSame")}`}
                {c.relation === "sync" && ` · ${t("ups.chainSync", { k: rateRatioText(c.src, c.out, lang) })}`}
                {c.relation === "async" && (
                  <>
                    {" · "}
                    <span className="text-warn">{t("ups.chainAsync", { k: rateRatioText(c.src, c.out, lang) })}</span>
                  </>
                )}
              </div>
            ))
          )}
        </div>

        <SetRow
          as="label"
          label={t("ups.rule")}
          hint={rule === 3 ? <span className="aq-set-warn">{t("ups.syncWarnRule")}</span> : undefined}
        >
          <select
            className="aq-select"
            disabled={readOnly}
            value={rule}
            onChange={(e) => updateAudioOpts({ upsampleRule: Number(e.target.value) })}
            data-testid="ups-rule-select"
          >
            <option value={0}>{t("ups.ruleOff")}</option>
            <option value={1}>{t("ups.ruleDoubleSync")}</option>
            <option value={2}>{t("ups.ruleSync")}</option>
            <option value={3}>{t("ups.ruleDacMax")}</option>
            <option value={4}>{t("ups.ruleCustom")}</option>
          </select>
        </SetRow>

        {/* Álló lejátszónál is: figyelmeztetés, ha a rendszer visszaalakíthatja a felmintavételezett hangot */}
        {showFollowRateWarn && (
          <div className="aq-set-alert" role="status" data-testid="ups-follow-rate-warn">
            <span>
              <AlertTriangle size={14} aria-hidden="true" /> {t("ups.followRateWarn")}
            </span>
            <button
              type="button"
              className="aq-btn"
              disabled={readOnly}
              onClick={() => updateAudioOpts({ rateMode: "follow" })}
              data-testid="btn-ups-switch-follow"
            >
              {t("ups.switchFollowBtn")}
            </button>
          </div>
        )}

        {/* Egyéni táblázat (rule === 4) */}
        {rule === 4 && (
          <div className="aq-set-table">
            <div className="aq-set-table-grid">
              {CUSTOM_SRC_RATES.map((src) => {
                const tgt = customMap[String(src)] ?? src;
                const asyncMark = tgt !== src && !isSyncRatio(src, tgt);
                return (
                  <label key={src}>
                    <span>
                      {fmtKhz(src)} {asyncMark ? "⚠" : ""}
                    </span>
                    <select
                      className="aq-select"
                      disabled={readOnly}
                      value={tgt}
                      onChange={(e) => {
                        const nextTgt = Number(e.target.value);
                        const nextMap = { ...customMap };
                        if (nextTgt === src) {
                          delete nextMap[String(src)];
                        } else {
                          nextMap[String(src)] = nextTgt;
                        }
                        updateAudioOpts({ upsampleCustom: nextMap });
                      }}
                      data-testid={`ups-custom-${src}`}
                    >
                      <option value={src}>{t("ups.customKeep")}</option>
                      {CUSTOM_TGT_RATES.filter((r) => r > src).map((r) => (
                        <option key={r} value={r}>
                          {fmtKhz(r)} {!isSyncRatio(src, r) ? "⚠" : ""}
                        </option>
                      ))}
                    </select>
                  </label>
                );
              })}
            </div>
            {hasAsyncCustom && <div className="aq-set-warn">{t("ups.syncWarnCustom")}</div>}
          </div>
        )}

        <SetRow as="label" label={t("ups.preset")}>
          <select
            className="aq-select"
            disabled={readOnly}
            value={opts.upsamplePreset ?? 1}
            onChange={(e) => {
              const v = Number(e.target.value);
              if (v === 0 || v === 1 || v === 2 || v === 4) {
                setFilterErr(null);
                setTapsErr(null);
                applyUpsamplePreset(v);
              }
            }}
            data-testid="ups-preset-select"
          >
            <option value={0}>{t("ups.presetLinear")}</option>
            <option value={1}>{t("ups.presetIntermediate")}</option>
            <option value={2}>{t("ups.presetMinimum")}</option>
            <option value={4}>{t("ups.presetReference")}</option>
            {opts.upsamplePreset === 3 && <option value={3}>{t("ups.presetCustom")}</option>}
          </select>
        </SetRow>

        {/* Minden hang (rendszerhang felmintavételezés) */}
        {hasSystem && (
          <SetRow
            as="label"
            testId="section-system-upsample"
            label={t("ups.systemAudio")}
            hint={t("ups.systemAudioHint")}
          >
            <SetSwitch
              disabled={readOnly}
              checked={Boolean(opts.upsampleSystemAudio)}
              onChange={(e) => updateAudioOpts({ upsampleSystemAudio: e.target.checked })}
              data-testid="ups-system-audio-chk"
            />
          </SetRow>
        )}

        {/* Állapotsor: mit csinál most a motor (a motor `upsample` / `liveUpsample` mezőiből, L11) */}
        {statusLines.length > 0 && (
          <div className="aq-set-statuslines" role="status" data-testid="ups-status">
            {statusLines.map((line) => (
              <div
                key={line.id}
                className={line.tone === "warn" ? "text-warn" : line.tone === "ok" ? "text-ink" : undefined}
                data-testid={`ups-status-${line.id}`}
                data-tone={line.tone}
              >
                {line.tone === "plain" ? "" : "● "}
                {t(line.key, line.vars)}
              </div>
            ))}
          </div>
        )}
      </SetCard>

      {/* Terhelés kártya: állapot, mért tartalék ívmérőn, T4, könnyítések, kapcsoló */}
      <LoadAdvisorCard readOnly={readOnly} />

      {/* Ritkán kell: korlát, átalakító motorok, fejtér, rendszerhang-bemenet, feldolgozás, haladó szűrő */}
      <div className="aq-card aq-set-card">
        <SetMore count={moreCount}>
          <SetRow as="label" label={t("ups.maxRateCap")}>
            <select
              className="aq-select"
              disabled={readOnly || rule === 0}
              value={opts.upsampleMaxRate ?? 0}
              onChange={(e) => updateAudioOpts({ upsampleMaxRate: Number(e.target.value) })}
              data-testid="ups-maxrate-select"
            >
              {MAX_RATES.map((r) => (
                <option key={r} value={r}>
                  {r === 0 ? t("ups.maxRateNone") : fmtKhz(r)}
                </option>
              ))}
            </select>
          </SetRow>

          <SetRow as="label" label={t("ups.engine")}>
            <select
              className="aq-select"
              disabled={readOnly}
              value={opts.upsampleEngine ?? 0}
              onChange={(e) => updateAudioOpts({ upsampleEngine: Number(e.target.value) })}
              data-testid="ups-engine-select"
            >
              <option value={0}>{t("ups.engineSoxr")}</option>
              <option value={1}>{t("ups.engineFft64")}</option>
              <option value={2}>{t("ups.engineFftDD")}</option>
            </select>
          </SetRow>

          <SetRow as="label" label={t("ups.downEngine")}>
            <select
              className="aq-select"
              disabled={readOnly}
              value={opts.downsampleEngine ?? -1}
              onChange={(e) => updateAudioOpts({ downsampleEngine: Number(e.target.value) })}
              data-testid="ups-downengine-select"
            >
              <option value={-1}>{t("ups.downSystem")}</option>
              <option value={0}>{t("ups.engineSoxr")}</option>
              <option value={1}>{t("ups.engineFft64")}</option>
              <option value={2}>{t("ups.engineFftDD")}</option>
            </select>
          </SetRow>

          <SetRow as="label" label={t("ups.headroom")}>
            <select
              className="aq-select"
              disabled={readOnly}
              value={opts.upsampleHeadroomDb ?? -1}
              onChange={(e) => updateAudioOpts({ upsampleHeadroomDb: Number(e.target.value) })}
              data-testid="ups-headroom-select"
            >
              <option value={0}>0 dB</option>
              <option value={-1}>−1 dB</option>
              <option value={-3}>−3 dB</option>
              <option value={-6}>−6 dB</option>
            </select>
          </SetRow>

          {hasSystem && virtualCables !== null && (
            <>
              <SetRow as="label" label={t("ups.sysCapture")} hint={t("ups.systemAudio")}>
                <select
                  className="aq-select"
                  disabled={readOnly}
                  value={opts.systemCaptureDevice ?? ""}
                  onChange={(e) => updateAudioOpts({ systemCaptureDevice: e.target.value })}
                >
                  <option value="">{t("ups.sysAuto")}</option>
                  {virtualCables.map((c) => (
                    <option key={c.id} value={c.id}>
                      {c.name}
                    </option>
                  ))}
                </select>
              </SetRow>

              <SetRow as="label" label={t("ups.sysCableRate")} hint={t("ups.systemAudio")}>
                <select
                  className="aq-select"
                  disabled={readOnly}
                  value={opts.systemCableRate ?? 48000}
                  onChange={(e) => updateAudioOpts({ systemCableRate: Number(e.target.value) })}
                >
                  {CABLE_RATES.map((r) => (
                    <option key={r} value={r}>
                      {fmtKhz(r)}
                    </option>
                  ))}
                </select>
              </SetRow>
            </>
          )}

          {/* Felmintavételezés feldolgozáshoz (DSP): Decramp, számítási szálak, dedikált mag */}
          <SetRow as="label" label={t("ups.decrampLabel")} hint={t("ups.dspTitle")}>
            <select
              className="aq-select"
              disabled={readOnly}
              aria-disabled={readOnly || undefined}
              value={decramp}
              onChange={(e) => setDecramp(Number(e.target.value))}
              data-testid="ups-decramp-select"
            >
              {EQ_DECRAMP_MODES.map((m) => (
                <option key={m.value} value={m.value}>
                  {m.label}
                </option>
              ))}
            </select>
          </SetRow>

          <SetRow as="label" label={t("ups.threads")}>
            <select
              className="aq-select"
              disabled={readOnly}
              value={opts.upsampleThreads ?? 0}
              onChange={(e) => updateAudioOpts({ upsampleThreads: Number(e.target.value) })}
              data-testid="ups-threads-select"
            >
              <option value={0}>{t("ups.threadsAuto")}</option>
              <option value={1}>{t("ups.threads1")}</option>
              <option value={2}>{t("ups.threads2")}</option>
            </select>
          </SetRow>

          {hasCore && (
            <SetRow as="label" label={t("ups.core")}>
              <select
                className="aq-select"
                disabled={readOnly}
                value={opts.dedicatedCore ?? -1}
                onChange={(e) => updateAudioOpts({ dedicatedCore: Number(e.target.value) })}
              >
                <option value={-1}>{t("ups.coreOff")}</option>
                {Array.from({ length: cores }, (_, i) => (
                  <option key={i} value={i}>
                    {t("ups.coreN", { n: i + 1 })}
                  </option>
                ))}
              </select>
            </SetRow>
          )}

          {/* Haladó szűrőbeállítások és a súgó */}
          <div className="aq-set-row aq-set-toggles">
            <button
              type="button"
              className="aq-btn aq-btn-ghost"
              onClick={() => setAdvOpen((v) => !v)}
              aria-expanded={advOpen}
              data-testid="btn-ups-advanced-toggle"
            >
              <span>{advOpen ? "▾" : "▸"}</span>
              <span>{t("ups.advanced")}</span>
            </button>

            <button
              type="button"
              className="aq-btn aq-btn-ghost"
              onClick={() => setHelpOpen((v) => !v)}
              aria-expanded={helpOpen}
              data-testid="btn-ups-help-toggle"
            >
              <span>{helpOpen ? "▾" : "▸"}</span>
              <span>{t("ups.helpBtn")}</span>
            </button>
          </div>

          {helpOpen && (
            <div className="aq-set-help" data-testid="ups-help-panel">
              <p>{t("ups.helpText")}</p>
              <div>
                <b>{t("ups.infoEngH")}</b>
                <p>{t("ups.infoEngP")}</p>
              </div>
              <div>
                <b>{t("ups.infoPhaseH")}</b>
                <p>{t("ups.infoPhaseP")}</p>
              </div>
            </div>
          )}

          {advOpen && (
            <div className="aq-set-group aq-set-adv">
              <SetRow as="label" label={t("ups.passband")}>
                <input
                  type="number"
                  step={0.1}
                  min={80}
                  max={99.7}
                  className="aq-num-input"
                  disabled={readOnly}
                  aria-invalid={Boolean(filterErr)}
                  value={pbStr}
                  onChange={(e) => setPbStr(e.target.value)}
                  onBlur={() => commitPassbandStopband(pbStr, sbStr)}
                  data-testid="ups-passband-input"
                />
              </SetRow>

              <SetRow
                as="label"
                label={t("ups.stopband")}
                hint={
                  isFftEngine ? <span data-testid="ups-stopband-fft-hint">{t("ups.stopbandFftHint")}</span> : undefined
                }
              >
                <input
                  type="number"
                  step={1}
                  min={100}
                  max={150}
                  className="aq-num-input"
                  disabled={readOnly || isFftEngine}
                  aria-invalid={Boolean(filterErr)}
                  value={isFftEngine ? "100" : sbStr}
                  onChange={(e) => setSbStr(e.target.value)}
                  onBlur={() => commitPassbandStopband(pbStr, sbStr)}
                  data-testid="ups-stopband-input"
                />
              </SetRow>

              {/* R16: inline validációs hiba és stopband figyelmeztetés */}
              {filterErr && (
                <div className="aq-set-error" role="alert" data-testid="ups-filter-error">
                  <AlertTriangle size={13} aria-hidden="true" />
                  <span>{filterErr}</span>
                </div>
              )}
              {!filterErr && !isFftEngine && Number.isFinite(sbNum) && sbNum > 100 && Number.isFinite(pbNum) && (
                <div className="aq-set-warn">{t("ups.stopbandWarn")}</div>
              )}

              <SetRow
                as="label"
                label={t("ups.precision")}
                hint={
                  isFftEngine && !isManualTaps ? (
                    <span data-testid="ups-precision-fft-hint">{t("ups.precisionFftAutoHint")}</span>
                  ) : undefined
                }
              >
                <select
                  className="aq-select"
                  disabled={readOnly || (isFftEngine && !isManualTaps)}
                  value={opts.upsamplePrecision ?? 28}
                  onChange={(e) => updateAudioOpts({ upsamplePreset: 3, upsamplePrecision: Number(e.target.value) })}
                  data-testid="ups-precision-select"
                >
                  <option value={20}>20 bit</option>
                  <option value={24}>24 bit</option>
                  <option value={28}>28 bit</option>
                  <option value={32}>32 bit</option>
                </select>
              </SetRow>

              <SetRow as="label" label={t("ups.phase")} hint={t("ups.phaseScale")}>
                <span className="aq-set-slider">
                  <input
                    type="range"
                    className="aq-range"
                    min={0}
                    max={50}
                    step={1}
                    disabled={readOnly}
                    value={opts.upsamplePhase ?? DEFAULT_AUDIO_OPTS.upsamplePhase}
                    onChange={(e) => updateAudioOpts({ upsamplePreset: 3, upsamplePhase: Number(e.target.value) })}
                    {...sliderReset(t, String(DEFAULT_AUDIO_OPTS.upsamplePhase), () => updateAudioOpts({ upsamplePreset: 3, upsamplePhase: DEFAULT_AUDIO_OPTS.upsamplePhase }))}
                    data-testid="ups-phase-slider"
                  />
                  <b>{opts.upsamplePhase ?? DEFAULT_AUDIO_OPTS.upsamplePhase}</b>
                </span>
              </SetRow>

              {/* Szűrőhossz (taps): csak FFT64 / FFT-DD motoron aktív, libsoxr-nél tiltva magyarázattal */}
              <SetRow
                testId="ups-taps-field"
                label={t("ups.taps")}
                hint={
                  <span data-testid={isFftEngine ? "ups-taps-fft-hint" : "ups-taps-soxr-hint"}>
                    {isFftEngine ? t("ups.tapsFftHint") : t("ups.tapsSoxrHint")}
                  </span>
                }
              >
                <label className="aq-set-inline">
                  <input
                    type="checkbox"
                    disabled={readOnly || !isFftEngine}
                    checked={!isFftEngine || tapsAuto}
                    onChange={(e) => {
                      const checked = e.target.checked;
                      setTapsAuto(checked);
                      setTapsErr(null);
                      if (checked) {
                        updateAudioOpts({ upsampleTaps: 0 });
                      } else {
                        const next = Number(tapsStr);
                        const valid =
                          Number.isInteger(next) && next >= UPSAMPLE_TAPS_MIN && next <= UPSAMPLE_TAPS_MAX
                            ? next
                            : 4096;
                        setTapsStr(String(valid));
                        updateAudioOpts({ upsamplePreset: 3, upsampleTaps: valid });
                      }
                    }}
                    data-testid="ups-taps-auto-chk"
                  />
                  <span>{t("ups.tapsAuto")}</span>
                </label>
                <input
                  type="number"
                  step={1}
                  min={UPSAMPLE_TAPS_MIN}
                  max={UPSAMPLE_TAPS_MAX}
                  className="aq-num-input"
                  disabled={readOnly || !isFftEngine || tapsAuto}
                  aria-invalid={Boolean(tapsErr)}
                  aria-label={t("ups.taps")}
                  value={!isFftEngine || tapsAuto ? "" : tapsStr}
                  placeholder={!isFftEngine || tapsAuto ? t("ups.tapsAuto") : "4096"}
                  onChange={(e) => {
                    setTapsStr(e.target.value);
                    if (tapsErr) setTapsErr(null);
                  }}
                  onBlur={() => {
                    if (isFftEngine && !tapsAuto) commitTaps(tapsStr);
                  }}
                  onKeyDown={(e) => {
                    if (e.key === "Enter" && isFftEngine && !tapsAuto) {
                      commitTaps(tapsStr);
                    }
                  }}
                  data-testid="ups-taps-input"
                />
              </SetRow>

              {tapsErr && (
                <div className="aq-set-error" role="alert" data-testid="ups-taps-error">
                  <AlertTriangle size={13} aria-hidden="true" />
                  <span>{tapsErr}</span>
                </div>
              )}
            </div>
          )}
        </SetMore>
      </div>
    </div>
  );
}