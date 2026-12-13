export type SignalBadgeKind = "bitperfect" | "live" | "offline";

export interface SignalBadgeState {
  kind: SignalBadgeKind;
  i18nKey: "sig.bitperfect" | "sig.live" | "sig.offline";
  isBitperfect: boolean;
}

/**
 * Közös jelút-állapot számítás a Most szól DSP-kártya fejléce és a SignalPathCard számára (V3 2. lépés):
 * - Offline (nem connected): „Offline” (`sig.offline`)
 * - Streamelt hang (streaming === true): SOHA nem bitpontos → „Élő” (`sig.live`)
 * - „Bitpontos” (`sig.bitperfect`) kizárólag akkor, ha connected && !streaming && pathTransparent === true.
 */
export function computeSignalBadge(
  connected: boolean,
  streaming: boolean,
  pathTransparent: boolean | undefined | null
): SignalBadgeState {
  if (!connected) {
    return { kind: "offline", i18nKey: "sig.offline", isBitperfect: false };
  }
  const isBitperfect = !streaming && pathTransparent === true;
  if (isBitperfect) {
    return { kind: "bitperfect", i18nKey: "sig.bitperfect", isBitperfect: true };
  }
  return { kind: "live", i18nKey: "sig.live", isBitperfect: false };
}
