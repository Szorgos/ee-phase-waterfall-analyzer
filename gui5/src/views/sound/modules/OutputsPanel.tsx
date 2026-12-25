import { useEffect } from "react";
import { SlidersHorizontal } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { ModulePanelHeader } from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { multioutBoost } from "@/utils/multioutBoost";
import { multioutSkipsPlayer } from "@/utils/multioutPlayer";
import type { MultiOutOutput, MultiOutStatus } from "@/ws/protocol";

const DEFAULT_MULTIOUT: MultiOutStatus = {
  enabled: false,
  mode: "zones",
  slope: 24,
  crossovers: [80],
  outputs: [
    { sink: "", band: 0, gain: 0, delay: 0, invert: false, enabled: true },
    { sink: "", band: 1, gain: 0, delay: 0, invert: false, enabled: true },
  ],
};

function defaultCrossoversForCount(count: number): number[] {
  if (count <= 2) return [80];
  if (count === 3) return [80, 2500];
  return [80, 400, 3000];
}

function bandLabel(
  band: number,
  bandCount: number,
  t: (k: string, v?: Record<string, string | number>) => string
): string {
  if (band < 0) return t("mo.bandFull");
  if (band === 0) return t("mo.bandLow");
  if (band === bandCount - 1) return t("mo.bandHigh");
  return t("mo.bandMid", { n: band });
}

/**
 * Több kimenet / Aktív keresztváltó panel (F-044).
 * - R5: 2 mp-es get_multiout lekérdezés CSAK látható panelnél és bekapcsolt több kimenetnél fut.
 */
export function OutputsPanel() {
  const lang = useAppStore((s) => s.lang);
  const occluded = useAppStore((s) => s.occluded);
  const mo = useDspStore((s) => s.multiout) ?? DEFAULT_MULTIOUT;
  const outputSinks = useDspStore((s) => s.outputSinks);
  const editZone = useDspStore((s) => s.editZone);
  const requestMultiout = useDspStore((s) => s.requestMultiout);
  const updateMultiout = useDspStore((s) => s.updateMultiout);
  const setEditZone = useDspStore((s) => s.setEditZone);
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  const openWayEq = useDspStore((s) => s.openWayEq);
  const skipsPlayer = useSystemStore((s) => multioutSkipsPlayer(s.lastStatus));

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Panel megnyitásakor 1x frissítünk; ha engedélyezve van és látható az ablak, 2 mp-enként pollolunk (R5)
  useEffect(() => {
    requestMultiout();
  }, [requestMultiout]);

  useEffect(() => {
    if (!mo.enabled || occluded) return;
    const id = window.setInterval(() => {
      if (!document.hidden && !useAppStore.getState().occluded) {
        requestMultiout();
      }
    }, 2000);
    return () => window.clearInterval(id);
  }, [mo.enabled, occluded, requestMultiout]);

  const sinks = mo.sinks && mo.sinks.length > 0 ? mo.sinks : outputSinks;
  const count = Math.max(2, Math.min(4, mo.outputs.length || 2));
  const bandCount = mo.crossovers.length + 1;
  // A kimenetek erősítése és az út EQ a kimenet limitere előtt hat; kikapcsolt limiternél az emelés vághat
  const boost = multioutBoost(mo);

  const commit = (patch: Partial<MultiOutStatus>) => {
    updateMultiout({ ...mo, ...patch });
  };

  const setCount = (nextCount: number) => {
    const clamped = Math.max(2, Math.min(4, nextCount));
    const nextOutputs: MultiOutOutput[] = [];
    for (let i = 0; i < clamped; i++) {
      nextOutputs.push(
        mo.outputs[i] ?? {
          sink: "",
          band: i,
          gain: 0,
          delay: 0,
          invert: false,
          enabled: true,
        }
      );
    }
    const nextXovers = defaultCrossoversForCount(clamped).map((def, idx) => mo.crossovers[idx] ?? def);
    commit({ outputs: nextOutputs, crossovers: nextXovers });
  };

  const patchOutput = (idx: number, patch: Partial<MultiOutOutput>) => {
    const next = mo.outputs.map((o, i) => (i === idx ? { ...o, ...patch } : o));
    commit({ outputs: next });
  };

  return (
    <section className="flex flex-col gap-3" data-testid="panel-outputs">
      <ModulePanelHeader
        title={t("mo.title")}
        enabled={mo.enabled}
        onToggle={(enabled) => commit({ enabled })}
        testIdPrefix="mo"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">
        {mo.mode === "crossover" ? t("mo.xoverHint") : t("mo.zonesHint")}
      </p>

      {/* macOS: a beépített lejátszó hangja nem a motoron megy át, ezért a több kimenet nem hat rá */}
      {skipsPlayer && (
        <p
          role="note"
          className={`m-0 px-2.5 py-1.5 rounded-[var(--r-ctl)] border text-[11px] leading-relaxed ${
            mo.enabled ? "border-warn/50 bg-warn/10 text-warn-text" : "border-border text-ink-muted"
          }`}
          data-testid="mo-mac-player-note"
        >
          {t("mo.macPlayerNote")}
        </p>
      )}

      {/* Hangszóróvédelem: mikor juthat mégis teljes sávú hang a magassugárzóra */}
      {mo.mode === "crossover" && (
        <p
          role="note"
          className="m-0 px-2.5 py-1.5 rounded-[var(--r-ctl)] border border-warn/50 bg-warn/10 text-[11px] leading-relaxed text-warn-text"
          data-testid="mo-xover-warn"
        >
          {t("mo.xoverWarn")}
        </p>
      )}

      {/* Üzemmód + Kimenetek száma */}
      <div className="flex flex-col gap-2">
        <div className="flex flex-wrap items-center justify-between gap-2 text-[12px]">
          <span className="text-ink-muted">{t("mo.mode")}</span>
          <div className="aq-seg" role="group">
            <button
              type="button"
              aria-pressed={mo.mode === "zones"}
              onClick={() => commit({ mode: "zones" })}
              data-testid="btn-mo-mode-zones"
            >
              {t("mo.modeZones")}
            </button>
            <button
              type="button"
              aria-pressed={mo.mode === "crossover"}
              onClick={() => commit({ mode: "crossover" })}
              data-testid="btn-mo-mode-xover"
            >
              {t("mo.modeXover")}
            </button>
          </div>
        </div>

        <label className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
          <span>{t("mo.count")}</span>
          <select
            className="aq-select w-[90px] font-mono tabular-nums"
            value={count}
            onChange={(e) => setCount(Number(e.target.value))}
            data-testid="select-mo-count"
          >
            <option value={2}>2</option>
            <option value={3}>3</option>
            <option value={4}>4</option>
          </select>
        </label>

        {mo.mode === "crossover" && (
          <>
            <label className="flex items-center justify-between gap-2 text-[12px] text-ink-muted">
              <span>{t("mo.slope")}</span>
              <select
                className="aq-select min-w-0"
                value={mo.slope}
                onChange={(e) => commit({ slope: Number(e.target.value) as 12 | 24 | 48 })}
                data-testid="select-mo-slope"
              >
                <option value={12}>{t("mo.slope12")}</option>
                <option value={24}>{t("mo.slope24")}</option>
                <option value={48}>{t("mo.slope48")}</option>
              </select>
            </label>

            <div className="flex flex-col gap-1">
              <span className="text-[11px] text-ink-muted">{t("mo.xover")}</span>
              <div className="flex items-center gap-1.5 flex-wrap">
                {mo.crossovers.map((hz, i) => (
                  <NumberField
                    key={i}
                    min={20}
                    max={20000}
                    step={1}
                    value={hz}
                    format={(v) => String(Math.round(v))}
                    onChange={(val) => {
                      const next = mo.crossovers.map((x, k) => (k === i ? val : x));
                      commit({ crossovers: next });
                    }}
                    className="aq-num-input w-[84px]"
                    aria-label={`${t("mo.xover")} ${i + 1}`}
                    data-testid={`input-mo-xover-${i}`}
                  />
                ))}
              </div>
            </div>
          </>
        )}
      </div>

      {/* Emelés: a kimenet limitere visszafogja, kikapcsolt limiternél vághat */}
      {(boost.gain || boost.wayEq) && (
        <div
          role="status"
          className="flex flex-col gap-1 px-2.5 py-1.5 rounded-[var(--r-ctl)] border border-warn/50 bg-warn/10 text-[11px] leading-relaxed text-warn-text"
          data-testid="mo-boost-warn"
        >
          {boost.gain && <span data-testid="mo-boost-warn-gain">{t("mo.boostWarnGain")}</span>}
          {boost.wayEq && <span data-testid="mo-boost-warn-eq">{t("mo.boostWarnEq")}</span>}
        </div>
      )}

      {/* Kimenetkártyák */}
      <div className="flex flex-col gap-2">
        {mo.outputs.slice(0, count).map((out, idx) => {
          const isMain = idx === 0;
          const distCm = (out.delay * 34.3).toFixed(1);
          const wayBandCount = out.way?.bands?.length ?? 0;
          // A motor 1-től számozza a kimeneteket (zones: 2–4), a kártyák indexe 0-tól indul
          const runtime = mo.zones?.find((z) => z.output === idx + 1);

          return (
            <div
              key={idx}
              className="rounded-sm border border-border bg-surface-2 p-2.5 flex flex-col gap-2"
              data-testid={`mo-card-${idx}`}
            >
              <div className="flex flex-wrap items-center justify-between gap-2">
                <span className="text-[12px] font-semibold text-ink">
                  {t("mo.out", { n: idx + 1 })}
                </span>
                <div className="flex flex-wrap items-center gap-1.5">
                  {mo.mode === "zones" ? (
                    <button
                      type="button"
                      className={`aq-btn ${editZone === idx ? "aq-btn-primary" : ""}`}
                      onClick={() => {
                        setEditZone(idx);
                        setSelectedModule("eq");
                      }}
                      data-testid={`btn-mo-edit-zone-${idx}`}
                    >
                      {t("mo.edit")}
                    </button>
                  ) : (
                    <button
                      type="button"
                      className={`aq-btn ${out.way?.on ? "aq-btn-primary" : ""}`}
                      onClick={() => openWayEq(idx)}
                      data-testid={`btn-mo-wayeq-${idx}`}
                    >
                      <SlidersHorizontal size={12} aria-hidden="true" />
                      <span>
                        {t("way.editBtn")}
                        {wayBandCount > 0 ? ` (${wayBandCount})` : ""}
                      </span>
                    </button>
                  )}

                  {!isMain && (
                    <button
                      type="button"
                      role="switch"
                      aria-checked={out.enabled}
                      className="aq-led-switch"
                      onClick={() => patchOutput(idx, { enabled: !out.enabled })}
                    >
                      <span className="aq-led-dot" aria-hidden="true" />
                      <span>{out.enabled ? t("mod.btnOn") : t("mod.btnOff")}</span>
                    </button>
                  )}
                </div>
              </div>

              {/* Hangkártya választó */}
              {isMain ? (
                <div className="text-[11px] text-ink-subtle">{t("mo.mainDevice")}</div>
              ) : (
                <select
                  className="aq-select w-full"
                  value={out.sink}
                  onChange={(e) => patchOutput(idx, { sink: e.target.value })}
                  aria-label={t("mo.device")}
                  data-testid={`select-mo-sink-${idx}`}
                >
                  <option value="">{t("mo.noDevice")}</option>
                  {sinks.map((s) => (
                    <option key={s.name} value={s.name}>
                      {s.desc || s.name}
                    </option>
                  ))}
                  {out.sink && !sinks.some((s) => s.name === out.sink) && (
                    <option value={out.sink}>
                      {out.sink} ({t("mo.missing")})
                    </option>
                  )}
                </select>
              )}

              {/* Sáv választó keresztváltó módban */}
              {mo.mode === "crossover" && (
                <label className="flex items-center justify-between gap-2 text-[11px] text-ink-muted">
                  <span>{t("mo.band")}</span>
                  <select
                    className="aq-select min-w-0"
                    value={out.band}
                    onChange={(e) => patchOutput(idx, { band: Number(e.target.value) })}
                    data-testid={`select-mo-band-${idx}`}
                  >
                    <option value={-1}>{t("mo.bandFull")}</option>
                    {Array.from({ length: bandCount }, (_, b) => (
                      <option key={b} value={b}>
                        {bandLabel(b, bandCount, t)}
                      </option>
                    ))}
                  </select>
                </label>
              )}

              {/* Erősítés, késleltetés, polaritás */}
              <div className="grid grid-cols-2 gap-2 text-[11px]">
                <label className="flex flex-col gap-0.5 text-ink-muted">
                  <span>{t("mo.gain")} (dB)</span>
                  <NumberField
                    min={-24}
                    max={6}
                    step={0.1}
                    value={out.gain}
                    onChange={(gain) => patchOutput(idx, { gain })}
                    className="aq-num-input w-full"
                  />
                </label>
                <label className="flex flex-col gap-0.5 text-ink-muted">
                  <span>
                    {t("mo.delay")} ({t("mo.cm", { cm: distCm })})
                  </span>
                  <NumberField
                    min={0}
                    max={50}
                    step={0.1}
                    value={out.delay}
                    onChange={(delay) => patchOutput(idx, { delay })}
                    className="aq-num-input w-full"
                  />
                </label>
              </div>

              <label className="flex items-center justify-between text-[11px] text-ink-muted">
                <span>{t("mo.invert")}</span>
                <input
                  type="checkbox"
                  checked={out.invert}
                  onChange={(e) => patchOutput(idx, { invert: e.target.checked })}
                />
              </label>

              {/* Élő állapot (streaming / underruns) */}
              {runtime && typeof runtime.streaming === "boolean" && (
                <div className="flex items-center justify-between text-[10px] font-mono text-ink-subtle border-t border-border pt-1">
                  <span>{runtime.streaming ? t("mo.statusOk") : t("mo.statusIdle")}</span>
                  {typeof runtime.underruns === "number" && runtime.underruns > 0 && (
                    <span className="text-warn-text">{t("mo.statusUnder", { n: runtime.underruns })}</span>
                  )}
                </div>
              )}
            </div>
          );
        })}
      </div>

      <p className="m-0 text-[11px] leading-snug text-ink-subtle">{t("mo.note")}</p>
    </section>
  );
}
