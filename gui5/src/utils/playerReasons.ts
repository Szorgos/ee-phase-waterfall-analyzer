import type { PlayerMediaSnapshot } from "@/store/playerStore";

type T = (key: string) => string;

/** Miért nem nyomhatók a szállítógombok; `null`: nyomható. A lejátszósáv és a teljes képernyő közös szabálya. */
export function playerReasons(
  t: T,
  s: { connected: boolean; media: PlayerMediaSnapshot; queueIndex: number; queueCount: number }
): { prev: string | null; play: string | null; next: string | null; stop: string | null } {
  const { media, queueIndex, queueCount } = s;
  const none = !s.connected ? t("mcal.err.not_sent") : media.available ? null : t("why.noMedia");
  const external = Boolean(media.app) && media.app !== "Aqulify";
  const canPlay = external ? media.can.play || media.can.pause : media.playing ? media.can.pause : media.can.play;
  const last = !external && !media.live && queueCount > 0 && queueIndex >= queueCount - 1;
  return {
    stop: none,
    prev: none ?? (media.can.previous ? null : t("why.noPrev")),
    next: none ?? (media.can.next ? null : t(!last ? "why.noNext" : media.film ? "why.lastFilm" : "why.lastTrack")),
    // Üres lejátszónál a gomb a sort folytatja, ha van benne szám
    play: s.connected && !media.available && queueCount > 0 ? null : (none ?? (canPlay ? null : t("why.noPlayCtl"))),
  };
}
