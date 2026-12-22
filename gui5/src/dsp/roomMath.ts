/**
 * Szobakorrekció kliens-oldali segédszámítások (kizárólag megjelenítéshez, preamp-számításhoz
 * és A/B hangerő-eltérés becsléshez; a korrekciós sávokat mindig a motor számítja!).
 *
 * Szűrőmód: mode: 0 (RlcBt) — pontosan megegyezik a régi felülettel
 * (gui_integrated_system.html L20814, L20967–21011, L21044–21051) és a motorral
 * (include/ws_bridge.hpp L3990).
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { RoomEqMode } from "@/store/toolsStore";
import type { EqBandPayload, MeasurementBand, MeasurementResultMessage, RefineBand } from "@/ws/protocol";

export type RoomBandInput = MeasurementBand & { gain?: number };

export function measurementBandToEqPayload(b: RoomBandInput): EqBandPayload {
  return {
    type: b.type || 1,
    mode: 0, // RlcBt (L20814, L21044, include/ws_bridge.hpp L3990)
    slope: 0,
    freq: b.freq,
    gain: typeof b.gainDb === "number" ? b.gainDb : (b.gain ?? 0),
    q: b.q || 1.0,
    width: 4.0,
  };
}

/**
 * A lánc saját (nem a szobakorrekcióból való) sávjai: amelyeknek nincs párja az alkalmazott sávok között. A motor
 * float32-ben tárol, ezért az egyezés tűréssel értendő. `applied` null: nem ismert, minden sáv sajátnak számít.
 */
export function ownEqBands(
  chain: readonly EqBandPayload[],
  applied: readonly EqBandPayload[] | null
): EqBandPayload[] {
  const near = (a: number, b: number, rel: number, abs: number) => Math.abs(a - b) <= Math.max(abs, Math.abs(b) * rel);
  return chain.filter(
    (c) =>
      c.type !== 0 &&
      !(applied ?? []).some(
        (a) =>
          a.type === c.type &&
          a.mode === c.mode &&
          near(c.freq, a.freq, 0.001, 0.02) &&
          near(c.gain, a.gain, 0, 0.02) &&
          near(c.q, a.q, 0.005, 0.01)
      )
  );
}

export function evalMeasurementBandsDb(
  bands: readonly RoomBandInput[] | undefined,
  freqs: readonly number[],
  sr = 48000
): number[] {
  if (!bands || bands.length === 0) return freqs.map(() => 0);
  const compiled = compileBands(bands.map(measurementBandToEqPayload), sr);
  return freqs.map((f) => Math.max(-80, evalCompiledAt(compiled, f, sr).magDb));
}

export function computeRoomCorrectedCurve(
  measured: readonly number[] | undefined,
  bands: readonly RoomBandInput[] | undefined,
  freqs: readonly number[],
  sr = 48000
): number[] | null {
  if (!Array.isArray(measured) || measured.length !== freqs.length) return null;
  const eqDb = evalMeasurementBandsDb(bands, freqs, sr);
  return measured.map((v, i) => v + (eqDb[i] ?? 0));
}

/**
 * A javasolt szűrők kikapcsolt elemei listánként (a `bands` / `bands_left` / `bands_right` sorszámai). Csak a
 * felület tudja: a motor a `measurement_result`-ban mindig a teljes javaslatot küldi, az `apply_measurement` pedig a
 * felület sávlistáját alkalmazza.
 */
export interface RoomBandOff {
  common: readonly number[];
  left: readonly number[];
  right: readonly number[];
}

export const ROOM_BANDS_ALL_ON: RoomBandOff = { common: [], left: [], right: [] };

const BAND_FIELD = { common: "bands", left: "bands_left", right: "bands_right" } as const;

/** Egy javaslat szűrőlistái (a motor eredményéből vagy egy megőrzött kiválasztásból). */
export type RoomBandLists = Partial<Pick<MeasurementResultMessage, "bands" | "bands_left" | "bands_right">>;

export function roomAnyOff(off: RoomBandOff): boolean {
  return off.common.length + off.left.length + off.right.length > 0;
}

/** Fájlból vagy tárból olvasott kiválasztás: csak a listákban létező sorszám marad, minden más „bekapcsolva”. */
export function parseRoomBandOff(raw: unknown, lists: RoomBandLists): RoomBandOff {
  if (!raw || typeof raw !== "object") return ROOM_BANDS_ALL_ON;
  const pick = (key: keyof RoomBandOff): number[] => {
    const idx = (raw as Record<string, unknown>)[key];
    const bands = lists[BAND_FIELD[key]];
    if (!Array.isArray(idx) || !Array.isArray(bands)) return [];
    return [...new Set(idx)].filter((i): i is number => Number.isInteger(i) && i >= 0 && i < bands.length);
  };
  return { common: pick("common"), left: pick("left"), right: pick("right") };
}

/** Az érvényes módban alkalmazandó javaslatlisták (külön bal / jobb, vagy egy közös). */
export function roomBandLists(
  res: MeasurementResultMessage,
  eqMode: RoomEqMode
): { key: keyof RoomBandOff; bands: readonly RoomBandInput[] }[] {
  const split =
    res.channel === "both" && eqMode === "split" && Array.isArray(res.bands_left) && Array.isArray(res.bands_right);
  return split
    ? [
        { key: "left", bands: res.bands_left! },
        { key: "right", bands: res.bands_right! },
      ]
    : [{ key: "common", bands: res.bands ?? [] }];
}

export function roomFilterCounts(
  res: MeasurementResultMessage,
  eqMode: RoomEqMode,
  off: RoomBandOff
): { on: number; total: number } {
  let on = 0;
  let total = 0;
  for (const { key, bands } of roomBandLists(res, eqMode)) {
    total += bands.length;
    on += bands.filter((_, i) => !off[key].includes(i)).length;
  }
  return { on, total };
}

/**
 * Az eredmény csak a bekapcsolt szűrőkkel: ebből számol a görbe-előnézet, az előerősítés, az A/B-becslés és az
 * alkalmazás is. Ha minden be van kapcsolva, ugyanazt az objektumot adja vissza (a viselkedés változatlan). A motor
 * `recommended_preamp_db`-je a teljes listára vonatkozik, ezért szűrt listánál nem lehet tartalék.
 */
export function activeRoomResult(res: MeasurementResultMessage, off: RoomBandOff): MeasurementResultMessage {
  if (!roomAnyOff(off)) return res;
  const out: MeasurementResultMessage = { ...res, recommended_preamp_db: 0 };
  for (const key of ["common", "left", "right"] as const) {
    const list = res[BAND_FIELD[key]];
    if (Array.isArray(list)) out[BAND_FIELD[key]] = list.filter((_, i) => !off[key].includes(i));
  }
  return out;
}

/**
 * Újraszámolás (célgörbe, simítás, pont törlése) után a motor új listát küld, más sorszámokkal. A kikapcsolt szűrő
 * kikapcsolva marad, ha az új listában megvan a párja: azonos típus és előjel, 1/12 oktávon belüli frekvencia, és a
 * kettő kölcsönösen egymáshoz van a legközelebb. Aminek nincs párja, az új javaslat, tehát be van kapcsolva.
 * Változatlan listánál a sorszámok maradnak (két azonos frekvenciájú szűrő sem cserélődik fel).
 */
export function carryRoomBandOff(
  prev: RoomBandLists | null,
  next: RoomBandLists,
  off: RoomBandOff
): RoomBandOff {
  if (!prev || !roomAnyOff(off)) return ROOM_BANDS_ALL_ON;
  const same = (x: RoomBandInput, y: RoomBandInput): boolean =>
    x.type === y.type &&
    Math.abs(x.freq - y.freq) <= y.freq * 1e-3 &&
    Math.abs(x.gainDb - y.gainDb) <= 0.02 &&
    Math.abs((x.q ?? 0) - (y.q ?? 0)) <= 0.01;
  const nearest = (b: RoomBandInput, list: readonly RoomBandInput[]): number => {
    let best = -1;
    let bestD = 1 / 12;
    list.forEach((c, i) => {
      if (c.type !== b.type || Math.sign(c.gainDb) !== Math.sign(b.gainDb)) return;
      const d = Math.abs(Math.log2(c.freq / b.freq));
      if (d <= bestD && (best < 0 || d < bestD)) {
        best = i;
        bestD = d;
      }
    });
    return best;
  };
  const carry = (key: keyof RoomBandOff): number[] => {
    const a = prev[BAND_FIELD[key]] ?? [];
    const b = next[BAND_FIELD[key]] ?? [];
    if (a.length === b.length && a.every((x, i) => same(x, b[i]!))) return off[key].filter((i) => i < b.length);
    return off[key].flatMap((i) => {
      const j = a[i] ? nearest(a[i], b) : -1;
      return j >= 0 && nearest(b[j]!, a) === i ? [j] : [];
    });
  };
  return { common: carry("common"), left: carry("left"), right: carry("right") };
}

/** Az alkalmazandó szűrők összegzett emelésének csúcsa (dB, ≥ 0); csatornánkénti módban a nagyobb csatornáé. */
export function roomSummedBoostDb(res: MeasurementResultMessage, eqMode: RoomEqMode, sr = 48000): number {
  return Math.max(0, ...roomBandLists(res, eqMode).map(({ bands }) => peakPositiveDb(bands, sr)));
}

/**
 * Összegzett EQ-görbe pozitív csúcsa 20 Hz – 20 kHz között, N = 600 log-rácson
 * (gui_integrated_system.html L11985–12001 `curvePeakDbFor`).
 */
function peakPositiveDb(bands: readonly RoomBandInput[] | undefined, sr = 48000): number {
  if (!bands || bands.length === 0) return 0;
  const compiled = compileBands(bands.map(measurementBandToEqPayload), sr);
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  const N = 600;
  let pk = 0;
  for (let i = 0; i <= N; i++) {
    const f = Math.pow(10, lo + ((hi - lo) * i) / N);
    const d = Math.max(-80, evalCompiledAt(compiled, f, sr).magDb);
    if (d > pk) pk = d;
  }
  return pk;
}

/**
 * Pontos 4.0 `computeRwPreampDb` képlet (gui_integrated_system.html L20967–20981):
 * - N = 600 pontos rács csúcskeresés; csatornánkénti módban a két csatorna maximuma.
 * - Ha egyik csatornán sincs sáv: `recommended_preamp_db` tartalék (L20971–20974).
 * - Ha nincs 0,05 dB feletti kiemelés (csak vágás): 0.0 dB.
 * - Különben: max(-36.0, round(-(maxPosEq + |min(0, headroomDb)|) * 10) / 10).
 */
export function computeRoomPreampDb(
  res: MeasurementResultMessage | null,
  eqMode: RoomEqMode,
  headroomDb: number,
  sr = 48000
): number {
  if (!res) return 0;
  const useSplit =
    res.channel === "both" &&
    eqMode === "split" &&
    Array.isArray(res.bands_left) &&
    Array.isArray(res.bands_right);

  const bandsL = useSplit ? res.bands_left : res.bands;
  const bandsR = useSplit ? res.bands_right : undefined;
  const hasL = Array.isArray(bandsL) && bandsL.length > 0;
  const hasR = Array.isArray(bandsR) && bandsR.length > 0;

  let maxPosEq = Math.max(
    hasL ? peakPositiveDb(bandsL, sr) : 0,
    hasR ? peakPositiveDb(bandsR, sr) : 0
  );

  if (!hasL && !hasR) {
    maxPosEq =
      typeof res.recommended_preamp_db === "number"
        ? Math.max(0, -res.recommended_preamp_db)
        : 0;
  }

  if (maxPosEq <= 0.05) return 0.0;
  const margin = Number.isFinite(headroomDb) ? Math.abs(Math.min(0, headroomDb)) : 4.0;
  return Math.max(-36.0, Math.round(-(maxPosEq + margin) * 10) / 10);
}

/** U3: a finomító kör sávja a saját szűrőmódjával (a kézi sáv nem feltétlenül RLC BT, x1). */
export function refineBandToEqPayload(b: RefineBand): EqBandPayload {
  return {
    type: b.type || 1,
    mode: typeof b.mode === "number" ? b.mode : 0,
    slope: typeof b.slope === "number" ? b.slope : 0,
    freq: b.freq,
    gain: typeof b.gainDb === "number" ? b.gainDb : 0,
    q: b.q || 1.0,
    width: typeof b.width === "number" ? b.width : 4.0,
  };
}

function peakPositiveRefineDb(bands: readonly RefineBand[] | undefined, sr: number): number {
  if (!bands || bands.length === 0) return 0;
  const compiled = compileBands(bands.map(refineBandToEqPayload), sr);
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  const N = 600;
  let pk = 0;
  for (let i = 0; i <= N; i++) {
    const f = Math.pow(10, lo + ((hi - lo) * i) / N);
    const d = Math.max(-80, evalCompiledAt(compiled, f, sr).magDb);
    if (d > pk) pk = d;
  }
  return pk;
}

/**
 * U3 (G7, D3): a finomítás előerősítése. A motor `refine_preamp_db`-je tartalék nélküli (−(a teljes EQ legnagyobb
 * összegzett emelése)); a felület a „Tartalék” csúszkás képletét (`computeRoomPreampDb`: −(csúcs + |tartalék|),
 * 0,1 dB-re kerekítve, legalább −36 dB) is kiszámolja a finomított sávokra, és a kettő közül a **kisebbet** (a
 * biztonságosabbat) adja, hogy a tartalék a finomítás után se fogyjon el. Csatornánkénti listánál a két csatorna
 * csúcsa közül a nagyobb számít. Ha a motor nem küldött számot, a felület képlete marad.
 */
export function computeRefinePreampDb(
  bandsL: readonly RefineBand[] | undefined,
  bandsR: readonly RefineBand[] | undefined,
  enginePreampDb: number | undefined,
  headroomDb: number,
  sr = 48000
): number {
  const maxPosEq = Math.max(peakPositiveRefineDb(bandsL, sr), peakPositiveRefineDb(bandsR, sr));
  const margin = Number.isFinite(headroomDb) ? Math.abs(Math.min(0, headroomDb)) : 4.0;
  const ui = maxPosEq <= 0.05 ? 0.0 : Math.max(-36.0, Math.round(-(maxPosEq + margin) * 10) / 10);
  const eng = typeof enginePreampDb === "number" && Number.isFinite(enginePreampDb) ? enginePreampDb : ui;
  return Math.max(-36.0, Math.min(ui, eng));
}

/**
 * A/B összehasonlítás középsávos hangerő-különbsége 200 Hz – 5 kHz között,
 * N = 200 pontos log-rácson (gui_integrated_system.html L20984–21011 `computeRwAbMidbandDeltaDb`).
 */
export function computeRoomAbMidbandDeltaDb(
  res: MeasurementResultMessage | null,
  eqMode: RoomEqMode,
  preampDb: number,
  sr = 48000
): number {
  if (!res) return 0;
  const pre = Number.isFinite(preampDb) ? preampDb : 0.0;
  const useSplit =
    res.channel === "both" &&
    eqMode === "split" &&
    Array.isArray(res.bands_left) &&
    Array.isArray(res.bands_right);

  const avgOf = (list: readonly RoomBandInput[] | undefined): number => {
    const compiled = compileBands((list ?? []).map(measurementBandToEqPayload), sr);
    const lo = Math.log10(200);
    const hi = Math.log10(5000);
    const N = 200;
    let sum = 0.0;
    for (let i = 0; i <= N; i++) {
      const f = Math.pow(10, lo + ((hi - lo) * i) / N);
      sum += Math.max(-80, evalCompiledAt(compiled, f, sr).magDb);
    }
    return sum / (N + 1) + pre;
  };

  if (useSplit) {
    return (avgOf(res.bands_left) + avgOf(res.bands_right)) / 2;
  }
  return avgOf(res.bands);
}
