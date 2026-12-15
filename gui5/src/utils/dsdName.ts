/**
 * A DSD-fokozat neve a DSD-mintavételből (L13): 2 822 400 Hz → „DSD64”, 5 644 800 Hz → „DSD128” stb.
 *
 * A motor a `media.fmt.dsd` mezőben az eredeti DSD-mintavételt küldi Hz-ben (`include/media_session.hpp`:
 * `fmtDsd`). A fokozat a 44,1 kHz (ritkán a 48 kHz) többszöröse; a számítás a régi felületével azonos
 * (`gui_player.js`, `formatLabel`). Érvénytelen értékre (0, negatív, nem szám) null.
 */
export function formatDsdName(dsdHz: number | null | undefined): string | null {
  if (typeof dsdHz !== "number" || !Number.isFinite(dsdHz) || dsdHz <= 0) return null;
  const base = dsdHz % 44100 === 0 ? 44100 : 48000;
  const multiple = Math.round(dsdHz / base);
  return multiple > 0 ? `DSD${multiple}` : null;
}
