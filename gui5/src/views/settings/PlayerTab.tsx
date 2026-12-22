import { useState } from "react";
import { Disc3, FolderCog, ShieldAlert, Volume2 } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { Card } from "@/components/ui/Card";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { preloadStatusText } from "@/utils/preloadStatus";

/**
 * Az ASIO-hibakód lefordított oka (`ao.asioErr_<kód>`); ismeretlen kódnál általános
 * szöveg a kóddal (`ao.asioErr_other`), nem a nyers fordítási kulcs.
 */
export function asioErrorReason(lang: LangCode, code: string): string {
  const key = `ao.asioErr_${code}`;
  const translated = translate(lang, key, { code });
  if (translated !== key) return translated;
  const fallbackKey = "ao.asioErr_other";
  const fallback = translate(lang, fallbackKey, { code });
  return fallback !== fallbackKey ? fallback : code;
}

/**
 * Beállítások → Lejátszó fül (F-076):
 * - ReplayGain (off/track/album, előerősítés −15..+15 dB, túlvezérlés elleni védelem)
 * - Következő szám átmásolása előre (preload) és a hallott szám másolatának állapota (status.preload)
 * - Kizárólagos mód (WASAPI / ALSA / hog mode), hardveres hangerő (F-022 távoli tiltás)
 * - ASIO kimenet (Windows), Natív DSD / DoP (R12 ConfirmDialog figyelmeztetéssel!)
 */
export function PlayerTab({
  readOnly,
  isRemote,
}: {
  readOnly: boolean;
  isRemote: boolean;
}) {
  const lang = useAppStore((s) => s.lang);
  const opts = useSystemStore((s) => s.audioOpts);
  const caps = useSystemStore((s) => s.audioCaps);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const updateAudioOpts = useSystemStore((s) => s.updateAudioOpts);
  const openModal = useSystemStore((s) => s.openModal);

  const [dopConfirmOpen, setDopConfirmOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const platform = lastStatus?.platform ?? "";

  const exclTitleKey =
    platform === "linux"
      ? "ao.exclusiveAlsa"
      : platform === "macos"
        ? "ao.exclusiveHog"
        : "ao.exclusive";
  const exclHintKey =
    platform === "linux"
      ? "ao.exclusiveAlsaHint"
      : platform === "macos"
        ? "ao.exclusiveHogHint"
        : "ao.exclusiveHint";

  const exclDisabled = readOnly || isRemote;
  const asioDrivers = Array.isArray(caps.asioDrivers) ? caps.asioDrivers : [];
  const dopAllowed = Boolean(opts.exclusive || opts.asio);
  // A beépített lejátszó beállításait a motor csak caps.player mellett fogadja (buildAudioOptsPayload): nélküle
  // letiltva, magyarázattal (ne legyen halott vezérlő)
  const noPlayer = caps.player !== true;
  const playerDisabled = readOnly || noPlayer;
  const asioPath = lastStatus?.path?.asio;
  const preloadText = preloadStatusText(lang, lastStatus?.preload);

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] max-w-4xl" data-testid="settings-tab-player">
      {/* Beépített lejátszó: ReplayGain, preload, terhelés-tanácsadó, Zenei mappák (4b #14) */}
      <Card className="flex flex-col gap-3 text-[12px]">
        <div className="flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Volume2 size={15} className="text-accent" aria-hidden="true" />
            <h2 className="m-0 text-[14px] font-semibold text-ink">{t("ao.playerTitle")}</h2>
          </div>
          <button
            type="button"
            className="aq-btn h-[28px] text-[12px]"
            disabled={readOnly}
            aria-disabled={readOnly || undefined}
            onClick={() => openModal("libraryRoots")}
            title={t("library.btnTitle")}
            data-testid="btn-player-library-roots"
          >
            <FolderCog size={13} aria-hidden="true" />
            <span>{t("lib.roots")}</span>
          </button>
        </div>

        {noPlayer && (
          <div className="text-[11px] text-ink-muted" data-testid="ao-player-unavailable">
            {t("ao.noPlayerHint")}
          </div>
        )}

        <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("ao.replayGain")}</span>
            <select
              className="aq-select w-full"
              disabled={playerDisabled}
              value={opts.replayGain ?? "off"}
              onChange={(e) =>
                updateAudioOpts({
                  replayGain: e.target.value as "off" | "track" | "album",
                })
              }
              data-testid="ao-rg-select"
            >
              <option value="off">{t("ao.rgOff")}</option>
              <option value="track">{t("ao.rgTrack")}</option>
              <option value="album">{t("ao.rgAlbum")}</option>
            </select>
          </label>

          <label className="flex flex-col gap-1">
            <div className="flex items-center justify-between">
              <span className="text-ink-muted">{t("ao.rgPreamp")}</span>
              <span className="font-mono text-ink tabular-nums">
                {(opts.rgPreamp ?? 0) > 0 ? `+${opts.rgPreamp}` : opts.rgPreamp ?? 0} dB
              </span>
            </div>
            <input
              type="range"
              className="aq-range"
              min={-15}
              max={15}
              step={0.5}
              disabled={playerDisabled || opts.replayGain === "off"}
              value={opts.rgPreamp ?? 0}
              onChange={(e) => updateAudioOpts({ rgPreamp: Number(e.target.value) })}
              data-testid="ao-rg-preamp"
            />
          </label>
        </div>

        <label className="flex items-center gap-2 cursor-pointer">
          <input
            type="checkbox"
            disabled={playerDisabled || opts.replayGain === "off"}
            checked={opts.rgClip !== false}
            onChange={(e) => updateAudioOpts({ rgClip: e.target.checked })}
            data-testid="ao-rg-clip"
          />
          <span>{t("ao.rgClip")}</span>
        </label>

        <label className="flex items-start gap-2.5 cursor-pointer pt-1 border-t border-border">
          <input
            type="checkbox"
            className="mt-0.5"
            disabled={playerDisabled}
            checked={Boolean(opts.preload)}
            onChange={(e) => updateAudioOpts({ preload: e.target.checked })}
            data-testid="ao-preload"
          />
          <div>
            <div className="font-medium text-ink">{t("ao.preload")}</div>
            <div className="text-[11px] text-ink-muted">{t("ao.preloadHint")}</div>
          </div>
        </label>
        {preloadText && !noPlayer && (
          <div className="ps-6 text-[11px] text-ink" data-testid="ao-preload-status">
            {preloadText}
          </div>
        )}
      </Card>

      {/* Kizárólagos mód, ASIO és Natív DSD / DoP */}
      {caps.exclusive === true && (
        <Card
          className="flex flex-col gap-3 text-[12px]"
          data-testid="section-exclusive"
        >
          <div className="flex items-center justify-between gap-2">
            <div className="flex items-center gap-2">
              <Disc3 size={15} className="text-accent" aria-hidden="true" />
              <h3 className="m-0 text-[14px] font-semibold text-ink">{t(exclTitleKey)}</h3>
            </div>
            {isRemote && (
              <span
                className="flex items-center gap-1 text-[11px] text-warn"
                title={t("target.remoteForbiddenTooltip")}
              >
                <ShieldAlert size={13} aria-hidden="true" />
                <span>{t("target.remoteForbiddenTooltip")}</span>
              </span>
            )}
          </div>

          <label className="flex items-start gap-2.5 cursor-pointer">
            <input
              type="checkbox"
              className="mt-0.5"
              disabled={exclDisabled}
              checked={Boolean(opts.exclusive)}
              onChange={(e) => updateAudioOpts({ exclusive: e.target.checked })}
              data-testid="ao-exclusive-chk"
            />
            <div>
              <div className="font-medium text-ink">{t(exclTitleKey)}</div>
              <div className="text-[11px] text-ink-muted">{t(exclHintKey)}</div>
            </div>
          </label>

          {opts.exclusive && (
            <label className="flex flex-col gap-1 max-w-sm ps-6">
              <span className="text-ink-muted">{t("ao.exclVol")}</span>
              <select
                className="aq-select w-full"
                disabled={exclDisabled}
                value={opts.exclHwVolume ? "hw" : "digital"}
                onChange={(e) => updateAudioOpts({ exclHwVolume: e.target.value === "hw" })}
                data-testid="ao-excl-vol"
              >
                <option value="digital">{t("ao.exclVolDigital")}</option>
                <option value="hw">{t("ao.exclVolHw")}</option>
              </select>
              <span className="text-[11px] text-ink-muted">{t("ao.exclVolHint")}</span>
            </label>
          )}

          {/* ASIO (Windows) */}
          {caps.asio === true && (
            <div className="flex flex-col gap-2 pt-2 border-t border-border">
              <label className="flex items-start gap-2.5 cursor-pointer">
                <input
                  type="checkbox"
                  className="mt-0.5"
                  disabled={exclDisabled || asioDrivers.length === 0}
                  checked={Boolean(opts.asio)}
                  onChange={(e) => updateAudioOpts({ asio: e.target.checked })}
                  data-testid="ao-asio-chk"
                />
                <div>
                  <div className="font-medium text-ink">{t("ao.asio")}</div>
                  <div className="text-[11px] text-ink-muted">
                    {asioDrivers.length === 0 ? t("ao.asioNone") : t("ao.asioHint")}
                  </div>
                </div>
              </label>

              {asioDrivers.length > 0 && (
                <label className="flex flex-col gap-1 max-w-sm ps-6">
                  <span className="text-ink-muted">{t("ao.asioDriver")}</span>
                  <select
                    className="aq-select w-full"
                    disabled={exclDisabled}
                    value={opts.asioDriver ?? ""}
                    onChange={(e) => updateAudioOpts({ asioDriver: e.target.value })}
                    data-testid="ao-asio-driver"
                  >
                    <option value="">{t("ao.asioFirst")}</option>
                    {asioDrivers.map((drv) => (
                      <option key={drv.id} value={drv.id}>
                        {drv.name || drv.id}
                      </option>
                    ))}
                  </select>
                </label>
              )}

              {asioPath?.active && (
                <div className="ps-6 font-mono text-[11px] text-ok">
                  {t("ao.asioOn", {
                    driver: asioPath.driver || "ASIO",
                    format: asioPath.format || "PCM",
                  })}
                </div>
              )}
              {asioPath?.fallback && asioPath.error && (
                <div className="ps-6 text-[11px] text-warn">
                  {t("ao.asioFallback", {
                    reason: asioErrorReason(lang, asioPath.error),
                  })}
                </div>
              )}
              <div className="ps-6 text-[10px] text-ink-subtle">{t("ao.asioCredit")}</div>
            </div>
          )}

          {/* Natív DSD / DoP (R12 ConfirmDialog bekapcsoláskor) */}
          {caps.dop === true && (
            <div className="flex flex-col gap-1.5 pt-2 border-t border-border">
              <label className="flex items-start gap-2.5 cursor-pointer">
                <input
                  type="checkbox"
                  className="mt-0.5"
                  disabled={exclDisabled || !dopAllowed}
                  // Kizárólagos mód nélkül a DoP nem hat (a motor exclusive && dsdDop szerint kapuz): üresen látszik,
                  // a mentett érték nem változik, és kizárólagos módban visszajön
                  checked={dopAllowed && Boolean(opts.dsdDop)}
                  onChange={(e) => {
                    if (e.target.checked) {
                      setDopConfirmOpen(true);
                    } else {
                      updateAudioOpts({ dsdDop: false });
                    }
                  }}
                  data-testid="ao-dsd-dop-chk"
                />
                <div>
                  <div className="font-medium text-ink">{t("ao.dsdDop")}</div>
                  <div className="text-[11px] text-ink-muted">{t("ao.dsdDopHint")}</div>
                  {!dopAllowed && (
                    <div className="text-[11px] text-ink-muted" data-testid="ao-dsd-dop-needs-exclusive">
                      {t("ao.dsdDopNeedsExclusive")}
                    </div>
                  )}
                </div>
              </label>
            </div>
          )}
        </Card>
      )}

      {/* R12: DSD DoP zaj-figyelmeztetés */}
      <ConfirmDialog
        open={dopConfirmOpen}
        onOpenChange={setDopConfirmOpen}
        title={t("ao.dsdDop")}
        description={t("ao.dsdDopWarn")}
        confirmLabel={t("ao.enableBtn")}
        danger
        onConfirm={() => updateAudioOpts({ dsdDop: true })}
      />
    </div>
  );
}
