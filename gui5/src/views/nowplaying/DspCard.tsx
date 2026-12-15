import { CheckCircle2, ChevronDown } from "lucide-react";
import { useEffect, useState } from "react";
import { SignalPathCard } from "@/components/SignalPathCard";
import { Card } from "@/components/ui/Card";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { usePlayerStore } from "@/store/playerStore";
import { computeSignalBadge, detectSignalConversion } from "@/utils/signalPathBadge";
import type { DspModuleId } from "@/ws/protocol";

export const STORAGE_NP_DSP_OPEN = "aqulify_np_dsp_open";

interface QuickModuleDef {
  id: DspModuleId;
  labelKey: string;
  /** Teljes modulnév buborékhoz és képernyőolvasóhoz (pl. Mono → „Mono és mélyvágás”) */
  fullLabelKey?: string;
}

/** Összecsukva látható 4 fő kapcsoló (a tulajdonos döntése, 2026-12-11) */
export const CORE_DSP_MODULES: readonly QuickModuleDef[] = [
  { id: "eq", labelKey: "mod.eq" },
  { id: "convolver", labelKey: "mod.convolver" },
  { id: "mono", labelKey: "mod.mono", fullLabelKey: "mono.title" },
  { id: "limiter", labelKey: "mod.limiter" },
];

/** Kinyitva látható további 4 kapcsoló (összesen 8, 4×2 rácsban) */
export const EXTRA_DSP_MODULES: readonly QuickModuleDef[] = [
  { id: "loudness", labelKey: "mod.loudness" },
  { id: "bass", labelKey: "mod.bass" },
  { id: "crossfeed", labelKey: "mod.crossfeed" },
  { id: "autogain", labelKey: "mod.autogain" },
];

function readStoredOpen(): boolean {
  try {
    return localStorage.getItem(STORAGE_NP_DSP_OPEN) === "1";
  } catch {
    return false;
  }
}

/**
 * Most szól összecsukható DSP-kártya (V3 2. lépés, DESIGN.md 2.0):
 * - Összecsukva: jelút-jelvény (Bitpontos / Élő / Offline) + 4 kapcsoló (EQ, Convolver, Mono, Limiter).
 * - Kinyitva: beágyazott SignalPathCard (Forrás, DSP, Kimenet, profil, BT) + 8 kapcsoló (4×2).
 * - Csak ki-be kapcsolók: a profil, az A/B és a konzol a Hangzás nézetben van.
 * - Nyitott/csukott állapot mentése: `aqulify_np_dsp_open`.
 */
export function DspCard() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const offline = !connected;
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const mediaFmt = usePlayerStore((s) => s.media.fmt);

  const modules = useDspStore((s) => s.modules);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);

  const [open, setOpen] = useState<boolean>(readStoredOpen);

  useEffect(() => {
    try {
      localStorage.setItem(STORAGE_NP_DSP_OPEN, open ? "1" : "0");
    } catch {
      // privát mód
    }
  }, [open]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Közös jelvény-számítás a SignalPathCard-dal (soha nem térhetnek el; streamingnél soha nem bitpontos, és
  // DSD → PCM, felmintavételezés vagy rátaváltás mellett sem az, L10)
  const badge = computeSignalBadge(
    connected,
    streaming,
    lastStatus?.path?.transparent,
    detectSignalConversion(lastStatus, mediaFmt)
  );
  const visibleModules = open ? [...CORE_DSP_MODULES, ...EXTRA_DSP_MODULES] : CORE_DSP_MODULES;

  return (
    <Card
      as="section"
      className="aq-np-dsp-card"
      data-open={open ? "true" : "false"}
      aria-label={t("view.sound")}
      data-testid="cover-quick-card"
    >
      <div className="aq-np-dsp-head">
        <div className="flex items-center gap-2 min-w-0">
          <h2 className="m-0 text-[13px] font-semibold text-ink tracking-tight shrink-0">
            {t("sig.dsp")}
          </h2>
          <span
            className={`inline-flex items-center gap-1 px-2 py-0.5 rounded-full text-[11px] font-mono border shrink-0 ${
              badge.kind === "bitperfect"
                ? "border-ok/60 bg-ok/15 text-ink"
                : badge.kind === "offline"
                  ? "border-danger/60 bg-danger/15 text-ink"
                  : "border-border bg-surface-2 text-ink-muted"
            }`}
            data-testid="np-dsp-state-badge"
            data-signal-kind={badge.kind}
          >
            {badge.isBitperfect && <CheckCircle2 size={11} className="text-ok" aria-hidden="true" />}
            <span>{t(badge.i18nKey)}</span>
          </span>
        </div>

        <button
          type="button"
          className="aq-btn aq-np-dsp-toggle"
          aria-expanded={open}
          aria-controls="np-dsp-details"
          onClick={() => setOpen((v) => !v)}
          data-testid="btn-np-dsp-toggle"
        >
          <span>{open ? t("np.dspCollapse") : t("np.dspExpand")}</span>
          <ChevronDown size={14} className="aq-np-dsp-chevron" aria-hidden="true" />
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
        </div>
      )}

      <div className="aq-np-dsp-mods" role="group" aria-label={t("view.sound")}>
        {visibleModules.map((m) => {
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
              <span className="aq-np-tile-state">
                <span className="aq-np-tile-led" aria-hidden="true" />
                <span>{on ? t("mod.btnOn") : t("mod.btnOff")}</span>
              </span>
            </button>
          );
        })}
      </div>
    </Card>
  );
}
