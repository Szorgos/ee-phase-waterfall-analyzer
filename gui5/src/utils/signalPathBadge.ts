import type { EngineStatusMessage } from "@/ws/protocol";

export type SignalBadgeKind = "bitperfect" | "live" | "offline";

export interface SignalBadgeState {
  kind: SignalBadgeKind;
  i18nKey: "sig.bitperfect" | "sig.live" | "sig.offline";
  isBitperfect: boolean;
}

/** Miért nem azonos a kimenet a forrással akkor sem, ha a DSP-lánc érintetlen. */
export type SignalConversion = "dsd" | "upsample" | "resample" | "video";

/** Miért nem állítható a bitpontosság a kimenet hangereje miatt: nem 100% (vagy némítva), illetve nem ismert. */
export type VolumeDoubt = "volume" | "volumeUnknown";

type ConversionStatus = Pick<EngineStatusMessage, "path" | "upsample" | "liveUpsample">;
type SourceFmt = { rate?: number; bits?: number; dsd?: number } | null | undefined;

const pos = (v: unknown): number => (typeof v === "number" && Number.isFinite(v) && v > 0 ? v : 0);

/**
 * Átalakítja-e valami a jelet a DSP-láncon KÍVÜL (L10).
 *
 * A motor `path.transparent` mezője csak azt mondja, hogy a lánc nem nyúl a jelhez (`src/pipewire_plugin.cpp`), és a
 * lejátszó mintái is változatlanok (dekóder, ReplayGain; `FilePlayer::samplesIntact`), illetve DoP szól; a DSD → PCM
 * átalakítást, a felmintavételezést és a rátaváltást nem veszi figyelembe. Ezeket a `status` meglévő mezőiből olvassuk ki:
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
  if (isDopActive(path)) return null;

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

/** DoP vagy natív DSD megy-e ki (a motor `path.dop` mezője). */
export function isDopActive(path: EngineStatusMessage["path"]): boolean {
  const dop = path?.dop;
  return dop === true || (typeof dop === "object" && dop !== null && dop.active === true);
}

/**
 * Módosíthatja-e a kimenet hangereje a jelet. A motor `path.transparent` mezője a rendszer hangerejét nem nézi.
 *   - DoP / natív DSD: a DSD-adatot hangerő nem szorozza, nincs kétség.
 *   - `volume.level` = 1 és nincs némítás: nincs kétség.
 *   - `volume.digital: true`: a program maga halkít.
 *   - Kizárólagos mód `digital` nélkül (Windows, „Hardveres” hangerő): a motor csak akkor jelent így, ha a hangkártya
 *     hardveres hangerejét állítja (`aether_engine.cpp`, `digitalVolume`), tehát a jel érintetlenül megy ki.
 *   - Minden más esetben (megosztott mód, PipeWire, Core Audio) nem tudható, hogy a rendszer vagy a hangkártya halkít.
 * Ha a motor nem küld hangerőt (nem olvasható, vagy az eszköznek nincs), a bitpontosság szintén nem állítható.
 */
export function detectVolumeDoubt(status: Pick<EngineStatusMessage, "path" | "volume"> | null | undefined): VolumeDoubt | null {
  const path = status?.path;
  if (isDopActive(path)) return null;
  const volume = status?.volume;
  const level = volume?.level;
  if (typeof level !== "number" || !Number.isFinite(level)) return "volumeUnknown";
  if (Math.abs(level - 1) < 0.0005 && volume?.muted !== true) return null;
  const excl = path?.exclusive;
  const exclusive = excl === true || (typeof excl === "object" && excl !== null && excl.active === true);
  if (exclusive && volume?.digital !== true) return null;
  return "volume";
}

/**
 * Közös jelút-állapot számítás a Most szól DSP-kártya fejléce és a SignalPathCard számára (V3 2. lépés):
 * - Offline (nem connected): „Offline” (`sig.offline`)
 * - Streamelt hang (streaming === true): SOHA nem bitpontos → „Élő” (`sig.live`)
 * - „Bitpontos” (`sig.bitperfect`) kizárólag akkor, ha connected && !streaming && pathTransparent === true, ÉS a
 *   láncon kívül sincs akadálya (`obstacle` = null: nincs DSD → PCM, felmintavételezés vagy rátaváltás (L10), és a
 *   kimenet hangereje sem kérdőjelezi meg, `detectVolumeDoubt`).
 */
export function computeSignalBadge(
  connected: boolean,
  streaming: boolean,
  pathTransparent: boolean | undefined | null,
  obstacle: SignalConversion | VolumeDoubt | null = null
): SignalBadgeState {
  if (!connected) {
    return { kind: "offline", i18nKey: "sig.offline", isBitperfect: false };
  }
  const isBitperfect = !streaming && pathTransparent === true && obstacle === null;
  if (isBitperfect) {
    return { kind: "bitperfect", i18nKey: "sig.bitperfect", isBitperfect: true };
  }
  return { kind: "live", i18nKey: "sig.live", isBitperfect: false };
}
