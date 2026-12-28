import { useMemo, useState } from "react";
import { ChevronRight, Download, Headphones, Radio, Search } from "lucide-react";
import { HelpLink } from "@/help/HelpLink";
import { HelpMenu } from "@/help/HelpMenu";
import { buildRoomResultView, sideDeviation, type RoomResultView } from "@/dsp/roomResultView";
import { updatedText } from "@/dsp/storedMeasurement";
import type { HelpTopic } from "@/help/topics";
import { profileOptionText } from "@/views/sound/ProfileChainUi";
import { sortProfileNames } from "@/dsp/profileList";
import { translate } from "@/i18n";
import { useAppStore, type ToolsPage } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { tierLabel } from "./sound/SoundQualityCard";
import type { ViewSlots } from "@/types/layout";
import { buildMeasureViewSlots } from "@/views/measure/MeasureView";
import { openMeasureView } from "@/views/measure/navigation";
import { fmtDb } from "@/views/measure/roomFormat";
import { buildCompareViewSlots, openCompareView } from "@/views/tools/compare/CompareView";
import { useCompareStore } from "@/views/tools/compare/compareStore";

type T = (key: string, vars?: Record<string, string | number>) => string;

function Badge({ text, active, title, testId }: { text: string; active?: boolean; title?: string; testId?: string }) {
  return (
    <span className="aq-tools-badge" data-active={active ? "true" : "false"} title={title ?? text} data-testid={testId}>
      {text}
    </span>
  );
}

const CHART = { w: 560, h: 150, l: 34, r: 8, t: 10, b: 22 } as const;
const F_LO = 20;
const F_HI = 20000;
const F_TICKS: ReadonlyArray<[number, string]> = [
  [20, "20"],
  [50, "50"],
  [100, "100"],
  [200, "200"],
  [500, "500"],
  [1000, "1k"],
  [2000, "2k"],
  [5000, "5k"],
  [20000, "20k"],
];

/**
 * A legutóbbi mérés kis képe a nyitólapon: az „Előtte” (mért) és az „Utána (számított)” görbe, ugyanabból az
 * adatból, mint a Mérés „Eredmény” oldalán (`buildRoomResultView`). Csak nézni való: nincs rajta kurzor és állító.
 */
function RoomMiniChart({ view }: { view: RoomResultView }) {
  const sides = view.single ? [view.single] : [view.left, view.right].filter((s) => s !== null);
  const pw = CHART.w - CHART.l - CHART.r;
  const ph = CHART.h - CHART.t - CHART.b;
  const x = (f: number) => CHART.l + (Math.log10(f / F_LO) / Math.log10(F_HI / F_LO)) * pw;

  // A függőleges tartomány a görbékhez igazodik (legalább ±12 dB, 6 dB-es lépésben, legfeljebb ±36 dB)
  let peak = 0;
  for (const s of sides) {
    for (const ys of [s.before, s.after]) {
      for (let i = 0; i < view.freqs.length; i++) {
        const f = view.freqs[i]!;
        const v = ys[i];
        if (f >= F_LO && f <= F_HI && typeof v === "number" && Number.isFinite(v)) peak = Math.max(peak, Math.abs(v));
      }
    }
  }
  const range = Math.min(36, Math.max(12, Math.ceil(peak / 6) * 6));
  const y = (db: number) => CHART.t + ((range - Math.max(-range, Math.min(range, db))) / (2 * range)) * ph;

  const line = (ys: readonly number[]) => {
    let d = "";
    for (let i = 0; i < view.freqs.length; i++) {
      const f = view.freqs[i]!;
      const v = ys[i];
      if (f < F_LO || f > F_HI || typeof v !== "number" || !Number.isFinite(v)) continue;
      d += `${d ? "L" : "M"}${x(f).toFixed(1)} ${y(v).toFixed(1)}`;
    }
    return d;
  };

  return (
    <svg className="aq-tools-chart-svg" viewBox={`0 0 ${CHART.w} ${CHART.h}`} aria-hidden="true" data-testid="tool-room-chart">
      {F_TICKS.map(([f, label]) => (
        <g key={f}>
          <line className="aq-tools-chart-grid" x1={x(f)} x2={x(f)} y1={CHART.t} y2={CHART.t + ph} />
          <text className="aq-tools-chart-tick" x={x(f)} y={CHART.h - 6} textAnchor="middle">
            {label}
          </text>
        </g>
      ))}
      {[range, 0, -range].map((db) => (
        <g key={db}>
          <line
            className="aq-tools-chart-grid"
            data-zero={db === 0 ? "true" : undefined}
            x1={CHART.l}
            x2={CHART.l + pw}
            y1={y(db)}
            y2={y(db)}
          />
          <text className="aq-tools-chart-tick" x={CHART.l - 6} y={y(db) + 3} textAnchor="end">
            {db > 0 ? `+${db}` : db}
          </text>
        </g>
      ))}
      {sides.map((s, i) => (
        <path key={`b${i}`} className="aq-tools-chart-before" d={line(s.before)} data-series="before" />
      ))}
      {sides.map((s, i) => (
        <path key={`a${i}`} className="aq-tools-chart-after" d={line(s.after)} data-series="after" />
      ))}
    </svg>
  );
}

/**
 * Egy további eszköz sora: balra a név és a leírás, jobbra az állapot és a gombok. A sor súgócikke a kártya közös
 * „Súgó” menüjéből nyílik (K2: kártyánként egy súgóhivatkozás).
 */
function ToolRow({
  testId,
  title,
  desc,
  status,
  active,
  children,
}: {
  testId: string;
  title: string;
  desc: string;
  status: string;
  active: boolean;
  children: React.ReactNode;
}) {
  return (
    <section className="aq-tools-row" data-testid={testId}>
      <div className="aq-tools-row-text">
        <h3>{title}</h3>
        <p>{desc}</p>
      </div>
      <span className="aq-tools-row-state" data-active={active ? "true" : "false"} title={status}>
        {status}
      </span>
      <div className="aq-tools-row-ctl">{children}</div>
    </section>
  );
}

/**
 * Eszközök nyitólapja (F-060) az elfogadott terv szerint (asztal-A-eszkozok-5.png): felül a mérés kártyája a
 * legutóbbi mérés képével és a profilok kártyája (a mentett profilok keresővel és az importálóval), alatta a
 * többi eszköz egy kártyán, soronként állapottal és gombbal. Oldalsó panel nincs; az eszközök ablakban vagy saját
 * oldalon nyílnak.
 */
function ToolsStage() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const selectPreset = useDspStore((s) => s.selectPreset);
  const quality = useDspStore((s) => s.quality);
  const remoteState = useSystemStore((s) => s.remoteState);
  const openModal = useSystemStore((s) => s.openModal);
  const autoProfile = useToolsStore((s) => s.autoProfile);
  const burnRunning = useToolsStore((s) => s.burnIn.running);
  const roomPoints = useToolsStore((s) => s.room.points.length);
  const roomResult = useToolsStore((s) => s.room.result);
  const roomEqMode = useToolsStore((s) => s.room.eqMode);
  const roomApplied = useToolsStore((s) => s.room.applied);
  const roomResultAt = useToolsStore((s) => s.room.resultAt);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const compareCount = useCompareStore((s) => s.items.length);
  const [query, setQuery] = useState("");

  const t: T = (key, vars) => translate(lang, key, vars);

  const activePreset = presetsDoc.active;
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

  const roomHasResult = !!roomResult;
  // A jelvény a mérési pontok számát mondja: a folyamatban lévő mérését, vagy ha az nincs, a tárolt eredményét
  const roomPointCount = roomPoints > 0 ? roomPoints : (roomResult?.point_count ?? 0);
  const roomView = useMemo(
    () => (roomResult ? buildRoomResultView(roomResult, roomEqMode === "split") : null),
    [roomResult, roomEqMode]
  );
  // A terv jelvénye („4,1 → 1,3 dB”): csak tárolt mérésből, ugyanabból a számításból, mint az Eredmény oldal fő száma
  const roomDev = useMemo(() => (roomView ? sideDeviation(roomView, "both") : null), [roomView]);
  const roomStateText = roomHasResult
    ? t(roomApplied ? "tools.roomStateApplied" : "tools.roomStateMeasured", {
        time: updatedText(roomResultAt, Date.now(), lang) ?? "–",
      })
    : t("tools.roomStateNone");

  const presetNames = useMemo(
    () => sortProfileNames(Object.keys(presetsDoc.presets), lang),
    [presetsDoc.presets, lang]
  );
  const needle = query.trim().toLocaleLowerCase(lang);
  const shownPresets = needle ? presetNames.filter((n) => n.toLocaleLowerCase(lang).includes(needle)) : presetNames;
  const presetMeta = (name: string): string => {
    const p = presetsDoc.presets[name];
    if (!p) return "";
    if (p.ir) return p.ir.name ?? "";
    const preamp = p.preamp ?? 0;
    return `${t("eq.tableCount", { n: p.bands.length })} · ${t("canvas.preamp", { v: preamp.toFixed(1) })}`;
  };

  const moreCount = quality ? 5 : 4;
  // a kártya közös súgómenüje: a sorok cikkei a sorok sorrendjében
  const moreTopics: HelpTopic[] = ["tool.compare", "tool.remote", "tool.burnin", "tool.autoprofile"];
  if (quality) moreTopics.push("tool.quality");

  return (
    <div className="aq-tools" data-testid="tools-workspace">
      <header className="aq-tools-head">
        <h1>{t("nav.tools")}</h1>
        <p>{t("tools.subtitle")}</p>
      </header>

      <div className="aq-tools-top">
        {/* Mérés és szobakorrekció (F-063 – F-067): a legnagyobb kártya, a legutóbbi mérés képével */}
        <section className="aq-card aq-tools-room" data-testid="tool-card-room">
          <div className="aq-tools-card-head">
            <div className="aq-tools-title">
              <h2>{t("meas.cardTitle")}</h2>
              {(roomPointCount > 0 || !roomHasResult) && (
                <Badge
                  text={roomPointCount > 0 ? t("meas.cardBadgePoints", { n: roomPointCount }) : t("meas.cardBadge")}
                  active={roomPointCount > 0}
                />
              )}
              {roomDev && (
                <Badge
                  text={t("tools.roomDevBadge", { before: fmtDb(roomDev.before, lang), after: fmtDb(roomDev.after, lang) })}
                  title={t("tools.roomDevTitle", { before: fmtDb(roomDev.before, lang), after: fmtDb(roomDev.after, lang) })}
                  active
                  testId="tool-room-dev"
                />
              )}
            </div>
            <div className="aq-tools-actions">
              <button
                type="button"
                className="aq-btn"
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
              {/* F3: a mérés és az elemzés az Eszközök › Mérés nézetben; kapcsolat nélkül is megnyitható (utolsó eredmény) */}
              <button
                type="button"
                className="aq-btn aq-btn-primary"
                onClick={() => openMeasureView()}
                data-testid="btn-tool-room"
              >
                <span>{t(roomHasResult ? "tools.roomContinue" : "meas.cardOpen")}</span>
                <ChevronRight size={14} aria-hidden="true" />
              </button>
            </div>
          </div>
          <p className="aq-tools-desc">{t("meas.cardDesc")}</p>

          {/* G4-1: a legutóbbi mérés és hogy hol tart (a tárolt mérésből; kapcsolat nélkül is látszik) */}
          <div className="aq-tools-chart" data-empty={roomView ? undefined : "true"}>
            {roomView ? (
              <RoomMiniChart view={roomView} />
            ) : (
              <p data-testid="tool-room-state">{roomStateText}</p>
            )}
          </div>
          <div className="aq-tools-room-foot">
            {roomView && (
              <>
                <span className="aq-tools-legend" data-series="before">
                  {t("res.before")}
                </span>
                <span className="aq-tools-legend" data-series="after">
                  {t("res.after")}
                </span>
                <p className="aq-tools-room-state" data-testid="tool-room-state">
                  {roomStateText}
                </p>
              </>
            )}
            <HelpLink topic="tool.room" short />
          </div>
        </section>

        {/* AutoEq & Profil Importáló (F-061, F-062): a mentett profilok keresővel, alul az importáló */}
        <section className="aq-card aq-tools-profiles" data-testid="tool-card-autoeq">
          <div className="aq-tools-card-head">
            <div className="aq-tools-title">
              <Headphones size={16} aria-hidden="true" />
              <h2>{t("imp.title")}</h2>
            </div>
            <div className="aq-tools-actions">
              <HelpLink topic="tool.autoeq" short />
              {/* a lapon egy kiemelt gomb van (a mérés megnyitása); az importáló sima gomb */}
              <button
                type="button"
                className="aq-btn"
                disabled={offline}
                aria-disabled={offline || undefined}
                onClick={() => openModal("importAutoEq")}
                data-testid="btn-tool-autoeq"
              >
                <Download size={13} aria-hidden="true" />
                <span>{t("tools.btnAutoEq")}</span>
              </button>
            </div>
          </div>
          <div className="aq-tools-desc-row">
            <p className="aq-tools-desc">{t("tools.autoEqDesc")}</p>
            <Badge text={autoEqBadgeText} active={Boolean(activePreset)} />
          </div>

          <label className="aq-tools-search">
            <Search size={14} aria-hidden="true" />
            <input
              type="search"
              value={query}
              onChange={(e) => setQuery(e.target.value)}
              placeholder={t("preset.searchPh")}
              aria-label={t("preset.searchPh")}
              data-testid="tool-profile-search"
            />
            <span className="aq-tools-count" data-testid="tool-profile-count">
              {t("tools.profilesCount", { n: shownPresets.length })}
            </span>
          </label>

          {shownPresets.length === 0 ? (
            <p className="aq-tools-empty" data-testid="tool-profile-none">
              {t(presetNames.length === 0 ? "tools.profilesNone" : "tools.profilesNoMatch")}
            </p>
          ) : (
            <ul className="aq-tools-profile-list" data-testid="tool-profile-list">
              {shownPresets.map((name) => {
                const isActive = name === activePreset;
                return (
                  <li key={name} data-active={isActive ? "true" : "false"} data-testid="tool-profile-row">
                    <span className="aq-tools-profile-text">
                      <b title={name}>{profileOptionText(t, presetsDoc, name)}</b>
                      <small>{presetMeta(name)}</small>
                    </span>
                    {isActive ? (
                      <span className="aq-tools-profile-active">{t("sig.active")}</span>
                    ) : (
                      <button
                        type="button"
                        className="aq-btn"
                        disabled={offline}
                        aria-disabled={offline || undefined}
                        aria-label={`${t("bj.apply")}: ${name}`}
                        onClick={() => selectPreset(name)}
                        data-testid="btn-tool-profile-apply"
                      >
                        {t("bj.apply")}
                      </button>
                    )}
                  </li>
                );
              })}
            </ul>
          )}
        </section>
      </div>

      {/* A többi eszköz egy kártyán: soronként név, leírás, állapot és gomb */}
      <section className="aq-card aq-tools-more" data-testid="tools-more">
        <header className="aq-tools-more-head">
          <h2>{t("tools.more")}</h2>
          <span className="aq-tools-more-count">{t("tools.moreCount", { n: moreCount })}</span>
          {/* a sorok cikkei egy helyről: soronként nem ismétlődik a „Súgó” felirat */}
          <HelpMenu topics={moreTopics} testId="tools-more-help" />
        </header>

        {/* Fejhallgatók összevetése (J5) */}
        <ToolRow
          testId="tool-card-compare"
          title={t("hpc.cardTitle")}
          desc={t("hpc.cardDesc")}
          status={compareCount > 0 ? t("hpc.cardBadgeCount", { n: compareCount }) : t("hpc.cardBadge")}
          active={compareCount > 0}
        >
          <button type="button" className="aq-btn" onClick={() => openCompareView()} data-testid="btn-tool-compare">
            <span>{t("hpc.cardOpen")}</span>
          </button>
        </ToolRow>

        {/* Telefonos távirányító & Távoli gép (F-080, F-070) */}
        <ToolRow
          testId="tool-card-remote"
          title={t("remote.title")}
          desc={t("tools.remoteDesc")}
          status={remoteBadgeText}
          active={Boolean(remoteState?.enabled)}
        >
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("targetPair")}
            data-testid="btn-tool-target-pair"
          >
            <Radio size={13} aria-hidden="true" />
            <span>{t("target.addMachine")}</span>
          </button>
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("remote")}
            data-testid="btn-tool-remote"
          >
            <span>{t("tools.btnRemote")}</span>
          </button>
        </ToolRow>

        {/* Burn-in (F-068) */}
        <ToolRow
          testId="tool-card-burnin"
          title={t("burnin.title")}
          desc={t("tools.burnInDesc")}
          status={burnRunning ? t("tools.stateRunning") : t("tools.stateStandby")}
          active={burnRunning}
        >
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("burnIn")}
            data-testid="btn-tool-burnin"
          >
            <span>{t("tools.btnBurnIn")}</span>
          </button>
        </ToolRow>

        {/* Automatikus profilváltó (F-069) */}
        <ToolRow
          testId="tool-card-autoprofile"
          title={t("profile.autoSwitch")}
          desc={t("profile.autoDesc")}
          status={autoProfile.enabled ? t("tools.stateOn") : t("tools.stateOff")}
          active={autoProfile.enabled}
        >
          <button
            type="button"
            className="aq-btn"
            disabled={offline}
            aria-disabled={offline || undefined}
            onClick={() => openModal("autoProfile")}
            data-testid="btn-tool-autoprofile"
          >
            <span>{t("tools.btnAutoProfile")}</span>
          </button>
        </ToolRow>

        {/* Hangminőség (M6) – csak ha a motor küldi */}
        {quality && (
          <ToolRow
            testId="tool-card-soundquality"
            title={t("sq.title")}
            desc={t("sq.desc")}
            status={tierLabel(quality.tier, t)}
            active={quality.tier !== "custom"}
          >
            <button
              type="button"
              className="aq-btn"
              disabled={offline}
              aria-disabled={offline || undefined}
              onClick={() => openModal("soundQuality")}
              data-testid="btn-tool-soundquality"
            >
              <span>{t("sq.openBtn")}</span>
            </button>
          </ToolRow>
        )}
      </section>
    </div>
  );
}

/**
 * Eszközök munkaterület: a nyitólap a teljes színpadon, oldalsó panel nélkül (az eszközök ablakban vagy saját
 * oldalon nyílnak).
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
