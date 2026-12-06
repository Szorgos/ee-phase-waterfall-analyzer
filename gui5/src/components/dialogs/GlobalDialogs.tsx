import { CloseDialog } from "./CloseDialog";
import { ErrorReportDialog } from "./ErrorReportDialog";
import { LibraryRootsDialog } from "./LibraryRootsDialog";
import { PairRequestDialog } from "./PairRequestDialog";
import { RemoteDialog } from "./RemoteDialog";
import { RestoreDialog } from "./RestoreDialog";
import { SupportDialog } from "./SupportDialog";
import { TargetPairDialog } from "./TargetPairDialog";
import { UpdateDialog } from "./UpdateDialog";

/**
 * Összes globális rendszerdialógus egyetlen helyen (Base UI Dialog / AlertDialog, R11, R12).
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
      <CloseDialog />
      <RestoreDialog />
      <SupportDialog />
    </>
  );
}
