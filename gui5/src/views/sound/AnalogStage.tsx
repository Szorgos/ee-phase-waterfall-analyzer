import { useCallback, useEffect, useId, useMemo, useRef, useState } from "react";
import type { AnalogMediaView, AnalogSource } from "@/analog/analogFeed";
import { formatClock, LEVEL_FLOOR_DB, needleAngleDeg, TT } from "@/analog/analogMath";
import type { AnalogMotionState } from "@/analog/analogMotion";
import { ANALOG_MACHINES, ANALOG_STYLES, type AnalogMachine } from "@/analog/analogSettings";
import {
  useAnalogAnimation,
  useAnalogFeed,
  useReducedMotion,
  type AnalogSample,
} from "@/analog/useAnalogFeed";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import type { PartMap } from "./analog/common";
import { f1, REEL_LAYOUT, reelTapePath, vuPivot } from "./analog/geometry";
import { ReelDrawing } from "./analog/ReelDrawing";
import { TurntableDrawing, type TurntableLabel } from "./analog/TurntableDrawing";
import { VuDrawing } from "./analog/VuDrawing";

/**
 * Analóg fül: orsós magnó, lemezjátszó és két VU-mérő, három stílusban (Fém, Fa, Vonalas).
 * - Az adatfolyam, a mozgás és a geometria a V1b moduljaiból jön (`@/analog/*`); a rajzok (V1c) csak a képkockánként
 *   változó attribútumokat kapják meg, React-újrarenderelés nélkül.
 * - R5: csak akkor van mountolva, ha a színpad az Analóg nézetben áll; képkockát csak látható fülön és mozgáskor kér.
 * - Hozzáférhetőség: a rajz neve a gép, a stílus és az állapot; gép- vagy stílusváltáskor, illetve a forrás vagy az
 *   állapot váltásakor rövid bejelentés (élő régió); a szintek és a pozíció számkijelzése nem élő régió (≤ 4/s).
 * - R20: a rajz helyén, a keret ugrása nélkül: nincs kapcsolat · nem szól semmi (egy mondat + egy gomb) ·
 *   nincs csatornánkénti szint (régebbi motor). Egyszerre egy állapot látszik.
 */

/** A feliratok és a számkijelzés frissítése legfeljebb 4/s (nem élő régió). */
const UI_INTERVAL_MS = 250;

interface UiInfo {
  source: AnalogSource;
  state: AnalogMediaView["state"];
  positionFrom: AnalogMediaView["positionFrom"];
  position: number | null;
  duration: number | null;
  spinFromSignal: boolean;
  perChannel: boolean;
  perChannelKnown: boolean;
  rmsL: number;
  rmsR: number;
  peakLampL: boolean;
  peakLampR: boolean;
}

const INITIAL_UI: UiInfo = {
  source: "none",
  state: "stopped",
  positionFrom: null,
  position: null,
  duration: null,
  spinFromSignal: false,
  perChannel: false,
  perChannelKnown: false,
  rmsL: LEVEL_FLOOR_DB,
  rmsR: LEVEL_FLOOR_DB,
  peakLampL: false,
  peakLampR: false,
};

function uiFromSample(s: AnalogSample): UiInfo {
  return {
    source: s.media.source,
    state: s.media.state,
    positionFrom: s.media.positionFrom,
    position: s.media.position === null ? null : Math.floor(s.media.position),
    duration: s.media.duration,
    spinFromSignal: s.media.spinFromSignal,
    perChannel: s.levels.perChannel,
    perChannelKnown: s.levels.perChannelKnown,
    rmsL: s.levels.rmsL,
    rmsR: s.levels.rmsR,
    peakLampL: s.levels.peakLampL,
    peakLampR: s.levels.peakLampR,
  };
}

/** Állapotváltás (nem a számok változása): ilyenkor azonnal frissül a felirat. */
function discreteKey(u: UiInfo): string {
  return [
    u.source,
    u.state,
    u.positionFrom,
    u.spinFromSignal,
    u.perChannel,
    u.perChannelKnown,
    u.peakLampL,
    u.peakLampR,
  ].join("|");
}

export function formatDb(lang: LangCode, db: number): string {
  if (db <= LEVEL_FLOOR_DB + 0.05) return "−∞";
  const s = new Intl.NumberFormat(lang, { minimumFractionDigits: 1, maximumFractionDigits: 1 }).format(Math.abs(db));
  return db < 0 ? `−${s}` : s;
}

const SOURCE_KEY: Record<AnalogSource, string> = {
  player: "analog.src.player",
  program: "analog.src.system",
  system: "analog.src.system",
  live: "analog.src.live",
  none: "analog.src.none",
};

export function captionKeys(machine: AnalogMachine, u: UiInfo, reducedMotion: boolean): string[] {
  const keys: string[] = [];
  if (u.source === "none") {
    keys.push("analog.cap.none");
  } else if (u.state === "paused") {
    keys.push("analog.cap.paused");
  } else if (machine !== "vu") {
    if (u.positionFrom === "player") keys.push("analog.cap.posPlayer");
    else if (u.positionFrom === "program") keys.push("analog.cap.posProgram");
    else if (u.source === "live") keys.push(machine === "reel" ? "analog.cap.liveReel" : "analog.cap.liveTt");
    else keys.push(machine === "reel" ? "analog.cap.noPosReel" : "analog.cap.noPosTt");
  }
  if (u.spinFromSignal && machine !== "vu") keys.push("analog.cap.signalSpin");
  // régebbi motornál az ok a rajz helyén áll (R20), itt nem ismételjük
  if (machine === "vu" && u.perChannel) keys.push("analog.cap.vuRef");
  if (reducedMotion && machine !== "vu") keys.push("analog.cap.rm");
  return keys;
}

/** R20: a rajz helyén egyszerre egy állapot. */
export type AnalogPanel = "offline" | "empty" | "nocap" | null;

export function analogPanel(machine: AnalogMachine, offline: boolean, u: UiInfo): AnalogPanel {
  if (offline) return "offline";
  if (u.source === "none") return "empty";
  if (machine === "vu" && u.perChannelKnown && !u.perChannel) return "nocap";
  return null;
}

function setAttr(el: SVGElement | null | undefined, name: string, value: string): void {
  if (el && el.getAttribute(name) !== value) el.setAttribute(name, value);
}

function setFill(el: SVGElement | null | undefined, value: string): void {
  if (el && el.style.fill !== value) el.style.fill = value;
}

const r1 = (v: number) => v.toFixed(1);
const LAMP_ON = "var(--an-lamp)";
const LAMP_OFF = "var(--an-lamp-off)";
const PEAK_ON = "var(--danger)";
/** a forgás jelzőfénye e fölött világít (az indulás / megállás simításának vége) */
const RUN_LAMP_SPIN = 0.02;

function applyFrame(machine: AnalogMachine, parts: PartMap, m: AnalogMotionState, s: AnalogSample): void {
  if (machine === "vu") {
    [m.needleL, m.needleR].forEach((n, i) => {
      const [px, py] = vuPivot(i as 0 | 1);
      setAttr(parts[`needle${i}`], "transform", `rotate(${r1(needleAngleDeg(n.x))} ${px} ${py})`);
    });
    setFill(parts.lamp0, s.levels.peakLampL ? PEAK_ON : LAMP_OFF);
    setFill(parts.lamp1, s.levels.peakLampR ? PEAK_ON : LAMP_OFF);
    return;
  }
  const running = m.spin > RUN_LAMP_SPIN;
  if (machine === "reel") {
    const clock = formatClock(s.media.position);
    if (parts.counter && parts.counter.textContent !== clock) parts.counter.textContent = clock;
    REEL_LAYOUT.C.forEach(([x, y], i) => {
      setAttr(parts[`pack${i}`], "r", String(f1(m.reelRadius[i]!)));
      const tr = `rotate(${r1(m.reelDeg[i]!)} ${x} ${y})`;
      setAttr(parts[`rot${i}`], "transform", tr);
      setAttr(parts[`hub${i}`], "transform", tr);
    });
    setAttr(parts.tape, "d", reelTapePath(f1(m.reelRadius[0]), f1(m.reelRadius[1])));
    setFill(parts.speedlamp, running ? LAMP_ON : LAMP_OFF);
    return;
  }
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  const tr = `rotate(${r1(m.platterDeg)} ${cx} ${cy})`;
  setAttr(parts.disc, "transform", tr);
  setAttr(parts.strobe, "transform", tr);
  setAttr(parts.arm, "transform", `translate(${px} ${py}) rotate(${r1(m.armDeg)})`);
  setFill(parts.runlamp, running ? LAMP_ON : LAMP_OFF);
}

export function AnalogStage() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const setActiveView = useAppStore((s) => s.setActiveView);
  const machine = useDspStore((s) => s.analogMachine);
  const styles = useDspStore((s) => s.analogStyles);
  const setMachine = useDspStore((s) => s.setAnalogMachine);
  const setStyle = useDspStore((s) => s.setAnalogStyle);
  const look = styles[machine];

  // a lemezcímke: cím, előadó, borító (a lejátszósávval azonos forrásból)
  const mediaOn = usePlayerStore((s) => s.media.available);
  const title = usePlayerStore((s) => s.media.title);
  const artist = usePlayerStore((s) => s.media.artist);
  const artId = usePlayerStore((s) => s.media.artId);
  const mediaArtUrl = usePlayerStore((s) => s.mediaArtUrl);
  const cachedArt = usePlayerStore((s) => (s.media.artId ? s.artCache[s.media.artId] : undefined));
  const label = useMemo<TurntableLabel>(
    () =>
      mediaOn
        ? { title, artist, art: mediaArtUrl || (artId ? cachedArt ?? null : null) }
        : { title: "", artist: "", art: null },
    [mediaOn, title, artist, artId, mediaArtUrl, cachedArt]
  );

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);
  const speedLabels = useMemo<readonly [string, string]>(() => {
    const nf = new Intl.NumberFormat(lang);
    return [nf.format(9.5), `${nf.format(19)} cm/s`];
  }, [lang]);

  const idp = `aqan${useId().replace(/[^a-zA-Z0-9]/g, "")}`;
  const hostRef = useRef<HTMLDivElement | null>(null);
  const partsRef = useRef<PartMap>({});
  const regCache = useRef(new Map<string, (el: SVGElement | null) => void>());
  const reg = useCallback((name: string) => {
    let cb = regCache.current.get(name);
    if (!cb) {
      cb = (el) => {
        partsRef.current[name] = el;
      };
      regCache.current.set(name, cb);
    }
    return cb;
  }, []);
  const machineRef = useRef(machine);
  machineRef.current = machine;

  const feed = useAnalogFeed();
  const reducedMotion = useReducedMotion();

  const [ui, setUi] = useState<UiInfo>(INITIAL_UI);
  const uiRef = useRef({ at: 0, key: discreteKey(INITIAL_UI) });

  useAnalogAnimation(hostRef, feed, reducedMotion, `${machine}|${look}|${lang}`, (motion, sample, now) => {
    applyFrame(machineRef.current, partsRef.current, motion, sample);
    const next = uiFromSample(sample);
    const key = discreteKey(next);
    if (key !== uiRef.current.key || now - uiRef.current.at >= UI_INTERVAL_MS) {
      uiRef.current = { at: now, key };
      setUi(next);
    }
  });

  const machineName = t(`analog.machine.${machine}`);
  const styleName = t(`analog.style.${look}`);
  const stateWord = t(`analog.state.${ui.state}`);
  const hasPos = machine !== "vu" && ui.position !== null && ui.duration !== null;
  const drawingLabel = hasPos
    ? t("analog.labelPos", {
        machine: machineName,
        style: styleName,
        state: stateWord,
        pos: formatClock(ui.position),
        dur: formatClock(ui.duration),
      })
    : t("analog.label", { machine: machineName, style: styleName, state: stateWord });

  // Bejelentés (élő régió): csak váltáskor, a számok változásakor soha.
  const [announce, setAnnounce] = useState("");
  // a bejelentés oka a gép vagy a stílus váltása; a szöveg a pillanatnyi nevekből és állapotból
  const machineStyleText = useRef("");
  machineStyleText.current = t("analog.label", { machine: machineName, style: styleName, state: stateWord });
  const lastMachineStyle = useRef(`${machine}|${look}`);
  useEffect(() => {
    const k = `${machine}|${look}`;
    if (k === lastMachineStyle.current) return;
    lastMachineStyle.current = k;
    setAnnounce(machineStyleText.current);
  }, [machine, look]);
  const lastSourceState = useRef<string | null>(null);
  useEffect(() => {
    const k = `${ui.source}|${ui.state}`;
    if (uiRef.current.at === 0) return; // még nem jött képkocka: a kezdőállapotot nem jelentjük be
    if (lastSourceState.current === null) {
      lastSourceState.current = k;
      return;
    }
    if (k === lastSourceState.current) return;
    lastSourceState.current = k;
    setAnnounce(t("analog.announceState", { source: t(SOURCE_KEY[ui.source]), state: t(`analog.state.${ui.state}`) }));
  }, [ui.source, ui.state, t]);

  const caption = useMemo(
    () =>
      captionKeys(machine, ui, reducedMotion)
        .map((k) => t(k))
        .join(" "),
    [machine, ui, reducedMotion, t]
  );

  const panel = analogPanel(machine, offline, ui);

  let readout = "";
  if (machine === "vu") {
    if (ui.perChannel) {
      readout = t("analog.readout", { l: formatDb(lang, ui.rmsL), r: formatDb(lang, ui.rmsR) });
      const peak =
        ui.peakLampL && ui.peakLampR
          ? "analog.peakLitLR"
          : ui.peakLampL
            ? "analog.peakLitL"
            : ui.peakLampR
              ? "analog.peakLitR"
              : null;
      if (peak) readout += ` · ${t(peak)}`;
    }
  } else if (ui.source !== "none") {
    readout = hasPos
      ? t("analog.readoutPos", { pos: formatClock(ui.position), dur: formatClock(ui.duration) })
      : t("analog.readoutNoPos");
  }

  const drawingProps = { look, idp, reg, t };

  return (
    <div className="aq-analog flex flex-col gap-2.5 h-full min-h-0" data-testid="analog-stage" data-style={look}>
      <div className="flex items-center gap-3 flex-wrap">
        <div className="aq-seg" role="group" aria-label={t("analog.machineGroup")}>
          {ANALOG_MACHINES.map((m) => (
            <button
              key={m}
              type="button"
              aria-pressed={machine === m}
              onClick={() => setMachine(m)}
              data-testid={`btn-analog-machine-${m}`}
            >
              {t(`analog.machine.${m}`)}
            </button>
          ))}
        </div>
        <div className="aq-seg" role="group" aria-label={t("analog.styleGroup")}>
          {ANALOG_STYLES.map((s) => (
            <button
              key={s}
              type="button"
              aria-pressed={look === s}
              onClick={() => setStyle(machine, s)}
              data-testid={`btn-analog-style-${s}`}
            >
              {t(`analog.style.${s}`)}
            </button>
          ))}
        </div>
        <span
          className="ms-auto px-2 py-0.5 rounded-sm border border-border bg-surface-2 text-[12px] text-ink-muted"
          data-testid="analog-source-badge"
          data-source={ui.source}
        >
          {t(SOURCE_KEY[ui.source])}
        </span>
      </div>

      <div
        ref={hostRef}
        className="relative flex-1 min-h-[240px] rounded-md border border-border bg-surface-0 overflow-hidden flex flex-col"
        dir="ltr"
      >
        <div
          className={`flex-1 min-h-0 p-3 transition-opacity ${panel === "offline" || panel === "nocap" ? "opacity-50" : ""}`}
          role="img"
          aria-label={drawingLabel}
          data-testid="analog-drawing"
          data-machine={machine}
          data-look={look}
          data-state={ui.state}
        >
          {machine === "vu" ? (
            <VuDrawing key={`vu-${look}`} {...drawingProps} />
          ) : machine === "reel" ? (
            <ReelDrawing key={`reel-${look}`} {...drawingProps} speedLabels={speedLabels} />
          ) : (
            <TurntableDrawing key={`tt-${look}`} {...drawingProps} label={label} rpmLabel={t("analog.rpm")} />
          )}
        </div>
        <div
          className="min-h-[26px] px-3 pb-2 text-center font-mono text-[12px] text-ink-muted"
          data-testid="analog-readout"
        >
          {readout}
        </div>
        {panel !== null && (
          <div
            className="absolute left-1/2 top-3 -translate-x-1/2 w-max max-w-[calc(100%-24px)] flex items-center gap-3 flex-wrap justify-center rounded-md border border-border bg-surface-1 px-3 py-2 text-[12px] text-ink shadow-[var(--shadow-panel)]"
            data-testid="analog-panel"
            data-panel={panel}
          >
            <span>
              {panel === "offline" ? t("analog.offline") : panel === "nocap" ? t("analog.cap.noChannel") : t("analog.empty")}
            </span>
            {panel === "empty" && (
              <button
                type="button"
                className="aq-btn h-[28px] text-[12px]"
                onClick={() => setActiveView("library")}
                data-testid="btn-analog-open-library"
              >
                {t("analog.openLibrary")}
              </button>
            )}
          </div>
        )}
      </div>

      <p className="text-[12px] text-ink-muted m-0 min-h-[18px]" data-testid="analog-caption">
        {caption}
      </p>
      <p className="sr-only" role="status" aria-live="polite" data-testid="analog-announce">
        {announce}
      </p>
    </div>
  );
}
