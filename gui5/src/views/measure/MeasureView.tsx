import { HelpLink } from "@/help/HelpLink";
import type { ViewSlots } from "@/types/layout";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";

/**
 * F3: Eszközök › Mérés (terv: `_eszkozok/terv-meres-felulet-2026-12-09.md`). Eszköztár (nézetválasztó, „Új mérés…”),
 * színpad (a közös mérési grafikon) és inspektor (pontok, görbék, beállítások, szobakorrekció, súgó).
 */
export function buildMeasureViewSlots(): ViewSlots {
  return {
    toolbar: <MeasureToolbar />,
    stage: <MeasureStage />,
    inspector: (
      <>
        <MeasureInspector />
        <HelpLink topic="tool.room" />
        <HelpLink topic="tool.measure" />
      </>
    ),
  };
}
