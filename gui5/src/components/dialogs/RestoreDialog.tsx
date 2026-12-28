import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { RotateCcw, Sparkles } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import type { RestoreParts } from "@/ws/protocol";

/**
 * Indítási visszaállítási dialógus (F-085).
 * Pontos WS-üzenet: `{ type: "restore_choice", choice: "restore"|"default", parts, remember }`.
 */
export function RestoreDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const restoreState = useSystemStore((s) => s.restoreState);
  const sendRestoreChoice = useSystemStore((s) => s.sendRestoreChoice);
  const closeModal = useSystemStore((s) => s.closeModal);

  const [parts, setParts] = useState<RestoreParts>(restoreState.parts);
  const [remember, setRemember] = useState(false);

  const open = activeModal === "restore";

  useEffect(() => {
    if (open) {
      setParts(restoreState.parts);
      setRemember(false);
    }
  }, [open, restoreState.parts]);

  const t = (key: string) => translate(lang, key);

  const choose = (choice: "restore" | "default") => {
    sendRestoreChoice(choice, parts, remember);
    closeModal();
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-restore">
          <Dialog.Title className="m-0 text-[15px] font-semibold text-ink mb-2">
            {t("restore.title")}
          </Dialog.Title>
          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-3">
            {t("restore.desc")}
          </Dialog.Description>

          <div className="flex flex-col gap-2 p-3 rounded-sm border border-border bg-surface-0 mb-3 text-[12px]">
            <label className="flex items-center gap-2 cursor-pointer">
              <input
                type="checkbox"
                checked={parts.chain}
                disabled={!restoreState.available.chain}
                onChange={(e) => setParts((p) => ({ ...p, chain: e.target.checked }))}
              />
              <span>{t("restore.chain")}</span>
            </label>
            <label className="flex items-center gap-2 cursor-pointer">
              <input
                type="checkbox"
                checked={parts.multi}
                disabled={!restoreState.available.multi}
                onChange={(e) => setParts((p) => ({ ...p, multi: e.target.checked }))}
              />
              <span>{t("restore.multi")}</span>
            </label>
            <label className="flex items-center gap-2 cursor-pointer">
              <input
                type="checkbox"
                checked={parts.audio}
                disabled={!restoreState.available.audio}
                onChange={(e) => setParts((p) => ({ ...p, audio: e.target.checked }))}
              />
              <span>{t("restore.audio")}</span>
            </label>
          </div>

          <label className="flex items-start gap-2 text-[12px] cursor-pointer mb-4">
            <input
              type="checkbox"
              className="mt-0.5"
              checked={remember}
              onChange={(e) => setRemember(e.target.checked)}
            />
            <div>
              <div className="text-ink">{t("restore.always")}</div>
              <div className="text-[11px] text-ink-subtle">{t("restore.alwaysNote")}</div>
            </div>
          </label>

          <div className="flex flex-col gap-2">
            <button
              type="button"
              className="aq-btn aq-btn-primary justify-start aq-btn-multiline"
              onClick={() => choose("restore")}
              data-testid="btn-restore-yes"
            >
              <RotateCcw size={14} className="shrink-0 mt-0.5" aria-hidden="true" />
              <div className="flex flex-col gap-1 min-w-0 flex-1">
                <span className="font-medium text-[13px] leading-snug">{t("restore.restore")}</span>
                <span className="text-[11px] opacity-85 font-normal leading-snug">{t("restore.restoreHint")}</span>
              </div>
            </button>
            <button
              type="button"
              className="aq-btn justify-start aq-btn-multiline"
              onClick={() => choose("default")}
              data-testid="btn-restore-default"
            >
              <Sparkles size={14} className="shrink-0 mt-0.5 text-ink-muted" aria-hidden="true" />
              <div className="flex flex-col gap-1 min-w-0 flex-1">
                <span className="font-medium text-[13px] leading-snug">{t("restore.default")}</span>
                <span className="text-[11px] text-ink-muted font-normal leading-snug">
                  {t("restore.defaultHint")}
                </span>
              </div>
            </button>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
