/**
 * Analóg fül: a motor adataiból (spectrum + status.media) a gépek bemenete. Tiszta modul, DOM és React nélkül;
 * a `useAnalogFeed` horog csak összeköti a WebSocket-feliratkozással és a lejátszó állapotával.
 *
 * Szabályok (terv: `_eszkozok/terv-analog-ful-2026-12-09.md`, 1–3. pont; V0-döntések):
 * - Csendben és szünetben a motor nem küld `spectrum` üzenetet, ezért 300 ms üzenet nélkül a szint az alsó határ
 *   (a tű a saját mozgásával visszaesik).
 * - Csatornánkénti szint csak a `rms_l/rms_r/peak_l/peak_r` mezőkből jön. Régebbi motornál ezek hiányoznak: ekkor
 *   nincs csatornánkénti adat (a közös `peak` csak a forgás jelzésére szolgál, a tűt nem hajtja).
 * - A pozíciót a saját lejátszó és a médiamenetet adó más program is jelentheti (ha van hossza és nem élő folyam).
 * - Médiamenet nélküli rendszerhangnál a gép a jelből forog (friss spektrum és −60 dBFS fölötti szint).
 */
import type { PlayerMediaSnapshot } from "@/store/playerStore";
import type { SpectrumMessage } from "@/ws/protocol";
import {
  CLIP_DB,
  LED_PEAK_DECAY_DB_PER_S,
  LEVEL_FLOOR_DB,
  PEAK_HOLD_MS,
  PEAK_LAMP_DB,
  progressOf,
  sanitizeDb,
  type TransportState,
} from "./analogMath";

/** Ennyi ideig érvényes az utolsó `spectrum` üzenet (ms). */
export const FEED_TIMEOUT_MS = 300;
/** Médiamenet nélkül e szint fölött számít úgy, hogy szól valami (dBFS). */
export const SIGNAL_ON_DB = -60;
/** A közös `peak` régi alsó határa (dBFS). */
const COMMON_PEAK_FLOOR_DB = -90;

export interface AnalogLevels {
  rmsL: number;
  rmsR: number;
  peakL: number;
  peakR: number;
  /** a két csatorna közös csúcsa (régi mező) */
  peak: number;
  /** a motor küld-e csatornánkénti szintet (V1a óta) */
  perChannel: boolean;
  /**
   * tudjuk-e már, hogy küld-e: csak `spectrum` üzenet után (csendben és szünetben nem jön üzenet, ezért addig
   * nem állítható, hogy régebbi a motor)
   */
  perChannelKnown: boolean;
  /** van-e 300 ms-nál frissebb `spectrum` */
  fresh: boolean;
  /** −1 dBFS fölötti csúcs az utóbbi 1,5 s-ban, csatornánként */
  peakLampL: boolean;
  peakLampR: boolean;
  /** LED-sáv és kompakt csík: 1,5 s-ig tartott, majd ~28 dB/s-mal lecsengő csúcsérték (dBFS), csatornánként */
  peakHoldL: number;
  peakHoldR: number;
  /** 0 dBFS túlvezérlés (`peak >= 0`) az utóbbi 1,5 s-ban, csatornánként */
  clipL: boolean;
  clipR: boolean;
}

const SILENT_LEVELS: Omit<
  AnalogLevels,
  "perChannel" | "perChannelKnown" | "peakLampL" | "peakLampR" | "peakHoldL" | "peakHoldR" | "clipL" | "clipR"
> = {
  rmsL: LEVEL_FLOOR_DB,
  rmsR: LEVEL_FLOOR_DB,
  peakL: LEVEL_FLOOR_DB,
  peakR: LEVEL_FLOOR_DB,
  peak: LEVEL_FLOOR_DB,
  fresh: false,
};

function isNum(v: unknown): v is number {
  return typeof v === "number" && Number.isFinite(v);
}

/**
 * A `spectrum` üzenetek gyűjtője. Az utolsó üzenetet, a csúcsfények / CLIP időbélyegeit és a
 * képkocka-ütemtől független, 1,5 s-os csúcstartást tartja nyilván.
 */
export class AnalogFeedModel {
  private last: { rmsL: number; rmsR: number; peakL: number; peakR: number; peak: number; perChannel: boolean } | null =
    null;
  private lastAt = Number.NEGATIVE_INFINITY;
  private peakUntilL = 0;
  private peakUntilR = 0;
  private clipUntilL = 0;
  private clipUntilR = 0;
  private peakHoldVal: [number, number] = [LEVEL_FLOOR_DB, LEVEL_FLOOR_DB];
  private peakHoldAt: [number, number] = [Number.NEGATIVE_INFINITY, Number.NEGATIVE_INFINITY];
  private everPerChannel = false;

  /** Az időbélyegből számolt aktuális csúcstartás-érték (1,5 s tartás, majd 28 dB/s lecsengés). */
  private decayedPeak(ch: 0 | 1, nowMs: number): number {
    const val = this.peakHoldVal[ch];
    if (val <= LEVEL_FLOOR_DB) return LEVEL_FLOOR_DB;
    const holdEnd = this.peakHoldAt[ch] + PEAK_HOLD_MS;
    if (nowMs <= holdEnd) return val;
    const elapsedS = (nowMs - holdEnd) / 1000;
    return Math.max(LEVEL_FLOOR_DB, val - LED_PEAK_DECAY_DB_PER_S * elapsedS);
  }

  ingestSpectrum(msg: SpectrumMessage, nowMs: number): void {
    const perChannel = isNum(msg.rms_l) && isNum(msg.rms_r);
    const peak = isNum(msg.peak) ? Math.max(LEVEL_FLOOR_DB, msg.peak) : LEVEL_FLOOR_DB;
    const next = {
      rmsL: perChannel ? sanitizeDb(msg.rms_l) : LEVEL_FLOOR_DB,
      rmsR: perChannel ? sanitizeDb(msg.rms_r) : LEVEL_FLOOR_DB,
      peakL: isNum(msg.peak_l) ? sanitizeDb(msg.peak_l) : LEVEL_FLOOR_DB,
      peakR: isNum(msg.peak_r) ? sanitizeDb(msg.peak_r) : LEVEL_FLOOR_DB,
      peak,
      perChannel,
    };
    if (perChannel) this.everPerChannel = true;
    if (next.peakL > PEAK_LAMP_DB) this.peakUntilL = nowMs + PEAK_HOLD_MS;
    if (next.peakR > PEAK_LAMP_DB) this.peakUntilR = nowMs + PEAK_HOLD_MS;
    if (perChannel) {
      if (next.peakL >= CLIP_DB) this.clipUntilL = nowMs + PEAK_HOLD_MS;
      if (next.peakR >= CLIP_DB) this.clipUntilR = nowMs + PEAK_HOLD_MS;
      const peaks: [number, number] = [next.peakL, next.peakR];
      for (const ch of [0, 1] as const) {
        const cur = this.decayedPeak(ch, nowMs);
        if (peaks[ch] > LEVEL_FLOOR_DB && peaks[ch] >= cur) {
          this.peakHoldVal[ch] = peaks[ch];
          this.peakHoldAt[ch] = nowMs;
        }
      }
    }
    this.last = next;
    this.lastAt = nowMs;
  }

  /** Az utolsó üzenet ideje (ms), vagy −∞. */
  get lastSpectrumAt(): number {
    return this.lastAt;
  }

  /** A csúcstartás, a csúcsfény és a CLIP kézi törlése (pl. LED-sáv „Csúcs törlése” gomb). */
  clearPeakHold(): void {
    this.peakUntilL = 0;
    this.peakUntilR = 0;
    this.clipUntilL = 0;
    this.clipUntilR = 0;
    this.peakHoldVal = [LEVEL_FLOOR_DB, LEVEL_FLOOR_DB];
    this.peakHoldAt = [Number.NEGATIVE_INFINITY, Number.NEGATIVE_INFINITY];
  }

  /** A pillanatnyi szintek; 300 ms üzenet nélkül csend. */
  levelsAt(nowMs: number): AnalogLevels {
    const fresh = this.last !== null && nowMs - this.lastAt <= FEED_TIMEOUT_MS;
    const perChannel = this.last ? this.last.perChannel : this.everPerChannel;
    const perChannelKnown = this.last !== null || this.everPerChannel;
    const curPeakL = fresh && this.last && perChannel ? this.last.peakL : LEVEL_FLOOR_DB;
    const curPeakR = fresh && this.last && perChannel ? this.last.peakR : LEVEL_FLOOR_DB;
    const lamps = {
      peakLampL: nowMs < this.peakUntilL,
      peakLampR: nowMs < this.peakUntilR,
      peakHoldL: Math.max(curPeakL, this.decayedPeak(0, nowMs)),
      peakHoldR: Math.max(curPeakR, this.decayedPeak(1, nowMs)),
      clipL: nowMs < this.clipUntilL,
      clipR: nowMs < this.clipUntilR,
    };
    if (!fresh || !this.last) return { ...SILENT_LEVELS, perChannel, perChannelKnown, ...lamps };
    return { ...this.last, perChannelKnown, fresh: true, ...lamps };
  }

  /** Szól-e most hang a jel alapján (médiamenet nélküli forgáshoz). */
  signalOn(nowMs: number): boolean {
    const lv = this.levelsAt(nowMs);
    if (!lv.fresh) return false;
    const loudest = lv.perChannel
      ? Math.max(lv.rmsL, lv.rmsR, lv.peakL, lv.peakR)
      : lv.peak > COMMON_PEAK_FLOOR_DB
        ? lv.peak
        : LEVEL_FLOOR_DB;
    return loudest > SIGNAL_ON_DB;
  }

  reset(): void {
    this.last = null;
    this.lastAt = Number.NEGATIVE_INFINITY;
    this.clearPeakHold();
  }
}

/** A forrás jelvénye. */
export type AnalogSource = "player" | "program" | "live" | "system" | "none";

export interface AnalogMediaView {
  source: AnalogSource;
  state: TransportState;
  /** ismert pozíció (s), két `status` között interpolálva; null, ha nincs */
  position: number | null;
  duration: number | null;
  progress: number | null;
  /** ki jelenti a pozíciót */
  positionFrom: "player" | "program" | null;
  /** a forgás a jelből jön (nincs médiamenet) */
  spinFromSignal: boolean;
}

/**
 * A pozíció két `status` között: a `playerStore` időbélyegéből (positionAtMs) továbbszámolva, ha szól.
 */
export function interpolatePosition(
  media: Pick<PlayerMediaSnapshot, "position" | "positionAtMs" | "playing" | "duration">,
  nowMs: number
): number {
  const base = Number.isFinite(media.position) ? Math.max(0, media.position) : 0;
  const elapsed = media.playing ? Math.max(0, (nowMs - media.positionAtMs) / 1000) : 0;
  const pos = base + elapsed;
  return media.duration > 0 ? Math.min(pos, media.duration) : pos;
}

/**
 * A médiamenet és a jel alapján: honnan szól a hang, milyen állapotban van a gép, és van-e pozíció.
 */
export function deriveAnalogMedia(
  media: PlayerMediaSnapshot,
  nowMs: number,
  signalOn: boolean
): AnalogMediaView {
  if (media.available) {
    const live = media.live;
    const own = !live && media.fmt !== null;
    const source: AnalogSource = live ? "live" : own ? "player" : "program";
    const hasPos = !live && media.duration > 0;
    const position = hasPos ? interpolatePosition(media, nowMs) : null;
    const duration = hasPos ? media.duration : null;
    const state: TransportState = media.playing ? "playing" : "paused";
    return {
      source,
      state,
      position,
      duration,
      progress: progressOf(position, duration),
      positionFrom: hasPos ? (own ? "player" : "program") : null,
      spinFromSignal: false,
    };
  }
  if (signalOn) {
    return {
      source: "system",
      state: "playing",
      position: null,
      duration: null,
      progress: null,
      positionFrom: null,
      spinFromSignal: true,
    };
  }
  return {
    source: "none",
    state: "stopped",
    position: null,
    duration: null,
    progress: null,
    positionFrom: null,
    spinFromSignal: false,
  };
}
