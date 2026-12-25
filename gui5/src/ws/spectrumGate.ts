/**
 * Nem látható ablaknál a motor ne küldjön spektrumot (és ha más kliens sem kéri, ne is számolja).
 *
 * A motor meglévő `subscribe` üzenetét használja; a jelző kliensenkénti, a telefonét nem érinti. Új kapcsolatnál a
 * motor alapból küldi a spektrumot, ezért rejtett ablaknál a kapcsolat felépülése után újra le kell mondani.
 */
import type { ClientMessage, SpectrumMessage } from "./protocol";

/** Ennyi ideig kell rejtve maradnia az ablaknak a lemondásig (gyors ki-be váltásnál nem megy üzenet). */
export const SPECTRUM_PAUSE_DELAY_MS = 1000;

export interface SpectrumGateOptions {
  /** false: az üzenet nem ment el */
  send: (msg: ClientMessage) => boolean;
  isHidden: () => boolean;
  /** a lemondás elment: a megőrzött utolsó spektrum ettől kezdve nem élő adat */
  onPaused: () => void;
}

export interface SpectrumGate {
  /** a láthatóság (vagy a takarás) változhatott */
  update(): void;
  /** külön bal/jobb spektrum kérése vagy lemondása (Alagút és Tölcsér látványnál) */
  setStereo(want: boolean): void;
  /** új kapcsolat épült fel: a motor oldalán a küldés be van kapcsolva */
  connected(): void;
  disconnected(): void;
  dispose(): void;
}

export function createSpectrumGate({ send, isHidden, onPaused }: SpectrumGateOptions): SpectrumGate {
  let online = false;
  let paused = false;
  let wantStereo = false;
  let timer: ReturnType<typeof setTimeout> | null = null;

  const cancel = () => {
    if (timer !== null) {
      clearTimeout(timer);
      timer = null;
    }
  };
  const pause = () => {
    cancel();
    if (!online || paused || !isHidden()) return;
    if (!send({ type: "subscribe", spectrum: 0 })) return;
    paused = true;
    onPaused();
  };

  return {
    update() {
      if (!isHidden()) {
        cancel();
        if (paused) {
          const msg: ClientMessage = wantStereo
            ? { type: "subscribe", spectrum: 1, fps: 60, stereo: 1 }
            : { type: "subscribe", spectrum: 1, fps: 60 };
          if (send(msg)) paused = false;
        }
      } else if (online && !paused && timer === null) {
        timer = setTimeout(pause, SPECTRUM_PAUSE_DELAY_MS);
      }
    },
    setStereo(want: boolean) {
      if (wantStereo === want) return;
      wantStereo = want;
      if (online && !paused) {
        send({ type: "subscribe", spectrum: 1, fps: 60, stereo: want ? 1 : 0 });
      }
    },
    connected() {
      online = true;
      paused = false;
      if (isHidden()) {
        pause();
      } else if (wantStereo) {
        send({ type: "subscribe", spectrum: 1, fps: 60, stereo: 1 });
      }
    },
    disconnected() {
      online = false;
      paused = false;
      cancel();
    },
    dispose() {
      online = false;
      cancel();
    },
  };
}

/**
 * Csendet jelentő változat az utolsó spektrumból, hogy visszatéréskor ne a régi kép látszódjon élőként. Csak a
 * meglévő mezőket írja felül (amit a motor nem küld, az itt sem jelenik meg).
 */
export function silentSpectrum(last: SpectrumMessage): SpectrumMessage {
  const out: SpectrumMessage = { ...last };
  if (out.levels) out.levels = [];
  if (out.levels_l) out.levels_l = [];
  if (out.levels_r) out.levels_r = [];
  if (out.phase) out.phase = [];
  if (out.peak !== undefined) out.peak = -90;
  for (const key of ["rms_l", "rms_r", "peak_l", "peak_r"] as const) {
    if (out[key] !== undefined) out[key] = -120;
  }
  if (out.gr !== undefined) out.gr = 0;
  if (out.bh !== undefined) out.bh = -100;
  return out;
}
