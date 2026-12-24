import {
  Activity,
  AudioLines,
  Download,
  Gauge,
  GitCompareArrows,
  Headphones,
  Radio,
  Smartphone,
  Sparkles,
  Wrench,
} from "lucide-react";
import { HelpLink } from "@/help/HelpLink";
import { updatedText } from "@/dsp/storedMeasurement";
import { translate } from "@/i18n";
import { useAppStore, type ToolsPage } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { tierLabel } from "./sound/SoundQualityCard";
import type { ViewSlots } from "@/types/layout";
import { buildMeasureViewSlots } from "@/views/measure/MeasureView";
import { openMeasureView } from "@/views/measure/navigation";
import { buildCompareViewSlots, openCompareView } from "@/views/tools/compare/CompareView";
import { useCompareStore } from "@/views/tools/compare/compareStore";

function Badge({ text, active }: { text: string; active?: boolean }) {
  return (
    <span
      className={`px-2 py-0.5 rounded-sm font-mono text-[11px] border shrink-0 truncate max-w-[180px] ${
        active
          ? "border-accent/60 bg-accent/15 text-ink"
          : "border-border bg-surface-2 text-ink-muted"
      }`}
      title={text}
    >
      {text}
    </span>
  );
}

/**
 * Eszközök munkaterület (F-060):
 * 6 kártya a színpadon élő állapotjelvényekkel (inspektor nélkül; a funkciók Base UI Dialogban nyílnak).
 */
function ToolsStage() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const activePreset = useDspStore((s) => s.presetsDoc.active);
  const quality = useDspStore((s) => s.quality);
  const remoteState = useSystemStore((s) => s.remoteState);
  const openModal = useSystemStore((s) => s.openModal);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const burnRunning = useToolsStore((s) => s.burnIn.running);
  const roomPoints = useToolsStore((s) => s.room.points.length);
  const roomHasResult = useToolsStore((s) => !!s.room.result);
  const roomApplied = useToolsStore((s) => s.room.applied);
  const roomResultAt = useToolsStore((s) => s.room.resultAt);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const compareCount = useCompareStore((s) => s.items.length);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const autoEqBadgeText = activePreset
    ? activePreset.length > 24
      ? `${activePreset.slice(0, 23)}…`
      : activePreset
    : t("tools.autoEqBadge");

  const onlineDevices = (remoteState?.devices ?? []).filter((d) => d.online).length;
  const remoteBadgeText = remoteState?.enabled
    ? onlineDevices > 0
      ? t("tools.remoteOnDevices", { n: onlineDevices })
      : t("tools.stateOn")
    : t("tools.stateOff");

  return (
    <div className="flex flex-col gap-4 w-full max-w-5xl mx-auto" data-testid="tools-workspace">
      <div className="flex flex-col gap-1">
        <div className="flex items-center gap-2">
          <Wrench size={16} className="text-accent" aria-hidden="true" />
          <h1 className="m-0 text-[16px] font-semibold text-ink">{t("nav.tools")}</h1>
        </div>
        <p className="m-0 text-[12px] text-ink-muted">{t("tools.subtitle")}</p>
      </div>

      <div className="aq-tools-grid">
        {/* 1. AutoEq & Profil Importáló (F-061, F-062) */}
        <section
          className="aq-tool-card-main flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-autoeq"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <Headphones size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge text={autoEqBadgeText} active={Boolean(activePreset)} />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("imp.title")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("tools.autoEqDesc")}</p>
            <HelpLink topic="tool.autoeq" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[32px] w-full justify-center text-[12px]"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("importAutoEq")}
              data-testid="btn-tool-autoeq"
            >
              <Download size={13} aria-hidden="true" />
              <span>{t("tools.btnAutoEq")}</span>
            </button>
          </div>
        </section>

        {/* 2. Szobakorrekció (F-063 – F-067) */}
        <section
          className="aq-tool-card-main aq-tool-card-first flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-room"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <Activity size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge
                text={roomPoints > 0 ? t("meas.cardBadgePoints", { n: roomPoints }) : t("meas.cardBadge")}
                active={roomPoints > 0}
              />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("meas.cardTitle")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("meas.cardDesc")}</p>
            {/* G4-1: a legutóbbi mérés és hogy hol tart (a tárolt mérésből; kapcsolat nélkül is látszik) */}
            <p className="m-0 text-[12px] text-ink" data-testid="tool-room-state">
              {roomHasResult
                ? t(roomApplied ? "tools.roomStateApplied" : "tools.roomStateMeasured", {
                    time: updatedText(roomResultAt, Date.now(), lang) ?? "–",
                  })
                : t("tools.roomStateNone")}
            </p>
            <HelpLink topic="tool.room" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            {/* F3: a mérés és az elemzés az Eszközök › Mérés nézetben; kapcsolat nélkül is megnyitható (utolsó eredmény) */}
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[32px] w-full justify-center text-[12px]"
              onClick={() => openMeasureView()}
              data-testid="btn-tool-room"
            >
              <Activity size={13} aria-hidden="true" />
              <span>{t(roomHasResult ? "tools.roomContinue" : "meas.cardOpen")}</span>
            </button>
            <button
              type="button"
              className="aq-btn aq-tool-btn-second"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => {
                setRoomVerifyMode(false);
                setRoomStep(1);
                openModal("roomCorrection");
              }}
              data-testid="btn-tool-room-new"
            >
              <span>{t("tools.roomNew")}</span>
            </button>
          </div>
        </section>

        {/* 2b. Fejhallgatók összevetése (J5) */}
        <section
          className="flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-compare"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <GitCompareArrows size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge
                text={compareCount > 0 ? t("hpc.cardBadgeCount", { n: compareCount }) : t("hpc.cardBadge")}
                active={compareCount > 0}
              />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("hpc.cardTitle")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("hpc.cardDesc")}</p>
            <HelpLink topic="tool.compare" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[32px] w-full justify-center text-[12px]"
              onClick={() => openCompareView()}
              data-testid="btn-tool-compare"
            >
              <GitCompareArrows size={13} aria-hidden="true" />
              <span>{t("hpc.cardOpen")}</span>
            </button>
          </div>
        </section>

        {/* 3. Telefonos távirányító & Távoli gép (F-080, F-070) */}
        <section
          className="flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-remote"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <Smartphone size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge text={remoteBadgeText} active={Boolean(remoteState?.enabled)} />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("remote.title")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("tools.remoteDesc")}</p>
            <HelpLink topic="tool.remote" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[32px] w-full justify-center text-[12px]"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("remote")}
              data-testid="btn-tool-remote"
            >
              <Smartphone size={13} aria-hidden="true" />
              <span>{t("tools.btnRemote")}</span>
            </button>
            <button
              type="button"
              className="aq-btn h-[32px] w-full justify-center text-[12px]"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("targetPair")}
              data-testid="btn-tool-target-pair"
            >
              <Radio size={13} aria-hidden="true" />
              <span>{t("target.addMachine")}</span>
            </button>
          </div>
        </section>

        {/* 4. Burn-in (F-068) */}
        <section
          className="flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-burnin"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <AudioLines size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge
                text={burnRunning ? t("tools.stateRunning") : t("tools.stateStandby")}
                active={burnRunning}
              />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("burnin.title")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("tools.burnInDesc")}</p>
            <HelpLink topic="tool.burnin" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            <button
              type="button"
              className="aq-btn h-[32px] w-full justify-center text-[12px]"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("burnIn")}
              data-testid="btn-tool-burnin"
            >
              <AudioLines size={13} aria-hidden="true" />
              <span>{t("tools.btnBurnIn")}</span>
            </button>
          </div>
        </section>

        {/* 5. Automatikus profilváltó (F-069) */}
        <section
          className="flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
          data-testid="tool-card-autoprofile"
        >
          <div className="flex flex-col gap-2">
            <div className="flex items-center justify-between gap-2">
              <Sparkles size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Badge
                text={autoProfile.enabled ? t("tools.stateOn") : t("tools.stateOff")}
                active={autoProfile.enabled}
              />
            </div>
            <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
              {t("profile.autoSwitch")}
            </h2>
            <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("profile.autoDesc")}</p>
            <HelpLink topic="tool.autoprofile" short />
          </div>
          <div className="grid gap-2 pt-2 border-t border-border">
            <button
              type="button"
              className="aq-btn h-[32px] w-full justify-center text-[12px]"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("autoProfile")}
              data-testid="btn-tool-autoprofile"
            >
              <Sparkles size={13} aria-hidden="true" />
              <span>{t("tools.btnAutoProfile")}</span>
            </button>
          </div>
        </section>

        {/* 6. Hangminőség (M6) – csak ha a motor küldi */}
        {quality && (
          <section
            className="flex flex-col justify-between gap-3 rounded-md border border-border bg-surface-1 p-4"
            data-testid="tool-card-soundquality"
          >
            <div className="flex flex-col gap-2">
              <div className="flex items-center justify-between gap-2">
                <Gauge size={16} className="text-accent shrink-0" aria-hidden="true" />
                <Badge
                  text={tierLabel(quality.tier, t)}
                  active={quality.tier !== "custom"}
                />
              </div>
              <h2 className="m-0 text-[14px] font-semibold text-ink leading-snug break-words">
                {t("sq.title")}
              </h2>
              <p className="m-0 text-[12px] text-ink-muted leading-relaxed">{t("sq.desc")}</p>
            <HelpLink topic="tool.quality" short />
            </div>
            <div className="grid gap-2 pt-2 border-t border-border">
              <button
                type="button"
                className="aq-btn aq-btn-primary h-[32px] w-full justify-center text-[12px]"
                disabled={offline}
                aria-disabled={offline || undefined}
                onClick={() => openModal("soundQuality")}
                data-testid="btn-tool-soundquality"
              >
                <Gauge size={13} aria-hidden="true" />
                <span>{t("sq.openBtn")}</span>
              </button>
            </div>
          </section>
        )}
      </div>
    </div>
  );
}

/**
 * Eszközök munkaterület: 5 kártya a teljes színpadon, inspektor nélkül (az eszközök Base UI Dialogban nyílnak).
 */
export function buildToolsViewSlots(page: ToolsPage = "cards"): ViewSlots {
  // F3: a „measure” oldal az Eszközök › Mérés nézet (eszköztár, színpad, inspektor)
  if (page === "measure") return buildMeasureViewSlots();
  // J5: a „compare” oldal az Eszközök › Összevetés nézet (eszköztár, színpad, inspektor)
  if (page === "compare") return buildCompareViewSlots();
  return {
    stage: <ToolsStage />,
  };
}
