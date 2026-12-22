import { Fragment, useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { takeClassicUiRetiredNotice } from "@/utils/classicUiRetired";
import type { WhatsNewVersion } from "@/utils/updateCheck";
import { decideWhatsNew, readWhatsNewSeen, whatsNewGroups, writeWhatsNewSeen } from "@/utils/whatsNew";

/** Verzióváltás utáni első indításkor egyszer megjelenő újdonságlista (lásd utils/whatsNew.ts). */
export function WhatsNewDialog({
  version = __AQULIFY_APP_VERSION__,
  versions = __AQULIFY_WHATSNEW__,
}: {
  version?: string;
  versions?: WhatsNewVersion[];
}) {
  const lang = useAppStore((s) => s.lang);
  const activeModal = useSystemStore((s) => s.activeModal);
  const openModal = useSystemStore((s) => s.openModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const stateSeen = useSystemStore((s) => s.engineStateSeen);
  const asking = useSystemStore((s) => s.restoreState.pending);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const [decision] = useState(() =>
    decideWhatsNew({
      current: version,
      stored: readWhatsNewSeen(),
      hadState: window.__aqHadState === true,
      otherNotice: takeClassicUiRetiredNotice(),
      versions,
    })
  );
  const [pending, setPending] = useState(decision.from !== null);

  useEffect(() => {
    // Megjelenítendő lista nélkül azonnal tárolunk; különben csak akkor, amikor tényleg megnyílik
    if (decision.from === null && decision.store !== null) writeWhatsNewSeen(decision.store);
  }, [decision]);

  // Csak az első motorállapot után (addigra eldőlt, lesz-e visszaállítási kérdés), és a kérdés megválaszolása után.
  // Más ablak fölé nem ugrik fel; ha valami elnyomja, utána visszajön, amíg a felhasználó be nem zárta.
  useEffect(() => {
    if (!pending || !connected || !stateSeen || asking || activeModal !== null) return;
    // A friss érték: a frissítési ablak ugyanebben a körben már megnyílhatott
    if (useSystemStore.getState().activeModal === null) openModal("whatsNew");
  }, [pending, connected, stateSeen, asking, activeModal, openModal]);

  // Látottnak csak a felhasználó bezárása számít
  const dismiss = () => {
    setPending(false);
    if (decision.store !== null) writeWhatsNewSeen(decision.store);
    closeModal();
  };

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const { groups, more } = whatsNewGroups(versions, decision.from ?? "", version, lang);

  return (
    <Dialog.Root open={activeModal === "whatsNew"} onOpenChange={(o) => !o && dismiss()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-whatsnew">
          <div className="flex items-center justify-between gap-2 mb-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("whatsNew.title")}</Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>
          <div className="flex flex-col gap-3 text-[12px]">
            <ul className="m-0 pl-5 max-h-[55vh] overflow-y-auto flex flex-col gap-1.5 text-ink leading-[1.45]">
              {groups.map((g) => (
                <Fragment key={g.version}>
                  <li className="list-none -ml-5 mt-1.5 first:mt-0 font-semibold font-mono text-[11px] text-ink-muted">{g.version}</li>
                  {g.notes.map((line, idx) => (
                    <li key={`${g.version}-${idx}`}>{line}</li>
                  ))}
                </Fragment>
              ))}
              {more > 0 && <li className="list-none -ml-5 mt-1 text-ink-muted">{t("upd.more", { n: more })}</li>}
            </ul>
            <div className="flex justify-end aq-actions pt-2 border-t border-border">
              <Dialog.Close className="aq-btn aq-btn-primary">{t("whatsNew.ok")}</Dialog.Close>
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
