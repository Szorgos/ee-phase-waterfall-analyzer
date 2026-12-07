import { useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Check, Copy, Download, ExternalLink, X } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { openExternalUrl } from "@/ws/nativeBridge";
import { sendEngineMessage } from "@/ws/session";

/**
 * Frissítés dialógus (F-083).
 * - R12: A `update_install` kizárólag AlertDialog megerősítés után küldhető el.
 * - F-022: Távoli gépnél letiltva.
 */
export function UpdateDialog() {
  const lang = useAppStore((s) => s.lang);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const activeTargetId = useAppStore((s) => s.activeTargetId);

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);
  const updateResultError = useSystemStore((s) => s.updateResultError);

  const [confirmInstallOpen, setConfirmInstallOpen] = useState(false);
  const [copiedCmd, setCopiedCmd] = useState(false);

  const open = activeModal === "update";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const avail = lastStatus?.update_available;
  const progress = lastStatus?.update;
  const platform = lastStatus?.platform ?? "";
  const installKind = lastStatus?.install ?? "";
  const isRemote = activeTargetId !== "local";

  const newVer = avail?.ver || progress?.version || "";
  const releaseUrl = avail?.url || "https://github.com/gergoqhg6/Aqulify/releases/latest";

  const linuxCmd =
    platform === "linux"
      ? installKind === "copr"
        ? "sudo dnf upgrade aqulify"
        : installKind === "rpm"
          ? "sudo dnf upgrade ./aqulify-*.rpm"
          : installKind === "deb"
            ? "sudo apt install ./aqulify_*.deb"
            : installKind === "arch"
              ? "sudo pacman -U ./aqulify-*.pkg.tar.zst"
              : "./install.sh"
      : "";

  const linuxHintKey =
    installKind === "copr"
      ? "upd.linuxCopr"
      : installKind === "rpm"
        ? "upd.linuxRpm"
        : installKind === "deb"
          ? "upd.linuxDeb"
          : installKind === "arch"
            ? "upd.linuxArch"
            : "upd.linuxScript";

  const pct =
    progress && progress.total && progress.total > 0 && typeof progress.got === "number"
      ? Math.min(100, Math.round((progress.got / progress.total) * 100))
      : null;

  const canAutoInstall = !isRemote && (platform === "windows" || platform === "macos");

  const handleInstallConfirmed = () => {
    if (!newVer) return;
    sendEngineMessage({ type: "update_install", version: newVer });
  };

  const handleSkip = () => {
    if (newVer) {
      try {
        localStorage.setItem("aq_upd_skip", newVer);
      } catch {
        // Figyelmen kívül hagyható
      }
    }
    closeModal();
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup" data-testid="dialog-update">
          <div className="flex items-center justify-between gap-2 mb-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {t("upd.title")}
            </Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <div className="flex flex-col gap-3 text-[12px]">
            {newVer && (
              <div className="font-mono text-ink-muted">
                {t("upd.versions", { cur: engineVersion || "—", ver: newVer })}
              </div>
            )}

            <p className="m-0 text-ink-muted">{t("upd.noNotes")}</p>

            {/* Letöltési / telepítési állapot */}
            {progress?.phase && (
              <div className="p-2.5 rounded-sm border border-border bg-surface-0 font-mono text-[11px] text-ink">
                {progress.phase === "downloading"
                  ? pct !== null
                    ? t("upd.downloading", { pct })
                    : t("upd.downloadingStart")
                  : progress.phase === "verifying"
                    ? t("upd.verifying")
                    : progress.phase === "launching"
                      ? t("upd.launching")
                      : progress.phase === "installing"
                        ? t("upd.installing")
                        : progress.phase === "opened"
                          ? t("upd.opened")
                          : progress.phase}
              </div>
            )}

            {(updateResultError || progress?.error) && (
              <div className="p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink">
                {t("upd.errOther")} ({updateResultError || progress?.error}) — {t("upd.errHint")}
              </div>
            )}

            {platform === "linux" && linuxCmd && (
              <div className="flex flex-col gap-1.5 p-2.5 rounded-sm border border-border bg-surface-0">
                <span className="text-ink-muted">{t(linuxHintKey, { ver: newVer })}</span>
                <div className="flex items-center gap-1.5">
                  <code className="font-mono text-[11px] flex-1 truncate">{linuxCmd}</code>
                  <button
                    type="button"
                    className="aq-btn h-[24px] text-[10px]"
                    onClick={() => {
                      navigator.clipboard?.writeText(linuxCmd).then(() => {
                        setCopiedCmd(true);
                        window.setTimeout(() => setCopiedCmd(false), 2000);
                      }).catch(() => {});
                    }}
                  >
                    {copiedCmd ? <Check size={11} /> : <Copy size={11} />}
                    <span>{copiedCmd ? t("upd.copied") : t("upd.copy")}</span>
                  </button>
                </div>
              </div>
            )}

            <div className="flex flex-wrap items-center justify-end gap-2 aq-actions pt-2 border-t border-border">
              {newVer && (
                <button type="button" className="aq-btn aq-btn-ghost" onClick={handleSkip}>
                  {t("upd.skip")}
                </button>
              )}
              <Dialog.Close className="aq-btn">{t("upd.later")}</Dialog.Close>
              {canAutoInstall ? (
                <button
                  type="button"
                  className="aq-btn aq-btn-primary"
                  onClick={() => setConfirmInstallOpen(true)}
                  data-testid="btn-update-install"
                >
                  <Download size={13} aria-hidden="true" />
                  <span>{t("upd.update")}</span>
                </button>
              ) : (
                <button
                  type="button"
                  className="aq-btn aq-btn-primary"
                  onClick={() => openExternalUrl(releaseUrl)}
                >
                  <ExternalLink size={13} aria-hidden="true" />
                  <span>{t("upd.update")}</span>
                </button>
              )}
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>

      {/* R12: Frissítés telepítése megerősítéssel */}
      <ConfirmDialog
        open={confirmInstallOpen}
        onOpenChange={setConfirmInstallOpen}
        title={t("upd.update")}
        description={t("upd.installing")}
        confirmLabel={t("upd.update")}
        danger={false}
        onConfirm={handleInstallConfirmed}
      />
    </Dialog.Root>
  );
}
