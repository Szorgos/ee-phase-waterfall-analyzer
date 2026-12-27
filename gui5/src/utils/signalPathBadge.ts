import type { EngineStatusMessage } from "@/ws/protocol";

export type SignalBadgeKind = "bitperfect" | "live" | "offline";

export interface SignalBadgeState {
  kind: SignalBadgeKind;
  i18nKey: "sig.bitperfect" | "sig.live" | "sig.offline";
  isBitperfect: boolean;
}

/** Miért nem azonos a kimenet a forrással akkor sem, ha a DSP-lánc érintetlen. */
export type SignalConversion = "dsd" | "upsample" | "resample" | "video";

type ConversionStatus = Pick<EngineStatusMessage, "path" | "upsample" | "liveUpsample">;
type SourceFmt = { rate?: number; bits?: number; dsd?: number } | null | undefined;

const pos = (v: unknown): number => (typeof v === "number" && Number.isFinite(v) && v > 0 ? v : 0);

/**
 * Átalakítja-e valami a jelet a DSP-láncon KÍVÜL (L10).
 *
 * A motor `path.transparent` mezője csak azt mondja, hogy a lánc nem nyúl a jelhez (`src/pipewire_plugin.cpp`:
 * `chainTransparent(p)`, illetve DoP); a DSD → PCM átalakítást, a felmintavételezést és a rátaváltást nem veszi
 * figyelembe. Ezeket a `status` meglévő mezőiből olvassuk ki:
 *   - `media.fmt.dsd` > 0 és nincs DoP / natív DSD (`path.dop.active`): a DSD PCM-re alakul;
 *   - `upsample.active`: a beépített lejátszó felmintavételez (a „szűrő a DAC rátáján” is ide tartozik); csak akkor számít, ha a lejátszó szól (`path.playerRate` > 0);
 *   - `liveUpsample.active`: a rendszerhang felmintavételezése, kivéve az 1:1 átengedést (`converter: "none"`);
 *     csak akkor számít, ha a lejátszó nem szól (`path.playerRate` = 0);
 *   - rátaváltás: a forrás rátája (`media.fmt.rate`) ≠ a lejátszó kimenő rátája (`path.playerRate`), vagy az
 *     ≠ a DAC tényleges rátája (`upsample.actualDacRate`), illetve a motor `upsample.resampleWarning` jelzése.
 * DoP / natív DSD mellett a motor a DSD-adatot változatlanul adja tovább, ott nem keresünk átalakítást.
 * Hiányzó mező (régebbi motor, más platform) nem jelent átalakítást.
 */
export function detectSignalConversion(status: ConversionStatus | null | undefined, fmt: SourceFmt): SignalConversion | null {
  const path = status?.path;
  const dop = path?.dop;
  const dopActive = dop === true || (typeof dop === "object" && dop !== null && dop.active === true);
  if (dopActive) return null;

  if (pos(fmt?.dsd) > 0) return "dsd";

  const playerRate = pos(path?.playerRate);
  const ups = status?.upsample;
  if (playerRate > 0 && ups?.active === true) return "upsample";

  const live = status?.liveUpsample;
  if (playerRate === 0 && live?.active === true && !(live.ownEngine === true && live.converter === "none")) {
    return "upsample";
  }

  if (ups?.resampleWarning === true) return "resample";
  const srcRate = pos(fmt?.rate);
  if (playerRate > 0) {
    if (srcRate > 0 && srcRate !== playerRate) return "resample";
    const dacRate = pos(ups?.actualDacRate);
    if (dacRate > 0 && dacRate !== playerRate) return "resample";
  }
  return null;
}

/**
 * Közös jelút-állapot számítás a Most szól DSP-kártya fejléce és a SignalPathCard számára (V3 2. lépés):
 * - Offline (nem connected): „Offline” (`sig.offline`)
 * - Streamelt hang (streaming === true): SOHA nem bitpontos → „Élő” (`sig.live`)
 * - „Bitpontos” (`sig.bitperfect`) kizárólag akkor, ha connected && !streaming && pathTransparent === true, ÉS a
 *   láncon kívül sincs átalakítás (`conversion` = null: nincs DSD → PCM, felmintavételezés vagy rátaváltás, L10).
 */
export function computeSignalBadge(
  connected: boolean,
  streaming: boolean,
  pathTransparent: boolean | undefined | null,
  conversion: SignalConversion | null = null
): SignalBadgeState {
  if (!connected) {
    return { kind: "offline", i18nKey: "sig.offline", isBitperfect: false };
  }
  const isBitperfect = !streaming && pathTransparent === true && conversion === null;
  if (isBitperfect) {
    return { kind: "bitperfect", i18nKey: "sig.bitperfect", isBitperfect: true };
  }
  return { kind: "live", i18nKey: "sig.live", isBitperfect: false };
}
