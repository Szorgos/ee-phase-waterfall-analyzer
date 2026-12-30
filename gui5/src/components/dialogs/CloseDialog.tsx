import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Power, Minimize2, X } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { closeWindowSafely } from "@/ws/closeFlow";
import { ackNativeClose } from "@/ws/nativeBridge";

/**
 * Ablak bezárása dialógus (F-084):
 * - Tálcára / Menüsorra / Háttérbe vs Bezárás (motor leállítása)
 * - „Mindig ezt válaszd” → `localStorage["aqulify_close_action"]`
 * - Válasz nélkül eltűnve az ablak nyitva marad (`bindCloseQuestion`, ws/closeFlow.ts)
 * - R12: Motor leállítása (`engine_quit`) megerősítő AlertDialog-gal.
 */
export function CloseDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const closeAsks = useSystemStore((s) => s.closeAsks);
  const setClosePref = useSystemStore((s) => s.setClosePref);
  const lastStatus = useSystemStore((s) => s.lastStatus);

  const [remember, setRemember] = useState(false);
  const [confirmQuitOpen, setConfirmQuitOpen] = useState(false);

  const open = activeModal === "close";
  const t = (key: string) => translate(lang, key);

  useEffect(() => {
    if (open) ackNativeClose();
    else setConfirmQuitOpen(false);
  }, [open, closeAsks]);

  const platform = lastStatus?.platform ?? "";
  const trayLabel =
    platform === "macos"
      ? t("close.trayMac")
      : platform === "windows"
        ? t("close.trayWin")
        : t("close.trayLinux");

  const handleTray = () => {
    if (remember) setClosePref("tray");
    closeWindowSafely("tray");
  };

  const handleQuitConfirmed = () => {
    if (remember) setClosePref("quit");
    closeWindowSafely("quit");
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-close">
          <div className="flex items-center justify-between gap-2 mb-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {t("close.title")}
            </Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>
          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-4">
            {t("close.desc")}
          </Dialog.Description>

          <div className="flex flex-col gap-2 mb-4">
            <button
              type="button"
              className="aq-btn aq-btn-primary justify-start h-auto py-2.5 px-3 text-start"
              onClick={handleTray}
              data-testid="btn-close-tray"
            >
              <Minimize2 size={15} className="shrink-0" aria-hidden="true" />
              <div className="flex flex-col">
                <span className="font-medium text-[13px]">{trayLabel}</span>
                <span className="text-[11px] opacity-85 font-normal">{t("close.trayHint")}</span>
              </div>
            </button>

            <button
              type="button"
              className="aq-btn justify-start h-auto py-2.5 px-3 text-start"
              onClick={() => setConfirmQuitOpen(true)}
              data-testid="btn-close-quit"
            >
              <Power size={15} className="shrink-0 text-danger" aria-hidden="true" />
              <div className="flex flex-col">
                <span className="font-medium text-[13px]">{t("close.quit")}</span>
                <span className="text-[11px] text-ink-muted font-normal">{t("close.quitHint")}</span>
              </div>
            </button>
          </div>

          <label className="flex items-start gap-2 text-[12px] cursor-pointer mb-1">
            <input
              type="checkbox"
              className="mt-0.5"
              checked={remember}
              onChange={(e) => setRemember(e.target.checked)}
            />
            <div>
              <div className="text-ink">{t("close.always")}</div>
              <div className="text-[11px] text-ink-subtle">{t("close.alwaysNote")}</div>
            </div>
          </label>
        </Dialog.Popup>
      </Dialog.Portal>

      {/* R12: Motor teljes leállításának megerősítése */}
      <ConfirmDialog
        open={confirmQuitOpen}
        onOpenChange={setConfirmQuitOpen}
        title={t("close.quit")}
        description={t("close.quitHint")}
        confirmLabel={t("close.quit")}
        danger
        onConfirm={handleQuitConfirmed}
      />
    </Dialog.Root>
  );
}
