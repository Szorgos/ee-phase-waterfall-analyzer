import { AlertDialog } from "@base-ui/react/alert-dialog";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";

/**
 * Automatikus profilváltás nem mentett hangzásról: a motor már átváltott, és ami addig szólt, új profilként megőrizte.
 * Itt dől el, maradjon-e. Az Escape is megtartja: magától semmi nem vész el.
 */
export function AutoKeptDialog() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const info = useToolsStore((s) => s.autoKept);
  const close = useToolsStore((s) => s.clearAutoKept);
  const exists = useDspStore((s) => Boolean(info && Object.hasOwn(s.presetsDoc.presets, info.kept)));
  const selectPreset = useDspStore((s) => s.selectPreset);
  const deletePreset = useDspStore((s) => s.deletePreset);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  return (
    <AlertDialog.Root open={info !== null} onOpenChange={(open) => !open && close()}>
      <AlertDialog.Portal>
        <AlertDialog.Backdrop className="aq-dialog-backdrop" />
        <AlertDialog.Popup className="aq-dialog-popup" data-testid="dialog-auto-kept">
          <AlertDialog.Title className="m-0 text-[15px] font-semibold text-ink">
            {t("autokept.title", { name: info?.profile ?? "" })}
          </AlertDialog.Title>
          <AlertDialog.Description className="m-0 mt-2 text-[13px] text-ink-muted">
            {t("autokept.desc", { kept: info?.kept ?? "" })}
          </AlertDialog.Description>
          <div className="flex flex-wrap items-center justify-end gap-2 aq-actions mt-5">
            <ReasonButton
              className="aq-btn"
              reason={offline ? t("mcal.err.not_sent") : !exists ? t("why.noSavedProfile") : null}
              onClick={() => {
                if (info) deletePreset(info.kept);
                close();
              }}
              data-testid="btn-auto-kept-drop"
            >
              {t("autokept.drop")}
            </ReasonButton>
            <ReasonButton
              className="aq-btn"
              reason={offline ? t("mcal.err.not_sent") : !exists ? t("why.noSavedProfile") : null}
              onClick={() => {
                if (info) selectPreset(info.kept);
                close();
              }}
              data-testid="btn-auto-kept-back"
            >
              {t("autokept.back")}
            </ReasonButton>
            <AlertDialog.Close className="aq-btn aq-btn-primary" data-testid="btn-auto-kept-keep">
              {t("autokept.keep")}
            </AlertDialog.Close>
          </div>
        </AlertDialog.Popup>
      </AlertDialog.Portal>
    </AlertDialog.Root>
  );
}
