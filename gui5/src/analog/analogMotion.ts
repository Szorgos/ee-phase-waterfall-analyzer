/**
 * Analóg fül: a gépek mozgásállapota képkockáról képkockára (tű, forgás, orsók, tányér, kar). Tiszta modul;
 * a rajz (V1c) csak az itt kiszámolt számokat olvassa.
 */
import type { AnalogLevels, AnalogMediaView } from "./analogFeed";
import {
  armTargetAngle,
  DEFAULT_VU_REF_DBFS,
  needleResting,
  NEEDLE_REST,
  PLATTER_DEG_PER_S,
  REEL,
  reelOmega,
  reelRadii,
  stepArm,
  stepNeedle,
  stepPinch,
  stepSpin,
  TT,
  vuFraction,
  type NeedleState,
} from "./analogMath";

export interface AnalogFrameInput {
  levels: AnalogLevels;
  media: AnalogMediaView;
  reducedMotion: boolean;
  /** VU-referencia (0 VU = ennyi dBFS RMS); hiányában az alapérték */
  vuRefDbfs?: number;
}

export interface AnalogMotionState {
  needleL: NeedleState;
  needleR: NeedleState;
  /** a forgás aránya (0…1) */
  spin: number;
  /** tányérszög (fok) */
  platterDeg: number;
  /** orsószögek (fok; az óramutatóval ellentétes irány negatív) */
  reelDeg: [number, number];
  reelRadius: [number, number];
  /**
   * a két terelőgörgő szöge (fok; a szalag alattuk balról jobbra fut, ezért az óramutatóval ellentétesen, negatív
   * irányba forognak, mint az orsók)
   */
  rollerDeg: number;
  /** a nyomógörgő szöge (fok; a szalag a tetején fut, ezért az óramutató szerint, pozitív irányba forog) */
  pinchDeg: number;
  /** a nyomógörgő állása: 0 = elengedve, 1 = a tengelyhez szorítva (lejátszás közben) */
  pinch: number;
  /** karszög (fok) */
  armDeg: number;
}

export function initialMotion(): AnalogMotionState {
  const { r1, r2 } = reelRadii(null);
  return {
    needleL: { ...NEEDLE_REST },
    needleR: { ...NEEDLE_REST },
    spin: 0,
    platterDeg: 0,
    reelDeg: [0, 0],
    reelRadius: [r1, r2],
    rollerDeg: 0,
    pinchDeg: 0,
    pinch: 0,
    armDeg: TT.REST,
  };
}

function wrapDeg(a: number): number {
  const w = a % 360;
  return w < 0 ? w + 360 : w;
}

/**
 * Egy képkocka. A `dt` másodpercben; a böngésző elakadása után legfeljebb 0,1 s-ot lép (ne ugorjon a tű).
 */
export function stepMotion(prev: AnalogMotionState, input: AnalogFrameInput, dtRaw: number): AnalogMotionState {
  const dt = Math.min(0.1, Math.max(0, dtRaw));
  const { levels, media, reducedMotion } = input;

  // Tű: csatornánkénti RMS; régebbi motornál (nincs csatornánkénti adat) nyugalomban marad.
  const ref = input.vuRefDbfs ?? DEFAULT_VU_REF_DBFS;
  const tL = levels.perChannel ? vuFraction(levels.rmsL, ref) : 0;
  const tR = levels.perChannel ? vuFraction(levels.rmsR, ref) : 0;
  const needleL = stepNeedle(prev.needleL, tL, dt, reducedMotion);
  const needleR = stepNeedle(prev.needleR, tR, dt, reducedMotion);

  // Forgás: csak lejátszás közben; kevesebb mozgásnál nincs forgás.
  const spinTarget = media.state === "playing" && !reducedMotion ? 1 : 0;
  const spin = reducedMotion ? spinTarget : stepSpin(prev.spin, spinTarget, dt);

  const { r1, r2 } = reelRadii(media.progress);
  const toDeg = 180 / Math.PI;
  const reelDeg: [number, number] = [
    wrapDeg(prev.reelDeg[0] - reelOmega(r1, spin) * dt * toDeg),
    wrapDeg(prev.reelDeg[1] - reelOmega(r2, spin) * dt * toDeg),
  ];
  // Görgők: ugyanaz a szalagsebesség, a saját sugarukkal (ω = v / r); kevesebb mozgásnál a spin 0, nem forognak.
  const rollerDeg = wrapDeg(prev.rollerDeg - reelOmega(REEL.ROLLER_R, spin) * dt * toDeg);
  const pinchDeg = wrapDeg(prev.pinchDeg + reelOmega(REEL.PINCH_R, spin) * dt * toDeg);
  // Nyomógörgő: lejátszás közben a tengelyhez szorul, szünetben és álló gépnél elenged.
  const pinch = stepPinch(prev.pinch, media.state === "playing" ? 1 : 0, dt, reducedMotion);
  const platterDeg = wrapDeg(prev.platterDeg + PLATTER_DEG_PER_S * spin * dt);
  const armDeg = stepArm(prev.armDeg, armTargetAngle(media.state, media.progress), dt, reducedMotion);

  return { needleL, needleR, spin, platterDeg, reelDeg, reelRadius: [r1, r2], rollerDeg, pinchDeg, pinch, armDeg };
}

/**
 * Kell-e még képkocka: szól valami, a forgás még lassul, a nyomógörgő vagy a kar még áll be, vagy a tű még nem
 * nyugodott meg. Ha nem kell, a rajz egyetlen statikus kép marad (nincs requestAnimationFrame).
 */
export function motionNeedsFrames(state: AnalogMotionState, input: AnalogFrameInput): boolean {
  if (input.media.state === "playing") return true;
  if (input.levels.fresh) return true;
  if (state.spin > 0) return true;
  if (state.pinch > 0) return true;
  const armTarget = armTargetAngle(input.media.state, input.media.progress);
  if (Math.abs(state.armDeg - armTarget) > 0.01) return true;
  return !needleResting(state.needleL) || !needleResting(state.needleR);
}
