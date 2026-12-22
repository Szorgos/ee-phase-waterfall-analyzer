import type { MultiOutStatus } from "@/ws/protocol";

/** Mi emel a több kimenet beállításában (a kimenet limitere előtt). */
export interface MultioutBoost {
  /** Van bekapcsolt kimenet 0 dB fölötti erősítéssel. */
  gain: boolean;
  /** Van bekapcsolt út EQ emelő sávval (csak aktív keresztváltó módban hat). */
  wayEq: boolean;
}

const NO_BOOST: MultioutBoost = { gain: false, wayEq: false };

/**
 * Megmondja, van-e a több kimenet beállításában emelés: ezt a kimenet limitere fogja vissza, kikapcsolt limiternél vághat.
 *
 * A motorban (`include/multi_output.hpp`, `MultiOutputEngine`) a kimenetenkénti erősítés mindkét üzemmódban, az út
 * EQ pedig aktív keresztváltó módban a kimenet saját limitere ELŐTT hat. Kikapcsolt limiternél kemény vágás védi a
 * kimenetet, ott az emelés torzíthat. A számítás csak azt nézi, ami a motorban tényleg hat:
 *   - kikapcsolt több kimenetnél semmi (`include/pipewire_sink_node.hpp`: a több kimenet csak `multiOn_` mellett fut);
 *   - kikapcsolt kimenet némítva van (`on ? o.gain : 0`); az 1. kimenetnek a felületen nincs kapcsolója;
 *   - az út EQ csak keresztváltó módban és bekapcsolva él (`designWayEq`: `mode == Crossover && w.on`), a 0 dB-es
 *     sáv pedig áteresztő (`eqBand`).
 * Csak a meglévő `multiout` állapotból dolgozik; a hangúton nem változtat.
 */
export function multioutBoost(mo: MultiOutStatus | null | undefined): MultioutBoost {
  if (!mo || !mo.enabled) return NO_BOOST;
  const outputs = (mo.outputs ?? []).slice(0, 4);
  let gain = false;
  let wayEq = false;
  outputs.forEach((out, idx) => {
    if (idx > 0 && !out.enabled) return;
    if (Number.isFinite(out.gain) && out.gain > 0) gain = true;
    if (mo.mode === "crossover" && out.way?.on && (out.way.bands ?? []).some((b) => Number.isFinite(b.gain) && b.gain > 0)) {
      wayEq = true;
    }
  });
  return { gain, wayEq };
}
