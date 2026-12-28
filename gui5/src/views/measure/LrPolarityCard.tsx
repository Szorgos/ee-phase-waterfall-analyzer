import { useEffect, useState } from "react";
import { AlertTriangle, CheckCircle2, ClipboardCheck, Info, Undo2 } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { outstageRestNeutral, writeOutstageAutoOn } from "@/dsp/outstageNeutral";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { hasRoomVerifyCap, lrBassFields, useToolsStore, type LrBassFields } from "@/store/toolsStore";
import type { T } from "@/views/measure/useMeasureModel";
import { askEngineState } from "@/ws/stateAsks";

/** Ennyi idő alatt kell a motornak visszaigazolnia a megfordítást (a kérés után küldött `get_state` válaszában). */
export const INVERT_CONFIRM_MS = 5000;

const pct = (j: number) => Math.round(j * 100);

/** Van-e a mostani eredményben polaritás-ellenőrzés (régebbi motornál és IR nélküli mérésnél nincs). */
export function useHasLrPolarity(): boolean {
  return useToolsStore((s) => lrBassFields(s.room.result) !== null);
}

/** A jelzés szövege szintenként: cím és magyarázat. Egyik sem állít biztosat a bekötésről. */
function LevelText({ f, t }: { f: LrBassFields; t: T }) {
  const warn = f.level === "both";
  const Icon = warn ? AlertTriangle : f.level === "none" ? CheckCircle2 : Info;
  return (
    <div
      className={warn ? "rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink flex flex-col gap-1" : "text-ink flex flex-col gap-1"}
      role="note"
      data-testid="lrpol-level"
      data-level={f.level}
    >
      <span className="flex items-start gap-1.5 font-semibold">
        <Icon size={14} className={`mt-px shrink-0 ${warn ? "text-warn" : f.level === "none" ? "text-ok" : "text-ink-muted"}`} aria-hidden="true" />
        <span>{t(`lrpol.${f.level}.title`)}</span>
      </span>
      <p className="m-0">{t(`lrpol.${f.level}.text`)}</p>
    </div>
  );
}

/**
 * S5-2: a bal–jobb polaritás-ellenőrzés kártyája. A szintet és a két összegzési értéket a motor számolja; a gomb a
 * jobb csatorna polaritását fordítja meg a „Csatornák és dither” modulban (`set_outstage` `invertR`), és mást nem
 * állít át. Kikapcsolt modult csak akkor kapcsol be, ha a motor állapota szerint minden más értéke alapállásban van
 * (különben a tárolt késleltetés, szint vagy dither is megszólalna); egyébként csak odavezet. A motor a `set_outstage`-re nem válaszol a küldőnek,
 * ezért a felület `get_state`-et kér, és „megfordítva” csak a motor állapotából látszik.
 */
export function LrPolarityCard({ t }: { t: T }) {
  const result = useToolsStore((s) => s.room.result);
  const check = useToolsStore((s) => s.room.lrPolarityCheck);
  const fromFile = useToolsStore((s) => s.room.loadedFromFile);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const openModal = useSystemStore((s) => s.openModal);
  const setActiveView = useAppStore((s) => s.setActiveView);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const engine = useDspStore((s) => s.engineOutstage);
  const caps = useDspStore((s) => s.caps);
  const zoneEdit = useDspStore((s) => s.editZone !== 0);
  const localOn = useDspStore((s) => s.modules.outstage);
  const localL = useDspStore((s) => s.outstage.invertL);
  const localNeutral = useDspStore((s) => outstageRestNeutral(s.outstage));
  const autoOn = useDspStore((s) => s.outstageAutoOn === "on");
  const localR = useDspStore((s) => s.outstage.invertR);
  const setOutstage = useDspStore((s) => s.setOutstage);
  const invertWithModule = useDspStore((s) => s.invertRightWithModule);
  const undoWithModule = useDspStore((s) => s.undoInvertRightWithModule);
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);

  // A kért állás, amíg a motor vissza nem igazolja; `failed`: nem igazolta vissza
  const [want, setWant] = useState<{ on: boolean; invertR: boolean; module: boolean } | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    if (want === null) return;
    if (engine?.invertR === want.invertR && engine.on === want.on) {
      setWant(null);
      setFailed(false);
      return;
    }
    if (!connected) {
      setWant(null);
      setFailed(true);
    }
  }, [want, engine, connected]);

  useEffect(() => {
    if (want === null) return;
    const id = window.setTimeout(() => {
      // A felület saját értéke is visszaáll a motor legutóbb ismert állására, hogy a gomb újra nyomható legyen
      useDspStore.setState((s) =>
        s.engineOutstage
          ? {
              outstage: { ...s.outstage, invertR: s.engineOutstage.invertR },
              modules: { ...s.modules, outstage: s.engineOutstage.on },
              ...(s.outstageAutoOn === "pending" ? { outstageAutoOn: null } : {}),
            }
          : {}
      );
      // Sikertelen visszavonás: a modult továbbra is ez a gomb kapcsolta be, az újabb próba is kikapcsolhassa
      if (want.module && !want.invertR && useDspStore.getState().engineOutstage?.on) {
        useDspStore.setState({ outstageAutoOn: "on" });
        writeOutstageAutoOn("on");
      }
      setWant(null);
      setFailed(true);
    }, INVERT_CONFIRM_MS);
    return () => window.clearTimeout(id);
  }, [want]);

  // A modul panelén végzett helyi módosítást a motor nem küldi vissza: ilyenkor a kártya is rákérdez
  const outOfSync =
    engine !== null &&
    !zoneEdit &&
    (engine.on !== localOn ||
      engine.invertL !== localL ||
      engine.invertR !== localR ||
      (engine.restNeutral !== null && engine.restNeutral !== localNeutral));
  useEffect(() => {
    if (!outOfSync || !connected || want !== null) return;
    const id = window.setTimeout(() => askEngineState(), 300);
    return () => window.clearTimeout(id);
  }, [outOfSync, connected, want]);

  const f = lrBassFields(result);
  if (!f) return null;

  const pending = want !== null;
  const swapped = engine !== null && engine.on && engine.invertL !== engine.invertR;
  const known = connected && engine !== null && !outOfSync && !pending;
  // Az ellenőrző mérés eredménye csak addig érvényes, amíg ugyanaz az állás szól, mint a mérésekor
  const checked = check && check.swapped === swapped && !outOfSync ? check : null;
  const levelDiff =
    typeof result?.lr_level_diff_db === "number" && Math.abs(result.lr_level_diff_db) > 1 ? result.lr_level_diff_db : null;

  const request = (invertR: boolean) => {
    if (!engine) return;
    const withModule = invertR ? !engine.on : undoModule;
    setFailed(false);
    setWant({ invertR, on: withModule ? invertR : engine.on, module: withModule });
    if (!withModule) setOutstage({ invertR });
    else if (invertR) invertWithModule();
    else undoWithModule();
    askEngineState();
  };
  const canChange = known && !zoneEdit && !fromFile && !sweepRunning;
  const changeReason = canChange
    ? null
    : !connected
      ? t("mcal.err.not_sent")
      : sweepRunning
        ? t("why.sweepRunning")
        : zoneEdit
          ? t("lrpol.zone")
          : fromFile
            ? t("why.loadedFromFile")
            : t("why.busy");
  // Felajánlás: csak ha mindkét jel fordított bekötésre utal, és még egyik csatorna sincs megfordítva
  const offer = f.level === "both" && !fromFile && engine !== null && !engine.invertL && !engine.invertR;
  const undo = !fromFile && engine !== null && engine.invertR;
  const restNeutral = engine !== null && engine.restNeutral === true && localNeutral === true;
  // Kikapcsolt modulnál a gomb csak semleges modult kapcsolhat be, és a visszavonás csak azt kapcsolja ki, amit ő kapcsolt be
  const offerModule = offer && !engine.on && restNeutral;
  const undoModule = undo && engine.on && autoOn && restNeutral;

  return (
    <div className="flex flex-col gap-2 text-[12px]" data-testid="lrpol-card">
      <LevelText f={f} t={t} />
      <p className="m-0 text-[11px] text-ink-muted tabular-nums" data-testid="lrpol-numbers">
        {t("lrpol.numbers", { lo: f.band[0], hi: f.band[1], now: pct(f.jNormal), inv: pct(f.jInverted) })}
      </p>
      {f.level === "none" && result?.lr_polarity_differs === true && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="lrpol-other-point">
          {t("lrpol.otherPoint")}
        </p>
      )}
      {f.level !== "none" && (
        <p className="m-0 text-ink-muted" data-testid="lrpol-wiring-tip">
          <span className="font-semibold text-ink">{t("lrpol.wiringTitle")}</span> {t("lrpol.wiringText")}
        </p>
      )}
      {levelDiff !== null && (
        <p className="m-0 text-ink-muted" data-testid="lrpol-level-diff">
          {t(levelDiff > 0 ? "rw.lrDiffRight" : "rw.lrDiffLeft", { db: Math.abs(levelDiff).toFixed(1) })}
        </p>
      )}
      {fromFile && f.level !== "none" && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="lrpol-from-file">
          {t("lrpol.fromFile")}
        </p>
      )}

      {/* A szoftveres megfordítás állása: mindig a motor állapotából */}
      {pending ? (
        <p className="m-0 text-ink-muted" role="status" data-testid="lrpol-pending">
          {t("lrpol.pending")}
        </p>
      ) : (
        !fromFile &&
        swapped &&
        known && (
          <div className="flex flex-col gap-1" role="status" data-testid="lrpol-swapped">
            <span className="flex items-start gap-1.5 text-ink">
              <CheckCircle2 size={13} className="mt-px shrink-0 text-ok" aria-hidden="true" />
              <span>{t(engine.invertR ? "lrpol.swappedRight" : "lrpol.swappedLeft")}</span>
            </span>
            <span className="text-[11px] text-ink-muted">{t(f.level === "none" ? "lrpol.swappedButOk" : "lrpol.swappedNote")}</span>
          </div>
        )
      )}
      {failed && !pending && (
        <p className="m-0 rounded-sm border border-warn/60 bg-warn/15 p-2 text-ink" role="alert" data-testid="lrpol-failed">
          {t("lrpol.failed")}
        </p>
      )}

      {offer && !swapped && (engine.on || offerModule) && (
        <>
          <ReasonButton
            className="aq-btn self-start"
            reason={changeReason}
            onClick={() => request(true)}
            data-testid="btn-lrpol-invert"
          >
            <span>{t("lrpol.invertBtn")}</span>
          </ReasonButton>
          <span className="text-[11px] text-ink-muted" data-testid="lrpol-invert-hint">
            {offerModule && `${t("lrpol.invertModuleHint", { module: t("os.title") })} `}
            {t("lrpol.invertHint")}
          </span>
        </>
      )}
      {offer && !engine.on && !offerModule && (
        <div className="flex flex-col gap-1.5" data-testid="lrpol-module-off">
          <p className="m-0 text-ink-muted">{t("lrpol.moduleOff", { module: t("os.title") })}</p>
          <button
            type="button"
            className="aq-btn self-start"
            onClick={() => {
              setSelectedModule("outstage");
              setActiveView("sound");
            }}
            data-testid="btn-lrpol-module"
          >
            <span>{t("lrpol.openModule")}</span>
          </button>
        </div>
      )}
      {undo && !pending && (
        <ReasonButton
          className="aq-btn self-start"
          reason={changeReason}
          onClick={() => request(false)}
          data-testid="btn-lrpol-undo"
        >
          <Undo2 size={13} aria-hidden="true" />
          <span>{t("lrpol.undoBtn")}</span>
        </ReasonButton>
      )}
      {undoModule && !pending && (
        <span className="text-[11px] text-ink-muted" data-testid="lrpol-undo-module">
          {t("lrpol.undoModuleHint", { module: t("os.title") })}
        </span>
      )}
      {(offer || undo) && zoneEdit && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="lrpol-zone">
          {t("lrpol.zone")}
        </p>
      )}

      {/* Az ellenőrző mérés ajánlása, majd az eredménye */}
      {!fromFile && swapped && known && f.level !== "none" && (
        <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="lrpol-verify">
          {checked ? (
            <p className="m-0 text-ink" role="status" data-testid="lrpol-check" data-level={checked.level}>
              {t(checked.level === "none" ? "lrpol.checkOk" : checked.level === "both" ? "lrpol.checkStill" : "lrpol.checkUnsure", {
                now: pct(checked.jNormal),
                inv: pct(checked.jInverted),
              })}
            </p>
          ) : (
            <p className="m-0 text-ink-muted">{t("lrpol.verifyAdvice")}</p>
          )}
          {hasRoomVerifyCap(caps) && (
            <button
              type="button"
              className="aq-btn self-start"
              disabled={sweepRunning}
              onClick={() => {
                setRoomVerifyMode(true);
                openModal("roomCorrection");
              }}
              data-testid="btn-lrpol-verify"
            >
              <ClipboardCheck size={13} aria-hidden="true" />
              <span>{t("verify.openBtn")}</span>
            </button>
          )}
          <span className="text-[11px] text-ink-muted">{t("lrpol.applyNote")}</span>
        </div>
      )}
    </div>
  );
}
