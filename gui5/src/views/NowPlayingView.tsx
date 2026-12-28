import { QueuePanel } from "@/components/QueuePanel";
import { Card } from "@/components/ui/Card";
import { HelpLink } from "@/help/HelpLink";
import type { ViewSlots } from "@/types/layout";
import { CoverCard } from "@/views/nowplaying/CoverCard";
import { DspCard } from "@/views/nowplaying/DspCard";
import { VideoStage } from "@/views/nowplaying/VideoStage";
import { usePlayerStore } from "@/store/playerStore";
import { useVideoStore, videoVisible } from "@/store/videoStore";

function NowPlayingStage() {
  const mediaAvailable = usePlayerStore((s) => s.media.available);
  const video = useVideoStore((s) => videoVisible(s.engine, mediaAvailable));
  if (video) return <VideoStage />;
  return (
    <div className="aq-np" data-testid="now-playing-stage">
      <Card as="div" className="aq-np-bento">
        <CoverCard />
        <DspCard />
      </Card>
    </div>
  );
}

/**
 * Most szól nézet (asztali újradizájn, G1; DESIGN.md 2.0, F-049, F-050):
 * - Színpad: egy kártya; fent a borító és mellette nagy betűvel a cím, az előadó, az album és a jelvények,
 *   alul a halk, kinyitható DSP-sáv (egysoros jelút; kinyitva a részletes jelút és a 8 kapcsoló)
 * - Ha a sorban videó jön, a borító helyén a kép látszik (VideoStage); a keret, a sor és a lejátszósáv nem mozdul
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
