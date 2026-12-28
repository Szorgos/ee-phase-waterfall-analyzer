import { useEffect, useMemo, useRef } from "react";
import { Calculator, Check, ChevronRight, Ear, SlidersHorizontal, Square } from "lucide-react";
import { uiColor, type ChartLayers } from "@/components/chart/MeasureChart";
import { ReasonButton } from "@/components/ReasonButton";
import {
  buildDetailedView,
  cardDeviation,
  detailedBlock,
  detailedElsewhere,
  detailedReasonKey,
  detailedSelectable,
  mergeDips,
  ROOM_DETAILED_CAP,
  type CorrectionChoice,
} from "@/dsp/detailedCorrection";
import { roomAnyOff } from "@/dsp/roomMath";
import type { RoomResultView } from "@/dsp/roomResultView";
import { useAppStore } from "@/store/appStore";
import { useDetailedStore, type ListenState } from "@/store/detailedStore";
import { useDspStore } from "@/store/dspStore";
import { convolverBlock } from "@/store/roomConvolver";
import { useToolsStore } from "@/store/toolsStore";
import type { GuardZone, MeasurementResultMessage } from "@/ws/protocol";
import { RoomApplyRow, UnsavedIrFix } from "@/views/measure/roomApply";
import { fmtDb } from "@/views/measure/roomFormat";
import type { T } from "@/views/measure/useMeasureModel";

export const useDetailedCap = (): boolean => useDspStore((s) => s.caps.includes(ROOM_DETAILED_CAP));

/** Hz a felület nyelve szerinti ezreselválasztóval, tizedes nélkül. */
const fmtHz = (v: number, lang: string) => Math.round(v).toLocaleString(lang);

function Change({ before, after, lang }: { before: number; after: number; lang: string }) {
  return (
    <span className="aq-res-card-num">
      {fmtDb(before, lang)} dB <ChevronRight size={13} aria-hidden="true" /> <b>{fmtDb(after, lang)} dB</b>
    </span>
  );
}

/**
 * A két korrekció egymás mellett (caps „room_detailed”). A kiválasztott kártya adja az „Utána” görbét, a korrekció árát
 * és az oldalsó panel gombjait. A Részletes csak gombra számolódik; az „arrébb ülve” szám mindig a kihagyásos
 * ellenőrzésé, nem a saját pontos (szebb) érték.
 */
export function CorrectionCards({
  t,
  simpleView,
  simpleCostDb,
  simpleFilters,
  onDetails,
}: {
  t: T;
  simpleView: RoomResultView;
  /** Az Egyszerű hangerő-ára (dB, pozitív; 0: nincs). */
  simpleCostDb: number;
  simpleFilters: { on: number; total: number };
  onDetails: () => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const room = useToolsStore((s) => s.room);
  const { status, error, result, outdated, choice } = useDetailedStore();
  const request = useDetailedStore((s) => s.request);
  const choose = useDetailedStore((s) => s.choose);

  const elsewhere = result ? detailedElsewhere(result) : null;
  const detView = result ? buildDetailedView(simpleView, result) : null;
  const selectable = detailedSelectable(result);
  const block = detailedBlock({
    connected,
    measuring: room.sweepRunning || room.levelCheckRunning,
    fromFile: room.loadedFromFile,
    result: room.result,
    points: room.points,
  });
  const recommended: CorrectionChoice | null = result && result.advice !== "none" ? result.advice : null;
  // A kihagyásos szám a motor teljes, oldalankénti javaslatára szól
  const simplePartial = roomAnyOff(room.bandOff) || room.eqMode !== "split";

  const card = (id: CorrectionChoice) => {
    const dev = cardDeviation(id === "simple" ? simpleView : (detView ?? simpleView));
    const cost = id === "simple" ? simpleCostDb : (result?.gainCostDb ?? 0);
    const kept = elsewhere?.kept[id];
    const applied = room.applied && (room.appliedDetailed !== null) === (id === "detailed");
    const picked = result !== null && choice === id;
    const ready = id === "simple" || selectable;
    return (
      <section className="aq-res-card aq-res-choice" data-picked={picked || undefined} data-testid={`res-card-${id}`} key={id}>
        <div className="aq-res-card-head">
          <h3 className="aq-res-card-title">{t(`res.card.${id}`)}</h3>
          {recommended === id && (
            <span className="aq-res-badge" data-testid={`res-recommended-${id}`}>
              {t("res.card.recommended")}
            </span>
          )}
          {applied && (
            <span className="aq-res-card-sub" data-testid={`res-applied-${id}`}>
              <Check size={12} aria-hidden="true" /> {t("res.step.applied")}
            </span>
          )}
        </div>
        <p className="aq-res-hint" data-testid={id === "simple" ? "res-simple-filters" : undefined}>
          {id === "simple" ? t("res.simple.filters", simpleFilters) : t("res.det.sub")}
        </p>
        {ready ? (
          <dl className="aq-res-facts">
            {dev && (
              <div data-testid={`res-here-${id}`}>
                <dt>{t("res.card.here")}</dt>
                <dd>
                  <Change before={dev.before} after={dev.after} lang={lang} />
                </dd>
              </div>
            )}
            {elsewhere && (
              <div data-testid={`res-elsewhere-${id}`}>
                <dt>{t(id === "simple" && simplePartial ? "res.card.elsewhereAll" : "res.card.elsewhere")}</dt>
                <dd>
                  <Change before={elsewhere.none} after={elsewhere[id]} lang={lang} />
                  {typeof kept === "number" && (
                    <span className="aq-res-hint">{t("res.card.kept", { p: Math.round(kept * 100) })}</span>
                  )}
                </dd>
              </div>
            )}
            <div data-testid={`res-cost-${id}`}>
              <dt>{t("res.card.cost")}</dt>
              <dd>{cost >= 0.05 ? t("res.card.costDb", { db: fmtDb(cost, lang) }) : t("res.card.costNone")}</dd>
            </div>
          </dl>
        ) : (
          <p className="aq-res-hint">{t("res.det.notSelectable")}</p>
        )}
        <div className="aq-res-card-actions">
          {result && (
            <ReasonButton
              className="aq-btn aq-res-details-btn"
              aria-pressed={picked}
              reason={!ready ? t("why.notReady") : null}
              onClick={() => choose(id)}
              data-testid={`btn-res-choose-${id}`}
            >
              {picked && <Check size={13} aria-hidden="true" />}
              <span>{t(picked ? "res.card.picked" : "res.card.pick")}</span>
            </ReasonButton>
          )}
          {(picked || (!result && id === "simple")) && (
            <button type="button" className="aq-btn aq-res-details-btn" onClick={onDetails} data-testid="btn-res-details">
              <SlidersHorizontal size={13} aria-hidden="true" />
              <span>{t("res.simple.details")}</span>
            </button>
          )}
        </div>
      </section>
    );
  };

  return (
    <div className="aq-res-choices-wrap" data-testid="res-choices">
      {result && (
        <p className="aq-res-why" role="status" data-testid="res-why">
          {t(detailedReasonKey(result))}
        </p>
      )}
      <div className="aq-res-choices">
        {card("simple")}
        {result ? (
          card("detailed")
        ) : (
          <section className="aq-res-card aq-res-choice" data-testid="res-card-detailed">
            <div className="aq-res-card-head">
              <h3 className="aq-res-card-title">{t("res.card.detailed")}</h3>
              {room.applied && room.appliedDetailed && (
                <span className="aq-res-card-sub" data-testid="res-applied-detailed">
                  <Check size={12} aria-hidden="true" /> {t("res.step.applied")}
                </span>
              )}
            </div>
            <p className="aq-res-hint">{t("res.det.intro")}</p>
            {outdated && status === "idle" && (
              <p className="aq-res-hint" role="status" data-testid="res-det-outdated">
                {t("res.det.outdated")}
              </p>
            )}
            {status === "error" && (
              <p className="m-0 text-[11px] text-warn" role="alert" data-testid="res-det-error">
                {t("res.det.error", { code: error ?? "" })}
              </p>
            )}
            <button
              type="button"
              className="aq-btn aq-res-details-btn"
              disabled={status === "running" || block !== null}
              aria-describedby="res-det-block"
              onClick={() => request()}
              data-testid="btn-res-det-compute"
            >
              <Calculator size={13} aria-hidden="true" />
              <span>{t(status === "running" ? "res.det.running" : "res.det.compute")}</span>
            </button>
            {block && status !== "running" && (
              <p id="res-det-block" className="aq-res-hint" data-testid="res-det-block">
                {t(`res.det.block.${block}`, { n: room.points.length })}
              </p>
            )}
          </section>
        )}
      </div>
    </div>
  );
}

/**
 * „Hallgasd meg” három állással: mindkét korrekció szűrőfájlként, a motor által azonos becsült hangerőre igazítva szól.
 * Az oldal elhagyásakor a próba véget ér, és a lánc előtte lévő állapota visszaáll.
 */
export function ListenTrialBar({ t }: { t: T }) {
  const { result, listening, busy, actionError } = useDetailedStore();
  const listen = useDetailedStore((s) => s.listen);
  const end = useDetailedStore((s) => s.endListening);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const subsonicEngineHz = useDspStore((s) => s.subsonicEngineHz);
  useEffect(() => () => void useDetailedStore.getState().endListening(), []);
  const states: ListenState[] = ["original", "simple", "detailed"];
  // A próba a Convolver szűrőjének helyére a sajátjait tölti: ha az nem tölthető vissza, a három állás előre le van tiltva
  const ir = useDspStore((s) => s.ir);
  const irBlock = useMemo(() => convolverBlock(ir), [ir]);
  const block = listening === null && !busy ? irBlock : null;
  // Sikertelen vagy letiltott állapotban a fókuszkeret se jelöljön meg egy állást: az okra kerül
  const seg = useRef<HTMLDivElement>(null);
  const note = useRef<HTMLSpanElement>(null);
  const stopped = !busy && listening === null && (block !== null || actionError !== null);
  useEffect(() => {
    if (stopped && seg.current?.contains(document.activeElement)) note.current?.focus({ preventScroll: true });
  }, [stopped]);
  return (
    <section className="aq-res-listen" aria-label={t("res.listen.title")} data-testid="res-listen">
      <span className="aq-res-listen-title">
        <Ear size={15} aria-hidden="true" />
        {t("res.listen.title")}
      </span>
      <div ref={seg} className="aq-seg aq-res-listen-seg" role="group" aria-label={t("res.listen.title")} aria-describedby="res-listen-note">
        {states.map((s) => (
          <ReasonButton
            key={s}
            aria-pressed={listening === s}
            reason={
              !connected
                ? t("mcal.err.not_sent")
                : busy
                  ? t("why.busy")
                  : block !== null
                    ? t(`res.listen.block.${block}`)
                    : s === "detailed" && !detailedSelectable(result)
                      ? t("why.notReady")
                      : null
            }
            onClick={() => void listen(s)}
            data-testid={`btn-res-listen-${s}`}
          >
            {t(s === "original" ? "res.listen.original" : `res.card.${s}`)}
          </ReasonButton>
        ))}
      </div>
      {listening !== null && (
        <button type="button" className="aq-btn aq-res-details-btn" onClick={end} data-testid="btn-res-listen-end">
          <Square size={12} aria-hidden="true" />
          <span>{t("res.listen.end")}</span>
        </button>
      )}
      <span ref={note} id="res-listen-note" className="aq-res-listen-note" role="status" tabIndex={-1} data-testid="res-listen-note">
        {t(
          busy
            ? "res.listen.preparing"
            : block
              ? `res.listen.err.${block}`
              : actionError
                ? `res.listen.err.${actionError}`
                : listening !== null
                  ? "res.listen.trial"
                  : "res.listen.idle"
        )}
      </span>
      {block && <UnsavedIrFix t={t} block={block} id="btn-res-listen-ir" />}
      {(subsonicEngineHz ?? 0) > 0 && (
        <span className="aq-res-listen-sub" data-testid="res-listen-subsonic">
          {t("res.listen.subsonicBoth")}
        </span>
      )}
      <RoomApplyRow t={t} />
    </section>
  );
}

/** Ahol a korrekció szándékosan nem (vagy nem teljesen) javít: védett sávok és kihagyott kioltások. */
export function CautionList({
  t,
  zones,
  result,
  detailedDips,
}: {
  t: T;
  zones: readonly GuardZone[];
  result: MeasurementResultMessage;
  /** A Részletes kihagyott kioltásai, ha az a kiválasztott; különben `null` (az Egyszerűéi látszanak). */
  detailedDips: readonly number[] | null;
}) {
  const lang = useAppStore((s) => s.lang);
  const dips = detailedDips
    ? mergeDips(detailedDips)
    : mergeDips(result.skipped_dips, result.skipped_dips_left, result.skipped_dips_right);
  if (zones.length === 0 && dips.length === 0) return null;
  const list = new Intl.ListFormat(lang, { type: "conjunction" }).format(dips.map((f) => `${fmtHz(f, lang)} Hz`));
  return (
    <section className="aq-res-card" data-testid="res-caution">
      <h3 className="aq-res-card-title">{t("res.caution.title")}</h3>
      <ul className="aq-res-caution">
        {zones.map((z) => (
          <li key={z.lo_hz} data-testid="res-caution-zone">
            {t(z.reason === "hum" ? (detailedDips ? "res.caution.humDetailed" : "res.caution.hum") : "res.caution.other", {
              lo: fmtHz(z.lo_hz, lang),
              hi: fmtHz(z.hi_hz, lang),
            })}
          </li>
        ))}
        {dips.length > 0 && <li data-testid="res-caution-dips">{t("res.caution.dips", { list })}</li>}
      </ul>
    </section>
  );
}

/** A védett sávok halvány sávja a grafikonon, a görbék alatt, felirattal. */
export function guardLayer(zones: readonly GuardZone[], label: string): ChartLayers | undefined {
  if (zones.length === 0) return undefined;
  return {
    under: (ctx, g) => {
      ctx.save();
      const color = uiColor(g.colors, "--warn");
      for (const z of zones) {
        const a = Math.max(g.plot.l, g.xOf(Math.max(z.lo_hz, g.domain[0])));
        const b = Math.min(g.plot.l + g.plot.w, g.xOf(Math.min(z.hi_hz, g.domain[1])));
        if (!(b > a)) continue;
        ctx.globalAlpha = 0.16;
        ctx.fillStyle = color;
        ctx.fillRect(a, g.plot.t, b - a, g.plot.h);
        ctx.globalAlpha = 1;
        ctx.fillStyle = uiColor(g.colors, "--ink-muted");
        ctx.font = "10px sans-serif";
        ctx.textAlign = "center";
        ctx.textBaseline = "bottom";
        ctx.fillText(label, (a + b) / 2, g.plot.t + g.plot.h - 4);
      }
      ctx.restore();
    },
  };
}
