/**
 * Kimarad-e a beépített lejátszó a több kimenetből (macOS). Ott a több kimenetet a motor adja, és a lejátszó hangja csak
 * BlackHole-forrásnál megy át a motoron; a rendszerhang-tapnél és a kizárólagos módban a lejátszó a saját láncával, a
 * rendszer kimenetén szól. A source a motor status üzenetének mezője.
 */
export function multioutSkipsPlayer(status: { platform?: string; source?: string } | null | undefined): boolean {
  return status?.platform === "macos" && !(status.source ?? "").includes("BlackHole");
}
