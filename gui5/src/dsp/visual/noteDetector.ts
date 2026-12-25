/**
 * Hangfelismerés a „Gyöngyök” és a „Gyöngycső” látványhoz a motor `levels` sávjaiból.
 * Szabályok:
 * - helyi csúcs, amely legalább 7 dB-t nőtt a közvetlen előzmény minimumához képest,
 * - legfeljebb 2 új gyöngy képkockánként,
 * - ugyanaz a hang (szomszédos sávok is) 0,3 mp-en belül nem ad újat,
 * - legfeljebb 260 gyöngy él egyszerre (előre foglalt gyűrűs pool, zéró képkockánkénti allokáció).
 */
import { VIS_BINS, VIS_F_MAX, VIS_F_MIN, VIS_FREQS } from "./spectrumAdapter";

export const MAX_PEARLS = 260;
export const NOTE_RISE_DB = 7.0;
export const NOTE_COOLDOWN_SEC = 0.3;
export const NOTE_MAX_PER_FRAME = 2;
/** 0..1 spektrumértékből dBFS (-90 .. 0) */
const FLOOR_DB = -90;
const SPAN_DB = 90;
/** Ennél halkabb sávból (csend / zajküszöb) nem születik gyöngy. */
const MIN_PEAK_DB = -58;
const HISTORY_FRAMES = 4;

export interface Pearl {
  alive: boolean;
  /** Születési idő (mp) */
  bornSec: number;
  /** Frekvencia (Hz) */
  freqHz: number;
  /** Normalizált frekvenciapozíció [0..1] a 30 Hz – 16 kHz log tengelyen */
  u: number;
  /** Normalizált hangerő [0..1] */
  strength: number;
  /** Születéskori csőszint (Gyöngycső sugárhoz) */
  tubeLevel: number;
  /** Igaz, ha basszus tartomány (< 170 Hz, külön szál köti össze őket) */
  isBass: boolean;
}

export class NoteDetector {
  readonly pearls: Pearl[];
  private readonly dbHist: Float32Array[];
  private histIdx = 0;
  private histFilled = 0;
  private readonly lastTriggerSec: Float32Array;
  private readonly curDb: Float32Array;
  private readonly candIdx: Int32Array;
  private readonly candDb: Float32Array;
  private nextSlot = 0;
  private peakTrackDb = -30;
  /** Új gyöngyök kerete: tartósan legfeljebb 14 másodpercenként, rövid ütésre 5 */
  private tokens = 5;
  private lastSec = 0;

  constructor() {
    this.pearls = Array.from({ length: MAX_PEARLS }, () => ({
      alive: false,
      bornSec: 0,
      freqHz: 440,
      u: 0.5,
      strength: 0,
      tubeLevel: 0,
      isBass: false,
    }));
    this.dbHist = Array.from({ length: HISTORY_FRAMES }, () => new Float32Array(VIS_BINS).fill(FLOOR_DB));
    this.lastTriggerSec = new Float32Array(VIS_BINS).fill(-100);
    this.curDb = new Float32Array(VIS_BINS).fill(FLOOR_DB);
    this.candIdx = new Int32Array(VIS_BINS);
    this.candDb = new Float32Array(VIS_BINS);
  }

  reset(): void {
    for (let i = 0; i < MAX_PEARLS; i++) this.pearls[i]!.alive = false;
    for (let h = 0; h < HISTORY_FRAMES; h++) this.dbHist[h]!.fill(FLOOR_DB);
    this.lastTriggerSec.fill(-100);
    this.histIdx = 0;
    this.histFilled = 0;
    this.nextSlot = 0;
    this.peakTrackDb = -30;
  }

  /**
   * Egy spektrumkocka feldolgozása; új gyöngyök születése (legfeljebb 2) és régiek elöregítése.
   * @param rawLevels144 0..1 tartományú, 144 sávos nyers (még nem erősített) szintek
   * @param tubeLevels144 a cső aktuális sávértékei (Gyöngycső sugárhoz)
   * @param nowSec aktuális idő másodpercben
   * @param maxAgeSec ennyi másodperc után halványul el / szűnik meg egy gyöngy
   * @returns az újonnan született gyöngyök száma (0..2)
   */
  update(
    rawLevels144: Float32Array,
    tubeLevels144: Float32Array,
    nowSec: number,
    maxAgeSec = 11.5
  ): number {
    // 1. Öreg gyöngyök elengedése
    for (let i = 0; i < MAX_PEARLS; i++) {
      const p = this.pearls[i]!;
      if (p.alive && nowSec - p.bornSec > maxAgeSec) {
        p.alive = false;
      }
    }

    // 2. dB konverzió enyhe magas-kompenzációval (+2,0 dB/oktáv 100 Hz-től, látványterv hangok())
    let frameMaxDb = FLOOR_DB;
    for (let b = 0; b < VIS_BINS; b++) {
      const lv = rawLevels144[b]!;
      if (lv <= 0.001) {
        this.curDb[b] = FLOOR_DB;
        continue;
      }
      const db = FLOOR_DB + lv * SPAN_DB + 2.0 * Math.log2(VIS_FREQS[b]! / 100);
      this.curDb[b] = db;
      if (db > frameMaxDb) frameMaxDb = db;
    }

    // Adaptív csúcskövetés (csendben lassan esik, hangos jelnél azonnal követi)
    if (frameMaxDb > this.peakTrackDb) {
      this.peakTrackDb = frameMaxDb;
    } else {
      this.peakTrackDb = Math.max(-42, this.peakTrackDb - 0.15);
    }

    this.tokens = Math.min(5, this.tokens + Math.max(0, Math.min(0.5, nowSec - this.lastSec)) * 14);
    this.lastSec = nowSec;
    let spawned = 0;
    const relFloorDb = Math.max(MIN_PEAK_DB, this.peakTrackDb - 24);

    if (this.histFilled >= 3 && frameMaxDb > MIN_PEAK_DB) {
      let candCount = 0;
      for (let b = 1; b < VIS_BINS - 1; b++) {
        const cur = this.curDb[b]!;
        if (cur <= relFloorDb) continue;
        // Helyi csúcs
        if (cur < this.curDb[b - 1]! || cur < this.curDb[b + 1]!) continue;

        // Legalább 7 dB növekedés az elmúlt 3..4 lépés minimumához képest
        let minPrev = Infinity;
        const lookback = Math.min(this.histFilled, HISTORY_FRAMES);
        for (let h = 0; h < lookback; h++) {
          const v = this.dbHist[h]![b]!;
          if (v < minPrev) minPrev = v;
        }
        if (cur - minPrev < NOTE_RISE_DB) continue;

        // 0,3 mp várakozás ugyanarra a hangra (szomszédos sávokra is)
        let recent = false;
        for (let nb = Math.max(0, b - 2); nb <= Math.min(VIS_BINS - 1, b + 2); nb++) {
          if (nowSec - this.lastTriggerSec[nb]! < NOTE_COOLDOWN_SEC) {
            recent = true;
            break;
          }
        }
        if (recent) continue;

        this.candIdx[candCount] = b;
        this.candDb[candCount] = cur;
        candCount++;
      }

      // Legfeljebb 2 legerősebb csúcs kiválasztása
      for (let pick = 0; pick < NOTE_MAX_PER_FRAME && pick < candCount && this.tokens >= 1; pick++) {
        let best = pick;
        for (let j = pick + 1; j < candCount; j++) {
          if (this.candDb[j]! > this.candDb[best]!) best = j;
        }
        if (best !== pick) {
          const ti = this.candIdx[pick]!;
          const td = this.candDb[pick]!;
          this.candIdx[pick] = this.candIdx[best]!;
          this.candDb[pick] = this.candDb[best]!;
          this.candIdx[best] = ti;
          this.candDb[best] = td;
        }
        const b = this.candIdx[pick]!;
        const db = this.candDb[pick]!;
        this.lastTriggerSec[b] = nowSec;

        const freq = VIS_FREQS[b]!;
        const u = Math.log(freq / VIS_F_MIN) / Math.log(VIS_F_MAX / VIS_F_MIN);
        const strength = Math.max(0, Math.min(1, (db - relFloorDb) / 24));
        const slot = this.findSlot();
        const p = this.pearls[slot]!;
        p.alive = true;
        p.bornSec = nowSec;
        p.freqHz = freq;
        p.u = Math.max(0, Math.min(1, u));
        p.strength = strength;
        p.tubeLevel = tubeLevels144[b] ?? 0;
        p.isBass = freq < 170;
        spawned++;
        this.tokens--;
      }
    }

    // 3. Aktuális dB sor mentése az előzménygyűrűbe
    this.dbHist[this.histIdx]!.set(this.curDb);
    this.histIdx = (this.histIdx + 1) % HISTORY_FRAMES;
    if (this.histFilled < HISTORY_FRAMES) this.histFilled++;

    return spawned;
  }

  /** Szabad vagy legrégebbi hely keresése a 260 elemű poolban. */
  private findSlot(): number {
    for (let k = 0; k < MAX_PEARLS; k++) {
      const idx = (this.nextSlot + k) % MAX_PEARLS;
      if (!this.pearls[idx]!.alive) {
        this.nextSlot = (idx + 1) % MAX_PEARLS;
        return idx;
      }
    }
    // Ha mind a 260 él, a legrégebbi gyöngyöt cseréljük le
    let oldestIdx = 0;
    let oldestTime = Infinity;
    for (let i = 0; i < MAX_PEARLS; i++) {
      if (this.pearls[i]!.bornSec < oldestTime) {
        oldestTime = this.pearls[i]!.bornSec;
        oldestIdx = i;
      }
    }
    this.nextSlot = (oldestIdx + 1) % MAX_PEARLS;
    return oldestIdx;
  }

  /** Élő gyöngyök száma (tesztekhez). */
  aliveCount(): number {
    let n = 0;
    for (let i = 0; i < MAX_PEARLS; i++) if (this.pearls[i]!.alive) n++;
    return n;
  }
}
