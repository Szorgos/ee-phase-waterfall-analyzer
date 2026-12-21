import { useState } from "react";
import { Activity, Cast, Radio, Sliders } from "lucide-react";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { StreamerList } from "./StreamerList";

const BUFFER_OPTIONS = [0, 64, 128, 256, 512, 1024, 2048, 4096] as const;
const FIXED_RATES = [44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000] as const;
const RESAMPLE_QUALITIES = [
  { v: -1, k: "ao.qDef" },
  { v: 2, k: "ao.q2" },
  { v: 6, k: "ao.q6" },
  { v: 10, k: "ao.q10" },
  { v: 14, k: "ao.q14" },
] as const;

/**
 * Beállítások → Hangkimenet fül (F-073, F-074, F-075):
 * - Pufferméret, mintavétel (system/follow/fixed), újramintavételezés, ébren tartás
 * - Jelút telemetria kártya
 * - Hálózati vevő (AirPlay / shairport-sync) ha `caps.netRecv`
 * - UPnP / DLNA lejátszó ha `caps.upnp`
 */
export function OutputTab({ readOnly }: { readOnly: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const sampleRate = useAppStore((s) => s.sampleRate);

  const opts = useSystemStore((s) => s.audioOpts);
  const caps = useSystemStore((s) => s.audioCaps);
  const netRecvState = useSystemStore((s) => s.netRecvState);
  const upnpState = useSystemStore((s) => s.upnpState);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const updateAudioOpts = useSystemStore((s) => s.updateAudioOpts);

  const [netNameDraft, setNetNameDraft] = useState<string | null>(null);
  const [upnpNameDraft, setUpnpNameDraft] = useState<string | null>(null);
  const [upnpAllowDraft, setUpnpAllowDraft] = useState<string | null>(null);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const srHz = lastStatus?.sr ?? sampleRate ?? 48000;
  const path = lastStatus?.path;
  // A Windows- és a macOS-motor a caps-ban keepAwake:false-t ad, és a beállítást mindig hamisra állítja:
  // ott a jelölőnégyzet letiltva, a tényleges állapottal. Ha a mező hiányzik, a régi viselkedés marad.
  const keepAwakeMissing = caps.keepAwake === false;
  const platform = lastStatus?.platform ?? "";

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] max-w-4xl" data-testid="settings-tab-output">
      {/* Haladó hangkimenet (F-073) */}
      <Card className="flex flex-col gap-3">
        <div className="flex items-center gap-2">
          <Sliders size={15} className="text-accent" aria-hidden="true" />
          <h2 className="m-0 text-[14px] font-semibold text-ink">{t("ao.title")}</h2>
        </div>

        <div className="grid grid-cols-1 md:grid-cols-2 gap-3 text-[12px]">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ao.buffer")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly}
              value={opts.buffer ?? 0}
              onChange={(e) => updateAudioOpts({ buffer: Number(e.target.value) })}
              data-testid="ao-buffer-select"
            >
              {BUFFER_OPTIONS.map((n) => (
                <option key={n} value={n}>
                  {n === 0
                    ? t("ao.auto")
                    : t("ao.frames", { n, ms: ((n / srHz) * 1000).toFixed(1) })}
                </option>
              ))}
            </select>
          </label>

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ao.rate")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly}
              value={opts.rateMode ?? "system"}
              onChange={(e) =>
                updateAudioOpts({
                  rateMode: e.target.value as "system" | "follow" | "fixed",
                })
              }
              data-testid="ao-ratemode-select"
            >
              <option value="system">{t("ao.rateSystem")}</option>
              <option value="follow">{t("ao.rateFollow")}</option>
              <option value="fixed">
                {t("ao.rateFixed", { rate: `${((opts.fixedRate ?? 48000) / 1000).toFixed(1)} kHz` })}
              </option>
            </select>
            <span className="text-[11px] text-ink-subtle" data-testid="ao-rate-hint">
              {t("ao.rateHint")}
            </span>
          </label>

          {opts.rateMode === "fixed" && (
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("ao.rateFixed", { rate: "" }).replace(":", "")}</span>
              <select
                className="aq-select w-full"
                disabled={readOnly}
                value={opts.fixedRate ?? 48000}
                onChange={(e) => updateAudioOpts({ fixedRate: Number(e.target.value) })}
                data-testid="ao-fixedrate-select"
              >
                {FIXED_RATES.map((r) => (
                  <option key={r} value={r}>
                    {(r / 1000).toFixed(r % 1000 === 0 ? 0 : 1)} kHz
                  </option>
                ))}
              </select>
            </label>
          )}

          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ao.resample")}</span>
            <select
              className="aq-select w-full"
              disabled={readOnly}
              value={opts.resampleQuality ?? -1}
              onChange={(e) => updateAudioOpts({ resampleQuality: Number(e.target.value) })}
              data-testid="ao-resample-select"
            >
              {RESAMPLE_QUALITIES.map((q) => (
                <option key={q.v} value={q.v}>
                  {t(q.k)}
                </option>
              ))}
            </select>
          </label>
        </div>

        <label
          className={`flex items-start gap-2.5 text-[12px] pt-1 ${keepAwakeMissing ? "cursor-not-allowed" : "cursor-pointer"}`}
        >
          <input
            type="checkbox"
            className="mt-0.5"
            disabled={readOnly || keepAwakeMissing}
            checked={keepAwakeMissing ? false : Boolean(opts.keepAwake)}
            onChange={(e) => updateAudioOpts({ keepAwake: e.target.checked })}
            data-testid="ao-keepawake-chk"
          />
          <div>
            <div className={`font-medium ${keepAwakeMissing ? "text-ink-muted" : "text-ink"}`}>
              {t("ao.keepAwake")}
            </div>
            {keepAwakeMissing ? (
              <div className="text-[11px] text-warn" data-testid="ao-keepawake-missing">
                {t(
                  platform === "windows"
                    ? "ao.keepAwakeNoWin"
                    : platform === "macos"
                      ? "ao.keepAwakeNoMac"
                      : "ao.keepAwakeNoHere"
                )}
              </div>
            ) : (
              <div className="text-[11px] text-ink-muted">{t("ao.keepAwakeHint")}</div>
            )}
          </div>
        </label>
      </Card>

      {/* Jelút telemetria kártya */}
      {path && (
        <Card className="flex flex-col gap-2 text-[12px]">
          <div className="flex items-center gap-2">
            <Activity size={14} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[13px] font-semibold text-ink">{t("ao.statusTitle")}</h3>
          </div>
          <div className="grid grid-cols-2 sm:grid-cols-4 gap-2 font-mono text-[11px]">
            <div className="p-2 rounded-sm bg-surface-0 border border-border">
              <div className="text-ink-subtle">{t("ao.pathBuffer")}</div>
              <div className="text-ink tabular-nums">
                {path.bufferSamples ?? lastStatus?.buffer_size ?? "—"} {t("ao.samples")}
              </div>
            </div>
            <div className="p-2 rounded-sm bg-surface-0 border border-border">
              <div className="text-ink-subtle">{t("ao.pathDsp")}</div>
              <div className="text-ink tabular-nums">
                {typeof path.dspLatencyMs === "number" ? `${path.dspLatencyMs.toFixed(1)} ms` : "—"}
              </div>
            </div>
            <div className="p-2 rounded-sm bg-surface-0 border border-border">
              <div className="text-ink-subtle">{t("ao.pathTotal")}</div>
              <div className="text-ink tabular-nums">
                {typeof path.totalLatencyMs === "number"
                  ? `${path.totalLatencyMs.toFixed(1)} ms`
                  : "—"}
              </div>
            </div>
            <div className="p-2 rounded-sm bg-surface-0 border border-border">
              <div className="text-ink-subtle">{t("ao.pathLoad")}</div>
              <div className="text-ink tabular-nums">
                {typeof path.loadPct === "number"
                  ? `${path.loadPct.toFixed(1)}%`
                  : typeof lastStatus?.cpu_load === "number"
                    ? `${lastStatus.cpu_load.toFixed(1)}%`
                    : "—"}
              </div>
            </div>
          </div>
        </Card>
      )}

      {/* Hálózati vevő (F-074) */}
      {caps.netRecv === true && (
        <Card
          className="flex flex-col gap-3 text-[12px]"
          data-testid="section-netrecv"
        >
          <div className="flex items-center gap-2">
            <Radio size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ao.netRecv")}</h3>
          </div>

          <label className="flex items-start gap-2.5 cursor-pointer">
            <input
              type="checkbox"
              className="mt-0.5"
              disabled={readOnly}
              checked={Boolean(opts.netRecv)}
              onChange={(e) => updateAudioOpts({ netRecv: e.target.checked })}
              data-testid="ao-netrecv-chk"
            />
            <div>
              <div className="font-medium text-ink">{t("ao.netRecv")}</div>
              <div className="text-[11px] text-ink-muted">{t("ao.netRecvHint")}</div>
            </div>
          </label>

          <label className="flex flex-col gap-1 max-w-sm">
            <span className="text-ink-muted">{t("ao.netRecvName")}</span>
            <input
              type="text"
              className="aq-text-input w-full"
              maxLength={50}
              disabled={readOnly}
              value={netNameDraft ?? opts.netRecvName ?? ""}
              onChange={(e) => setNetNameDraft(e.target.value)}
              onBlur={() => {
                if (netNameDraft !== null) {
                  updateAudioOpts({ netRecvName: netNameDraft.trim().slice(0, 50) });
                  setNetNameDraft(null);
                }
              }}
              data-testid="ao-netrecv-name"
            />
          </label>

          {opts.netRecv && netRecvState?.state && netRecvState.state !== "stopped" && (
            <div className="text-[11px] text-ink-muted font-mono">
              {netRecvState.state === "running"
                ? t("ao.netRecvRunning", { name: opts.netRecvName || "Aqulify" })
                : netRecvState.state === "missing"
                  ? t("ao.netRecvMissing")
                  : netRecvState.state === "failed"
                    ? t("ao.netRecvFailed", { detail: netRecvState.detail || "?" })
                    : netRecvState.state === "restarting"
                      ? t("ao.netRecvRestarting", { detail: netRecvState.detail || "" })
                      : t("ao.netRecvStarting")}
            </div>
          )}
        </Card>
      )}

      {/* UPnP / DLNA lejátszó (F-075) */}
      {caps.upnp === true && (
        <Card
          className="flex flex-col gap-3 text-[12px]"
          data-testid="section-upnp"
        >
          <div className="flex items-center gap-2">
            <Cast size={15} className="text-accent" aria-hidden="true" />
            <h3 className="m-0 text-[14px] font-semibold text-ink">{t("ao.upnp")}</h3>
          </div>

          <label className="flex items-start gap-2.5 cursor-pointer">
            <input
              type="checkbox"
              className="mt-0.5"
              disabled={readOnly}
              checked={Boolean(opts.upnp)}
              onChange={(e) => updateAudioOpts({ upnp: e.target.checked })}
              data-testid="ao-upnp-chk"
            />
            <div>
              <div className="font-medium text-ink">{t("ao.upnp")}</div>
              <div className="text-[11px] text-ink-muted">{t("ao.upnpHint")}</div>
            </div>
          </label>

          <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("ao.upnpName")}</span>
              <input
                type="text"
                className="aq-text-input w-full"
                maxLength={64}
                disabled={readOnly}
                value={upnpNameDraft ?? opts.upnpName ?? ""}
                onChange={(e) => setUpnpNameDraft(e.target.value)}
                onBlur={() => {
                  if (upnpNameDraft !== null) {
                    updateAudioOpts({ upnpName: upnpNameDraft.trim().slice(0, 64) });
                    setUpnpNameDraft(null);
                  }
                }}
                data-testid="ao-upnp-name"
              />
            </label>

            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("ao.upnpAllow")}</span>
              <input
                type="text"
                className="aq-text-input w-full font-mono"
                maxLength={512}
                disabled={readOnly}
                placeholder={t("ao.upnpAllowPh")}
                value={upnpAllowDraft ?? opts.upnpAllow ?? ""}
                onChange={(e) => setUpnpAllowDraft(e.target.value)}
                onBlur={() => {
                  if (upnpAllowDraft !== null) {
                    updateAudioOpts({ upnpAllow: upnpAllowDraft.trim().slice(0, 512) });
                    setUpnpAllowDraft(null);
                  }
                }}
                data-testid="ao-upnp-allow"
              />
            </label>
          </div>

          <label className="flex items-center gap-2 cursor-pointer">
            <input
              type="checkbox"
              disabled={readOnly}
              checked={Boolean(opts.upnpFixedVolume)}
              onChange={(e) => updateAudioOpts({ upnpFixedVolume: e.target.checked })}
              data-testid="ao-upnp-fixed-chk"
            />
            <span>{t("ao.upnpFixed")}</span>
          </label>

          {/* A motor állapotai: "running" | "failed" | "off" (`include/upnp_bridge.hpp`); nyers kód nem kerül ki */}
          {upnpState?.state && ["running", "failed", "off"].includes(upnpState.state) && (
            <div className="text-[11px] text-ink-muted font-mono" data-testid="ao-upnp-state">
              {upnpState.state === "running"
                ? upnpState.addresses && upnpState.addresses.length > 0
                  ? t("ao.upnpRunning", {
                      name: upnpState.name || opts.upnpName || "Aqulify",
                      addr: `${upnpState.addresses.join(", ")}${upnpState.port ? `:${upnpState.port}` : ""}`,
                    })
                  : t("ao.upnpNoAddr")
                : upnpState.state === "failed"
                  ? t("ao.upnpFailed", { detail: upnpState.error || upnpState.detail || "?" })
                  : t("ao.upnpOff")}
            </div>
          )}
        </Card>
      )}

      {/* Hálózati lejátszók felismerése */}
      <StreamerList />
    </div>
  );
}
