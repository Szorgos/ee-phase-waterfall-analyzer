import { useState } from "react";
import { CheckCircle2, ClipboardCheck, Sliders } from "lucide-react";
import { useAppStore } from "@/store/appStore";
import { ROOM_DETAILED_CAP } from "@/dsp/detailedCorrection";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import {
  eqPayloadToRefineBand,
  hasRoomVerifyCap,
  isSumVerifyRound,
  planRoomRefine,
  roomCurveSmoothing,
  useToolsStore,
  type RoomSmoothing,
} from "@/store/toolsStore";
import { phoneNoticeKey } from "@/dsp/storedMeasurement";
import { bandResidualRmsDb, refineRows, verifyTrend, VERIFY_OCTAVE_CENTERS, type RefineRow } from "@/dsp/verifyMath";
import type { MeasurementBand, MeasurementResultMessage, RefineStopReason } from "@/ws/protocol";
import type { T } from "@/views/measure/useMeasureModel";

/** Egy tizedes dB a nyelv tizedesjelével, valódi mínuszjellel; `signed`: pozitívnál is előjel. */
export function formatDb1(v: number, lang: string, signed = false): string {
  return new Intl.NumberFormat(lang || "en", {
    minimumFractionDigits: 1,
    maximumFractionDigits: 1,
    signDisplay: signed ? "exceptZero" : "auto",
    useGrouping: false,
  })
    .format(v)
    .replace("-", "−");
}

const finite = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);

/** A leállási okok szövegkulcsai (a terv 2.6/6. pontja). */
export const VERIFY_STOP_KEYS: Readonly<Record<RefineStopReason, string>> = {
  no_improvement: "verify.stop.no_improvement",
  below_spread: "verify.stop.below_spread",
  max_rounds: "verify.stop.max_rounds",
  nothing_to_refine: "verify.stop.nothing_to_refine",
  chain_changed: "verify.stop.chain_changed",
  channel_mismatch: "verify.stop.channel_mismatch",
};

/** Van-e ellenőrző pont az eredményben (az „Ellenőrzés” rész csak ekkor látszik). */
export function hasVerifyData(res: MeasurementResultMessage | null | undefined): boolean {
  return !!res && (res.verify_point_count ?? 0) > 0;
}

function smoothingText(s: RoomSmoothing | null, t: T): string {
  if (s === null) return t("verify.smoothUnknown");
  return s === "var" ? t("meas.smooth.var") : t("verify.smoothOct", { d: s });
}

/** Javaslattáblázat egy csatornára: a változott és az új sorok, a változatlanok összecsukva. */
function ProposalTable({
  rows,
  title,
  lang,
  t,
  testId,
}: {
  rows: RefineRow[];
  title?: string;
  lang: string;
  t: T;
  testId: string;
}) {
  const [showAll, setShowAll] = useState(false);
  const changed = rows.filter((r) => r.changed);
  const same = rows.length - changed.length;
  const shown = showAll ? rows : changed;
  const hz = (b: MeasurementBand) => formatDb1(b.freq, lang);
  const g = (b: MeasurementBand) => formatDb1(b.gainDb, lang, true);
  const q = (b: MeasurementBand) =>
    new Intl.NumberFormat(lang || "en", { minimumFractionDigits: 1, maximumFractionDigits: 2, useGrouping: false }).format(b.q);
  return (
    <div className="flex flex-col gap-1" data-testid={testId}>
      {title && <span className="text-[11px] text-ink-muted">{title}</span>}
      <ul className="m-0 p-0 list-none flex flex-col gap-0.5 max-h-[12rem] overflow-auto">
        {shown.map((r) => (
          <li
            key={r.index}
            className="flex items-baseline gap-2 font-mono text-[11px] tabular-nums text-ink"
            data-testid={`${testId}-row-${r.index}`}
            data-changed={r.changed ? "true" : "false"}
          >
            <span className="min-w-0">
              {r.cur && Math.abs(r.cur.freq - r.next.freq) > 0.05
                ? // A frekvencia is mozdult: a régit is kiírjuk (különben a sor változatlannak látszhat; U4 élő próba)
                  t("verify.rowChangedFreq", {
                    f0: hz(r.cur),
                    f1: hz(r.next),
                    g0: g(r.cur),
                    g1: g(r.next),
                    q0: q(r.cur),
                    q1: q(r.next),
                  })
                : r.cur
                ? t("verify.rowChanged", { f: hz(r.next), g0: g(r.cur), g1: g(r.next), q0: q(r.cur), q1: q(r.next) })
                : t("verify.rowNew", { f: hz(r.next), g1: g(r.next), q1: q(r.next) })}
            </span>
            {!r.cur && (
              <span className="ms-auto shrink-0 px-1 rounded-sm bg-accent/15 text-accent-text font-sans" data-testid={`${testId}-new-${r.index}`}>
                {t("verify.newBand")}
              </span>
            )}
          </li>
        ))}
      </ul>
      {same > 0 && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost self-start"
          aria-expanded={showAll}
          onClick={() => setShowAll((v) => !v)}
          data-testid={`${testId}-unchanged`}
        >
          {showAll ? t("verify.hideUnchanged") : t("verify.unchanged", { n: same })}
        </button>
      )}
    </div>
  );
}

/**
 * U3d: az inspektor „Ellenőrzés” része (terv 2.6, 3.2). A számok a motor mezőiből jönnek (kör, RMS, javaslat,
 * leállási ok); csak a sávonkénti táblázatot számolja a felület, és ennek a fejléce ezt ki is mondja. A javaslat a
 * „Finomítás alkalmazása” gombbal kerül a láncba (az alkalmazás tartalma: `toolsStore.applyRoomRefine`).
 */
export function VerifyPanel({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const applyRoomRefine = useToolsStore((s) => s.applyRoomRefine);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const openModal = useSystemStore((s) => s.openModal);
  // Csak a szükséges mezők (a dsp tároló gyakran frissül; a teljes tárolóra feliratkozva minden frissítés újrarajzolna)
  const caps = useDspStore((s) => s.caps);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const bandsL = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const preamp = useDspStore((s) => s.preamp);
  const dsp = { eqSplit, bands: bandsL, bandsR, preamp };
  const verifyCap = hasRoomVerifyCap(caps);
  const res = room.result;
  if (!res || !hasVerifyData(res)) return null;

  const f1 = (v: number, signed = false) => formatDb1(v, lang, signed);
  const round = res.verify_round;
  const maxRounds = res.refine_max_rounds;
  const band = res.verify_residual_band_hz;
  const fromFile = room.loadedFromFile;
  // L4: a mostani kör összeg-mérés (a két hangfal együtt): nincs bal / jobb sor, és a leállás oka a saját szövege
  const sum = isSumVerifyRound(res, room.verifySumIds);

  // K30: telefonos mérésből nincs értékelés és finomítás, csak a görbe látszik
  const phoneKey = phoneNoticeKey(res);

  // 2. Eltérés a céltól: a motor számai
  const rmsLine = (before: number | undefined, now: number | undefined, key: string, id: string) => {
    if (!finite(before) || !finite(now)) return null;
    const tr = verifyTrend(before, now);
    return (
      <div className="flex flex-col" data-testid={`verify-rms-${id}`}>
        <span className="text-ink tabular-nums">{t(key, { before: f1(before), now: f1(now) })}</span>
        <span className="text-[11px] text-ink-muted" data-testid={`verify-trend-${id}`} data-trend={tr.kind}>
          {tr.kind === "same" ? t("verify.trendSame") : t(tr.kind === "better" ? "verify.trendBetter" : "verify.trendWorse", { d: f1(tr.d) })}
        </span>
      </div>
    );
  };
  const hasLrRms = !sum && finite(res.verify_residual_rms_left_db) && finite(res.verify_residual_rms_right_db);

  // 3. Sávonként: a felület számolja a megjelenített görbékből (a korrekció simításával)
  const freqs = res.freqs ?? [];
  const vCurve = res.verify_measured_dbs ?? [];
  const bandRows = VERIFY_OCTAVE_CENTERS.map((fc) => ({
    fc,
    before: bandResidualRmsDb(freqs, res.measured_dbs ?? [], res.target_dbs ?? [], fc),
    now: bandResidualRmsDb(freqs, vCurve, res.target_dbs ?? [], fc),
  })).filter((r) => phoneKey === null && (r.before !== null || r.now !== null));
  const curveSmoothing = roomCurveSmoothing(room);

  // 4–6. Javaslat vagy leállás
  const stop = res.refine_stop_reason;
  // Alkalmazás után a lánc már a javaslat: az összevetés alapja ekkor a kör előtti lánc (a visszavonás pillanatképe),
  // különben a táblázat minden sort „változatlan”-nak mutatna (U4 élő próba)
  const lastUndo = room.refineUndo[room.refineUndo.length - 1];
  const appliedSnap =
    lastUndo && room.refineAppliedRound !== null && room.refineAppliedRound === res.refine_round ? lastUndo.snapshot : null;
  const base = appliedSnap ?? dsp;
  const prepared = planRoomRefine(room, base);
  const curFor = (side: "L" | "R" | "common"): MeasurementBand[] => {
    const bands = side === "R" && base.eqSplit ? base.bandsR : base.bands;
    return bands.map(eqPayloadToRefineBand);
  };
  let tables: Array<{ rows: RefineRow[]; title?: string; id: string; curCount: number }> = [];
  if (prepared) {
    const { plan } = prepared;
    if (plan.bandsR) {
      tables = [
        { rows: refineRows(plan.bands, curFor("L")), title: t("verify.proposalL"), id: "verify-proposal-l", curCount: curFor("L").length },
        { rows: refineRows(plan.bandsR, curFor("R")), title: t("verify.proposalR"), id: "verify-proposal-r", curCount: curFor("R").length },
      ];
    } else {
      const side = plan.channel === "right" ? "R" : plan.channel === "left" ? "L" : "common";
      const cur = curFor(side);
      tables = [{ rows: refineRows(plan.bands, cur), id: "verify-proposal", curCount: cur.length }];
    }
  }
  // A motor a lánc sávjait megtartja és újakat fűz hozzá; ha a mostani EQ-ban több sáv van, a lánc a mérés óta változott
  const eqChangedSince = tables.some((tb) => tb.curCount > tb.rows.length);
  const unverified = Math.max(0, room.pointCount - (res.verify_point_count ?? 0));
  const applied = prepared !== null && appliedSnap !== null;
  // Újratöltés vagy másik eszköz után a felület nem tudja, hogy ő alkalmazta-e, de a motor láncából látszik, ha a
  // javaslat már benne van (minden sáv és az előerősítés egyezik): ilyenkor nem kínálja fel újra
  const inChainAlready =
    !applied &&
    !fromFile &&
    prepared !== null &&
    tables.length > 0 &&
    tables.every((tb) => tb.curCount === tb.rows.length && tb.rows.every((r) => !r.changed)) &&
    Math.abs(prepared.preampDb - dsp.preamp) < 0.05;
  const skipped = res.refine_skipped_dips ?? [];
  // L4: összeg-mérésből nincs finomítás (a motor channel_mismatch-csel áll le; a felület sem kínál fel ilyet)
  const hasProposal = !sum && phoneKey === null && typeof res.refine_round === "number" && !stop;
  // Bekapcsolt Convolverrel mért kör: a motor nem küld kört és finomítást (a korrekció nem az EQ-n szól)
  const viaConvolver = !sum && phoneKey === null && !finite(round) && caps.includes(ROOM_DETAILED_CAP);

  return (
    <div className="flex flex-col gap-2.5 text-[12px]" data-testid="verify-panel">
      {/* 1. Kör (a motor száma) */}
      <div className="flex flex-wrap items-center gap-2">
        {finite(round) && (
          <span className="font-semibold text-ink" data-testid="verify-round">
            {finite(maxRounds) ? t("verify.round", { round, max: maxRounds }) : t("verify.roundOnly", { round })}
          </span>
        )}
        {fromFile && (
          <span className="px-1.5 rounded-sm border border-border text-[11px] text-ink-muted" data-testid="verify-from-file">
            {t("verify.fromFile")}
          </span>
        )}
      </div>
      {sum && (
        <p className="m-0 text-ink" data-testid="verify-sum">
          {t("verify.sumNote")}
        </p>
      )}

      {viaConvolver && (
        <p className="m-0 text-ink-muted" data-testid="verify-convolver">
          {t("verify.detailedNoRefine")}
        </p>
      )}
      {phoneKey && (
        <p className="m-0 text-ink" role="status" data-testid="verify-phone">
          {t(phoneKey)}
        </p>
      )}

      {/* 2. Eltérés a céltól */}
      {!phoneKey && <div className="flex flex-col gap-1" data-testid="verify-rms">
        <span className="text-[11px] text-ink-muted" title={t("verify.rmsTip")}>
          {band ? t("verify.rmsTitle", { lo: band[0], hi: band[1] }) : t("verify.rmsTitleBare")}
        </span>
        {hasLrRms ? (
          <>
            {rmsLine(res.verify_before_residual_rms_left_db, res.verify_residual_rms_left_db, "verify.rmsLineL", "l")}
            {rmsLine(res.verify_before_residual_rms_right_db, res.verify_residual_rms_right_db, "verify.rmsLineR", "r")}
          </>
        ) : (
          rmsLine(res.verify_before_residual_rms_db, res.verify_residual_rms_db, "verify.rmsLine", "avg")
        )}
        {hasProposal && finite(res.refine_predicted_rms_db) && (
          <span className="text-ink tabular-nums" data-testid="verify-predicted">
            {/* K23: bal és jobb sor alatt az együttes érték csak a mostani együttessel összevetve érthető */}
            {hasLrRms && finite(res.refine_rms_db)
              ? t("verify.predictedBoth", { now: f1(res.refine_rms_db), v: f1(res.refine_predicted_rms_db) })
              : t("verify.predicted", { v: f1(res.refine_predicted_rms_db) })}
          </span>
        )}
        {finite(res.refine_prev_rms_db) && finite(res.refine_rms_db) && (
          <span className="text-[11px] text-ink-muted tabular-nums" data-testid="verify-prev-round">
            {t("verify.prevRound", { d: f1(res.refine_rms_db - res.refine_prev_rms_db, true) })}
          </span>
        )}
        {(res.verify_point_count ?? 0) >= 2 && finite(res.refine_spread_db) && (
          <span className="text-[11px] text-ink-muted tabular-nums" data-testid="verify-spread">
            {t("verify.spread", { v: f1(res.refine_spread_db) })}
          </span>
        )}
      </div>}

      {/* 3. Sávonként (felületi számolás) */}
      {bandRows.length > 0 && (
        <div className="flex flex-col gap-1" data-testid="verify-bands">
          <span className="text-[11px] text-ink-muted" data-testid="verify-bands-title">
            {t("verify.bandsTitle", { s: smoothingText(curveSmoothing, t) })}
          </span>
          <table className="w-full text-[11px] tabular-nums border-collapse">
            <thead>
              <tr className="text-ink-muted">
                <th className="text-start font-normal">{t("verify.colBand")}</th>
                <th className="text-end font-normal">{t("verify.colBefore")}</th>
                <th className="text-end font-normal">{t("verify.colNow")}</th>
              </tr>
            </thead>
            <tbody>
              {bandRows.map((r) => (
                <tr key={r.fc} data-testid={`verify-band-${r.fc}`}>
                  <td className="text-ink">{t("verify.bandHz", { f: formatDb1(r.fc, lang).replace(/[,.]0$/, "") })}</td>
                  <td className="text-end font-mono text-ink" data-testid={`verify-band-${r.fc}-before`}>
                    {r.before === null ? "–" : `${f1(r.before)} dB`}
                  </td>
                  <td className="text-end font-mono text-ink" data-testid={`verify-band-${r.fc}-now`}>
                    {r.now === null ? "–" : `${f1(r.now)} dB`}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
          <span className="text-[11px] text-ink-subtle">{t("verify.bandsNote")}</span>
        </div>
      )}

      {!hasProposal && !phoneKey && unverified > 0 && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-partial">
          {t("verify.partialResult", { n: unverified, k: res.verify_point_count ?? 0 })}
        </p>
      )}

      {/* 4–6. Javaslat, alkalmazás vagy leállás */}
      {phoneKey ? null : stop ? (
        <p className="m-0 text-ink" role="status" data-testid="verify-stop" data-reason={stop}>
          {t(sum && stop === "channel_mismatch" ? "verify.stop.sum" : (VERIFY_STOP_KEYS[stop] ?? "verify.stop.unknown"), { max: finite(maxRounds) ? maxRounds : finite(round) ? round : 3 })}
        </p>
      ) : !finite(round) ? (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-no-refine">
          {t("verify.noRefine")}
        </p>
      ) : hasProposal ? (
        <div className="flex flex-col gap-2" data-testid="verify-proposal-block">
          <span className="font-semibold text-ink">{t("verify.proposalTitle", { round: res.refine_round! })}</span>
          {unverified > 0 && (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-partial">
              {t("verify.partial", { n: unverified, k: res.verify_point_count ?? 0 })}
            </p>
          )}
          {tables.map((tb) => (
            <ProposalTable key={tb.id} rows={tb.rows} title={tb.title} lang={lang} t={t} testId={tb.id} />
          ))}
          {eqChangedSince && (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-eq-changed">
              {t("verify.eqChangedSince")}
            </p>
          )}
          {prepared && (
            <span className="text-ink tabular-nums" data-testid="verify-preamp">
              {appliedSnap
                ? t("verify.preampApplied", { v: f1(prepared.preampDb), cur: f1(appliedSnap.preamp) })
                : t("verify.preamp", { v: f1(prepared.preampDb), cur: f1(dsp.preamp) })}
            </span>
          )}
          {skipped.length > 0 && (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-skipped">
              {t("verify.skippedDips", { list: skipped.map((f) => `${Math.round(f)} Hz`).join(", ") })}
            </p>
          )}
          {fromFile ? (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-file-no-apply">
              {t("verify.fileNoApply")}
            </p>
          ) : !prepared ? (
            <p className="m-0 text-[11px] text-ink-muted" data-testid="verify-no-plan">
              {t("verify.noPlan")}
            </p>
          ) : applied || inChainAlready ? (
            <div className="flex flex-col gap-1.5" role="status" data-testid={applied ? "verify-applied" : "verify-in-chain"}>
              <span className="flex items-center gap-1.5 text-ink">
                <CheckCircle2 size={13} className="text-ok shrink-0" aria-hidden="true" />
                {applied ? t("verify.applied") : t("verify.inChainAlready", { round: prepared.round })}
              </span>
              {verifyCap && (
                <button
                  type="button"
                  className="aq-btn self-start"
                  disabled={room.sweepRunning}
                  onClick={() => {
                    setRoomVerifyMode(true);
                    openModal("roomCorrection");
                  }}
                  data-testid="btn-verify-again"
                >
                  <ClipboardCheck size={13} aria-hidden="true" />
                  <span>{t("verify.openBtn")}</span>
                </button>
              )}
            </div>
          ) : (
            <button
              type="button"
              className="aq-btn aq-btn-primary self-start h-[30px]"
              disabled={room.sweepRunning}
              onClick={() => applyRoomRefine()}
              data-testid="btn-verify-apply"
            >
              <Sliders size={13} aria-hidden="true" />
              <span>{t("verify.applyBtn", { round: prepared.round })}</span>
            </button>
          )}
        </div>
      ) : null}
    </div>
  );
}
