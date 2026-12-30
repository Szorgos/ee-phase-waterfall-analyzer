import { useState } from "react";
import { FolderCog, ShieldAlert } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_AUDIO_OPTS, useSystemStore } from "@/store/systemStore";
import { useVideoPackageStore } from "@/store/videoPackageStore";
import { preloadStatusText } from "@/utils/preloadStatus";
import { asioErrorReason, exclusiveErrorReason, heldOutput, heldOutputText, sharedInstead } from "@/utils/heldOutput";
import { macFound, macProblem } from "@/views/nowplaying/VideoPackageMac";
import { QuietRow } from "./QuietRow";
import { SetCard, SetMore, SetRow, SetSwitch } from "./SettingsRows";

export { asioErrorReason };

/** Csak a maces ablakban: a videóhoz kellő csomag állapota, és ha hiányzik vagy nem használható, a beszerzése. */
function VideoPackageRow({ t }: { t: (key: string, vars?: Record<string, string | number>) => string }) {
  const info = useVideoPackageStore((s) => s.info);
  const show = useVideoPackageStore((s) => s.show);
  if (!info?.mac) return null;
  const ready = info.state === "ready";
  return (
    <SetRow
      label={<>{t("video.pkg.title")} <span className="aq-sub-exp-badge">{t("rmic.experimental")}</span></>}
      hint={ready ? macFound(info, t) : macProblem(info.mac, null, t) || t("video.pkg.missing")}
      testId="row-video-package"
    >
      {!ready && (
        <button type="button" className="aq-btn" onClick={() => show()} data-testid="btn-player-video-package">
          {t("video.pkg.get")}
        </button>
      )}
    </SetRow>
  );
}

/**
 * Beállítások → Lejátszó fül (F-076):
 * - ReplayGain (off/track/album, előerősítés −15..+15 dB, túlvezérlés elleni védelem)
 * - Szám betöltése a memóriába (preload) és a hallott szám betöltésének állapota (status.preload)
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
  const held = heldOutput(lastStatus, opts.exclHwVolume === true);
  const sharedReason = sharedInstead(lastStatus);
  const preloadText = preloadStatusText(lang, lastStatus?.preload);
  const hasDop = caps.exclusive === true && caps.dop === true;
  const hasQuiet = caps.quietPlayback === true;
  const rgPreamp = opts.rgPreamp ?? DEFAULT_AUDIO_OPTS.rgPreamp;

  return (
    <div className="aq-set-page" data-testid="settings-tab-player">
      {/* Beépített lejátszó: zenei mappák, ReplayGain, kizárólagos mód */}
      <SetCard title={t("ao.playerTitle")}>
        {noPlayer && (
          <div className="aq-set-note" data-testid="ao-player-unavailable">
            {t("ao.noPlayerHint")}
          </div>
        )}

        <SetRow label={t("lib.roots")} hint={t("set.rootsHint")}>
          <button
            type="button"
            className="aq-btn"
            disabled={readOnly}
            aria-disabled={readOnly || undefined}
            onClick={() => openModal("libraryRoots")}
            title={t("library.btnTitle")}
            data-testid="btn-player-library-roots"
          >
            <FolderCog size={13} aria-hidden="true" />
            <span>{t("lib.roots")}</span>
          </button>
        </SetRow>

        <SetRow as="label" label={t("ao.replayGain")}>
          <select
            className="aq-select"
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
        </SetRow>

        {/* Kizárólagos mód és ASIO */}
        {caps.exclusive === true && (
          <div className="aq-set-group" data-testid="section-exclusive">
            <SetRow
              as="label"
              label={t(exclTitleKey)}
              hint={
                <>
                  {t(exclHintKey)}
                  {(held?.kind === "exclusive" || sharedReason) && (
                    <span className="aq-set-warn" data-testid="ao-excl-held">
                      {held
                        ? heldOutputText(lang, held)
                        : t("ao.exclFallback", { reason: exclusiveErrorReason(lang, sharedReason) })}
                    </span>
                  )}
                  {isRemote && (
                    <span className="aq-set-warn" title={t("target.remoteForbiddenTooltip")}>
                      <ShieldAlert size={13} aria-hidden="true" /> {t("target.remoteForbiddenTooltip")}
                    </span>
                  )}
                </>
              }
            >
              <SetSwitch
                disabled={exclDisabled}
                checked={Boolean(opts.exclusive)}
                onChange={(e) => updateAudioOpts({ exclusive: e.target.checked })}
                data-testid="ao-exclusive-chk"
              />
            </SetRow>

            {opts.exclusive && (
              <SetRow as="label" sub label={t("ao.exclVol")} hint={t("ao.exclVolHint")}>
                <select
                  className="aq-select"
                  disabled={exclDisabled}
                  value={opts.exclHwVolume ? "hw" : "digital"}
                  onChange={(e) => updateAudioOpts({ exclHwVolume: e.target.value === "hw" })}
                  data-testid="ao-excl-vol"
                >
                  <option value="digital">{t("ao.exclVolDigital")}</option>
                  <option value="hw">{t("ao.exclVolHw")}</option>
                </select>
              </SetRow>
            )}

            {/* ASIO (Windows) */}
            {caps.asio === true && (
              <>
                <SetRow
                  as="label"
                  label={t("ao.asio")}
                  hint={
                    <>
                      {asioDrivers.length === 0 ? t("ao.asioNone") : t("ao.asioHint")}
                      {asioPath?.active && (
                        <span className="aq-set-state aq-set-ok">
                          {t("ao.asioOn", {
                            driver: asioPath.driver || "ASIO",
                            format: asioPath.format || "PCM",
                          })}
                        </span>
                      )}
                      {held?.kind === "asio" && (
                        <span className="aq-set-warn" data-testid="ao-asio-held">
                          {heldOutputText(lang, held)}
                        </span>
                      )}
                      <span className="aq-set-credit">{t("ao.asioCredit")}</span>
                    </>
                  }
                >
                  <SetSwitch
                    disabled={exclDisabled || asioDrivers.length === 0}
                    checked={Boolean(opts.asio)}
                    onChange={(e) => updateAudioOpts({ asio: e.target.checked })}
                    data-testid="ao-asio-chk"
                  />
                </SetRow>

                {asioDrivers.length > 0 && (
                  <SetRow as="label" sub label={t("ao.asioDriver")}>
                    <select
                      className="aq-select"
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
                  </SetRow>
                )}
              </>
            )}
          </div>
        )}
        {!isRemote && <VideoPackageRow t={t} />}
      </SetCard>

      {/* Ritkán kell: a ReplayGain finomítása, előre másolás, natív DSD, „Audiofil úri huncutság” */}
      <div className="aq-card aq-set-card">
        <SetMore count={3 + Number(hasDop) + Number(hasQuiet)}>
          <SetRow as="label" label={t("ao.rgPreamp")}>
            <span className="aq-set-slider">
              <input
                type="range"
                className="aq-range"
                min={-15}
                max={15}
                step={0.5}
                disabled={playerDisabled || opts.replayGain === "off"}
                value={rgPreamp}
                onChange={(e) => updateAudioOpts({ rgPreamp: Number(e.target.value) })}
                {...sliderReset(t, `${DEFAULT_AUDIO_OPTS.rgPreamp} dB`, () => updateAudioOpts({ rgPreamp: DEFAULT_AUDIO_OPTS.rgPreamp }))}
                data-testid="ao-rg-preamp"
              />
              <b>{rgPreamp > 0 ? `+${rgPreamp}` : rgPreamp} dB</b>
            </span>
          </SetRow>

          <SetRow as="label" label={t("ao.rgClip")}>
            <SetSwitch
              disabled={playerDisabled || opts.replayGain === "off"}
              checked={opts.rgClip !== false}
              onChange={(e) => updateAudioOpts({ rgClip: e.target.checked })}
              data-testid="ao-rg-clip"
            />
          </SetRow>

          <SetRow
            as="label"
            label={t("ao.preload")}
            hint={
              <>
                {t("ao.preloadHint")}
                {preloadText && !noPlayer && (
                  <span className="aq-set-state" data-testid="ao-preload-status">
                    {preloadText}
                  </span>
                )}
              </>
            }
          >
            <SetSwitch
              disabled={playerDisabled}
              checked={Boolean(opts.preload)}
              onChange={(e) => updateAudioOpts({ preload: e.target.checked })}
              data-testid="ao-preload"
            />
          </SetRow>

          {/* Natív DSD / DoP (R12 ConfirmDialog bekapcsoláskor) */}
          {hasDop && (
            <SetRow
              as="label"
              label={t("ao.dsdDop")}
              hint={
                <>
                  {t("ao.dsdDopHint")}
                  {!dopAllowed && (
                    <span className="aq-set-state" data-testid="ao-dsd-dop-needs-exclusive">
                      {t("ao.dsdDopNeedsExclusive")}
                    </span>
                  )}
                </>
              }
            >
              <SetSwitch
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
            </SetRow>
          )}

          {hasQuiet && <QuietRow name={t("quiet.name")} disabled={playerDisabled} />}
        </SetMore>
      </div>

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