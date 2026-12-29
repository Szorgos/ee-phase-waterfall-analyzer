import { useEffect, useState, type ReactNode } from "react";
import { Cable, CheckCircle2, ClipboardCheck, Info, Mic, MoveHorizontal, Save, SlidersHorizontal, TriangleAlert, Undo2 } from "lucide-react";
import { PromptDialog } from "@/components/PromptDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { compensates, fitsMeasurement, judgeLr, lrOutputs, lrWording, otherSide, outputsInRange, pointLr, sameOutputs, type LrNumbers } from "@/dsp/lrAlign";
import { outstageRestNeutral } from "@/dsp/outstageNeutral";
import { PROFILE_CHAIN_CAP } from "@/dsp/profileChain";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { lrAlignUndoable, useLrAlignStore } from "@/store/lrAlignStore";
import { useSubAlignStore } from "@/store/subAlignStore";
import { useSystemStore } from "@/store/systemStore";
import { hasRoomVerifyCap, lrBassFields, useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { fmtDb } from "@/views/measure/roomFormat";
import type { T } from "@/views/measure/useMeasureModel";
import { useDspRateBypassed } from "@/views/sound/modules/filterModeUi";
import { askEngineState } from "@/ws/stateAsks";

const BOTH = { delay: true, level: true };
const said = (v: number) => Math.abs(v) >= 0.005;

/**
 * Bal–jobb igazítás a mérés Eredmény oldalán: egy kérdés, egy gomb. A számok a hallgatóhely (az első mérési pont) saját számai; a
 * szabályok a `dsp/lrAlign.ts`-ben, az állapot és a visszavonás a `store/lrAlignStore.ts`-ben van. Nem jelenik meg telefonos és
 * fájlból betöltött mérésnél, külön zónánál és aktív keresztváltónál.
 */
export function LrAlignStrip({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const setActiveView = useAppStore((s) => s.setActiveView);
  const setInspectorOpen = useAppStore((s) => s.setInspectorOpen);
  const setPanelOpen = useMeasureStore((s) => s.setPanelOpen);
  const openModal = useSystemStore((s) => s.openModal);
  const result = useToolsStore((s) => s.room.result);
  const fromFile = useToolsStore((s) => s.room.loadedFromFile);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const engine = useDspStore((s) => s.engineOutstage);
  const local = useDspStore((s) => s.outstage);
  const localOn = useDspStore((s) => s.modules.outstage);
  const caps = useDspStore((s) => s.caps);
  const presetsDoc = useDspStore((s) => s.presetsDoc);
  const zone = useDspStore((s) => s.editZone !== 0);
  const crossover = useDspStore((s) => s.multiout?.enabled === true && s.multiout.mode === "crossover");
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  const savePresetAs = useDspStore((s) => s.savePresetAs);
  const bypassed = useDspRateBypassed();
  const subAligned = useSubAlignStore((s) => s.analysisResult !== null || s.polarityResult !== null);
  const { memory, phase, check, skipped, apply, undo, skip } = useLrAlignStore();
  const [saveOpen, setSaveOpen] = useState(false);

  const waiting = phase === "applying" || phase === "undoing";
  // A modul paneljén végzett helyi módosítást a motor nem küldi vissza: ilyenkor a sáv is rákérdez
  const outOfSync =
    engine !== null &&
    !zone &&
    (engine.on !== localOn || !sameOutputs(engine, local) || engine.invertL !== local.invertL || engine.invertR !== local.invertR);
  useEffect(() => {
    if (!outOfSync || !connected || waiting) return;
    const id = window.setTimeout(() => askEngineState(), 300);
    return () => window.clearTimeout(id);
  }, [outOfSync, connected, waiting]);

  if (!result || fromFile || zone || crossover || engine === null || result.channel !== "both" || seriesUsesPhoneMic(result)) return null;

  const point = result.points?.[0];
  const n = pointLr(point);
  const mine = memory !== null && engine.on && sameOutputs(engine, memory.set);
  if (!n && !mine) return null;
  const judged = n && point ? judgeLr(n, point.snr_db, lrBassFields(result)?.level ?? null) : null;
  const now = compensates(engine);
  const fits = n !== null && engine.on && fitsMeasurement(engine, n, judged?.kind === "ask" ? judged : undefined);
  const done = judged === null || (judged.kind !== "no" && fits && (mine || judged.kind === "ask"));
  const key = `${point?.id ?? ""}|${point?.measured_at ?? ""}`;

  const ms = (v: number) => Math.abs(v).toLocaleString(lang, { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  const db = (v: number) => fmtDb(Math.abs(v), lang);
  const amount = (d: number, l: number, part: { delay: boolean; level: boolean }) =>
    [part.delay ? `${ms(d)} ms` : "", part.level ? `${db(l)} dB` : ""].filter(Boolean).join(" · ");
  const both = (x: LrNumbers) => amount(x.delayMs, x.levelDb, BOTH);

  const reason = !connected ? t("mcal.err.not_sent") : sweepRunning ? t("why.sweepRunning") : waiting || outOfSync ? t("why.busy") : null;
  const undoBtn = mine && lrAlignUndoable(memory, presetsDoc) && (
    <ReasonButton className="aq-btn" reason={reason} onClick={undo} data-testid="btn-lral-undo">
      <Undo2 size={13} aria-hidden="true" />
      <span>{t("room.undoBtn")}</span>
    </ReasonButton>
  );
  const newBtn = (
    <button
      type="button"
      className="aq-btn"
      disabled={sweepRunning}
      onClick={() => {
        // Új sorozat: a hozzáfűzött pont nem a hallgatóhelyé volna
        setRoomVerifyMode(false);
        setRoomStep(1);
        openModal("roomCorrection");
      }}
      data-testid="btn-lral-new"
    >
      <Mic size={13} aria-hidden="true" />
      <span>{t("meas.new")}</span>
    </button>
  );
  const moduleBtn = (
    <button
      type="button"
      className="aq-btn"
      onClick={() => {
        setSelectedModule("outstage");
        setActiveView("sound");
      }}
      data-testid="btn-lral-module"
    >
      <SlidersHorizontal size={13} aria-hidden="true" />
      <span>{t("lrpol.openModule")}</span>
    </button>
  );
  const strip = (state: "ask" | "done" | "no" | "even" | "wait", Icon: typeof Info, title: string, lines: string[], buttons?: ReactNode) => (
    <section className="aq-lral" data-state={state} data-testid="lral" aria-label={t("lral.name")}>
      <Icon size={20} aria-hidden="true" />
      <div className="aq-lral-text" role="status">
        <strong data-testid="lral-title">{title}</strong>
        {lines.length > 0 && <p data-testid="lral-text">{lines.join(" ")}</p>}
        {phase === "failed" && (
          <p className="aq-lral-failed" role="alert" data-testid="lral-failed">
            {t("lrpol.failed")}
          </p>
        )}
      </div>
      {buttons && <div className="aq-lral-btns">{buttons}</div>}
    </section>
  );

  if (waiting) return strip("wait", MoveHorizontal, t("lral.name"), [t("lrpol.pending")]);

  if (done) {
    const part = { delay: said(now.delayMs), level: said(now.levelDb) };
    // A beállítás oldala: aki később érkezett, annak a párja szól most később; aki halkabb volt, annak a párja halkult
    const w = lrWording(-now.delayMs, -now.levelDb, part);
    const checked = mine && check && sameOutputs(check.set, engine) ? check : null;
    const still = checked && judgeLr(checked.now, 100, null).kind !== "even";
    const chain = caps.includes(PROFILE_CHAIN_CAP);
    return (
      <>
        {strip(
          "done",
          CheckCircle2,
          t(`lral.done.${w.form}`, { a: t(`lral.mid.${w.first}`), b: t(`lral.mid.${w.second}`), ms: ms(now.delayMs), db: db(now.levelDb) }),
          [
            bypassed
              ? t("lral.bypassed")
              : checked
                ? t(still ? "lral.checkedStill" : "lral.checked", { before: both(checked.before), now: both(checked.now) })
                : t("lral.notChecked"),
            ...(bypassed ? [] : [t("lral.notBitPerfect")]),
            ...(mine && chain && lrAlignUndoable(memory, presetsDoc) ? [t("lral.saveHint", { tag: t("chainp.tag") })] : []),
            ...(subAligned ? [t("lral.subHint")] : []),
          ],
          <>
            {hasRoomVerifyCap(caps) && (
              <ReasonButton
                className="aq-btn"
                reason={reason}
                onClick={() => {
                  setRoomVerifyMode(true);
                  openModal("roomCorrection");
                }}
                data-testid="btn-lral-verify"
              >
                <ClipboardCheck size={13} aria-hidden="true" />
                <span>{t("verify.openBtn")}</span>
              </ReasonButton>
            )}
            {mine && chain && lrAlignUndoable(memory, presetsDoc) && (
              <ReasonButton className="aq-btn" reason={reason} onClick={() => setSaveOpen(true)} data-testid="btn-lral-save">
                <Save size={13} aria-hidden="true" />
                <span>{t("room.saveProfileBtn")}</span>
              </ReasonButton>
            )}
            {undoBtn}
          </>
        )}
        <PromptDialog
          open={saveOpen}
          onOpenChange={setSaveOpen}
          title={t("room.saveProfileBtn")}
          description={t("lral.saveDesc", { tag: t("chainp.tag") })}
          initialValue={t("rw.defaultProfileName")}
          confirmLabel={t("lib.save")}
          onSubmit={(name) => savePresetAs(name, true)}
        />
      </>
    );
  }
  if (!n || !judged) return null;

  if (judged.kind === "no") {
    const text =
      judged.reason === "delay"
        ? t("lral.no.delay", { ms: ms(n.delayMs), cm: Math.round(Math.abs(n.delayMs) * 34.3) })
        : judged.reason === "level"
          ? t("lral.no.level", { db: db(n.levelDb) })
          : t(`lral.no.${judged.reason}`);
    return strip(
      "no",
      TriangleAlert,
      t("lral.no.title"),
      [text],
      <>
        {judged.reason === "wiring" && lrBassFields(result) !== null && (
          <button
            type="button"
            className="aq-btn"
            onClick={() => {
              setPanelOpen("result", true);
              setInspectorOpen(true);
              const show = () =>
                document.querySelector<HTMLElement>('[data-testid="meas-sec-lrpol"]')?.scrollIntoView?.({ block: "start" });
              if (typeof requestAnimationFrame === "function") requestAnimationFrame(show);
              else show();
            }}
            data-testid="btn-lral-wiring"
          >
            <Cable size={13} aria-hidden="true" />
            <span>{t("lral.wiringBtn")}</span>
          </button>
        )}
        {newBtn}
        {undoBtn}
      </>
    );
  }

  if (judged.kind === "even") {
    return mine
      ? strip("no", Info, t("lral.stale"), [], undoBtn || moduleBtn)
      : strip("even", CheckCircle2, t("lral.even"), []);
  }

  if (skipped === key) return null;
  const w = lrWording(n.delayMs, n.levelDb, judged);
  // Az új beállítás alapja: élő igazításnál az előtte volt értékek, így a most nem kért rész régi igazítása is megszűnik
  const next = lrOutputs(n, judged, mine && memory ? memory.before : local);
  if (!outputsInRange(next)) return null;
  const restOn = localOn && engine.on;
  const canSwitchOn = restOn || (engine.restNeutral === true && !engine.invertR && !local.invertR && outstageRestNeutral({ ...local, invertR: false }) === true);
  const old = { delay: judged.delay && said(now.delayMs), level: judged.level && said(now.levelDb) };
  return strip(
    "ask",
    MoveHorizontal,
    t(`lral.ask.${w.form}`, { a: t(`lral.start.${w.first}`), b: t(`lral.mid.${w.second}`), ms: ms(n.delayMs), db: db(n.levelDb) }),
    [
      t("lral.stage"),
      t(`lral.do.${w.form}`, { a: t(`lral.start.${otherSide(w.first)}`), b: t(`lral.mid.${otherSide(w.second)}`) }),
      ...(restOn && (old.delay || old.level) ? [t("lral.instead", { cur: amount(now.delayMs, now.levelDb, old) })] : []),
      canSwitchOn ? t("lral.safe") : t("lral.moduleOff", { module: t("os.title") }),
    ],
    <>
      <button type="button" className="aq-btn aq-btn-ghost" onClick={() => skip(key)} data-testid="btn-lral-skip">
        <span>{t("lral.notNow")}</span>
      </button>
      {canSwitchOn ? (
        <ReasonButton className="aq-btn aq-lral-yes" reason={reason} onClick={() => apply(next, { delay: judged.delay, level: judged.level })} data-testid="btn-lral-apply">
          <span>{t("lral.yes")}</span>
        </ReasonButton>
      ) : (
        moduleBtn
      )}
    </>
  );
}