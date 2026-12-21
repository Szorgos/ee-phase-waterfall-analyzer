/**
 * A modulpanelek módválasztóinak feliratai, közösen: a panel választója és az „Élő úton: …” jelzősor
 * (SoundQualityCard, QualityNote) ugyanazt a nevet írja ki.
 */

/** A limiter túlmintavételezése (a motor LIM_OVS sorszáma szerint). */
export const LIM_OVS_LABELS = [
  "None",
  "Half x2/16 bit", "Half x2/24 bit", "Half x3/16 bit", "Half x3/24 bit",
  "Half x4/16 bit", "Half x4/24 bit", "Half x6/16 bit", "Half x6/24 bit",
  "Half x8/16 bit", "Half x8/24 bit",
  "Full x2/16 bit", "Full x2/24 bit", "Full x3/16 bit", "Full x3/24 bit",
  "Full x4/16 bit", "Full x4/24 bit", "Full x6/16 bit", "Full x6/24 bit",
  "Full x8/16 bit", "Full x8/24 bit",
  "True Peak/16 bit", "True Peak/24 bit",
] as const;

/** A loudness módja (fordítókulcsok, a motor loudMode sorszáma szerint). */
export const LOUD_MODE_KEYS = [
  "loud.modeIir",
  "loud.modeFft256",
  "loud.modeFft512",
  "loud.modeFft1024",
  "loud.modeFft2048",
  "loud.modeFft4096",
  "loud.modeFft8192",
  "loud.modeFft16384",
] as const;
