import { HelpMenu } from "@/help/HelpMenu";
import type { HelpTopic } from "@/help/topics";
import type { ViewSlots } from "@/types/layout";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { useMeasureStore, type MeasurePage } from "@/views/measure/measureStore";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";

const PAGE_TOPIC = {
  result: "tool.result",
  analysis: "tool.measure",
  decay: "tool.measure",
  plan: "tool.roomplan",
  subalign: "tool.subalign",
  archive: "tool.archive",
} as const satisfies Record<MeasurePage, HelpTopic>;

/** A panel egyetlen súgógombja: az éppen nyitott oldal cikke és az első szobamérésé egy menüben. */
function PageHelp() {
  const page = useMeasureStore((s) => s.page);
  return <HelpMenu topics={[PAGE_TOPIC[page], "tool.room"]} testId="measure-help" />;
}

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
        <PageHelp />
      </>
    ),
  };
}
