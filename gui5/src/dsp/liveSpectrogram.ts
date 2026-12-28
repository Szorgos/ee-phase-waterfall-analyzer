/**
 * Az élő spektrogram adata: az utolsó 15 másodperc színképe gyűrűs pufferben. Tiszta modul, DOM és React nélkül. Az
 * adat kizárólag a motor `spectrum` üzenete; ami nem érkezett meg, az „nincs adat” marad, kitalált kép nincs.
 *
 * Egy oszlop 20 ms. Az oszlopok sorai logaritmikus hangmagasság szerint egyenközűek (20 Hz – 20 kHz), így a sávok
 * száma (160 vagy 320) menet közben is változhat. A puffereket a konstruktor foglalja le; a `push` és az `advance`
 * nem foglal.
 */
import { FS_MAX_HZ } from "@/dsp/freqAxis";

export const SG_SECONDS = 15;
export const SG_STEP_MS = 20;
export const SG_COLS = (SG_SECONDS * 1000) / SG_STEP_MS;
export const SG_ROWS = 384;
/** A puffer hossza: a látható oszlopok és a jobb szél késésének tartaléka (különben a bal szélen a legújabb kép látszana). */
export const SG_CAP = SG_COLS + 26;
export const SG_F_MIN = 20;
export const SG_F_MAX = 20000;
/** A motor szintskálája: 0..1 = −90..0 dBFS. */
export const SG_FLOOR_DB = -90;
/** Két üzenet közötti rövid kihagyásnál az utolsó kép érvényes; ennél hosszabbnál „nincs adat”. */
export const SG_HOLD_MS = 200;
/** A kép jobb széle ennyi oszloppal a jelen mögött jár, hogy a legfrissebb, még üres oszlop ne villogjon. */
export const SG_DELAY_COLS = 3;
export const SG_NO_DATA = -1;

const LOG_SPAN = Math.log(SG_F_MAX / SG_F_MIN);

/** A hangmagasság helye alulról fölfelé, 0..1. */
export const sgPos = (hz: number): number => Math.log(hz / SG_F_MIN) / LOG_SPAN;
export const sgHz = (pos: number): number => SG_F_MIN * Math.exp(LOG_SPAN * pos);
/** A legalsó sor a 0. */
export const sgRowHz = (row: number): number => sgHz((row + 0.5) / SG_ROWS);
export const sgRowAt = (pos: number): number => Math.max(0, Math.min(SG_ROWS - 1, Math.floor(pos * SG_ROWS)));

/** Melyik sáv adja a sor értékét: amelyikbe a sor hangmagassága esik. Átlagolás nincs, így a kiírt szint a motor értéke. */
export interface SgBandMap {
  bands: number;
  f0: number;
  band: Uint16Array;
}

/**
 * A motor sávtengelye: ln(1 + f / f0) szerint egyenközű, 0 Hz – 24 kHz. Régi motor
 * (`f0` nélkül): 10 Hz – 24 kHz, logaritmikus.
 */
export function fillBandMap(map: SgBandMap, bands: number, f0: number): void {
  map.bands = bands;
  map.f0 = f0;
  for (let r = 0; r < SG_ROWS; r++) {
    const f = sgRowHz(r);
    const u = f0 > 0 ? Math.log1p(f / f0) / Math.log1p(FS_MAX_HZ / f0) : Math.log(f / 10) / Math.log(FS_MAX_HZ / 10);
    map.band[r] = Math.max(0, Math.min(bands - 1, Math.floor(u * bands)));
  }
}

export class LiveSpectrogram {
  /** Oszloponként `SG_ROWS` érték: 0..1, vagy `SG_NO_DATA`. */
  readonly data = new Float32Array(SG_CAP * SG_ROWS).fill(SG_NO_DATA);
  readonly map: SgBandMap = { bands: 0, f0: -1, band: new Uint16Array(SG_ROWS) };
  /** A legutóbb megkezdett oszlop sorszáma (idő / 20 ms); -1: még nincs. */
  head = -1;
  /** Az utolsó oszlop, amelyben hang volt. */
  lastSoundCol = -Infinity;
  private lastPushMs = -Infinity;
  private lastPushCol = -1;

  slot(col: number): number {
    return ((col % SG_CAP) + SG_CAP) % SG_CAP;
  }

  clear(): void {
    this.data.fill(SG_NO_DATA);
    this.head = -1;
    this.lastSoundCol = -Infinity;
    this.lastPushMs = -Infinity;
    this.lastPushCol = -1;
  }

  /**
   * Az idő előrehalad `now`-ig. Az új oszlopokat rövid kihagyásnál az utolsó kép tölti ki, különben üresek. Az első
   * megváltozott oszlop sorszámát adja vissza (a `head` az utolsó); ha nem változott semmi: `head + 1`.
   */
  advance(now: number): number {
    const col = Math.floor(now / SG_STEP_MS);
    if (this.head < 0) {
      this.head = col;
      return col;
    }
    if (col <= this.head) return this.head + 1;
    const from = Math.max(this.head + 1, col - SG_CAP + 1);
    const heldUntil = this.lastPushMs + SG_HOLD_MS;
    const src = this.slot(this.lastPushCol) * SG_ROWS;
    const sound = this.lastSoundCol === this.lastPushCol;
    for (let c = from; c <= col; c++) {
      const at = this.slot(c) * SG_ROWS;
      if (c * SG_STEP_MS <= heldUntil) {
        this.data.copyWithin(at, src, src + SG_ROWS);
        if (sound) this.lastSoundCol = c;
      } else {
        this.data.fill(SG_NO_DATA, at, at + SG_ROWS);
      }
    }
    if (sound && this.lastSoundCol > this.lastPushCol) this.lastPushCol = this.lastSoundCol;
    this.head = col;
    return from;
  }

  /** Egy `spectrum` üzenet sávjai a `now` oszlopába; ugyanabba az oszlopba érkező két kép közül soronként az erősebb marad. */
  push(levels: ArrayLike<number>, f0: number | undefined, now: number): number {
    const n = levels.length;
    if (n < 2) return this.head + 1;
    const axis = typeof f0 === "number" && f0 > 0 ? f0 : 0;
    if (this.map.bands !== n || this.map.f0 !== axis) fillBandMap(this.map, n, axis);
    const before = this.head;
    const from = Math.min(this.advance(now), this.head);
    const col = this.head;
    const at = this.slot(col) * SG_ROWS;
    const merge = col === before && this.lastPushMs >= col * SG_STEP_MS;
    const { band } = this.map;
    let sound = false;
    for (let r = 0; r < SG_ROWS; r++) {
      const v = levels[band[r]!]!;
      const y = v > 0 ? (v < 1 ? v : 1) : 0;
      if (y > 0) sound = true;
      const k = at + r;
      this.data[k] = merge && this.data[k]! > y ? this.data[k]! : y;
    }
    this.lastPushMs = now;
    this.lastPushCol = col;
    if (sound) this.lastSoundCol = col;
    return from;
  }

  /** Van-e hang az utolsó 15 másodpercben. */
  hasSound(): boolean {
    return this.head - this.lastSoundCol < SG_COLS + SG_DELAY_COLS;
  }

  /** Az érték dB-ben; `null`: arra a pillanatra nincs adat. `ageMs`: ennyivel a kép jobb széle előtt. */
  dbAt(edgeCol: number, ageMs: number, row: number): number | null {
    const col = Math.floor(edgeCol - ageMs / SG_STEP_MS);
    if (col > this.head || col <= this.head - SG_CAP) return null;
    const v = this.data[this.slot(col) * SG_ROWS + row]!;
    return v < 0 ? null : SG_FLOOR_DB * (1 - v);
  }
}
