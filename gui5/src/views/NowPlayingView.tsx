import { QueuePanel } from "@/components/QueuePanel";
import { HelpLink } from "@/help/HelpLink";
import type { ViewSlots } from "@/types/layout";
import { CoverCard } from "@/views/nowplaying/CoverCard";
import { DspCard } from "@/views/nowplaying/DspCard";

function NowPlayingStage() {
  return (
    <div className="aq-np" data-testid="now-playing-stage">
      <div className="aq-np-bento">
        <CoverCard />
        <DspCard />
      </div>
    </div>
  );
}

/**
 * Most szól nézet (V3 2. lépés, DESIGN.md 2.0, F-049, F-050):
 * - Színpad: bento-rács nagy borító-kártyával és összecsukható DSP-kártyával (benne az Aktív jelúttal)
 * - Inspektor: lejátszási sor lista-pillékkel és keverés/ismétlés gombokkal
 */
export function buildNowPlayingViewSlots(): ViewSlots {
  return {
    stage: <NowPlayingStage />,
    inspector: (
      <>
        <HelpLink topic="cover" />
        <QueuePanel />
      </>
    ),
  };
}
