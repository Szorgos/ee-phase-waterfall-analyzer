import { ArrowRight, Bluetooth, CheckCircle2, Cpu, Radio, Speaker } from "lucide-react";
import { isPhaseSmoothOn } from "@/dsp/phaseSmooth";
import { isSubsonicOn } from "@/dsp/subsonic";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useListeningOriginal } from "@/views/sound/ListenSwitch";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { codecName, useVideoStore } from "@/store/videoStore";
import { formatDsdName } from "@/utils/dsdName";
import { engineSourceText } from "@/utils/engineTexts";
import { computeSignalBadge, detectSignalConversion, detectVolumeDoubt } from "@/utils/signalPathBadge";
import { isOutputBluetooth } from "@/utils/sinkUtils";
import type { DspModuleId } from "@/ws/protocol";

const DSP_MODULE_KEYS: readonly DspModuleId[] = [
  "eq",
  "convolver",
  "loudness",
  "magic",
  "crossfeed",
  "stereo",
  "bass",
  "harmonics",
  "compressor",
  "mono",
  "autogain",
  "limiter",
  "outstage",
];

function fmtRate(hz?: number | null): string {
  if (!hz || hz <= 0) return "";
  const k = hz / 1000;
  return `${k % 1 === 0 ? k.toFixed(0) : k.toFixed(1)} kHz`;
}

/**
 * A jelút szövegei és jelvénye egy helyen: a jelút-kártya és a Most szól egysoros jelútja ugyanebből dolgozik,
 * így a kettő soha nem térhet el.
 */
export function useSignalPath() {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const sampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const masterBypass = useAppStore((s) => s.masterBypass);

  const modules = useDspStore((s) => s.modules);
  const subsonicOn = useDspStore(isSubsonicOn);
  const phaseSmoothOn = useDspStore(isPhaseSmoothOn);
  const activePreset = useDspStore((s) => s.presetsDoc.active);
  const currentSink = useDspStore((s) => s.currentSink);
  const outputSinks = useDspStore((s) => s.outputSinks);

  const media = usePlayerStore((s) => s.media);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  // Streamer-célnál a lejátszó az eredeti fájlt kapja: a helyi DSP, a helyi kimenet és a profil nem része a jelútnak.
  const target = useStreamerStore((s) => s.target);
  const streaming = isStreaming(target);

  // Film: a hang dekódolva, sztereóra keverve érkezik a láncra, ezért soha nem „Bitpontos”
  const video = useVideoStore((s) => (s.engine && s.engine.status !== "idle" ? s.engine : null));

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const activeCount = DSP_MODULE_KEYS.filter((id) => modules[id]).length + (subsonicOn ? 1 : 0) + (phaseSmoothOn ? 1 : 0);
  const path = lastStatus?.path;
  const dopInfo = path?.dop && typeof path.dop === "object" ? path.dop : null;
  const dopActive = path?.dop === true || Boolean(dopInfo?.active);
  const asioInfo = path?.asio;
  const exclInfo = path?.exclusive && typeof path.exclusive === "object" ? path.exclusive : null;
  const exclActive = path?.exclusive === true || Boolean(exclInfo?.active);

  // Közös jelút-jelvény számítás (a DSP-kártya fejléce és a SignalPathCard ugyanazt a függvényt használja).
  // Az érintetlen lánc még nem bitpontos kimenet: DSD → PCM, felmintavételezés és rátaváltás mellett nem az (L10).
  // Ha a kimenet hangereje nem 100%, és nem biztos, hogy a hangkártya maga halkít, szintén nem az.
  const conversion = video ? "video" : detectSignalConversion(lastStatus, media.fmt);
  const volumeDoubt = detectVolumeDoubt(lastStatus);
  const badgeFor = (obstacle: typeof conversion | typeof volumeDoubt) =>
    computeSignalBadge(phase === "connected", streaming, path?.transparent, obstacle);
  const badge = badgeFor(conversion ?? volumeDoubt);
  const isBitperfect = badge.isBitperfect;
  // Csak akkor magyarázunk, ha egyedül a hangerő miatt nincs „Bitpontos” jelvény
  const volumeNote =
    volumeDoubt && badgeFor(conversion).isBitperfect
      ? t(volumeDoubt === "volume" ? "sig.volNotFull" : "sig.volUnknown")
      : null;

  // Bluetooth kimenet: "default" elemnél devKind, egyébként kind (isOutputBluetooth segédfüggvény)
  const isBtSink = !streaming && isOutputBluetooth(currentSink, outputSinks);

  // Forrás leírás
  const srcParts: string[] = [];
  if (video) srcParts.push(t("video.picture"));
  else if (media.available && media.app) srcParts.push(media.app);
  else if (lastStatus?.source) srcParts.push(engineSourceText(lang, lastStatus.source));
  else srcParts.push(t("engine.src"));

  const dsdName = formatDsdName(media.fmt?.dsd);
  if (video) {
    if (video.acodec) srcParts.push(codecName(video.acodec));
  } else if (dsdName) {
    srcParts.push(dsdName);
  } else {
    const playerRate = typeof path?.playerRate === "number" && Number.isFinite(path.playerRate) ? path.playerRate : 0;
    const isPlayerActive = playerRate > 0 || (typeof path?.player?.srcRate === "number" && path.player.srcRate > 0);
    const liveRate =
      typeof lastStatus?.liveUpsample?.srcRate === "number" && lastStatus.liveUpsample.srcRate > 0
        ? lastStatus.liveUpsample.srcRate
        : undefined;
    // Élő úton a rendszerhang tényleges bemeneti rátáját mutatjuk (liveUpsample.srcRate), és nem esünk vissza a motor rátájára.
    const srcRate = isPlayerActive
      ? (path?.player?.srcRate ?? media.fmt?.rate ?? sampleRate ?? lastStatus?.sr)
      : (liveRate ?? media.fmt?.rate);
    const rateStr = fmtRate(srcRate);
    if (rateStr) srcParts.push(rateStr);
  }
  // Streamer-célnál nincs helyi formátum-adat: a sor számát nevezzük meg, a helyi rátát nem.
  const sourceText = streaming ? (media.available && media.title ? media.title : "Aqulify") : srcParts.join(" · ");

  // DSP leírás
  let dspText: string;
  if (streaming) {
    dspText = t("streamer.dspSkipped");
  } else if (dopActive && dopInfo?.native) {
    dspText = t("ao.asioDsdNative");
  } else if (isBitperfect) {
    dspText = t("sig.bitperfect");
  } else if (masterBypass) {
    dspText = t("sig.dspOff");
  } else if (activeCount > 0) {
    dspText = t("sig.activeMods", { n: activeCount });
  } else {
    dspText = t("sig.noActiveDsp");
  }

  // Kimenet leírás
  const sinkObj = outputSinks.find((s) => s.name === currentSink);
  const outName =
    asioInfo?.active && asioInfo.driver
      ? `ASIO: ${asioInfo.driver}`
      : sinkObj?.label || sinkObj?.desc || lastStatus?.device || currentSink || t("sink.systemDefault");
  const outRateStr = fmtRate(outputRate ?? path?.rate ?? lastStatus?.sr);
  const outTags: string[] = [outName];
  if (exclActive && !asioInfo?.active) outTags.push("Exclusive");
  if (dopActive) outTags.push(dopInfo?.native ? "DSD" : "DoP");
  if (outRateStr) outTags.push(outRateStr);
  const outputText = streaming ? target.name || target.id : outTags.join(" · ");

  return { t, badge, isBitperfect, volumeNote, isBtSink, streaming, masterBypass, activePreset, sourceText, dspText, outputText };
}

/**
 * Aktív jelút kártya (F-005, F-050):
 * Forrás → DSP (aktív modulok / motor által igazolt Bitpontos / DSP ki) → Kimenet + aktív profil.
 * Szabály: Bitpontos jelzés CSAK akkor jelenik meg, ha a motor `path.transparent === true`-t jelent, ÉS a láncon
 * kívül sincs átalakítás (DSD → PCM, felmintavételezés, rátaváltás; `detectSignalConversion`), ÉS a kimenet hangereje
 * sem módosíthatja a jelet (`detectVolumeDoubt`; az okot a Kimenet doboza kiírja).
 */
export function SignalPathCard({
  compact = false,
  stacked = false,
  embedded = false,
}: {
  compact?: boolean;
  stacked?: boolean;
  embedded?: boolean;
}) {
  const { t, badge, isBitperfect, volumeNote, isBtSink, streaming, activePreset, sourceText, dspText, outputText } = useSignalPath();
  const listeningOriginal = useListeningOriginal() && !streaming;

  return (
    <section
      className={
        embedded
          ? "aq-signal-embedded"
          : compact
            ? "aq-card p-2.5"
            : "aq-card"
      }
      aria-label={t("sig.pathAria")}
      data-testid="signal-path-card"
      data-embedded={embedded ? "true" : undefined}
    >
      <div className="flex flex-wrap items-center justify-between gap-2 mb-2">
        <div className="flex items-center gap-2">
          <span
            className={`text-[11px] font-mono uppercase tracking-wide ${
              embedded ? "aq-signal-k" : "text-ink-subtle"
            }`}
          >
            {t("sig.title")}
          </span>
          <span
            className={`inline-flex items-center gap-1 px-1.5 py-0.5 rounded-sm text-[10px] font-mono border ${
              badge.kind === "bitperfect"
                ? "border-ok/60 bg-ok/15 text-ink"
                : badge.kind === "offline"
                  ? "border-danger/60 bg-danger/15 text-ink"
                  : embedded
                    ? "aq-signal-live-pill"
                    : "border-border bg-surface-2 text-ink-muted"
            }`}
            title={volumeNote ?? undefined}
            data-testid="signal-path-badge"
            data-signal-kind={badge.kind}
          >
            {isBitperfect && <CheckCircle2 size={10} className="text-ok" aria-hidden="true" />}
            {t(badge.i18nKey)}
          </span>
        </div>

        {activePreset && !streaming && (
          <span
            className={`text-[11px] truncate max-w-[240px] ${
              embedded ? "aq-signal-preset" : "text-ink-muted"
            }`}
          >
            {t("sig.presetPrefix", { name: activePreset })}
          </span>
        )}
      </div>

      {/* embedded: konténer-szélesség alapján 3 vízszintes lépés vagy egymás alatt; stacked: mindig egymás alatt */}
      <div
        className={
          embedded
            ? "aq-signal-steps text-[12px]"
            : `grid grid-cols-1 items-center text-[12px] ${
                stacked ? "gap-1.5 [&>svg]:hidden" : "gap-2 md:grid-cols-[1fr_auto_1fr_auto_1fr]"
              }`
        }
      >
        <div
          className={`flex items-center gap-2 px-2.5 py-1.5 rounded-sm border min-w-0 ${
            embedded ? "aq-signal-node" : "bg-surface-0 border-border"
          }`}
        >
          <Radio size={13} className={`${embedded ? "aq-signal-ico" : "text-ink-muted"} shrink-0`} aria-hidden="true" />
          <div className="min-w-0">
            <div className={`text-[10px] uppercase font-mono ${embedded ? "aq-signal-k" : "text-ink-subtle"}`}>
              {t("sig.source")}
            </div>
            <div className={`truncate font-mono text-[11px] ${embedded ? "aq-signal-v" : "text-ink"}`}>
              {sourceText}
            </div>
          </div>
        </div>

        <ArrowRight
          size={13}
          className={`shrink-0 rtl:rotate-180 ${
            embedded ? "aq-signal-arrow" : "text-ink-subtle hidden md:block"
          }`}
          aria-hidden="true"
        />

        <div
          className={`flex items-center gap-2 px-2.5 py-1.5 rounded-sm border min-w-0 ${
            embedded ? "aq-signal-node" : "bg-surface-0 border-border"
          }`}
        >
          <Cpu size={13} className={`${embedded ? "aq-signal-accent" : "text-accent"} shrink-0`} aria-hidden="true" />
          <div className="min-w-0">
            <div className={`text-[10px] uppercase font-mono ${embedded ? "aq-signal-k" : "text-ink-subtle"}`}>
              {t("sig.dsp")}
            </div>
            <div className={`truncate font-mono text-[11px] ${embedded ? "aq-signal-v" : "text-ink"}`}>
              {dspText}
            </div>
            {/* P17: „Eredeti” állásnál a doboz kimondja, hogy az Equalizer / Convolver nélküli hang szól */}
            {listeningOriginal && (
              <div
                className="truncate text-[10px] font-medium text-warn-text"
                title={t("sig.abOriginal")}
                data-testid="signal-path-ab-original"
              >
                {t("sig.abOriginal")}
              </div>
            )}
          </div>
        </div>

        <ArrowRight
          size={13}
          className={`shrink-0 rtl:rotate-180 ${
            embedded ? "aq-signal-arrow" : "text-ink-subtle hidden md:block"
          }`}
          aria-hidden="true"
        />

        <div
          className={`flex items-center gap-2 px-2.5 py-1.5 rounded-sm border min-w-0 ${
            embedded ? "aq-signal-node" : "bg-surface-0 border-border"
          }`}
        >
          <Speaker size={13} className={`${embedded ? "aq-signal-ico" : "text-ink-muted"} shrink-0`} aria-hidden="true" />
          <div className="min-w-0">
            <div className={`text-[10px] uppercase font-mono ${embedded ? "aq-signal-k" : "text-ink-subtle"}`}>
              {t("sig.output")}
            </div>
            <div className={`truncate font-mono text-[11px] ${embedded ? "aq-signal-v" : "text-ink"}`}>
              {outputText}
            </div>
            {volumeNote && (
              <div
                className={`text-[10px] mt-0.5 leading-snug ${embedded ? "aq-signal-k" : "text-ink-muted"}`}
                data-testid="signal-path-volume-note"
              >
                {volumeNote}
              </div>
            )}
            {isBtSink && (
              <div
                className={`flex items-center gap-1 text-[10px] mt-0.5 font-mono ${
                  embedded ? "aq-signal-k" : "text-ink-muted"
                }`}
              >
                <Bluetooth size={10} className="shrink-0" aria-hidden="true" />
                <span>{t("sig.btCompressed")}</span>
              </div>
            )}
          </div>
        </div>
      </div>
    </section>
  );
}
