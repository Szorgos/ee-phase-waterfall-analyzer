import { useCallback, useId, useRef } from "react";
import type { AnalogMotionState } from "@/analog/analogMotion";
import type { AnalogMachine, AnalogStyle } from "@/analog/analogSettings";
import { ledNeedsFrames, useAnalogAnimation, type AnalogFeed, type AnalogSample } from "@/analog/useAnalogFeed";
import { useAppStore } from "@/store/appStore";
import { StageFullscreen } from "../StageFullscreen";
import type { PartEl, PartMap } from "./common";
import { LedBarDrawing } from "./LedBarDrawing";
import { PhotoReelDrawing } from "./PhotoReelDrawing";
import { PhotoTurntableDrawing } from "./PhotoTurntableDrawing";
import { PhotoVuDrawing } from "./PhotoVuDrawing";
import type { FitStageOptions } from "./photoStage";
import { ReelDrawing } from "./ReelDrawing";
import { TurntableDrawing, type TurntableLabel } from "./TurntableDrawing";
import { VuDrawing } from "./VuDrawing";

export { FULLSCREEN_IDLE_MS } from "../StageFullscreen";

/** 1920×1080 és nagyobb kijelzőn legfeljebb 1,2× nagyítás (1600×900 alaplap), alul hely a vezérlősávnak. */
export const FULLSCREEN_PHOTO_FIT: FitStageOptions = { maxScale: 1.2, padY: 42 };

export interface AnalogFullscreenProps {
  machine: AnalogMachine;
  look: AnalogStyle;
  vuRef: number;
  label: TurntableLabel;
  speedLabels: readonly [string, string];
  drawingLabel: string;
  feed: AnalogFeed;
  reducedMotion: boolean;
  t: (key: string, vars?: Record<string, string | number>) => string;
  applyFrame: (
    machine: AnalogMachine,
    look: AnalogStyle,
    parts: PartMap,
    motion: AnalogMotionState,
    sample: AnalogSample
  ) => void;
  onClose: () => void;
}

/**
 * Teljes képernyős analóg nézet a közös `StageFullscreen` keretben: a gép nagyban (fotós stílusnál legfeljebb 1,2×),
 * alul tömör vezérlősávval (`backdrop-filter` nélkül). A közös `useAnalogAnimation` hurkot futtatja, miközben a
 * rendes nézet gépe áll.
 */
export function AnalogFullscreen({
  machine,
  look,
  vuRef,
  label,
  speedLabels,
  drawingLabel,
  feed,
  reducedMotion,
  t,
  applyFrame,
  onClose,
}: AnalogFullscreenProps) {
  const lang = useAppStore((s) => s.lang);
  const stageHostRef = useRef<HTMLDivElement | null>(null);

  const idp = `aqanfs${useId().replace(/[^a-zA-Z0-9]/g, "")}`;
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
  const applyFrameRef = useRef(applyFrame);
  applyFrameRef.current = applyFrame;

  useAnalogAnimation(
    stageHostRef,
    feed,
    reducedMotion,
    `fs|${machine}|${look}|${lang}|${vuRef}`,
    (motion, sample) => {
      applyFrameRef.current(machineRef.current, lookRef.current, partsRef.current, motion, sample);
    },
    (sample) => {
      if (machineRef.current === "led") return ledNeedsFrames(sample.levels);
      if (machineRef.current === "vu") return sample.levels.peakLampL || sample.levels.peakLampR;
      return false;
    }
  );

  const drawingProps = { look, idp, reg, t };
  const isPhoto = look === "photo";

  return (
    <StageFullscreen
      dialogLabel={t("analog.fullscreen.dialogLabel")}
      dialogTestId="analog-fullscreen"
      dialogClassName={`aq-analog ${isPhoto ? `aq-analog-fs-photo aq-analog-stage-photo-${machine}` : "aq-analog-fs-vector"}`}
      dataStyle={look}
      barTestIdPrefix="analog-fs"
      exitBtnTestId="btn-analog-fs-exit"
      t={t}
      onClose={onClose}
    >
      {({ exit }) => (
        <div
          ref={stageHostRef}
          className={`aq-analog-fs-stage ${isPhoto ? "" : "aq-analog-fs-stage-vector"}`}
          dir="ltr"
          role="img"
          aria-label={drawingLabel}
          data-testid="analog-fs-drawing"
          data-machine={machine}
          data-look={look}
          onDoubleClick={exit}
        >
          {machine === "vu" && look === "photo" ? (
            <PhotoVuDrawing key="fs-vu-photo" {...drawingProps} vuRef={vuRef} fitOptions={FULLSCREEN_PHOTO_FIT} />
          ) : machine === "vu" ? (
            <VuDrawing key={`fs-vu-${look}`} {...drawingProps} vuRef={vuRef} />
          ) : machine === "led" ? (
            <LedBarDrawing key="fs-led-card" {...drawingProps} />
          ) : machine === "reel" && look === "photo" ? (
            <PhotoReelDrawing key="fs-reel-photo" {...drawingProps} fitOptions={FULLSCREEN_PHOTO_FIT} />
          ) : machine === "reel" ? (
            <ReelDrawing key={`fs-reel-${look}`} {...drawingProps} speedLabels={speedLabels} />
          ) : look === "photo" ? (
            <PhotoTurntableDrawing key="fs-tt-photo" {...drawingProps} label={label} fitOptions={FULLSCREEN_PHOTO_FIT} />
          ) : (
            <TurntableDrawing key={`fs-tt-${look}`} {...drawingProps} label={label} rpmLabel={t("analog.rpm")} />
          )}
        </div>
      )}
    </StageFullscreen>
  );
}
