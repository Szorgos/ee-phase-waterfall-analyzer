import { ArrowRight, CheckCircle2, ChevronUp } from "lucide-react";
import { useSyncExternalStore } from "react";
import { SignalPathCard, useSignalPath } from "@/components/SignalPathCard";
import { isPhaseSmoothOn } from "@/dsp/phaseSmooth";
import { isSubsonicOn } from "@/dsp/subsonic";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { ListenSwitch } from "@/views/sound/ListenSwitch";
import type { DspModuleId } from "@/ws/protocol";

export const STORAGE_NP_DSP_OPEN = "aqulify_np_dsp_open";

interface QuickModuleDef {
  id: DspModuleId;
  labelKey: string;
  /** Teljes modulnév buborékhoz és képernyőolvasóhoz (pl. Mono → „Mono basszus”) */
  fullLabelKey?: string;
}

/** A kinyitott sáv első négy kapcsolója (a tulajdonos döntése, 2026-12-11: ezek a fő kapcsolók) */
export const CORE_DSP_MODULES: readonly QuickModuleDef[] = [
  { id: "eq", labelKey: "mod.eq" },
  { id: "convolver", labelKey: "mod.convolver" },
  { id: "mono", labelKey: "mod.mono", fullLabelKey: "mono.title" },
  { id: "limiter", labelKey: "mod.limiter" },
];

/** A kinyitott sáv további négy kapcsolója (összesen 8) */
export const EXTRA_DSP_MODULES: readonly QuickModuleDef[] = [
  { id: "loudness", labelKey: "mod.loudness" },
  { id: "bass", labelKey: "mod.bass" },
  { id: "crossfeed", labelKey: "mod.crossfeed" },
  { id: "autogain", labelKey: "mod.autogain" },
];

/** A jelút sorában a bekapcsolt modulok neve (a lánc sorrendjében); a Hangzás nézet ugyanezeket a neveket használja */
const MODULE_NAME_KEYS: readonly (readonly [DspModuleId | "subsonic" | "phaseSmooth", string])[] = [
  ["phaseSmooth", "phase.smooth.enable"],
  ["eq", "mod.eq"],
  ["convolver", "mod.convolver"],
  ["loudness", "mod.loudness"],
  ["magic", "mod.magic"],
  ["crossfeed", "mod.crossfeed"],
  ["stereo", "mod.stereo"],
  ["bass", "mod.bass"],
  ["harmonics", "mod.harmonics"],
  ["compressor", "mod.compressor"],
  ["mono", "mod.mono"],
  ["subsonic", "ctl.monoSubsonic"],
  ["autogain", "mod.autogain"],
  ["limiter", "mod.limiter"],
  ["outstage", "os.tab"],
];

// A nyitott/csukott állapot közös: a borító melletti „Profil” sor csak csukott sávnál látszik (nyitva a jelút-kártya
// mutatja), így egy adat egyszer szerepel. Mentés: `aqulify_np_dsp_open`; ha a tároló nem írható, a munkamenetig él.
const figyelok = new Set<() => void>();
let memoriaban: boolean | null = null;

function readStoredOpen(): boolean {
  try {
    const v = localStorage.getItem(STORAGE_NP_DSP_OPEN);
    if (v !== null) return v === "1";
  } catch {
    // privát mód
  }
  return memoriaban ?? false;
}

function setStoredOpen(open: boolean) {
  memoriaban = open;
  try {
    localStorage.setItem(STORAGE_NP_DSP_OPEN, open ? "1" : "0");
    memoriaban = null;
  } catch {
    // privát mód: a memóriában marad
  }
  for (const f of figyelok) f();
}

function subscribeOpen(f: () => void) {
  figyelok.add(f);
  return () => {
    figyelok.delete(f);
  };
}

/**
 * A bekapcsolt feldolgozások neve a lánc sorrendjében: ugyanez a lista a DSP-sávban és a film adatai alatt.
 * night: az éjszakai mód a futó láncon a Kompresszor helyén dolgozik (ott a saját nevén áll), és ha kell, a Limitert is bekapcsolja;
 * a felhasználó kapcsolóit nem állítja át.
 */
export function useActiveDspNames(t: (key: string) => string, night?: { limiter: boolean }): string[] {
  const modules = useDspStore((s) => s.modules);
  const subsonicOn = useDspStore(isSubsonicOn);
  const phaseSmoothOn = useDspStore(isPhaseSmoothOn);
  const on = (id: DspModuleId | "subsonic" | "phaseSmooth") =>
    id === "subsonic" ? subsonicOn : id === "phaseSmooth" ? phaseSmoothOn : modules[id] || (id === "compressor" && night !== undefined) || (id === "limiter" && night?.limiter === true);
  return MODULE_NAME_KEYS.filter(([id]) => on(id)).map(([id, key]) => t(id === "compressor" && night ? "video.night" : key));
}

/** A Most szól DSP-sávja nyitva van-e (a mentett állapot szerint). */
export function useNpDspOpen(): boolean {
  return useSyncExternalStore(subscribeOpen, readStoredOpen, readStoredOpen);
}

/**
 * Most szól DSP-sáv (asztali újradizájn, G1; DESIGN.md 2.0):
 * - Csukva: egysoros jelút felirattal (Forrás → DSP: a bekapcsolt modulok neve → Kimenet) és a jelút-jelvény
 *   (Bitpontos / Élő / Offline). Kapcsoló nem látszik: a DSP itt halk és elrejthető.
 * - Nyitva: a részletes jelút-kártya (Forrás, DSP, Kimenet, profil, BT) és a 8 ki-be kapcsoló.
 * - Ki-be kapcsolók és a „Hallod” váltó (P17); a profil és a konzol a Hangzás nézetben van.
 */
export function DspCard() {
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const offline = !connected;

  const modules = useDspStore((s) => s.modules);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const playing = usePlayerStore((s) => s.media.playing);

  // Közös jelvény és szövegek a jelút-kártyával (soha nem térhetnek el; streamingnél soha nem bitpontos, és
  // DSD → PCM, felmintavételezés vagy rátaváltás mellett sem az, L10; 100% alatti hangerőnél a buborék mondja az okot)
  const { t, badge, volumeNote, streaming, masterBypass, sourceText, outputText } = useSignalPath();

  const open = useNpDspOpen();

  const activeNames = useActiveDspNames(t);
  const dspLine = streaming
    ? t("streamer.originalFile")
    : masterBypass
      ? t("sig.dspOff")
      : activeNames.length > 0
        ? activeNames.join(" · ")
        : t("sig.noActiveDsp");
  // A buborék a darabszámot is kiírja (a sorban a nevek állnak)
  const dspTitle = streaming
    ? dspLine
    : playing
      ? t("cover.playingBadge", { n: activeNames.length })
      : t("cover.idleBadge", { n: activeNames.length });
  const toggleHint = open ? t("np.dspCollapse") : t("np.dspExpand");

  return (
    <section
      className="aq-np-dsp-card"
      data-open={open ? "true" : "false"}
      aria-label={t("sig.dsp")}
      data-testid="cover-quick-card"
    >
      <div className="aq-np-dsp-head">
        {!open && (
          <div className="aq-np-path" role="group" aria-label={t("sig.pathAria")} data-testid="np-path-line">
            <span className="aq-np-path-step">
              <span className="aq-np-path-k">{t("sig.source")}</span>
              <span className="aq-np-path-v">{sourceText}</span>
            </span>
            <ArrowRight size={12} className="aq-np-path-arrow rtl:rotate-180" aria-hidden="true" />
            <span className="aq-np-path-step">
              <span className="aq-np-path-k">{t("sig.dsp")}</span>
              <span
                className="aq-np-path-v aq-np-path-dsp"
                title={dspTitle}
                data-active={!streaming && !masterBypass && activeNames.length > 0 ? "true" : undefined}
                data-testid="cover-state-badge"
              >
                {dspLine}
              </span>
            </span>
            <ArrowRight size={12} className="aq-np-path-arrow rtl:rotate-180" aria-hidden="true" />
            <span className="aq-np-path-step">
              <span className="aq-np-path-k">{t("sig.output")}</span>
              <span className="aq-np-path-v">{outputText}</span>
            </span>
            <span
              className={`inline-flex items-center gap-1 px-2 py-0.5 rounded-full text-[11px] font-mono border shrink-0 ${
                badge.kind === "bitperfect"
                  ? "border-ok/60 bg-ok/15 text-ink"
                  : badge.kind === "offline"
                    ? "border-danger/60 bg-danger/15 text-ink"
                    : "border-border bg-surface-2 text-ink-muted"
              }`}
              title={volumeNote ?? undefined}
              data-testid="np-dsp-state-badge"
              data-signal-kind={badge.kind}
            >
              {badge.isBitperfect && <CheckCircle2 size={11} className="text-ok" aria-hidden="true" />}
              <span>{t(badge.i18nKey)}</span>
            </span>
          </div>
        )}

        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-np-dsp-toggle"
          aria-expanded={open}
          aria-controls="np-dsp-details"
          aria-label={`${t("sig.dsp")} – ${toggleHint}`}
          onClick={() => setStoredOpen(!open)}
          data-testid="btn-np-dsp-toggle"
        >
          {/* A felirat a tényleges műveletet mondja; a „DSP” a képernyőolvasónak szóló névben van */}
          <span>{toggleHint}</span>
          {/* A sor felfelé nyílik: zárva felfelé mutat, nyitva a CSS lefelé fordítja (P4) */}
          <ChevronUp size={14} className="aq-np-dsp-chevron" data-dir={open ? "down" : "up"} aria-hidden="true" />
        </button>
      </div>

      {streaming && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="cover-streamer-note">
          {t("streamer.quickNote")}
        </p>
      )}

      {open && (
        <div id="np-dsp-details" className="aq-np-dsp-details">
          <SignalPathCard embedded />
          {/* P17: ugyanaz a váltó, mint a Hangzás oldalon (művelet, állapot, letiltás); streamelt hangnál a DSP-t a
              forrás megkerüli, ott nincs mit összevetni */}
          {!streaming && (
            <div className="aq-np-dsp-listen">
              <ListenSwitch place="nowplaying" />
            </div>
          )}
          <div className="aq-np-dsp-mods">
            {[...CORE_DSP_MODULES, ...EXTRA_DSP_MODULES].map((m) => {
              const on = modules[m.id];
              const shortLabel = t(m.labelKey);
              const fullLabel = m.fullLabelKey ? t(m.fullLabelKey) : shortLabel;
              return (
                <button
                  key={m.id}
                  type="button"
                  className="aq-np-tile"
                  disabled={offline}
                  aria-disabled={offline || undefined}
                  aria-pressed={on}
                  aria-label={fullLabel}
                  title={fullLabel}
                  onClick={() => setModuleEnabled(m.id, !on)}
                  data-testid={`cover-quick-mod-${m.id}`}
                >
                  <span className="aq-np-tile-name">{shortLabel}</span>
                  {/* Csak a kinézet: az állapotot a gomb aria-pressed-je mondja, a BE/KI felirat pedig látszik */}
                  <span className="aq-led-switch aq-np-tile-state" aria-hidden="true" aria-checked={on}>
                    <span className="aq-led-dot" />
                    <span>{on ? t("mod.btnOn") : t("mod.btnOff")}</span>
                  </span>
                </button>
              );
            })}
          </div>
        </div>
      )}
    </section>
  );
}
