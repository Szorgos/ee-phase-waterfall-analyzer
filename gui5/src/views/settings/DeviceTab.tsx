import { Layers, SlidersHorizontal } from "lucide-react";
import { SignalPathCard } from "@/components/SignalPathCard";
import { sortProfileNames } from "@/dsp/profileList";
import { profileOptionText } from "@/views/sound/ProfileChainUi";
import { useProfileChoice } from "@/components/useProfileChoice";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { sendEngineMessage } from "@/ws/session";
import { SetCard, SetMore, SetRow } from "./SettingsRows";

/**
 * Beállítások → Eszköz (F-072):
 * - Kimeneti eszköz (DAC) választó (`set_output_sink`), fejhallgató-profil, több kimenet
 * - Élő jelút (F-005)
 * - Ritkán kell: ugrás a Hangzás nézetre (EQ, Konvolver)
 */
export function DeviceTab({ offline = false }: { offline?: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const setActiveView = useAppStore((s) => s.setActiveView);

  const outputSinks = useDspStore((s) => s.outputSinks);
  const currentSink = useDspStore((s) => s.currentSink);
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const profile = useProfileChoice();
  const windows = useSystemStore((s) => s.lastStatus?.platform === "windows");

  // Ha név szerinti eszköz fut (nem a rendszer alapértelmezettje), a súgó sem beszélhet az alapértelmezettről.
  // Windowson a választás csak a beépített lejátszóra és a „Minden hang” hídra hat.
  const namedSink = currentSink !== "" && currentSink !== "default";
  const sinkHintKey = namedSink
    ? windows ? "sink.selectedHintWin" : "sink.selectedHint"
    : windows ? "sink.systemHint" : "sink.systemHintPlain";

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const presetNames = sortProfileNames(Object.keys(presetsDoc.presets), lang);

  const formatSinkLabel = (s: { name: string; label?: string; desc?: string; kind?: string }) => {
    const base = s.label || s.desc || s.name;
    if (s.kind && ["speaker", "analog", "usb", "hdmi", "bluetooth", "default"].includes(s.kind)) {
      return t(`sink.kind.${s.kind}`, { name: base });
    }
    return base;
  };

  return (
    <div className="aq-set-page" data-testid="settings-tab-device">
      {profile.dialog}
      <SetCard title={t("dev.tabDevice")}>
        {/* Kimeneti eszköz (DAC) */}
        <SetRow
          as="label"
          label={t("sink.label")}
          hint={<span data-testid="settings-sink-hint">{t(sinkHintKey)}</span>}
        >
          <select
            className="aq-select"
            disabled={offline}
            aria-disabled={offline || undefined}
            value={currentSink}
            onChange={(e) => sendEngineMessage({ type: "set_output_sink", sink: e.target.value })}
            aria-label={t("sink.label")}
            data-testid="settings-sink-select"
          >
            <option value="">{t("sink.systemDefault")}</option>
            {outputSinks.map((s) => (
              <option key={s.name} value={s.name}>
                {formatSinkLabel(s)}
              </option>
            ))}
          </select>
        </SetRow>

        {/* Fejhallgató-profil */}
        <SetRow as="label" label={t("dev.profileTitle")} hint={t("dev.profileHint")}>
          <select
            className="aq-select"
            disabled={offline}
            aria-disabled={offline || undefined}
            value={profile.value}
            onChange={(e) => profile.choose(e.target.value)}
            aria-label={t("dev.profileTitle")}
          >
            {!presetsDoc.active && <option value="">—</option>}
            {profile.modifiedOption}
            {presetNames.map((name) => (
              <option key={name} value={name}>
                {profileOptionText(t, presetsDoc, name)}
              </option>
            ))}
          </select>
        </SetRow>

        {/* Több kimenet: a beállítása a Hangzás nézetben nyílik */}
        <SetRow label={t("set.multiOut")} hint={t("set.multiOutHint")}>
          <button
            type="button"
            className="aq-btn"
            onClick={() => {
              setSelectedModule("outputs");
              setActiveView("sound");
            }}
          >
            <Layers size={13} aria-hidden="true" />
            <span>{t("dev.multiBtn")}</span>
          </button>
        </SetRow>
      </SetCard>

      {/* F-005: élő jelút, alatta a ritkán kellő ugrások */}
      <div className="aq-card aq-set-card aq-set-live">
        <SignalPathCard />
        <SetMore count={2}>
          <SetRow label={t("set.shortcuts")}>
            <button
              type="button"
              className="aq-btn"
              onClick={() => {
                setSelectedModule("eq");
                setActiveView("sound");
              }}
            >
              <SlidersHorizontal size={13} aria-hidden="true" />
              <span>{t("view.sound")}</span>
            </button>
            <button
              type="button"
              className="aq-btn"
              onClick={() => {
                setSelectedModule("convolver");
                setActiveView("sound");
              }}
            >
              <span>{t("dev.irBtn")}</span>
            </button>
          </SetRow>
        </SetMore>
      </div>
    </div>
  );
}
