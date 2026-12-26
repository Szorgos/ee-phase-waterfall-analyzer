import { HelpDialog } from "@/help/HelpDialog";
import { AutoKeptDialog } from "./AutoKeptDialog";
import { AutoProfileDialog } from "./AutoProfileDialog";
import { BurnInDialog } from "./BurnInDialog";
import { CloseDialog } from "./CloseDialog";
import { ErrorReportDialog } from "./ErrorReportDialog";
import { ImportAutoEqDialog } from "./ImportAutoEqDialog";
import { LibraryRootsDialog } from "./LibraryRootsDialog";
import { PairRequestDialog } from "./PairRequestDialog";
import { RemoteDialog } from "./RemoteDialog";
import { RestoreDialog } from "./RestoreDialog";
import { RoomCorrectionDialog } from "./RoomCorrectionDialog";
import { SoundQualityDialog } from "./SoundQualityDialog";
import { LoadAdvisorOptionsDialog } from "./LoadAdvisorOptionsDialog";
import { SupportDialog } from "./SupportDialog";
import { TargetPairDialog } from "./TargetPairDialog";
import { UpdateDialog } from "./UpdateDialog";
import { WhatsNewDialog } from "./WhatsNewDialog";

/**
 * Összes globális rendszer- és eszközdialógus egyetlen helyen (Base UI Dialog / AlertDialog, R11, R12).
 */
export function GlobalDialogs() {
  return (
    <>
      <LibraryRootsDialog />
      <ErrorReportDialog />
      <RemoteDialog />
      <PairRequestDialog />
      <TargetPairDialog />
      <UpdateDialog />
      <WhatsNewDialog />
      <CloseDialog />
      <RestoreDialog />
      <SupportDialog />
      <ImportAutoEqDialog />
      <RoomCorrectionDialog />
      <BurnInDialog />
      <AutoProfileDialog />
      <AutoKeptDialog />
      <SoundQualityDialog />
      <LoadAdvisorOptionsDialog />
      <HelpDialog />
    </>
  );
}
