import { useCallback, useMemo, useRef, useState } from "react";
import type { AnalogMediaView, AnalogSource } from "@/analog/analogFeed";
import {
  formatClock,
  LEVEL_FLOOR_DB,
  needleAngleDeg,
  REEL,
  TT,
  vuToFraction,
} from "@/analog/analogMath";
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

/**
 * Analóg fül (V1b): adatfolyam, mozgás és geometria egy egyszerűsített rajzon.
 * A három gép végleges, stílusonkénti rajza a V1c része; itt csak egy vonalas helyőrző mutatja az adatokat.
 * R5: csak akkor van mountolva, ha a színpad az Analóg nézetben áll; képkockát csak látható fülön és mozgáskor kér.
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
    rmsL: s.levels.rmsL,
    rmsR: s.levels.rmsR,
    peakLampL: s.levels.peakLampL,
    peakLampR: s.levels.peakLampR,
  };
}

/** Állapotváltás (nem a számok változása): ilyenkor azonnal frissül a felirat. */
function discreteKey(u: UiInfo): string {
  return [u.source, u.state, u.positionFrom, u.spinFromSignal, u.perChannel, u.peakLampL, u.peakLampR].join("|");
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

function captionKeys(machine: AnalogMachine, u: UiInfo, reducedMotion: boolean): string[] {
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
  if (machine === "vu") keys.push(u.perChannel ? "analog.cap.vuRef" : "analog.cap.noChannel");
  if (reducedMotion && machine !== "vu") keys.push("analog.cap.rm");
  return keys;
}

type PartMap = Record<string, SVGElement | null>;

function setAttr(el: SVGElement | null | undefined, name: string, value: string): void {
  if (el && el.getAttribute(name) !== value) el.setAttribute(name, value);
}

const r1 = (v: number) => v.toFixed(1);

/* ---------- helyőrző rajzok (vonalas; a végleges rajz a V1c) ---------- */

const VU_METERS = [
  { cx: 250, side: "L" as const },
  { cx: 750, side: "R" as const },
];
const VU_PIVOT_Y = 390;
const VU_LEN = 290;
const VU_TICKS = [-20, -10, -7, -5, -3, 0, 3];

function VuPlaceholder({ parts, t }: { parts: PartMap; t: (k: string) => string }) {
  return (
    <svg viewBox="0 0 1000 440" className="w-full h-full" aria-hidden="true">
      {VU_METERS.map((m, i) => (
        <g key={m.side}>
          {VU_TICKS.map((vu) => {
            const a = (needleAngleDeg(vuToFraction(vu)) * Math.PI) / 180;
            const x1 = m.cx + Math.sin(a) * (VU_LEN - 22);
            const y1 = VU_PIVOT_Y - Math.cos(a) * (VU_LEN - 22);
            const x2 = m.cx + Math.sin(a) * (VU_LEN + 4);
            const y2 = VU_PIVOT_Y - Math.cos(a) * (VU_LEN + 4);
            const tx = m.cx + Math.sin(a) * (VU_LEN + 30);
            const ty = VU_PIVOT_Y - Math.cos(a) * (VU_LEN + 30);
            const red = vu > 0;
            return (
              <g key={vu}>
                <line
                  x1={x1}
                  y1={y1}
                  x2={x2}
                  y2={y2}
                  stroke={red ? "var(--danger)" : "var(--border-strong)"}
                  strokeWidth={3}
                />
                <text
                  x={tx}
                  y={ty + 6}
                  textAnchor="middle"
                  fontSize={20}
                  fill={red ? "var(--danger)" : "var(--ink-muted)"}
                >
                  {vu > 0 ? `+${vu}` : vu < 0 ? `−${-vu}` : "0"}
                </text>
              </g>
            );
          })}
          <line
            ref={(el) => {
              parts[`needle${i}`] = el;
            }}
            x1={m.cx}
            y1={VU_PIVOT_Y}
            x2={m.cx}
            y2={VU_PIVOT_Y - VU_LEN}
            stroke="var(--accent-text)"
            strokeWidth={4}
            strokeLinecap="round"
            transform={`rotate(${needleAngleDeg(0)} ${m.cx} ${VU_PIVOT_Y})`}
          />
          <circle cx={m.cx} cy={VU_PIVOT_Y} r={10} fill="var(--ink-muted)" />
          <circle
            ref={(el) => {
              parts[`lamp${i}`] = el;
            }}
            cx={m.cx + 150}
            cy={VU_PIVOT_Y - 20}
            r={9}
            fill="var(--led-socket)"
            stroke="var(--border-strong)"
          />
          <text x={m.cx + 166} y={VU_PIVOT_Y - 13} fontSize={18} fill="var(--ink-muted)">
            {t("analog.peak")}
          </text>
          <text x={m.cx} y={VU_PIVOT_Y + 42} textAnchor="middle" fontSize={22} fill="var(--ink-muted)">
            {t(m.side === "L" ? "analog.left" : "analog.right")}
          </text>
        </g>
      ))}
    </svg>
  );
}

const REEL_C: ReadonlyArray<readonly [number, number]> = [
  [300, 290],
  [900, 290],
];
const REEL_FLANGE = 238;

function ReelPlaceholder({ parts }: { parts: PartMap }) {
  return (
    <svg viewBox="0 0 1200 600" className="w-full h-full" aria-hidden="true">
      {REEL_C.map(([x, y], i) => (
        <g key={i}>
          <circle cx={x} cy={y} r={REEL_FLANGE} fill="none" stroke="var(--border-strong)" strokeWidth={3} />
          <circle
            ref={(el) => {
              parts[`pack${i}`] = el;
            }}
            cx={x}
            cy={y}
            r={REEL.R0}
            fill="var(--surface-3)"
            stroke="var(--ink-muted)"
            strokeWidth={2}
          />
          <g
            ref={(el) => {
              parts[`spokes${i}`] = el;
            }}
          >
            {[0, 120, 240].map((a) => {
              const rad = ((a - 90) * Math.PI) / 180;
              return (
                <line
                  key={a}
                  x1={x}
                  y1={y}
                  x2={x + Math.cos(rad) * (REEL_FLANGE - 12)}
                  y2={y + Math.sin(rad) * (REEL_FLANGE - 12)}
                  stroke="var(--accent-text)"
                  strokeWidth={5}
                  strokeLinecap="round"
                />
              );
            })}
          </g>
          <circle cx={x} cy={y} r={REEL.R0 * 0.62} fill="var(--surface-2)" stroke="var(--border-strong)" />
        </g>
      ))}
      <text
        ref={(el) => {
          parts.counter = el;
        }}
        x={600}
        y={570}
        textAnchor="middle"
        fontSize={34}
        fill="var(--ink)"
        style={{ fontFamily: "var(--font-mono)" }}
      >
        –:––
      </text>
    </svg>
  );
}

function TurntablePlaceholder({ parts }: { parts: PartMap }) {
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  return (
    <svg viewBox="0 0 950 780" className="w-full h-full" aria-hidden="true">
      <circle cx={cx} cy={cy} r={312} fill="var(--surface-1)" stroke="var(--border-strong)" strokeWidth={3} />
      <g
        ref={(el) => {
          parts.disc = el;
        }}
      >
        <circle cx={cx} cy={cy} r={292} fill="var(--surface-3)" stroke="var(--ink-muted)" strokeWidth={2} />
        {[TT.RSTART, TT.RMID, TT.REND].map((r) => (
          <circle key={r} cx={cx} cy={cy} r={r} fill="none" stroke="var(--border)" strokeDasharray="6 8" />
        ))}
        <circle cx={cx} cy={cy} r={96} fill="var(--surface-2)" stroke="var(--border-strong)" />
        <line x1={cx} y1={cy - 96} x2={cx} y2={cy - 292} stroke="var(--accent-text)" strokeWidth={5} />
      </g>
      <circle cx={cx} cy={cy} r={8} fill="var(--ink-muted)" />
      <g
        ref={(el) => {
          parts.arm = el;
        }}
        transform={`translate(${px} ${py}) rotate(${TT.REST})`}
      >
        <line x1={0} y1={0} x2={TT.L} y2={0} stroke="var(--ink)" strokeWidth={6} strokeLinecap="round" />
        <circle cx={TT.L} cy={0} r={9} fill="var(--accent-text)" />
      </g>
      <circle cx={px} cy={py} r={22} fill="var(--surface-2)" stroke="var(--border-strong)" strokeWidth={3} />
      <text
        ref={(el) => {
          parts.counter = el;
        }}
        x={900}
        y={740}
        textAnchor="end"
        fontSize={30}
        fill="var(--ink)"
        style={{ fontFamily: "var(--font-mono)" }}
      >
        –:––
      </text>
    </svg>
  );
}

function applyFrame(machine: AnalogMachine, parts: PartMap, m: AnalogMotionState, s: AnalogSample): void {
  if (machine === "vu") {
    [m.needleL, m.needleR].forEach((n, i) => {
      const cx = VU_METERS[i]!.cx;
      setAttr(parts[`needle${i}`], "transform", `rotate(${r1(needleAngleDeg(n.x))} ${cx} ${VU_PIVOT_Y})`);
    });
    setAttr(parts.lamp0, "fill", s.levels.peakLampL ? "var(--danger)" : "var(--led-socket)");
    setAttr(parts.lamp1, "fill", s.levels.peakLampR ? "var(--danger)" : "var(--led-socket)");
    return;
  }
  const clock =
    s.media.position === null || s.media.duration === null
      ? "–:––"
      : `${formatClock(s.media.position)} / ${formatClock(s.media.duration)}`;
  if (parts.counter && parts.counter.textContent !== clock) parts.counter.textContent = clock;
  if (machine === "reel") {
    REEL_C.forEach(([x, y], i) => {
      setAttr(parts[`pack${i}`], "r", r1(m.reelRadius[i]!));
      setAttr(parts[`spokes${i}`], "transform", `rotate(${r1(m.reelDeg[i]!)} ${x} ${y})`);
    });
    return;
  }
  const [cx, cy] = TT.C;
  const [px, py] = TT.P;
  setAttr(parts.disc, "transform", `rotate(${r1(m.platterDeg)} ${cx} ${cy})`);
  setAttr(parts.arm, "transform", `translate(${px} ${py}) rotate(${r1(m.armDeg)})`);
}

export function AnalogStage() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const machine = useDspStore((s) => s.analogMachine);
  const styles = useDspStore((s) => s.analogStyles);
  const setMachine = useDspStore((s) => s.setAnalogMachine);
  const setStyle = useDspStore((s) => s.setAnalogStyle);
  const style = styles[machine];

  const t = useCallback((key: string, vars?: Record<string, string | number>) => translate(lang, key, vars), [lang]);

  const hostRef = useRef<HTMLDivElement | null>(null);
  const partsRef = useRef<PartMap>({});
  const machineRef = useRef(machine);
  machineRef.current = machine;

  const feed = useAnalogFeed();
  const reducedMotion = useReducedMotion();

  const [ui, setUi] = useState<UiInfo>(INITIAL_UI);
  const uiRef = useRef({ at: 0, key: discreteKey(INITIAL_UI) });

  useAnalogAnimation(hostRef, feed, reducedMotion, `${machine}|${style}|${lang}`, (motion, sample, now) => {
    applyFrame(machineRef.current, partsRef.current, motion, sample);
    const next = uiFromSample(sample);
    const key = discreteKey(next);
    if (key !== uiRef.current.key || now - uiRef.current.at >= UI_INTERVAL_MS) {
      uiRef.current = { at: now, key };
      setUi(next);
    }
  });

  const machineName = t(`analog.machine.${machine}`);
  const stateWord = t(`analog.state.${ui.state}`);
  const caption = useMemo(
    () =>
      captionKeys(machine, ui, reducedMotion)
        .map((k) =>
          t(k, {
            pos: formatClock(ui.position),
            dur: formatClock(ui.duration),
          })
        )
        .join(" "),
    [machine, ui, reducedMotion, t]
  );

  const parts = partsRef.current;

  return (
    <div className="flex flex-col gap-2.5 h-full min-h-0" data-testid="analog-stage" data-style={style}>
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
              aria-pressed={style === s}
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
        className={`relative flex-1 min-h-[300px] rounded-md border border-border bg-surface-0 overflow-hidden flex flex-col ${
          offline ? "opacity-60" : ""
        }`}
        dir="ltr"
      >
        <div
          className="flex-1 min-h-0 p-3"
          role="img"
          aria-label={`${machineName}: ${stateWord}`}
          data-testid="analog-drawing"
          data-machine={machine}
          data-state={ui.state}
        >
          {machine === "vu" ? (
            <VuPlaceholder key="vu" parts={parts} t={t} />
          ) : machine === "reel" ? (
            <ReelPlaceholder key="reel" parts={parts} />
          ) : (
            <TurntablePlaceholder key="tt" parts={parts} />
          )}
        </div>
        {machine === "vu" && ui.perChannel && (
          <div className="px-3 pb-2 text-center font-mono text-[12px] text-ink-muted" data-testid="analog-readout">
            {t("analog.readout", { l: formatDb(lang, ui.rmsL), r: formatDb(lang, ui.rmsR) })}
          </div>
        )}
        {offline && (
          <div className="absolute inset-x-0 top-3 text-center text-[12px] text-ink-muted" data-testid="analog-offline">
            {t("analog.offline")}
          </div>
        )}
      </div>

      <p className="text-[12px] text-ink-muted m-0" data-testid="analog-caption">
        {caption}
      </p>
      <p className="text-[11px] text-ink-subtle m-0">{t("analog.placeholder")}</p>
    </div>
  );
}
