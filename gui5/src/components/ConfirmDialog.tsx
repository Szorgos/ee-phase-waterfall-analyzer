import { AlertDialog } from "@base-ui/react/alert-dialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

export interface ConfirmDialogProps {
  open: boolean;
  onOpenChange: (open: boolean) => void;
  title: string;
  description: string;
  confirmLabel?: string;
  cancelLabel?: string;
  danger?: boolean;
  onConfirm: () => void;
  onCancel?: () => void;
}

/**
 * Egységes Base UI AlertDialog visszafordíthatatlan műveletek megerősítéséhez (R11, R12).
 * Beépített fókuszcsapda, Escape és fókusz-visszaállítás.
 */
export function ConfirmDialog({
  open,
  onOpenChange,
  title,
  description,
  confirmLabel,
  cancelLabel,
  danger = true,
  onConfirm,
  onCancel,
}: ConfirmDialogProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  return (
    <AlertDialog.Root open={open} onOpenChange={onOpenChange}>
      <AlertDialog.Portal>
        <AlertDialog.Backdrop className="aq-dialog-backdrop" />
        <AlertDialog.Popup className="aq-dialog-popup">
          <AlertDialog.Title className="m-0 text-[15px] font-semibold text-ink">
            {title}
          </AlertDialog.Title>
          <AlertDialog.Description className="m-0 mt-2 text-[13px] text-ink-muted">
            {description}
          </AlertDialog.Description>
          <div className="flex items-center justify-end gap-2 aq-actions mt-5">
            <AlertDialog.Close
              className="aq-btn"
              onClick={() => {
                onCancel?.();
              }}
            >
              {cancelLabel ?? t("common.cancel")}
            </AlertDialog.Close>
            <button
              type="button"
              className={danger ? "aq-btn aq-btn-danger-led" : "aq-btn aq-btn-primary"}
              onClick={() => {
                onConfirm();
                onOpenChange(false);
              }}
            >
              {confirmLabel ?? t("lib.ok")}
            </button>
          </div>
        </AlertDialog.Popup>
      </AlertDialog.Portal>
    </AlertDialog.Root>
  );
}
