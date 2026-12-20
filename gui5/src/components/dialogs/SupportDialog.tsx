import { Dialog } from "@base-ui/react/dialog";
import { ExternalLink, Heart, X } from "lucide-react";
import { QrCodeSvg } from "@/components/QrCodeSvg";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { openExternalUrl } from "@/ws/nativeBridge";

export const SUPPORT_URL = "https://revolut.me/gergoqhg6";

/**
 * Önkéntes támogatás dialógus (F-004).
 */
export function SupportDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);

  const open = activeModal === "support";
  const t = (key: string) => translate(lang, key);

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-support">
          <div className="flex items-center justify-between gap-2 mb-2">
            <div className="flex items-center gap-2">
              <Heart size={15} className="text-accent" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {t("support.q")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-4">
            {t("support.text")}
          </Dialog.Description>

          <div className="flex flex-col items-center gap-3 mb-4">
            <QrCodeSvg value={SUPPORT_URL} size={184} label={t("support.qrAlt")} />
            <span className="font-mono text-[11px] text-ink-subtle">@gergoqhg6</span>
          </div>

          <div className="flex items-center justify-end gap-2 aq-actions">
            <Dialog.Close className="aq-btn">{t("np.close")}</Dialog.Close>
            <button
              type="button"
              className="aq-btn aq-btn-primary"
              onClick={() => openExternalUrl(SUPPORT_URL)}
            >
              <ExternalLink size={13} aria-hidden="true" />
              <span>{t("support.open")}</span>
            </button>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
