import { Headphones, Layers, SlidersHorizontal, Speaker } from "lucide-react";
import { SignalPathCard } from "@/components/SignalPathCard";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { sendEngineMessage } from "@/ws/session";

/**
 * Beállítások → Eszköz fül (F-072):
 * - Kimeneti eszköz (DAC) választó (`set_output_sink`)
 * - Fejhallgató-profil gyorsválasztó, EQ / Konvolver / Több kimenet / Zenei mappák ugrások
 * - Aktív jelút összefoglaló (F-005)
 */
export function DeviceTab({ offline = false }: { offline?: boolean }) {
  const lang = useAppStore((s) => s.lang);
  const setActiveView = useAppStore((s) => s.setActiveView);

  const outputSinks = useDspStore((s) => s.outputSinks);
  const currentSink = useDspStore((s) => s.currentSink);
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const selectPreset = useDspStore((s) => s.selectPreset);
  const windows = useSystemStore((s) => s.lastStatus?.platform === "windows");

  // Ha név szerinti eszköz fut (nem a rendszer alapértelmezettje), a súgó sem beszélhet az alapértelmezettről.
  // Windowson a választás csak a beépített lejátszóra és a „Minden hang” hídra hat.
  const namedSink = currentSink !== "" && currentSink !== "default";
  const sinkHintKey = namedSink
    ? windows ? "sink.selectedHintWin" : "sink.selectedHint"
    : windows ? "sink.systemHint" : "sink.systemHintPlain";

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const presetNames = Object.keys(presetsDoc.presets);

  const formatSinkLabel = (s: { name: string; label?: string; desc?: string; kind?: string }) => {
    const base = s.label || s.desc || s.name;
    if (s.kind && ["speaker", "analog", "usb", "hdmi", "bluetooth", "default"].includes(s.kind)) {
      return t(`sink.kind.${s.kind}`, { name: base });
    }
    return base;
  };

  return (
    <div className="flex flex-col gap-[var(--gap-bento,12px)] max-w-4xl" data-testid="settings-tab-device">
      {/* Kimeneti eszköz (DAC) */}
      <Card className="flex flex-col gap-3">
        <div className="flex items-center gap-2">
          <Speaker size={15} className="text-accent" aria-hidden="true" />
          <h2 className="m-0 text-[14px] font-semibold text-ink">{t("sink.label")}</h2>
        </div>

        <div className="flex flex-wrap items-center justify-between gap-3">
          <select
            className="aq-select flex-1 min-w-[240px]"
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

          <button
            type="button"
            className="aq-btn h-[30px] text-[12px]"
            onClick={() => {
              setSelectedModule("outputs");
              setActiveView("sound");
            }}
          >
            <Layers size={13} aria-hidden="true" />
            <span>{t("dev.multiBtn")}</span>
          </button>
        </div>

        <p className="m-0 text-[11px] text-ink-muted" data-testid="settings-sink-hint">
          {t(sinkHintKey)}
        </p>
      </Card>

      {/* Fejhallgató-profil és gyors műveletek */}
      <Card className="flex flex-col gap-3">
        <div className="flex items-center gap-2">
          <Headphones size={15} className="text-accent" aria-hidden="true" />
          <h2 className="m-0 text-[14px] font-semibold text-ink">{t("dev.profileTitle")}</h2>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <select
            className="aq-select flex-1 min-w-[220px] max-w-[340px]"
            disabled={offline}
            aria-disabled={offline || undefined}
            value={presetsDoc.active ?? ""}
            onChange={(e) => {
              if (e.target.value) selectPreset(e.target.value);
            }}
            aria-label={t("dev.profileTitle")}
          >
            {!presetsDoc.active && <option value="">—</option>}
            {presetNames.map((name) => (
              <option key={name} value={name}>
                {name}
              </option>
            ))}
          </select>

          <div className="aq-eqbtns">
          <button
            type="button"
            className="aq-btn h-[30px] text-[12px]"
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
            className="aq-btn h-[30px] text-[12px]"
            onClick={() => {
              setSelectedModule("convolver");
              setActiveView("sound");
            }}
          >
            <span>{t("dev.irBtn")}</span>
          </button>
          </div>
        </div>

        <p className="m-0 text-[11px] text-ink-muted">{t("dev.profileHint")}</p>
      </Card>

      {/* F-005: Aktív jelút */}
      <SignalPathCard />
    </div>
  );
}
