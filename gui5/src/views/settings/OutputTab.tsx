import { useState } from "react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { SetCard, SetMore, SetRow, SetSwitch } from "./SettingsRows";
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
 * Beállítások → Hangkimenet (F-073, F-074, F-075):
 * - Pufferméret, mintavétel (system/follow/fixed), újramintavételezés, ébren tartás
 * - Jelenlegi állapot (a motor jelút-adatai)
 * - Hálózat: hálózati vevő (AirPlay / shairport-sync) ha `caps.netRecv`, UPnP / DLNA lejátszó ha `caps.upnp`,
 *   hálózati lejátszók keresése; a nevek és a szűkítések a „További beállítások” részben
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
  // ott a kapcsoló letiltva, a tényleges állapottal. Ha a mező hiányzik, a régi viselkedés marad.
  const keepAwakeMissing = caps.keepAwake === false;
  const platform = lastStatus?.platform ?? "";
  const hasNetRecv = caps.netRecv === true;
  const hasUpnp = caps.upnp === true;
  const moreCount = (hasNetRecv ? 1 : 0) + (hasUpnp ? 3 : 0);

  const netRecvStatus =
    opts.netRecv && netRecvState?.state && netRecvState.state !== "stopped"
      ? netRecvState.state === "running"
        ? t("ao.netRecvRunning", { name: opts.netRecvName || "Aqulify" })
        : netRecvState.state === "missing"
          ? t("ao.netRecvMissing")
          : netRecvState.state === "failed"
            ? t("ao.netRecvFailed", { detail: netRecvState.detail || "?" })
            : netRecvState.state === "restarting"
              ? t("ao.netRecvRestarting", { detail: netRecvState.detail || "" })
              : t("ao.netRecvStarting")
      : null;

  // A motor állapotai: "running" | "failed" | "off" (`include/upnp_bridge.hpp`); nyers kód nem kerül ki
  const upnpStatus =
    upnpState?.state && ["running", "failed", "off"].includes(upnpState.state)
      ? upnpState.state === "running"
        ? upnpState.addresses && upnpState.addresses.length > 0
          ? t("ao.upnpRunning", {
              name: upnpState.name || opts.upnpName || "Aqulify",
              addr: `${upnpState.addresses.join(", ")}${upnpState.port ? `:${upnpState.port}` : ""}`,
            })
          : t("ao.upnpNoAddr")
        : upnpState.state === "failed"
          ? t("ao.upnpFailed", { detail: upnpState.error || upnpState.detail || "?" })
          : t("ao.upnpOff")
      : null;

  return (
    <div className="aq-set-page" data-testid="settings-tab-output">
      {/* Haladó hangkimenet (F-073) */}
      <SetCard title={t("ao.title")}>
        <SetRow as="label" label={t("ao.buffer")}>
          <select
            className="aq-select"
            disabled={readOnly}
            value={opts.buffer ?? 0}
            onChange={(e) => updateAudioOpts({ buffer: Number(e.target.value) })}
            data-testid="ao-buffer-select"
          >
            {BUFFER_OPTIONS.map((n) => (
              <option key={n} value={n}>
                {n === 0 ? t("ao.auto") : t("ao.frames", { n, ms: ((n / srHz) * 1000).toFixed(1) })}
              </option>
            ))}
          </select>
        </SetRow>

        <SetRow as="label" label={t("ao.rate")} hint={<span data-testid="ao-rate-hint">{t("ao.rateHint")}</span>}>
          <select
            className="aq-select"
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
        </SetRow>

        {opts.rateMode === "fixed" && (
          <SetRow as="label" sub label={t("ao.rateFixed", { rate: "" }).replace(":", "")}>
            <select
              className="aq-select"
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
          </SetRow>
        )}

        <SetRow as="label" label={t("ao.resample")}>
          <select
            className="aq-select"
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
        </SetRow>

        <SetRow
          as="label"
          label={t("ao.keepAwake")}
          hint={
            keepAwakeMissing ? (
              <span className="aq-set-warn" data-testid="ao-keepawake-missing">
                {t(
                  platform === "windows"
                    ? "ao.keepAwakeNoWin"
                    : platform === "macos"
                      ? "ao.keepAwakeNoMac"
                      : "ao.keepAwakeNoHere"
                )}
              </span>
            ) : (
              t("ao.keepAwakeHint")
            )
          }
        >
          <SetSwitch
            disabled={readOnly || keepAwakeMissing}
            checked={keepAwakeMissing ? false : Boolean(opts.keepAwake)}
            onChange={(e) => updateAudioOpts({ keepAwake: e.target.checked })}
            data-testid="ao-keepawake-chk"
          />
        </SetRow>
      </SetCard>

      {/* Jelenlegi állapot: a motor jelút-adatai */}
      {path && (
        <SetCard title={t("ao.statusTitle")}>
          <div className="aq-set-stats">
            <div>
              <span>{t("ao.pathBuffer")}</span>
              <b>
                {path.bufferSamples ?? lastStatus?.buffer_size ?? "—"} {t("ao.samples")}
              </b>
            </div>
            <div>
              <span>{t("ao.pathDsp")}</span>
              <b>{typeof path.dspLatencyMs === "number" ? `${path.dspLatencyMs.toFixed(1)} ms` : "—"}</b>
            </div>
            <div>
              <span>{t("ao.pathTotal")}</span>
              <b>{typeof path.totalLatencyMs === "number" ? `${path.totalLatencyMs.toFixed(1)} ms` : "—"}</b>
            </div>
            <div>
              <span>{t("ao.pathLoad")}</span>
              <b>
                {typeof path.loadPct === "number"
                  ? `${path.loadPct.toFixed(1)}%`
                  : typeof lastStatus?.cpu_load === "number"
                    ? `${lastStatus.cpu_load.toFixed(1)}%`
                    : "—"}
              </b>
            </div>
          </div>
        </SetCard>
      )}

      {/* Hálózat: vevő (F-074), UPnP / DLNA (F-075), hálózati lejátszók */}
      <SetCard title={t("set.network")}>
        {hasNetRecv && (
          <SetRow
            as="label"
            testId="section-netrecv"
            label={t("ao.netRecv")}
            hint={
              <>
                {t("ao.netRecvHint")}
                {netRecvStatus && <span className="aq-set-state">{netRecvStatus}</span>}
              </>
            }
          >
            <SetSwitch
              disabled={readOnly}
              checked={Boolean(opts.netRecv)}
              onChange={(e) => updateAudioOpts({ netRecv: e.target.checked })}
              data-testid="ao-netrecv-chk"
            />
          </SetRow>
        )}

        {hasUpnp && (
          <SetRow
            as="label"
            testId="section-upnp"
            label={t("ao.upnp")}
            hint={
              <>
                {t("ao.upnpHint")}
                {upnpStatus && (
                  <span className="aq-set-state" data-testid="ao-upnp-state">
                    {upnpStatus}
                  </span>
                )}
              </>
            }
          >
            <SetSwitch
              disabled={readOnly}
              checked={Boolean(opts.upnp)}
              onChange={(e) => updateAudioOpts({ upnp: e.target.checked })}
              data-testid="ao-upnp-chk"
            />
          </SetRow>
        )}

        {/* Hálózati lejátszók felismerése */}
        <StreamerList />

        {moreCount > 0 && (
          <SetMore count={moreCount}>
            {hasNetRecv && (
              <SetRow as="label" label={t("ao.netRecvName")} hint={t("ao.netRecv")}>
                <input
                  type="text"
                  className="aq-text-input"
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
              </SetRow>
            )}

            {hasUpnp && (
              <>
                <SetRow as="label" label={t("ao.upnpName")} hint={t("ao.upnp")}>
                  <input
                    type="text"
                    className="aq-text-input"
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
                </SetRow>

                <SetRow as="label" label={t("ao.upnpAllow")} hint={t("ao.upnp")}>
                  <input
                    type="text"
                    className="aq-text-input font-mono"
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
                </SetRow>

                <SetRow as="label" label={t("ao.upnpFixed")} hint={t("ao.upnp")}>
                  <SetSwitch
                    disabled={readOnly}
                    checked={Boolean(opts.upnpFixedVolume)}
                    onChange={(e) => updateAudioOpts({ upnpFixedVolume: e.target.checked })}
                    data-testid="ao-upnp-fixed-chk"
                  />
                </SetRow>
              </>
            )}
          </SetMore>
        )}
      </SetCard>
    </div>
  );
}
