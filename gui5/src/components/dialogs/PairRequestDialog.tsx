import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { ShieldCheck, Smartphone } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";

const PAIR_TIMEOUT_SEC = 45;

/**
 * Bejövő mobil távirányító párosítási kérelem dialógus (F-081).
 * 45 másodperces visszaszámláló, Engedélyezés / Elutasítás (`pair_approve`).
 */
export function PairRequestDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const pairRequest = useSystemStore((s) => s.pairRequest);
  const respondPairRequest = useSystemStore((s) => s.respondPairRequest);

  const [remaining, setRemaining] = useState(PAIR_TIMEOUT_SEC);
  const open = activeModal === "pairRequest" && pairRequest !== null;

  useEffect(() => {
    if (!open || !pairRequest) return;
    const update = () => {
      const elapsed = Math.floor((Date.now() - pairRequest.receivedAt) / 1000);
      setRemaining(Math.max(0, PAIR_TIMEOUT_SEC - elapsed));
    };
    update();
    const id = window.setInterval(update, 500);
    return () => window.clearInterval(id);
  }, [open, pairRequest]);

  const t = (key: string) => translate(lang, key);

  return (
    <Dialog.Root
      open={open}
      onOpenChange={(o) => {
        if (!o && pairRequest) respondPairRequest(false);
      }}
    >
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-pair-request">
          <div className="flex items-center gap-2 mb-2">
            <Smartphone size={16} className="text-accent" aria-hidden="true" />
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {t("pair.modalTitle")}
            </Dialog.Title>
          </div>
          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-3">
            {t("pair.desc")}
          </Dialog.Description>

          {pairRequest && (
            <div className="rounded-sm border border-border bg-surface-0 p-3 text-[12px] flex flex-col gap-1.5 mb-4">
              <div>
                <span className="text-ink-muted">{t("pair.device")} </span>
                <strong className="text-ink">{pairRequest.name || t("pair.defaultName")}</strong>
              </div>
              <div>
                <span className="text-ink-muted">{t("pair.ip")} </span>
                <span className="font-mono text-ink">{pairRequest.ip}</span>
              </div>
              <div>
                <span className="text-ink-muted">{t("pair.clientLabel")} </span>
                <span className="text-ink">
                  {pairRequest.client === "aqulify-remote"
                    ? t("pair.clientVerified")
                    : t("pair.clientGeneric")}
                </span>
              </div>
              <div className="font-mono text-[11px] text-ink-subtle pt-1 tabular-nums">
                {t("pair.expiresIn")} {remaining} s
              </div>
            </div>
          )}

          <div className="flex items-center justify-end gap-2 aq-actions">
            <button
              type="button"
              className="aq-btn"
              onClick={() => respondPairRequest(false)}
              data-testid="btn-pair-reject"
            >
              {t("pair.btnReject")}
            </button>
            <button
              type="button"
              className="aq-btn aq-btn-primary"
              onClick={() => respondPairRequest(true)}
              data-testid="btn-pair-approve"
            >
              <ShieldCheck size={13} aria-hidden="true" />
              <span>{t("pair.btnApprove")}</span>
            </button>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
