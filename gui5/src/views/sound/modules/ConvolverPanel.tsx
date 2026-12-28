import { useRef, useState } from "react";
import { FolderOpen, Sparkles, Trash2 } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import {
  ModulePanelHeader,
  ParamSlider,
  ParamToggle,
  stripInlineHtml,
} from "@/components/ParamControls";
import {
  decodeWavBuffer,
  generateSampleIr,
  IrChannelCountError,
  isSupportedIrChannelCount,
} from "@/dsp/irBinary";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_CONVOLVER, useDspStore } from "@/store/dspStore";
import { listenSwitchCoversOnly } from "@/views/sound/ListenSwitch";

/**
 * Convolver paraméterpanel (F-035): WAV/IRS betöltés, minta IR-ek, törlés AlertDialog, 6 paraméter.
 */
export function ConvolverPanel() {
  const fileInputRef = useRef<HTMLInputElement | null>(null);
  const [clearConfirmOpen, setClearConfirmOpen] = useState(false);
  const [statusMsg, setStatusMsg] = useState<string | null>(null);

  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.convolver);
  const eqOn = useDspStore((s) => s.modules.eq);
  const compare = useDspStore((s) => s.ab.conv);
  const conv = useDspStore((s) => s.convolver);
  const ir = useDspStore((s) => s.ir);
  const irMissingId = useDspStore((s) => s.irMissingId);

  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setConvolver = useDspStore((s) => s.setConvolver);
  const uploadIr = useDspStore((s) => s.uploadIr);
  const clearIr = useDspStore((s) => s.clearIr);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const handleFileChange = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    e.target.value = "";
    if (!file) return;

    setStatusMsg(t("cv.loading", { name: file.name }));
    try {
      const buf = await file.arrayBuffer();
      let decoded = decodeWavBuffer(buf, file.name);
      if (!decoded && typeof AudioContext !== "undefined") {
        const ac = new AudioContext();
        try {
          const ab = await ac.decodeAudioData(buf.slice(0));
          if (!isSupportedIrChannelCount(ab.numberOfChannels)) throw new IrChannelCountError(ab.numberOfChannels);
          const chCount = ab.numberOfChannels;
          const channels: Float32Array[] = [];
          for (let c = 0; c < chCount; c++) {
            channels.push(new Float32Array(ab.getChannelData(c)));
          }
          decoded = { name: file.name, sr: ab.sampleRate, frames: ab.length, channels };
        } finally {
          void ac.close();
        }
      }
      if (!decoded) {
        setStatusMsg(t("cv.badFile"));
        return;
      }
      uploadIr(decoded);
      setStatusMsg(null);
    } catch (err) {
      // Nem támogatott csatornaszám (3, 5+): a tényleges okot írjuk ki, a korábbi IR érintetlen marad
      if (err instanceof IrChannelCountError) setStatusMsg(t("cv.multiChannel", { n: err.channels }));
      else setStatusMsg(t("cv.readFail", { name: file.name }));
    }
  };

  return (
    <section className="flex flex-col gap-3" data-testid="panel-convolver">
      <ModulePanelHeader
        title={t("cv.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("convolver", next)}
        compare={compare}
        // P10: ha a színpad fölötti „Hallod” váltó pontosan erre a modulra hat (a Convolver szól, az Equalizer nem),
        // itt nem jelenik meg még egyszer. Ha az Equalizer is szól, a fenti mindkettőre hat: ez a csak a szűrőre ható
        // váltó akkor megmarad.
        onCompareChange={listenSwitchCoversOnly("conv", eqOn, enabled) ? undefined : (orig) => setModuleCompare("conv", orig)}
        testIdPrefix="conv"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">
        {stripInlineHtml(t("cv.desc"))}
      </p>

      {/* IR betöltés és minta gombok */}
      <div className="flex flex-col gap-1.5 e2-conv-files">
        <input
          ref={fileInputRef}
          type="file"
          accept=".wav,.irs,.flac,.ogg,audio/*"
          className="hidden"
          onChange={handleFileChange}
        />
        <div className="flex items-center gap-1.5 flex-wrap">
          <button
            type="button"
            className="aq-btn aq-btn-primary flex-1"
            onClick={() => fileInputRef.current?.click()}
            data-testid="btn-conv-browse"
          >
            <FolderOpen size={13} aria-hidden="true" />
            <span>{t("cv.browse")}</span>
          </button>
          {ir && (
            <button
              type="button"
              className="aq-btn aq-btn-danger-led"
              onClick={() => setClearConfirmOpen(true)}
              data-testid="btn-conv-clear"
            >
              <Trash2 size={13} aria-hidden="true" />
              <span>{t("band.delete")}</span>
            </button>
          )}
        </div>

        <div className="flex flex-wrap items-center gap-1.5">
          <button
            type="button"
            className="aq-btn flex-1"
            title={t("cv.sampleRoomTitle")}
            onClick={() => uploadIr(generateSampleIr("room"))}
            data-testid="btn-conv-sample-room"
          >
            <Sparkles size={12} aria-hidden="true" />
            <span>{t("cv.sampleRoom")}</span>
          </button>
          <button
            type="button"
            className="aq-btn flex-1"
            title={t("cv.sampleHpTitle")}
            onClick={() => uploadIr(generateSampleIr("headphone"))}
            data-testid="btn-conv-sample-hp"
          >
            <Sparkles size={12} aria-hidden="true" />
            <span>{t("cv.sampleHp")}</span>
          </button>
        </div>

        {statusMsg && (
          <div className="text-[11px] text-accent-text rounded-sm border border-border bg-surface-2 px-2 py-1">
            {statusMsg}
          </div>
        )}

        {irMissingId && (
          <div className="text-[11px] text-warn-text rounded-sm border border-border bg-surface-2 px-2 py-1.5">
            {t("cv.missingFiles", { files: irMissingId })}
          </div>
        )}
        {ir?.failed && (
          <div data-testid="cv-build-failed" role="alert" className="text-[11px] text-warn-text rounded-sm border border-border bg-surface-2 px-2 py-1.5">
            {t("cv.buildFailed")}
          </div>
        )}
      </div>

      {/* 6 Convolver paraméter */}
      <div className="flex flex-col gap-2.5 border-t border-border pt-2.5 e2-conv-params">
        <ParamSlider
          label={t("ctl.irWidth")}
          value={conv.irWidth}
          def={DEFAULT_CONVOLVER.irWidth}
          min={0}
          max={200}
          step={1}
          unit="%"
          onChange={(irWidth) => setConvolver({ irWidth })}
          testId="input-conv-irwidth"
        />
        <ParamToggle
          label="Autogain"
          checked={conv.autogain}
          onChange={(autogain) => setConvolver({ autogain })}
          testId="toggle-conv-autogain"
        />
        <ParamSlider
          label="Dry"
          value={conv.dry}
          def={DEFAULT_CONVOLVER.dry}
          min={-100}
          max={20}
          step={0.1}
          unit="dB"
          sign
          offAt={-100}
          onChange={(dry) => setConvolver({ dry })}
          testId="input-conv-dry"
        />
        <ParamSlider
          label="Wet"
          value={conv.wet}
          def={DEFAULT_CONVOLVER.wet}
          min={-100}
          max={20}
          step={0.1}
          unit="dB"
          sign
          offAt={-100}
          onChange={(wet) => setConvolver({ wet })}
          testId="input-conv-wet"
        />
        <ParamSlider
          label={t("ctl.inGain")}
          value={conv.inputGain}
          def={DEFAULT_CONVOLVER.inputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(inputGain) => setConvolver({ inputGain })}
          testId="input-conv-ingain"
        />
        <ParamSlider
          label={t("ctl.outGain")}
          value={conv.outputGain}
          def={DEFAULT_CONVOLVER.outputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(outputGain) => setConvolver({ outputGain })}
          testId="input-conv-outgain"
        />
      </div>

      <ConfirmDialog
        open={clearConfirmOpen}
        onOpenChange={setClearConfirmOpen}
        title={t("cv.clearConfirmTitle")}
        description={t("cv.clearConfirmDesc", { name: ir?.name || "IR" })}
        confirmLabel={t("band.delete")}
        danger
        onConfirm={() => clearIr()}
      />
    </section>
  );
}
