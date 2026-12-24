/**
 * A betöltött konvolúciós szűrő (IR) nagyságmenete a felületen (G3e).
 *
 * SZÁMÍTOTT görbe a szűrőfájl mintáiból, nem visszamért: a motor a szűrőt a kimenet mintavételére átmintavételezheti,
 * a felület az eredeti fájlból számol. A motor a betöltött szűrő mintáit nem adja vissza, ezért csak annál a szűrőnél
 * számolható, amit ebben a munkamenetben a felületről töltöttek be.
 *
 * Módszer: a nagyság közvetlenül a kért frekvenciákon (Goertzel-rekurzió, dupla pontossággal), nem teljes FFT-vel:
 * néhány száz logaritmikus pont kell, a szűrő hossza legfeljebb 262 144 minta.
 */
import type { FrCurve } from "@/dsp/headphoneTarget";
import { CONV_MAX_FRAMES, type DecodedIr } from "@/dsp/irBinary";

/** A legkisebb kirajzolt érték: a szűrő nullhelyén a logaritmus nem fut ki a végtelenbe. */
const FLOOR_DB = -120;

/** Egy csatorna nagysága (dB) a megadott frekvenciákon; a Nyquist fölött és 0 Hz alatt a padló. */
export function magnitudeDbAt(samples: Float32Array, sr: number, freqs: readonly number[]): number[] {
  const n = Math.min(samples.length, CONV_MAX_FRAMES);
  const out = new Array<number>(freqs.length);
  for (let k = 0; k < freqs.length; k++) {
    const f = freqs[k]!;
    if (!(f > 0) || !(sr > 0) || f >= sr / 2 || n === 0) {
      out[k] = FLOOR_DB;
      continue;
    }
    const w = (2 * Math.PI * f) / sr;
    const c = 2 * Math.cos(w);
    let s1 = 0;
    let s2 = 0;
    for (let i = 0; i < n; i++) {
      const s0 = samples[i]! + c * s1 - s2;
      s2 = s1;
      s1 = s0;
    }
    const power = s1 * s1 + s2 * s2 - c * s1 * s2;
    out[k] = power > 1e-12 ? Math.max(FLOOR_DB, 10 * Math.log10(power)) : FLOOR_DB;
  }
  return out;
}

export type IrSide = "L" | "R" | "both";

/**
 * A szűrő csatornája egy oldalhoz. 1 csatorna: mindkét oldalra ugyanaz; 2: bal, jobb; 4 (true stereo, LL, LR, RL, RR):
 * az egyenes ágak (LL és RR), az átmenő ágak nélkül.
 */
function channelsForSide(ir: DecodedIr, side: IrSide): Float32Array[] {
  const ch = ir.channels;
  if (ch.length === 0) return [];
  if (ch.length === 1) return [ch[0]!];
  const left = ch[0]!;
  const right = ch.length >= 4 ? ch[3]! : ch[1]!;
  if (side === "L") return [left];
  if (side === "R") return [right];
  return [left, right];
}

const cache = new WeakMap<DecodedIr, Map<string, FrCurve>>();

/**
 * A szűrő nagyságmenete egy oldalra a megadott rácson; „both”: a két oldal dB-átlaga (ahogy a két oldal átlagolt
 * mért görbéjéhez illik). Ugyanarra a szűrőre és rácsra egyszer számol. Csatorna nélküli szűrőnél null.
 */
export function irResponseCurve(ir: DecodedIr, side: IrSide, grid: readonly number[]): FrCurve | null {
  const list = channelsForSide(ir, side);
  if (list.length === 0 || grid.length === 0) return null;
  const key = `${side}|${grid.length}|${grid[0]}|${grid[grid.length - 1]}`;
  let perIr = cache.get(ir);
  if (!perIr) {
    perIr = new Map();
    cache.set(ir, perIr);
  }
  const hit = perIr.get(key);
  if (hit) return hit;
  const mags = list.map((samples) => magnitudeDbAt(samples, ir.sr, grid));
  const db = grid.map((_, i) => mags.reduce((sum, m) => sum + m[i]!, 0) / mags.length);
  const curve: FrCurve = { freq: grid.slice(), db };
  perIr.set(key, curve);
  return curve;
}

/**
 * A motor `ir_curve` válasza: a ténylegesen szóló szűrő nagyságmenete (legfeljebb 241 ponton), oldalanként.
 * A nevek a motor üzenetének mezői.
 */
export interface EngineIrCurve {
  name: string;
  sr: number;
  channels: number;
  freqs: number[];
  left_dbs: number[];
  right_dbs: number[];
}

/** Az `ir_curve` üzenet ellenőrzése; hibás vagy hiányos adatnál null (akkor a felület a saját útját használja). */
export function parseEngineIrCurve(raw: unknown): EngineIrCurve | null {
  const m = raw as Partial<EngineIrCurve> | null;
  if (!m || typeof m.name !== "string") return null;
  const nums = (a: unknown): a is number[] => Array.isArray(a) && a.every((v) => typeof v === "number" && Number.isFinite(v));
  if (!nums(m.freqs) || !nums(m.left_dbs) || !nums(m.right_dbs)) return null;
  const n = m.freqs.length;
  if (n < 2 || n > 1024 || m.left_dbs.length !== n || m.right_dbs.length !== n) return null;
  for (let i = 1; i < n; i++) if (!(m.freqs[i]! > m.freqs[i - 1]!) || !(m.freqs[i - 1]! > 0)) return null;
  const sr = Number(m.sr);
  const channels = Number(m.channels);
  if (!(sr > 0) || !(channels > 0)) return null;
  return { name: m.name, sr, channels, freqs: m.freqs, left_dbs: m.left_dbs, right_dbs: m.right_dbs };
}

/**
 * A motor görbéje a kért rácson (a frekvencia logaritmusa szerint lineárisan közelítve; a görbe szélein túl a
 * szélső érték). „both”: a két oldal dB-átlaga, mint a felület saját számításánál.
 */
export function engineIrCurveOnGrid(curve: EngineIrCurve, side: IrSide, grid: readonly number[]): FrCurve {
  const lf = curve.freqs.map((f) => Math.log(f));
  const n = lf.length;
  const at = (ys: readonly number[], f: number): number => {
    const x = Math.log(Math.max(1e-6, f));
    if (x <= lf[0]!) return ys[0]!;
    if (x >= lf[n - 1]!) return ys[n - 1]!;
    let lo = 0;
    let hi = n - 1;
    while (hi - lo > 1) {
      const mid = (lo + hi) >> 1;
      if (lf[mid]! <= x) lo = mid;
      else hi = mid;
    }
    const k = (x - lf[lo]!) / (lf[hi]! - lf[lo]!);
    return ys[lo]! + (ys[hi]! - ys[lo]!) * k;
  };
  const db = grid.map((f) =>
    side === "L"
      ? at(curve.left_dbs, f)
      : side === "R"
        ? at(curve.right_dbs, f)
        : (at(curve.left_dbs, f) + at(curve.right_dbs, f)) / 2
  );
  return { freq: grid.slice(), db };
}