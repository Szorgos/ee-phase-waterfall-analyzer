import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_UNDO_TOAST_TAG, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";

function fmtHz(f: number): string {
  return f >= 1000 ? `${(f / 1000).toFixed(f % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(f)} Hz`;
}

/**
 * A kijelölt sáv törlése visszavonható értesítővel. Az oldalsó panel „Törlés” gombja és a sávtáblázat sortörlése
 * ugyanezt hívja, hogy a két helyen a művelet és a visszavonás azonos legyen.
 */
export function deleteSelectedBandWithUndo(): void {
  const lang = useAppStore.getState().lang;
  const showToast = useSystemStore.getState().showToast;
  const undo = useDspStore.getState().deleteSelectedBand();
  if (!undo) return;
  showToast(
    translate(lang, "band.deletedUndo", { n: undo.deletedIndex + 1, freq: fmtHz(undo.deletedBand.freq) }),
    "info",
    6500,
    {
      label: translate(lang, "ui5.undo"),
      onClick: () => {
        const res = useDspStore.getState().restoreDeletedBand(undo);
        if (res === "full") showToast(translate(lang, "band.max", { n: 32 }), "warn", 4000);
      },
    },
    EQ_BAND_UNDO_TOAST_TAG
  );
}
