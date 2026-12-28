import { sliderReset } from "@/components/sliderReset";
import { ReasonButton } from "@/components/ReasonButton";
import { useState, type KeyboardEvent } from "react";
import { AlertTriangle, CheckCircle2, RotateCcw } from "lucide-react";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import {
  clampSubsonicHz,
  hasSubsonic1HzCap,
  SUBSONIC_DEFAULT_HZ,
  SUBSONIC_MAX_HZ,
  SUBSONIC_MIN_HZ,
  subsonicCardInfo,
  subsonicLossDb,
  subsonicRecState,
  subsonicSeriesKey,
  subsonicWarnLevel,
} from "@/dsp/subsonic";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { effectiveSubsonicSelection, useMeasureStore, type SubsonicChoice } from "@/views/measure/measureStore";
import { fmtDb } from "@/views/measure/roomFormat";
import type { T } from "@/views/measure/useMeasureModel";
import type { MeasurementResultMessage } from "@/ws/protocol";

const RADIO_ORDER: readonly SubsonicChoice[] = ["none", "recommended", "custom"];

/**
 * A3: Mélyvágás-kérdés kártya a Korrekció panelen, a „Korrekció alkalmazása” gomb fölött (M1–M13).
 *
 * - Alaphelyzetben „Nem” van kiválasztva; a program magától soha nem kapcsol mélyvágást.
 * - A választás csak a felület állapota (a grafikonon azonnal látszik előnézetként); a hang csak az alkalmazás
 *   gombra változik. Ha a korrekció már szól, a kártya saját gombja állítja csak a mélyvágást.
 * - A „szól” felirat kizárólag a motor visszaigazolt értékéből (`subsonicEngineHz`) jön.
 */
export function SubsonicQuestionCard({
  t,
  result,
  detailedChosen,
}: {
  t: T;
  result: MeasurementResultMessage;
  detailedChosen: boolean;
}) {
  const lang = useAppStore((s) => s.lang);
  const cap = useDspStore((s) => hasSubsonic1HzCap(s.caps));
  const engineHz = useDspStore((s) => s.subsonicEngineHz);
  const undo = useDspStore((s) => s.subsonicUndo);
  const applySubsonic = useDspStore((s) => s.applySubsonicRecommendation);
  const revertSubsonic = useDspStore((s) => s.undoSubsonicRecommendation);
  const roomApplied = useToolsStore((s) => s.room.applied);

  const subsonicSeriesKeyState = useMeasureStore((s) => s.subsonicSeriesKey);
  const subsonicChoiceState = useMeasureStore((s) => s.subsonicChoice);
  const subsonicCustomHzState = useMeasureStore((s) => s.subsonicCustomHz);
  const subsonicCustomOpenState = useMeasureStore((s) => s.subsonicCustomOpen);
  const setSubsonicChoice = useMeasureStore((s) => s.setSubsonicChoice);
  const setSubsonicCustomHz = useMeasureStore((s) => s.setSubsonicCustomHz);
  const setSubsonicCustomOpen = useMeasureStore((s) => s.setSubsonicCustomOpen);
  const resetSubsonicChoice = useMeasureStore((s) => s.resetSubsonicChoice);

  // Képernyőolvasó (aria-live): csúszkahúzás közben nem frissítjük minden lépésnél, csak elengedéskor
  const [dragging, setDragging] = useState(false);

  if (!cap) return null;

  const phoneSeries = seriesUsesPhoneMic(result);
  const info = phoneSeries ? null : subsonicCardInfo(result);

  // M5: telefonos mérésnél vagy régi motornál a kártya nem látszik; a korábban alkalmazott mélyvágás visszavonása
  // viszont megmarad, hogy ne ragadjon bent.
  if (!info) {
    if (undo === null) return null;
    return (
      <div className="aq-subq-card" role="region" aria-label={t("subrec.title")} data-testid="subsonic-rec">
        <div className="aq-subq-head">
          <h4 className="aq-subq-title">{t("subrec.title")}</h4>
        </div>
        <div className="aq-subq-btns aq-subq-btns-one">
          <button
            type="button"
            className="aq-btn aq-subq-btn"
            onClick={revertSubsonic}
            data-testid="btn-subsonic-rec-undo"
          >
            <RotateCcw size={12} aria-hidden="true" />
            <span className="truncate">
              {t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
            </span>
          </button>
        </div>
      </div>
    );
  }

  const seriesKey = subsonicSeriesKey(result);
  const sel = effectiveSubsonicSelection(
    {
      subsonicSeriesKey: subsonicSeriesKeyState,
      subsonicChoice: subsonicChoiceState,
      subsonicCustomHz: subsonicCustomHzState,
      subsonicCustomOpen: subsonicCustomOpenState,
    },
    seriesKey
  );
  const rec = info.rec;
  const lowHz = info.lowHz;
  const engineOn = engineHz !== null && engineHz > 0;
  const applyBtnName = t(detailedChosen ? "rw.det.applyBtn" : "room.applyBtn");

  // Csúszka blokk (M7, M8): húzás közben soha nem küld semmit a motornak
  const renderCustomSlider = (opts: {
    showApplyOnly: boolean;
    hideLossWhenUnknown?: boolean;
  }) => {
    const hz = clampSubsonicHz(sel.customHz) || SUBSONIC_DEFAULT_HZ;
    const loss = lowHz > 0 ? subsonicLossDb(hz, lowHz) : 0;
    const warn = subsonicWarnLevel(hz, lowHz);
    const impactText =
      lowHz > 0
        ? opts.showApplyOnly
          ? t("subq.impactLive", { low: Math.round(lowHz), db: fmtDb(loss, lang) })
          : t("subq.impact", { low: Math.round(lowHz), db: fmtDb(loss, lang), btn: applyBtnName })
        : opts.hideLossWhenUnknown
          ? t("subq.m4NoLoss")
          : opts.showApplyOnly
            ? t("subq.activeDescNoLow")
            : t("subq.impactNoLow", { btn: applyBtnName });

    return (
      <div className="aq-subq-custom" data-testid="subsonic-custom-box">
        <div className="aq-subq-slider-row">
          <input
            type="range"
            className="aq-range aq-subq-range"
            min={SUBSONIC_MIN_HZ}
            max={SUBSONIC_MAX_HZ}
            step={1}
            value={hz}
            aria-label={t("subq.sliderLabel")}
            onPointerDown={() => setDragging(true)}
            onPointerUp={() => setDragging(false)}
            onPointerCancel={() => setDragging(false)}
            onBlur={() => setDragging(false)}
            onChange={(e) => setSubsonicCustomHz(seriesKey, Number(e.target.value))}
            {...sliderReset(t, `${SUBSONIC_DEFAULT_HZ} Hz`, () => setSubsonicCustomHz(seriesKey, SUBSONIC_DEFAULT_HZ))}
            data-testid="subsonic-custom-range"
          />
          <span className="aq-subq-hz" data-testid="subsonic-custom-hz">
            {hz} Hz
          </span>
        </div>
        <p
          className="aq-subq-impact"
          aria-live={dragging ? "off" : "polite"}
          aria-atomic="true"
          data-testid="subsonic-impact"
        >
          {impactText}
        </p>
        {warn !== "none" && (
          <div
            className={`aq-subq-warn ${warn === "strong" ? "aq-subq-warn-strong" : ""}`}
            role="status"
            data-level={warn}
            data-testid="subsonic-warn"
          >
            <AlertTriangle size={14} className="shrink-0 mt-[1px]" aria-hidden="true" />
            <span>{t(warn === "strong" ? "subq.warnStrong" : "subq.warnSoft", { db: fmtDb(loss, lang) })}</span>
          </div>
        )}
        {opts.showApplyOnly && (
          <ReasonButton
            className="aq-btn aq-subq-btn aq-subq-btn-full"
            reason={engineHz === hz ? t("why.defaultSettings") : null}
            onClick={() => {
              applySubsonic(hz);
              resetSubsonicChoice();
            }}
            data-testid="btn-subsonic-rec-apply"
          >
            <CheckCircle2 size={12} aria-hidden="true" />
            <span className="truncate">{t("subq.applyOnly", { hz })}</span>
          </ReasonButton>
        )}
      </div>
    );
  };

  // --- Állapot 1: Alkalmazás után, a motor szerint szól a mélyvágás ---
  if (engineOn && roomApplied) {
    const loss = lowHz > 0 ? subsonicLossDb(engineHz, lowHz) : 0;
    const customOpen = sel.customOpen;
    const customWarn = customOpen ? subsonicWarnLevel(sel.customHz, lowHz) : "none";
    return (
      <div
        className={`aq-subq-card aq-subq-live ${customWarn === "strong" ? "aq-subq-warn-frame" : ""}`}
        role="region"
        aria-label={t("subrec.title")}
        data-state="active"
        data-testid="subsonic-rec"
      >
        <div className="aq-subq-head">
          <span className="aq-subq-live-title" role="status" data-testid="subsonic-rec-state">
            {t("subq.activeTitle", { hz: engineHz })}
          </span>
        </div>
        <p className="aq-subq-desc" data-testid="subsonic-rec-text">
          {lowHz > 0
            ? t("subq.activeDesc", { low: Math.round(lowHz), db: fmtDb(loss, lang) })
            : t("subq.activeDescNoLow")}
        </p>
        <div className="aq-subq-btns">
          <button
            type="button"
            className="aq-btn aq-subq-btn"
            aria-expanded={customOpen}
            onClick={() => setSubsonicCustomOpen(seriesKey, !customOpen, engineHz)}
            data-testid="btn-subsonic-custom-toggle"
          >
            <span className="truncate">{t(customOpen ? "subq.closeCustom" : "subq.optCustom")}</span>
          </button>
          <ReasonButton
            className="aq-btn aq-subq-btn"
            reason={undo === null ? t("why.nothingToUndo") : null}
            onClick={() => {
              revertSubsonic();
              resetSubsonicChoice();
            }}
            data-testid="btn-subsonic-rec-undo"
          >
            <RotateCcw size={12} aria-hidden="true" />
            <span className="truncate">
              {undo === null
                ? t("subrec.undo")
                : t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
            </span>
          </ReasonButton>
        </div>
        {customOpen && renderCustomSlider({ showApplyOnly: true, hideLossWhenUnknown: info.mode === "unknown" })}
        <p className="aq-subq-profile" data-testid="subsonic-profile-note">
          {t("subq.profileNote")}
        </p>
      </div>
    );
  }

  // --- Állapot 2: M6 – már be van kapcsolva mélyvágás (mielőtt a korrekciót alkalmaznák) ---
  if (engineOn && !roomApplied) {
    const rel = rec ? subsonicRecState(engineHz, rec.hz) : null;
    const customOpen = sel.customOpen;
    const customWarn = customOpen ? subsonicWarnLevel(sel.customHz, lowHz) : "none";
    const relText =
      rel === "set"
        ? t("subq.m6Same")
        : rel === "lower"
          ? lowHz > 0
            ? t("subq.m6Lower", { rec: rec!.hz, low: Math.round(lowHz) })
            : t("subq.m6LowerNoLow", { rec: rec!.hz })
          : rel === "higher"
            ? lowHz > 0
              ? t("subq.m6Higher", { rec: rec!.hz, low: Math.round(lowHz) })
              : t("subq.m6HigherNoLow", { rec: rec!.hz })
            : "";

    return (
      <div
        className={`aq-subq-card aq-subq-active ${customWarn === "strong" ? "aq-subq-warn-frame" : ""}`}
        role="region"
        aria-label={t("subrec.title")}
        data-state="m6"
        data-testid="subsonic-rec"
      >
        <div className="aq-subq-head">
          <h4 className="aq-subq-title">{t("subrec.title")}</h4>
          <span className="aq-subq-badge aq-subq-badge-on" data-testid="subsonic-badge">
            {engineHz} Hz
          </span>
        </div>
        <p className="aq-subq-desc" role="status" data-testid="subsonic-rec-state">
          <strong>{t("subq.m6Current", { cur: engineHz })}</strong>
          {relText ? ` ${relText}` : ""}
        </p>
        <div className={rec && rel !== "set" ? "aq-subq-btns" : "aq-subq-btns aq-subq-btns-one"}>
          {rec && rel !== "set" && (
            <button
              type="button"
              className="aq-btn aq-subq-btn"
              onClick={() => {
                applySubsonic(rec.hz);
                resetSubsonicChoice();
              }}
              data-testid="btn-subsonic-rec-apply"
            >
              <span className="truncate">{t("subq.m6SetRec", { hz: rec.hz })}</span>
            </button>
          )}
          <button
            type="button"
            className="aq-btn aq-subq-btn"
            onClick={() => {
              applySubsonic(0);
              resetSubsonicChoice();
            }}
            data-testid="btn-subsonic-m6-off"
          >
            <span className="truncate">{t("subq.m6Off")}</span>
          </button>
        </div>
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-subq-btn-ghost"
          aria-expanded={customOpen}
          onClick={() => setSubsonicCustomOpen(seriesKey, !customOpen, engineHz)}
          data-testid="btn-subsonic-m6-other"
        >
          <span>{t(customOpen ? "subq.closeCustom" : "subq.m6Other")}</span>
        </button>
        {customOpen && renderCustomSlider({ showApplyOnly: true, hideLossWhenUnknown: info.mode === "unknown" })}
        {undo !== null && (
          <button
            type="button"
            className="aq-btn aq-subq-btn-sm aq-subq-btn-full"
            onClick={revertSubsonic}
            data-testid="btn-subsonic-rec-undo"
          >
            <RotateCcw size={12} aria-hidden="true" />
            <span className="truncate">
              {t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
            </span>
          </button>
        )}
      </div>
    );
  }

  // --- Állapot 3 & 4: M3 (mélyre szól ≤ 24 Hz) és M4 (nem mérhető alsó határ) ---
  if (info.mode === "deep" || info.mode === "unknown") {
    const customOpen = sel.customOpen;
    const hz = clampSubsonicHz(sel.customHz) || SUBSONIC_DEFAULT_HZ;
    const warn = customOpen ? subsonicWarnLevel(hz, lowHz) : "none";
    return (
      <div
        className={`aq-subq-card ${customOpen ? "aq-subq-active" : ""} ${warn === "strong" ? "aq-subq-warn-frame" : ""}`}
        role="region"
        aria-label={t("subrec.title")}
        data-state={info.mode === "deep" ? "m3" : "m4"}
        data-testid="subsonic-rec"
      >
        <div className="aq-subq-head">
          <h4 className="aq-subq-title">{t("subrec.title")}</h4>
          <span
            className={`aq-subq-badge ${customOpen ? (warn !== "none" ? "aq-subq-badge-warn" : "aq-subq-badge-on") : ""}`}
            data-testid="subsonic-badge"
          >
            {customOpen ? t("subq.previewBadge", { hz }) : t("subq.offBadge")}
          </span>
        </div>
        <p className="aq-subq-desc" data-testid="subsonic-rec-text">
          {t(info.mode === "deep" ? "subq.m3Desc" : "subq.m4Desc")}
        </p>
        <div className="aq-subq-btns aq-subq-btns-one">
          <button
            type="button"
            className="aq-btn aq-subq-btn"
            aria-expanded={customOpen}
            onClick={() => setSubsonicCustomOpen(seriesKey, !customOpen, SUBSONIC_DEFAULT_HZ)}
            data-testid="btn-subsonic-custom-toggle"
          >
            <span className="truncate">{t(customOpen ? "subq.closeCustom" : "subq.optCustom")}</span>
          </button>
        </div>
        {customOpen && (
          <>
            {renderCustomSlider({ showApplyOnly: roomApplied, hideLossWhenUnknown: info.mode === "unknown" })}
            <p className="aq-subq-profile" data-testid="subsonic-profile-note">
              {t("subq.profileNote")}
            </p>
          </>
        )}
        {undo !== null && (
          <button
            type="button"
            className="aq-btn aq-subq-btn-sm aq-subq-btn-full"
            onClick={revertSubsonic}
            data-testid="btn-subsonic-rec-undo"
          >
            <RotateCcw size={12} aria-hidden="true" />
            <span className="truncate">
              {t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
            </span>
          </button>
        )}
      </div>
    );
  }

  // --- Állapot 5: M1 / M2 – Kérdés van javaslattal („Nem · Javasolt: X Hz · Én állítom be”) ---
  const recInfo = info.rec;
  const choice = sel.choice;
  const previewHz =
    choice === "recommended" ? recInfo.hz : choice === "custom" ? clampSubsonicHz(sel.customHz) || recInfo.hz : 0;
  const previewLoss = previewHz > 0 && lowHz > 0 ? subsonicLossDb(previewHz, lowHz) : 0;
  const previewWarn = previewHz > 0 ? subsonicWarnLevel(previewHz, lowHz) : "none";

  const pickRadio = (next: SubsonicChoice) => {
    setSubsonicChoice(
      seriesKey,
      next,
      next === "custom" ? (sel.choice === "custom" ? sel.customHz : recInfo.hz) : undefined
    );
  };

  const onRadioKeyDown = (e: KeyboardEvent<HTMLButtonElement>, cur: SubsonicChoice) => {
    const idx = RADIO_ORDER.indexOf(cur);
    let nextIdx = -1;
    if (e.key === "ArrowRight" || e.key === "ArrowDown") nextIdx = (idx + 1) % RADIO_ORDER.length;
    else if (e.key === "ArrowLeft" || e.key === "ArrowUp") nextIdx = (idx - 1 + RADIO_ORDER.length) % RADIO_ORDER.length;
    if (nextIdx === -1) return;
    e.preventDefault();
    const next = RADIO_ORDER[nextIdx]!;
    pickRadio(next);
    const group = e.currentTarget.parentElement;
    const btns = group?.querySelectorAll<HTMLButtonElement>('[role="radio"]');
    btns?.[nextIdx]?.focus();
  };

  return (
    <div
      className={`aq-subq-card ${choice !== "none" ? "aq-subq-active" : ""} ${previewWarn === "strong" ? "aq-subq-warn-frame" : ""}`}
      role="region"
      aria-label={t("subrec.title")}
      data-state={choice === "none" ? "m1" : choice === "recommended" ? "m2" : "m7"}
      data-testid="subsonic-rec"
    >
      <div className="aq-subq-head">
        <h4 className="aq-subq-title" data-testid="subsonic-question-title">
          {t("subq.question")}
        </h4>
        {previewHz > 0 && (
          <span
            className={`aq-subq-badge ${previewWarn !== "none" ? "aq-subq-badge-warn" : "aq-subq-badge-on"}`}
            data-testid="subsonic-badge"
          >
            {t("subq.previewBadge", { hz: previewHz })}
          </span>
        )}
      </div>
      <p className="aq-subq-desc" data-testid="subsonic-rec-text">
        {lowHz > 0 ? t("subq.m2Desc", { low: Math.round(lowHz) }) : t("subq.m2DescNoLow")}
      </p>
      <div className="aq-subq-radios" role="radiogroup" aria-label={t("subq.question")} data-testid="subsonic-radios">
        <button
          type="button"
          role="radio"
          aria-checked={choice === "none"}
          tabIndex={choice === "none" ? 0 : -1}
          className={choice === "none" ? "aq-subq-radio-on" : ""}
          onClick={() => pickRadio("none")}
          onKeyDown={(e) => onRadioKeyDown(e, "none")}
          data-testid="subsonic-opt-none"
        >
          {t("subq.optNone")}
        </button>
        <button
          type="button"
          role="radio"
          aria-checked={choice === "recommended"}
          tabIndex={choice === "recommended" ? 0 : -1}
          className={choice === "recommended" ? "aq-subq-radio-on" : ""}
          onClick={() => pickRadio("recommended")}
          onKeyDown={(e) => onRadioKeyDown(e, "recommended")}
          data-testid="subsonic-opt-rec"
        >
          {t("subq.optRec", { hz: recInfo.hz })}
        </button>
        <button
          type="button"
          role="radio"
          aria-checked={choice === "custom"}
          tabIndex={choice === "custom" ? 0 : -1}
          className={choice === "custom" ? "aq-subq-radio-on" : ""}
          onClick={() => pickRadio("custom")}
          onKeyDown={(e) => onRadioKeyDown(e, "custom")}
          data-testid="subsonic-opt-custom"
        >
          {t("subq.optCustom")}
        </button>
      </div>

      {choice === "custom" && renderCustomSlider({ showApplyOnly: roomApplied })}

      {choice === "recommended" && (
        <>
          <p className="aq-subq-impact" aria-live="polite" aria-atomic="true" data-testid="subsonic-impact">
            {lowHz > 0
              ? roomApplied
                ? t("subq.impactLive", { low: Math.round(lowHz), db: fmtDb(previewLoss, lang) })
                : t("subq.impact", { low: Math.round(lowHz), db: fmtDb(previewLoss, lang), btn: applyBtnName })
              : roomApplied
                ? t("subq.activeDescNoLow")
                : t("subq.impactNoLow", { btn: applyBtnName })}
          </p>
          {roomApplied && (
            <button
              type="button"
              className="aq-btn aq-subq-btn aq-subq-btn-full"
              onClick={() => {
                applySubsonic(recInfo.hz);
                resetSubsonicChoice();
              }}
              data-testid="btn-subsonic-rec-apply"
            >
              <CheckCircle2 size={12} aria-hidden="true" />
              <span className="truncate">{t("subq.applyOnly", { hz: recInfo.hz })}</span>
            </button>
          )}
        </>
      )}

      {choice !== "none" && (
        <p className="aq-subq-profile" data-testid="subsonic-profile-note">
          {t("subq.profileNote")}
        </p>
      )}

      {undo !== null && (
        <button
          type="button"
          className="aq-btn aq-subq-btn-sm aq-subq-btn-full"
          onClick={revertSubsonic}
          data-testid="btn-subsonic-rec-undo"
        >
          <RotateCcw size={12} aria-hidden="true" />
          <span className="truncate">
            {t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
          </span>
        </button>
      )}
    </div>
  );
}
