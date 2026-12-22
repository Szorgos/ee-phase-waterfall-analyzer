import { useEffect, useState } from "react";
import { AlertTriangle, Cpu, Gauge, Waves } from "lucide-react";
import { Card } from "@/components/ui/Card";
import { LoadAdvisorCard } from "./LoadAdvisorCard";
import { EQ_DECRAMP_MODES } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { UPSAMPLE_TAPS_MAX, UPSAMPLE_TAPS_MIN, useSystemStore } from "@/store/systemStore";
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

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] max-w-4xl" data-testid="settings-tab-rate">
      {/* Felmintavételezés szabály + kimeneti korlát */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <Waves size={15} className="text-accent" aria-hidden="true" />
          <h2 className="m-0 text-[14px] font-semibold text-ink">{t("ups.outTitle")}</h2>
        </div>

        <p className="m-0 text-[11px] text-ink-muted">{t("ups.outHint")}</p>

        {/* A hang útja: forrás → [szűrő] → DSP → DAC, egy sor a lejátszónak és egy a rendszerhangnak (L11) */}
        <div className="flex flex-col gap-1 p-2.5 rounded-sm border border-border bg-surface-0" data-testid="ups-chain">
          <span className="text-[11px] text-ink-subtle">{t("ups.chainTitle")}</span>
          {chainLines.length === 0 ? (
            <span className="text-[11px] text-ink-muted" data-testid="ups-chain-idle">
              {t("ups.chainIdle")}
            </span>
          ) : (
            chainLines.map((c) => (
              <div key={c.kind} className="font-mono text-[11px] text-ink" data-testid={`ups-chain-${c.kind}`}>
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

        <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.rule")}</span>
            <select
              className="aq-select w-full"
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
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.maxRateCap")}</span>
            <select
              className="aq-select w-full"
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
          </label>
        </div>

        {rule === 3 && <div className="text-[11px] text-warn">{t("ups.syncWarnRule")}</div>}

        {/* Álló lejátszónál is: figyelmeztetés, ha a rendszer visszaalakíthatja a felmintavételezett hangot */}
        {showFollowRateWarn && (
          <div
            className="flex flex-wrap items-center justify-between gap-2 p-2.5 rounded-sm border border-warn/40 bg-surface-0 text-[11px] text-warn"
            role="status"
            data-testid="ups-follow-rate-warn"
          >
            <div className="flex items-start gap-1.5">
              <AlertTriangle size={14} className="shrink-0 mt-0.5" aria-hidden="true" />
              <span>{t("ups.followRateWarn")}</span>
            </div>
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
          <div className="flex flex-col gap-2 p-3 rounded-sm border border-border bg-surface-0">
            <div className="grid grid-cols-2 sm:grid-cols-3 gap-2">
              {CUSTOM_SRC_RATES.map((src) => {
                const tgt = customMap[String(src)] ?? src;
                const asyncMark = tgt !== src && !isSyncRatio(src, tgt);
                return (
                  <label key={src} className="flex flex-col gap-1 text-[11px]">
                    <span className="font-mono text-ink-muted">
                      {fmtKhz(src)} {asyncMark ? "⚠" : ""}
                    </span>
                    <select
                      className="aq-select h-[28px] text-[11px]"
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
            {hasAsyncCustom && (
              <div className="text-[11px] text-warn">{t("ups.syncWarnCustom")}</div>
            )}
          </div>
        )}

        {/* Állapotsor: mit csinál most a motor (a motor `upsample` / `liveUpsample` mezőiből, L11) */}
        {statusLines.length > 0 && (
          <div
            className="flex flex-col gap-0.5 font-mono text-[11px] text-ink-muted pt-1 border-t border-border"
            role="status"
            data-testid="ups-status"
          >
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
      </Card>

      {/* Átalakító motor, szűrő előbeállítás és haladó szűrőparaméterek */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <Gauge size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ups.engine")}</h3>
        </div>

        <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.engine")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly}
              value={opts.upsampleEngine ?? 0}
              onChange={(e) => updateAudioOpts({ upsampleEngine: Number(e.target.value) })}
              data-testid="ups-engine-select"
            >
              <option value={0}>{t("ups.engineSoxr")}</option>
              <option value={1}>{t("ups.engineFft64")}</option>
              <option value={2}>{t("ups.engineFftDD")}</option>
            </select>
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.downEngine")}</span>
            <select
              className="aq-select w-full"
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
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.preset")}</span>
            <select
              className="aq-select w-full"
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
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.headroom")}</span>
            <select
              className="aq-select w-full"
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
          </label>
        </div>

        {/* Haladó szűrőbeállítások */}
        <div className="pt-1 border-t border-border">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-[28px] text-[12px] px-1"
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
            <div
              className="flex flex-col gap-2 mt-2 p-3 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted"
              data-testid="ups-help-panel"
            >
              <p className="m-0">{t("ups.helpText")}</p>
              <div>
                <div className="font-medium text-ink">{t("ups.infoEngH")}</div>
                <p className="m-0">{t("ups.infoEngP")}</p>
              </div>
              <div>
                <div className="font-medium text-ink">{t("ups.infoPhaseH")}</div>
                <p className="m-0">{t("ups.infoPhaseP")}</p>
              </div>
            </div>
          )}

          {advOpen && (
            <div className="grid grid-cols-1 sm:grid-cols-2 gap-3 mt-2.5 p-3 rounded-sm border border-border bg-surface-0">
              <label className="flex flex-col gap-1">
                <span className="text-ink-muted">{t("ups.passband")}</span>
                <input
                  type="number"
                  step={0.1}
                  min={80}
                  max={99.7}
                  className="aq-num-input w-full"
                  disabled={readOnly}
                  aria-invalid={Boolean(filterErr)}
                  value={pbStr}
                  onChange={(e) => setPbStr(e.target.value)}
                  onBlur={() => commitPassbandStopband(pbStr, sbStr)}
                  data-testid="ups-passband-input"
                />
              </label>

              <label className="flex flex-col gap-1">
                <span className="text-ink-muted">{t("ups.stopband")}</span>
                <input
                  type="number"
                  step={1}
                  min={100}
                  max={150}
                  className="aq-num-input w-full"
                  disabled={readOnly || isFftEngine}
                  aria-invalid={Boolean(filterErr)}
                  value={isFftEngine ? "100" : sbStr}
                  onChange={(e) => setSbStr(e.target.value)}
                  onBlur={() => commitPassbandStopband(pbStr, sbStr)}
                  data-testid="ups-stopband-input"
                />
                {isFftEngine && (
                  <span className="text-[10px] text-ink-subtle" data-testid="ups-stopband-fft-hint">
                    {t("ups.stopbandFftHint")}
                  </span>
                )}
              </label>

              <label className="flex flex-col gap-1">
                <span className="text-ink-muted">{t("ups.precision")}</span>
                <select
                  className="aq-select w-full"
                  disabled={readOnly || (isFftEngine && !isManualTaps)}
                  value={opts.upsamplePrecision ?? 28}
                  onChange={(e) =>
                    updateAudioOpts({ upsamplePreset: 3, upsamplePrecision: Number(e.target.value) })
                  }
                  data-testid="ups-precision-select"
                >
                  <option value={20}>20 bit</option>
                  <option value={24}>24 bit</option>
                  <option value={28}>28 bit</option>
                  <option value={32}>32 bit</option>
                </select>
                {isFftEngine && !isManualTaps && (
                  <span className="text-[10px] text-ink-subtle" data-testid="ups-precision-fft-hint">
                    {t("ups.precisionFftAutoHint")}
                  </span>
                )}
              </label>

              <label className="flex flex-col gap-1">
                <div className="flex justify-between">
                  <span className="text-ink-muted">{t("ups.phase")}</span>
                  <span className="font-mono text-ink tabular-nums">{opts.upsamplePhase ?? 25}</span>
                </div>
                <input
                  type="range"
                  className="aq-range"
                  min={0}
                  max={50}
                  step={1}
                  disabled={readOnly}
                  value={opts.upsamplePhase ?? 25}
                  onChange={(e) =>
                    updateAudioOpts({ upsamplePreset: 3, upsamplePhase: Number(e.target.value) })
                  }
                  data-testid="ups-phase-slider"
                />
                <span className="text-[10px] text-ink-subtle">{t("ups.phaseScale")}</span>
              </label>

              {/* Szűrőhossz (taps): csak FFT64 / FFT-DD motoron aktív, libsoxr-nél tiltva magyarázattal */}
              {/* A mező a felette lévő számmezőkkel azonos, fél szélességű oszlopban; a hiba és a magyarázat teljes szélességű */}
              <div className="sm:col-span-2 grid grid-cols-1 sm:grid-cols-2 gap-x-3 gap-y-1.5 pt-2 border-t border-border">
                <div className="flex flex-col gap-1.5" data-testid="ups-taps-field">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <span className="text-ink-muted">{t("ups.taps")}</span>
                  <label className="flex items-center gap-1.5 cursor-pointer text-[11px] text-ink">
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
                </div>

                <input
                  type="number"
                  step={1}
                  min={UPSAMPLE_TAPS_MIN}
                  max={UPSAMPLE_TAPS_MAX}
                  className="aq-num-input w-full"
                  disabled={readOnly || !isFftEngine || tapsAuto}
                  aria-invalid={Boolean(tapsErr)}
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
                </div>

                {tapsErr && (
                  <div
                    className="sm:col-span-2 flex items-center gap-1.5 text-[12px] text-danger"
                    role="alert"
                    data-testid="ups-taps-error"
                  >
                    <AlertTriangle size={13} aria-hidden="true" />
                    <span>{tapsErr}</span>
                  </div>
                )}

                <span
                  className="sm:col-span-2 text-[10px] text-ink-subtle"
                  data-testid={isFftEngine ? "ups-taps-fft-hint" : "ups-taps-soxr-hint"}
                >
                  {isFftEngine ? t("ups.tapsFftHint") : t("ups.tapsSoxrHint")}
                </span>
              </div>

              {/* R16: inline validációs hiba és stopband figyelmeztetés */}
              {filterErr && (
                <div
                  className="sm:col-span-2 flex items-center gap-1.5 text-[12px] text-danger"
                  role="alert"
                  data-testid="ups-filter-error"
                >
                  <AlertTriangle size={13} aria-hidden="true" />
                  <span>{filterErr}</span>
                </div>
              )}
              {!filterErr && !isFftEngine && Number.isFinite(sbNum) && sbNum > 100 && Number.isFinite(pbNum) && (
                <div className="sm:col-span-2 text-[11px] text-warn">{t("ups.stopbandWarn")}</div>
              )}
            </div>
          )}
        </div>
      </Card>

      {/* Minden hang (rendszerhang felmintavételezés) */}
      {caps.systemUpsample === true && (
        <Card
          className="flex flex-col gap-3 text-[12px]"
          data-testid="section-system-upsample"
        >
          <label className="flex items-start gap-2.5 cursor-pointer">
            <input
              type="checkbox"
              className="mt-0.5"
              disabled={readOnly}
              checked={Boolean(opts.upsampleSystemAudio)}
              onChange={(e) => updateAudioOpts({ upsampleSystemAudio: e.target.checked })}
              data-testid="ups-system-audio-chk"
            />
            <div>
              <div className="font-medium text-ink">{t("ups.systemAudio")}</div>
              <div className="text-[11px] text-ink-muted">{t("ups.systemAudioHint")}</div>
            </div>
          </label>

          {virtualCables !== null && (
            <div className="grid grid-cols-1 md:grid-cols-2 gap-3 ps-6">
              <label className="flex flex-col gap-1">
                <span className="text-ink-muted">{t("ups.sysCapture")}</span>
                <select
                  className="aq-select w-full"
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
              </label>

              <label className="flex flex-col gap-1">
                <span className="text-ink-muted">{t("ups.sysCableRate")}</span>
                <select
                  className="aq-select w-full"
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
              </label>
            </div>
          )}
        </Card>
      )}

      {/* DSP Decramp + CPU szálak és dedikált mag */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex items-center gap-2">
          <Cpu size={15} className="text-accent" aria-hidden="true" />
          <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ups.dspTitle")}</h3>
        </div>

        <div className="grid grid-cols-1 md:grid-cols-3 gap-3">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.decrampLabel")}</span>
            <select
              className="aq-select w-full"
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
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ups.threads")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly}
              value={opts.upsampleThreads ?? 0}
              onChange={(e) => updateAudioOpts({ upsampleThreads: Number(e.target.value) })}
              data-testid="ups-threads-select"
            >
              <option value={0}>{t("ups.threadsAuto")}</option>
              <option value={1}>{t("ups.threads1")}</option>
              <option value={2}>{t("ups.threads2")}</option>
            </select>
          </label>

          {affinity && cores > 0 && (
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("ups.core")}</span>
              <select
                className="aq-select w-full"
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
            </label>
          )}
        </div>
      </Card>
      {/* Terhelés kártya: állapot, mért tartalék ívmérőn, T4, könnyítések, kapcsoló */}
      <LoadAdvisorCard readOnly={readOnly} />
    </div>
  );
}
