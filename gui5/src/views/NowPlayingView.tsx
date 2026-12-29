import { useEffect, useState } from "react";
import { QueuePanel } from "@/components/QueuePanel";
import { Card } from "@/components/ui/Card";
import { HelpLink } from "@/help/HelpLink";
import type { ViewSlots } from "@/types/layout";
import { CoverCard } from "@/views/nowplaying/CoverCard";
import { DspCard } from "@/views/nowplaying/DspCard";
import { EmptyStage } from "@/views/nowplaying/EmptyStage";
import { VideoStage } from "@/views/nowplaying/VideoStage";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useVideoStore, videoVisible } from "@/store/videoStore";

/** Számváltáskor egy pillanatra nincs mit játszani: az üres lap csak ennyi után jön, hogy a nézet ne villanjon. */
export const EMPTY_AFTER_MS = 500;

/** Nem szól semmi: ilyenkor a megnyitás lapja látszik. Kapcsolat nélkül és hálózati lejátszónál a borító kártyája marad. */
function useNothingPlaying(): boolean {
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const mediaAvailable = usePlayerStore((s) => s.media.available);
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const nothing = connected && !mediaAvailable && !streaming;
  const [settled, setSettled] = useState(nothing);
  useEffect(() => {
    if (!nothing) { setSettled(false); return; }
    const id = setTimeout(() => setSettled(true), EMPTY_AFTER_MS);
    return () => clearTimeout(id);
  }, [nothing]);
  return nothing && settled;
}

/** Film közben a súgó a filmekről szóló cikket nyitja */
function NowPlayingHelp() {
  const mediaAvailable = usePlayerStore((s) => s.media.available);
  const video = useVideoStore((s) => videoVisible(s.engine, mediaAvailable));
  return <HelpLink topic={video ? "film" : "cover"} />;
}

function NowPlayingStage() {
  const mediaAvailable = usePlayerStore((s) => s.media.available);
  const video = useVideoStore((s) => videoVisible(s.engine, mediaAvailable));
  const nothing = useNothingPlaying();
  if (video) return <VideoStage />;
  return (
    <div className="aq-np" data-testid="now-playing-stage">
      <Card as="div" className="aq-np-bento">
        {nothing ? <EmptyStage /> : <CoverCard />}
        <DspCard />
      </Card>
    </div>
  );
}

/**
 * Most szól nézet (asztali újradizájn, G1; DESIGN.md 2.0, F-049, F-050):
 * - Színpad: egy kártya; fent a borító és mellette nagy betűvel a cím, az előadó, az album és a jelvények,
 *   alul a halk, kinyitható DSP-sáv (egysoros jelút; kinyitva a részletes jelút és a 8 kapcsoló)
 * - Ha nem szól semmi, a borító helyén a megnyitás lapja van (EmptyStage)
 * - Ha a sorban videó jön, a borító helyén a kép látszik (VideoStage); a keret, a sor és a lejátszósáv nem mozdul
 * - Inspektor: lejátszási sor lista-pillékkel és keverés/ismétlés gombokkal
 */
export function buildNowPlayingViewSlots(): ViewSlots {
  return {
    stage: <NowPlayingStage />,
    inspector: (
      <>
        <NowPlayingHelp />
        <QueuePanel />
      </>
    ),
  };
}
