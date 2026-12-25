import { useCallback, useEffect, useId, useMemo, useRef, useState } from "react";
import { HelpCircle, Maximize2 } from "lucide-react";
import type { AnalogMediaView, AnalogSource } from "@/analog/analogFeed";
import {
  dbToLedCount,
  dbToLedIndex,
  formatClock,
  formatVuRef,
  VU_REF_OPTIONS,
  LEVEL_FLOOR_DB,
  needleAngleDeg,
  TT,
} from "@/analog/analogMath";
import type { AnalogMotionState } from "@/analog/analogMotion";
import {
  ANALOG_MACHINES,
  resolveAnalogStyle,
  stylesForMachine,
  type AnalogMachine,
  type AnalogStyle,
} from "@/analog/analogSettings";
import {
  ledNeedsFrames,
  useAnalogAnimation,
  useAnalogFeed,
  useReducedMotion,
  type AnalogSample,
} from "@/analog/useAnalogFeed";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import type { PartEl, PartMap } from "./analog/common";
import { f1, pinchCenter, REEL_LAYOUT, reelTapePath, vuPivot } from "./analog/geometry";
import { LedBarDrawing, ledSegX } from "./analog/LedBarDrawing";
import { AnalogFullscreen } from "./analog/AnalogFullscreen";
import { applyPhotoReelFrame, PhotoReelDrawing } from "./analog/PhotoReelDrawing";
import { applyPhotoTtFrame, PhotoTurntableDrawing } from "./analog/PhotoTurntableDrawing";
import { applyPhotoVuFrame, PhotoVuDrawing } from "./analog/PhotoVuDrawing";
import { ReelDrawing } from "./analog/ReelDrawing";
import { TurntableDrawing, type TurntableLabel } from "./analog/TurntableDrawing";
import { VuDrawing, vuLampColors } from "./analog/VuDrawing";

/**
 * Analóg fül: orsós magnó, lemezjátszó és két VU-mérő, három stílusban (Fém, Fa, Vonalas). A „Fotó – élő” stílus
 *   gépenként csak akkor választható, ha a gép fotókomponense kész (`PHOTO_READY_MACHINES`).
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
  clipL: boolean;
  clipR: boolean;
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
  clipL: false,
  clipR: false,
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
    clipL: s.levels.clipL,
    clipR: s.levels.clipR,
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
    u.clipL,
    u.clipR,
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
  const isMeter = machine === "vu" || machine === "led";
  const keys: string[] = [];
  if (u.source === "none") {
    keys.push("analog.cap.none");
  } else if (u.state === "paused") {
    keys.push("analog.cap.paused");
  } else if (!isMeter) {
    if (u.positionFrom === "player") keys.push("analog.cap.posPlayer");
    else if (u.positionFrom === "program") keys.push("analog.cap.posProgram");
    else if (u.source === "live") keys.push(machine === "reel" ? "analog.cap.liveReel" : "analog.cap.liveTt");
    else keys.push(machine === "reel" ? "analog.cap.noPosReel" : "analog.cap.noPosTt");
  }
  if (u.spinFromSignal && !isMeter) keys.push("analog.cap.signalSpin");
  // régebbi motornál az ok a rajz helyén áll (R20), itt nem ismételjük
  if (machine === "vu" && u.perChannel) keys.push("analog.cap.vuRef", "analog.cap.vuPeak");
  if (machine === "led" && u.perChannel) keys.push("analog.cap.ledRef");
  if (reducedMotion && !isMeter) keys.push("analog.cap.rm");
  return keys;
}

/** R20: a rajz helyén egyszerre egy állapot. */
export type AnalogPanel = "offline" | "empty" | "nocap" | null;

export function analogPanel(machine: AnalogMachine, offline: boolean, u: UiInfo): AnalogPanel {
  if (offline) return "offline";
  if (u.source === "none") return "empty";
  if ((machine === "vu" || machine === "led") && u.perChannelKnown && !u.perChannel) return "nocap";
  return null;
}

function setAttr(el: PartEl | null | undefined, name: string, value: string): void {
  if (el && el.getAttribute(name) !== value) el.setAttribute(name, value);
}

function setFill(el: PartEl | null | undefined, value: string): void {
  if (el && el.style.fill !== value) el.style.fill = value;
}

const r1 = (v: number) => v.toFixed(1);
const LAMP_ON = "var(--an-lamp)";
const LAMP_OFF = "var(--an-lamp-off)";
const CARD_LAMP_ON = "var(--vu-lamp-on)";
const CARD_LAMP_OFF = "var(--vu-lamp-off)";
const LED_CLIP_ON = "var(--led-clip-bg)";
const LED_CLIP_OFF = "var(--led-clip-off-bg)";
const LED_CLIP_BORDER_OFF = "var(--border)";
/** a forgás jelzőfénye e fölött világít (az indulás / megállás simításának vége) */
const RUN_LAMP_SPIN = 0.02;

interface LedDiffCache {
  rmsEl: [PartEl | null, PartEl | null];
  count: [number, number];
  peakIdx: [number, number];
  clip: [boolean, boolean];
  clipLabels: string;
}

function applyFrame(
  machine: AnalogMachine,
  look: AnalogStyle,
  parts: PartMap,
  m: AnalogMotionState,
  s: AnalogSample,
  ledCache: LedDiffCache,
  clipLabels: { ok: string; on: string }
): void {
  if (machine === "vu" && look === "photo") {
    // F6: „Fotó – élő” VU: ugyanaz a tűballisztika és csúcsjel, a fotó ablakaira vetített saját elemein
    applyPhotoVuFrame(parts, [m.needleL.x, m.needleR.x], [s.levels.peakLampL, s.levels.peakLampR]);
    return;
  }
  if (machine === "vu") {
    [m.needleL, m.needleR].forEach((n, i) => {
      const [px, py] = vuPivot(i as 0 | 1, look);
      setAttr(parts[`needle${i}`], "transform", `rotate(${r1(needleAngleDeg(n.x))} ${px} ${py})`);
    });
    if (look === "card") {
      setFill(parts.lamp0, s.levels.peakLampL ? CARD_LAMP_ON : CARD_LAMP_OFF);
      setFill(parts.lamp1, s.levels.peakLampR ? CARD_LAMP_ON : CARD_LAMP_OFF);
      parts.peaklabel0?.classList.toggle("is-on", s.levels.peakLampL);
      parts.peaklabel1?.classList.toggle("is-on", s.levels.peakLampR);
    } else {
      // G3: a Fém és a Fa borostyán műszerén a saját lámpaszín, a Vonalason a témáé
      const lamp = vuLampColors(look);
      setFill(parts.lamp0, s.levels.peakLampL ? lamp.on : lamp.off);
      setFill(parts.lamp1, s.levels.peakLampR ? lamp.on : lamp.off);
    }
    return;
  }
  if (machine === "led") {
    const labelKey = `${clipLabels.ok}|${clipLabels.on}`;
    const labelsChanged = ledCache.clipLabels !== labelKey;
    if (labelsChanged) ledCache.clipLabels = labelKey;

    const rmsArr = s.levels.perChannel ? [s.levels.rmsL, s.levels.rmsR] : [LEVEL_FLOOR_DB, LEVEL_FLOOR_DB];
    const pkArr = s.levels.perChannel ? [s.levels.peakHoldL, s.levels.peakHoldR] : [LEVEL_FLOOR_DB, LEVEL_FLOOR_DB];
    const clipArr = s.levels.perChannel ? [s.levels.clipL, s.levels.clipR] : [false, false];

    for (const ch of [0, 1] as const) {
      const rmsGroup = parts[`ledRms${ch}`] ?? null;
      if (rmsGroup !== ledCache.rmsEl[ch]) {
        ledCache.rmsEl[ch] = rmsGroup;
        ledCache.count[ch] = 0;
        ledCache.peakIdx[ch] = -1;
        ledCache.clip[ch] = false;
      }
      // 1. RMS szegmensek – csak a megváltozott tartomány opacity-ját írjuk
      if (rmsGroup) {
        const nextCount = dbToLedCount(rmsArr[ch]!);
        const prevCount = ledCache.count[ch];
        if (nextCount !== prevCount) {
          const lo = Math.min(prevCount, nextCount);
          const hi = Math.max(prevCount, nextCount);
          const val = nextCount > prevCount ? "1" : "0";
          const kids = rmsGroup.children;
          for (let i = lo; i < hi && i < kids.length; i++) {
            kids[i]!.setAttribute("opacity", val);
          }
          ledCache.count[ch] = nextCount;
        }
      }
      // 2. 1,5 s csúcstartó jelző – 1 translate + opacity
      const pkEl = parts[`ledPeak${ch}`];
      const nextPk = dbToLedIndex(pkArr[ch]!);
      if (pkEl && nextPk !== ledCache.peakIdx[ch]) {
        if (nextPk < 0) {
          pkEl.setAttribute("opacity", "0");
        } else {
          pkEl.setAttribute("transform", `translate(${ledSegX(nextPk)} 0)`);
          pkEl.setAttribute("opacity", "1");
        }
        ledCache.peakIdx[ch] = nextPk;
      }
      // 3. 0 dBFS CLIP blokk – szín és szöveg együtt (R15)
      const clipOn = clipArr[ch]!;
      const clipRect = parts[`ledClip${ch}`];
      const clipTxt = parts[`ledClipText${ch}`];
      if (clipOn !== ledCache.clip[ch] || labelsChanged) {
        ledCache.clip[ch] = clipOn;
        setFill(clipRect, clipOn ? LED_CLIP_ON : LED_CLIP_OFF);
        if (clipRect) {
          const st = clipOn ? LED_CLIP_ON : LED_CLIP_BORDER_OFF;
          if (clipRect.style.stroke !== st) clipRect.style.stroke = st;
        }
        if (clipTxt) {
          clipTxt.classList.toggle("is-on", clipOn);
          const txt = clipOn ? clipLabels.on : clipLabels.ok;
          if (clipTxt.textContent !== txt) clipTxt.textContent = txt;
        }
      }
    }
    return;
  }
  const running = m.spin > RUN_LAMP_SPIN;
  if (machine === "reel" && look === "photo") {
    // F4: „Fotó – élő” magnó: ugyanaz a mozgásállapot és számláló, a fotóra illesztett saját elemein
    applyPhotoReelFrame(parts, m, s.media.position, running);
    return;
  }
  if (machine === "reel") {
    const clock = formatClock(s.media.position);
    if (parts.counter && parts.counter.textContent !== clock) parts.counter.textContent = clock;
    REEL_LAYOUT.C.forEach(([x, y], i) => {
      setAttr(parts[`pack${i}`], "r", String(f1(m.reelRadius[i]!)));
      const tr = `rotate(${r1(m.reelDeg[i]!)} ${x} ${y})`;
      setAttr(parts[`rot${i}`], "transform", tr);
      setAttr(parts[`hub${i}`], "transform", tr);
    });
    const tapeD = reelTapePath(f1(m.reelRadius[0]), f1(m.reelRadius[1]));
    setAttr(parts.tape, "d", tapeD);
    setAttr(parts.tapehi, "d", tapeD);
    // G4: a terelőgörgők és a nyomógörgő ugyanabból a szalagsebességből forognak (stepMotion), a nyomógörgő
    // lejátszáskor a tengelyhez szorul, szünetben és álló gépnél elválik
    REEL_LAYOUT.ROLLER.forEach(([x, y], i) => {
      setAttr(parts[`roller${i}`], "transform", `rotate(${r1(m.rollerDeg)} ${x} ${y})`);
    });
    const [pcx, pcy] = pinchCenter(m.pinch);
    setAttr(parts.pinch, "transform", `translate(${pcx} ${pcy})`);
    setAttr(parts.pinchrot, "transform", `rotate(${r1(m.pinchDeg)})`);
    setFill(parts.speedlamp, running ? LAMP_ON : LAMP_OFF);
    return;
  }
  if (look === "photo") {
    // F5: „Fotó – élő” lemezjátszó: ugyanaz a tányérszög és karállás, a fotó címkéjén és a kar képkockáin
    applyPhotoTtFrame(parts, m, running);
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

export interface AnalogStageProps {
  /**
   * `pi`: a kis kijelző (Pi) nézet beágyazott változata. Nincs saját eszközsor (gép, stílus, referencia), felirat és
   * forráscímke; a gépet a hívó adja (`machine`), a stílus a közös analóg beállításból jön. A rajz, a mozgás, a
   * képkocka-korlát (alacsony grafikánál ~15/s) és az R20 állapotpanel ugyanaz, mint az asztali Analóg nézetben.
   */
  variant?: "full" | "pi";
  machine?: AnalogMachine;
  /** `pi` változatban: a csatornánkénti dBFS-érték a mérő alatt (csak VU-nál és LED-sávnál van ilyen) */
  showReadout?: boolean;
}

export function AnalogStage({ variant = "full", machine: machineProp, showReadout = true }: AnalogStageProps = {}) {
  const isPi = variant === "pi";
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const setActiveView = useAppStore((s) => s.setActiveView);
  const storeMachine = useDspStore((s) => s.analogMachine);
  const machine = machineProp ?? storeMachine;
  const styles = useDspStore((s) => s.analogStyles);
  const setMachine = useDspStore((s) => s.setAnalogMachine);
  const setStyle = useDspStore((s) => s.setAnalogStyle);
  const vuRef = useDspStore((s) => s.vuRef);
  const setVuRef = useDspStore((s) => s.setVuRef);
  // a ténylegesen kirajzolható stílus: a még nem kész „Fotó – élő” helyett a gép alapstílusa (nincs üres keret)
  const look = resolveAnalogStyle(machine, styles[machine]);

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
  const regCache = useRef(new Map<string, (el: PartEl | null) => void>());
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
  const lookRef = useRef(look);
  lookRef.current = look;
  const clipLabelsRef = useRef({ ok: "", on: "" });
  clipLabelsRef.current = { ok: t("analog.clipOk"), on: t("analog.clipOn") };
  const ledCacheRef = useRef<LedDiffCache>({
    rmsEl: [null, null],
    count: [0, 0],
    peakIdx: [-1, -1],
    clip: [false, false],
    clipLabels: "",
  });
  const fsLedCacheRef = useRef<LedDiffCache>({
    rmsEl: [null, null],
    count: [0, 0],
    peakIdx: [-1, -1],
    clip: [false, false],
    clipLabels: "",
  });

  const [fullscreen, setFullscreen] = useState(false);
  const [infoOpen, setInfoOpen] = useState(false);
  const fsBtnRef = useRef<HTMLButtonElement | null>(null);
  const infoWrapRef = useRef<HTMLDivElement | null>(null);

  const openFullscreen = useCallback(() => {
    if (!isPi) {
      setInfoOpen(false);
      setFullscreen(true);
    }
  }, [isPi]);

  const closeFullscreen = useCallback(() => {
    setFullscreen(false);
    fsBtnRef.current?.focus();
  }, []);

  // F11 belépés (csak rendes Analóg nézetben; más nézetben ez a komponens nincs mountolva)
  useEffect(() => {
    if (isPi || fullscreen) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "F11") {
        e.preventDefault();
        openFullscreen();
      }
    };
    window.addEventListener("keydown", onKeyDown);
    // a linuxos ablak az F11-et maga kapja meg, és ezzel az eseménnyel szól
    window.addEventListener("aether-fullscreen-enter", openFullscreen);
    return () => {
      window.removeEventListener("keydown", onKeyDown);
      window.removeEventListener("aether-fullscreen-enter", openFullscreen);
    };
  }, [isPi, fullscreen, openFullscreen]);

  // A „?” súgóbuborék bezárása kívülre kattintáskor vagy Esc-re
  useEffect(() => {
    if (!infoOpen) return;
    const onPointerDown = (e: MouseEvent) => {
      if (!infoWrapRef.current?.contains(e.target as Node | null)) setInfoOpen(false);
    };
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === "Escape") setInfoOpen(false);
    };
    document.addEventListener("mousedown", onPointerDown);
    window.addEventListener("keydown", onKeyDown);
    return () => {
      document.removeEventListener("mousedown", onPointerDown);
      window.removeEventListener("keydown", onKeyDown);
    };
  }, [infoOpen]);

  const feed = useAnalogFeed();
  const reducedMotion = useReducedMotion();

  const [ui, setUi] = useState<UiInfo>(INITIAL_UI);
  const uiRef = useRef({ at: 0, key: discreteKey(INITIAL_UI) });

  const applyFsFrame = useCallback(
    (mch: AnalogMachine, lk: AnalogStyle, parts: PartMap, motion: AnalogMotionState, sample: AnalogSample) => {
      applyFrame(mch, lk, parts, motion, sample, fsLedCacheRef.current, clipLabelsRef.current);
    },
    []
  );

  useAnalogAnimation(
    hostRef,
    feed,
    reducedMotion,
    // a referencia váltása álló rajznál is új tűcélt ad: újrarajzol
    `${machine}|${look}|${lang}|${vuRef}`,
    (motion, sample, now) => {
      applyFrame(
        machineRef.current,
        lookRef.current,
        partsRef.current,
        motion,
        sample,
        ledCacheRef.current,
        clipLabelsRef.current
      );
      const next = uiFromSample(sample);
      const key = discreteKey(next);
      if (key !== uiRef.current.key || now - uiRef.current.at >= UI_INTERVAL_MS) {
        uiRef.current = { at: now, key };
        setUi(next);
      }
    },
    (sample) => {
      if (machineRef.current === "led") return ledNeedsFrames(sample.levels);
      if (machineRef.current === "vu") return sample.levels.peakLampL || sample.levels.peakLampR;
      return false;
    },
    fullscreen
  );

  const availableStyles = stylesForMachine(machine);
  const machineName = t(`analog.machine.${machine}`);
  const styleName = t(`analog.style.${look}`);
  const stateWord = t(`analog.state.${ui.state}`);
  const isMeter = machine === "vu" || machine === "led";
  const hasPos = !isMeter && ui.position !== null && ui.duration !== null;
  const drawingLabel =
    machine === "led"
      ? t("analog.labelNoStyle", { machine: machineName, state: stateWord })
      : hasPos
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
  machineStyleText.current =
    machine === "led"
      ? t("analog.labelNoStyle", { machine: machineName, state: stateWord })
      : t("analog.label", { machine: machineName, style: styleName, state: stateWord });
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
        .map((k) => t(k, { ref: formatVuRef(vuRef) }))
        .join(" "),
    [machine, ui, reducedMotion, t, vuRef]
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
  } else if (machine === "led") {
    if (ui.perChannel) {
      readout = t("analog.readout", { l: formatDb(lang, ui.rmsL), r: formatDb(lang, ui.rmsR) });
      const clip =
        ui.clipL && ui.clipR
          ? "analog.clipLitLR"
          : ui.clipL
            ? "analog.clipLitL"
            : ui.clipR
              ? "analog.clipLitR"
              : null;
      if (clip) readout += ` · ${t(clip)}`;
    }
  } else if (ui.source !== "none") {
    readout = hasPos
      ? t("analog.readoutPos", { pos: formatClock(ui.position), dur: formatClock(ui.duration) })
      : t("analog.readoutNoPos");
  }

  const drawingProps = { look, idp, reg, t };
  const isPhoto = look === "photo";
  const panelStyleClass = isPi
    ? "left-1/2 bottom-0.5 -translate-x-1/2 justify-center rounded-md border border-border bg-surface-1 px-3 py-px min-h-[30px] text-ink shadow-[var(--shadow-panel)]"
    : isPhoto
      ? "left-3 bottom-3 aq-analog-panel-photo"
      : "left-3 bottom-3 aq-analog-panel-vector";
  // Pi: a szám csak a mérőknél és csak bekapcsolva (a pozíciót ott a vezérlősáv mutatja)
  const showPiReadoutRow = isPi && showReadout && isMeter;

  return (
    <div
      className={`aq-analog flex flex-col ${isPi ? "gap-2.5" : "gap-2"} h-full min-h-0`}
      data-testid="analog-stage"
      data-style={look}
      data-variant={variant}
    >
      {!isPi && (
      <div className="aq-analog-head flex items-center flex-wrap">
        <div className="aq-seg aq-seg-phone-wrap" role="group" aria-label={t("analog.machineGroup")}>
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
        {availableStyles.length > 0 && (
          <div className="aq-seg" role="group" aria-label={t("analog.styleGroup")}>
            {availableStyles.map((s) => (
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
        )}
        {machine === "vu" && (
          <div className="aq-seg" role="group" aria-label={t("analog.vuRef.group")} data-testid="analog-vu-ref">
            {VU_REF_OPTIONS.map((r) => (
              <button
                key={r}
                type="button"
                aria-pressed={vuRef === r}
                onClick={() => setVuRef(r)}
                title={t("analog.vuRef.title", { ref: formatVuRef(r) })}
                data-testid={`btn-analog-vuref-${Math.abs(r)}`}
              >
                {`${formatVuRef(r)} dBFS`}
              </button>
            ))}
          </div>
        )}
        {machine === "led" && (
          <button
            type="button"
            className="aq-btn h-[28px] px-2.5 text-[12px]"
            onClick={() => {
              feed.clearPeakHold();
              setUi((prev) => ({ ...prev, clipL: false, clipR: false, peakLampL: false, peakLampR: false }));
              setAnnounce(t("analog.resetPeak"));
            }}
            data-testid="btn-analog-led-reset"
          >
            {t("analog.resetPeak")}
          </button>
        )}
        <div className="aq-analog-head-right ms-auto flex items-center gap-1.5 flex-wrap">
          <span className={`aq-analog-status-pill ${ui.source === "none" || offline ? "is-idle" : "is-live"}`}>
            <span className="aq-analog-status-dot" aria-hidden="true" />
            <span data-testid="analog-source-badge" data-source={ui.source}>
              {t(SOURCE_KEY[ui.source])}
            </span>
            {readout ? (
              <>
                <span className="aq-analog-status-sep" aria-hidden="true">·</span>
                <span className="aq-analog-status-readout" data-testid="analog-readout">
                  {readout}
                </span>
              </>
            ) : (
              <span className="hidden" data-testid="analog-readout" />
            )}
          </span>
          <div ref={infoWrapRef} className="relative">
            <button
              type="button"
              className="aq-analog-info-btn"
              aria-label={t("analog.infoBtn")}
              aria-expanded={infoOpen}
              title={caption}
              onClick={() => setInfoOpen((prev) => !prev)}
              data-testid="btn-analog-info"
            >
              <HelpCircle size={14} aria-hidden="true" />
            </button>
            <p
              className={infoOpen ? "aq-analog-info-pop" : "sr-only"}
              role={infoOpen ? "note" : undefined}
              data-testid="analog-caption"
            >
              {caption}
            </p>
          </div>
          <button
            ref={fsBtnRef}
            type="button"
            className="aq-analog-fs-btn"
            title={t("analog.fullscreen.enterTitle")}
            onClick={openFullscreen}
            data-testid="btn-analog-fullscreen"
          >
            <Maximize2 size={13} aria-hidden="true" />
            <span>{t("analog.fullscreen.enter")}</span>
          </button>
        </div>
      </div>
      )}

      <div
        ref={hostRef}
        className={`relative flex-1 ${isPi ? "min-h-0" : "min-h-[240px]"} overflow-hidden flex flex-col ${
          isPi
            ? "rounded-md border border-border bg-surface-0"
            : isPhoto
              ? `aq-analog-stage aq-analog-stage-photo aq-analog-stage-photo-${machine}`
              : "aq-analog-stage aq-analog-stage-vector"
        }`}
        dir="ltr"
        onDoubleClick={!isPi ? openFullscreen : undefined}
      >
        <div
          className={`flex-1 min-h-0 ${isPi ? "p-3" : isPhoto ? "" : "p-2"} transition-opacity ${panel === "offline" || panel === "nocap" ? "opacity-50" : ""}`}
          role="img"
          aria-label={drawingLabel}
          data-testid="analog-drawing"
          data-machine={machine}
          data-look={look}
          data-state={ui.state}
        >
          {machine === "vu" && look === "photo" ? (
            <PhotoVuDrawing key="vu-photo" {...drawingProps} vuRef={vuRef} />
          ) : machine === "vu" ? (
            <VuDrawing key={`vu-${look}`} {...drawingProps} vuRef={vuRef} />
          ) : machine === "led" ? (
            <LedBarDrawing key="led-card" {...drawingProps} />
          ) : machine === "reel" && look === "photo" ? (
            <PhotoReelDrawing key="reel-photo" {...drawingProps} />
          ) : machine === "reel" ? (
            <ReelDrawing key={`reel-${look}`} {...drawingProps} speedLabels={speedLabels} />
          ) : look === "photo" ? (
            <PhotoTurntableDrawing key="tt-photo" {...drawingProps} label={label} />
          ) : (
            <TurntableDrawing key={`tt-${look}`} {...drawingProps} label={label} rpmLabel={t("analog.rpm")} />
          )}
        </div>
        {showPiReadoutRow && (
          <div
            className="min-h-[26px] px-3 pb-2 text-center font-mono text-[12px] text-ink-muted"
            data-testid="analog-readout"
          >
            {readout}
          </div>
        )}
        {panel !== null && (
          // Bal alsó sarok: csak akkor jelenik meg, ha van mit mondania (üres, offline, régi motor).
          <div
            className={`absolute z-[5] w-max max-w-[calc(100%-24px)] flex items-center gap-x-2.5 flex-wrap text-[12px] ${panelStyleClass}`}
            data-testid="analog-panel"
            data-panel={panel}
          >
            <span>
              {panel === "offline" ? t("analog.offline") : panel === "nocap" ? t("analog.cap.noChannel") : t("analog.empty")}
            </span>
            {panel === "empty" && !isPi && (
              <button
                type="button"
                className={isPhoto ? "aq-btn aq-btn-primary h-[28px] text-[12px]" : "aq-btn h-[28px] text-[12px]"}
                onClick={() => setActiveView("library")}
                data-testid="btn-analog-open-library"
              >
                {t("analog.openLibrary")}
              </button>
            )}
          </div>
        )}
      </div>

      {fullscreen && !isPi && (
        <AnalogFullscreen
          machine={machine}
          look={look}
          vuRef={vuRef}
          label={label}
          speedLabels={speedLabels}
          drawingLabel={drawingLabel}
          feed={feed}
          reducedMotion={reducedMotion}
          t={t}
          applyFrame={applyFsFrame}
          onClose={closeFullscreen}
        />
      )}

      <p className="sr-only" role="status" aria-live="polite" data-testid="analog-announce">
        {announce}
      </p>
    </div>
  );
}
