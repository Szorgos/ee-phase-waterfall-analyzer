import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { X } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";

export interface PromptDialogProps {
  open: boolean;
  onOpenChange: (open: boolean) => void;
  title: string;
  description?: string;
  initialValue?: string;
  inputType?: "text" | "number";
  min?: number;
  max?: number;
  placeholder?: string;
  confirmLabel?: string;
  onSubmit: (value: string) => void;
}

/**
 * Egységes Base UI Dialog szöveg-/számbekéréshez (nulla window.prompt, R11, R12).
 */
export function PromptDialog({
  open,
  onOpenChange,
  title,
  description,
  initialValue = "",
  inputType = "text",
  min,
  max,
  placeholder,
  confirmLabel,
  onSubmit,
}: PromptDialogProps) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);
  const [value, setValue] = useState(initialValue);

  useEffect(() => {
    if (open) setValue(initialValue);
  }, [open, initialValue]);

  const handleSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    if (!value.trim()) return;
    onSubmit(value.trim());
    onOpenChange(false);
  };

  return (
    <Dialog.Root open={open} onOpenChange={onOpenChange}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup">
          <div className="flex items-center justify-between gap-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {title}
            </Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>
          {description && (
            <Dialog.Description className="m-0 mt-2 text-[12px] text-ink-muted">
              {description}
            </Dialog.Description>
          )}
          <form onSubmit={handleSubmit} className="mt-3 flex flex-col gap-4">
            <input
              type={inputType}
              min={min}
              max={max}
              value={value}
              placeholder={placeholder}
              autoFocus
              onChange={(e) => setValue(e.target.value)}
              className={inputType === "number" ? "aq-num-input w-full" : "aq-text-input w-full"}
            />
            <div className="flex items-center justify-end gap-2 aq-actions">
              <Dialog.Close className="aq-btn">{t("common.cancel")}</Dialog.Close>
              <ReasonButton type="submit" className="aq-btn aq-btn-primary" reason={!value.trim() ? t("why.valueEmpty") : null}>
                {confirmLabel ?? t("lib.ok")}
              </ReasonButton>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
