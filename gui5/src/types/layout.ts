import type { ReactNode } from "react";

/**
 * Nézetek és keretek közös slot-szerződése (DESIGN.md 2.1).
 * A nézetek kizárólag ezt a felületet használják, így a keret később cserélhető.
 */
export interface ViewSlots {
  stage: ReactNode;
  inspector?: ReactNode;
  toolbar?: ReactNode;
}
