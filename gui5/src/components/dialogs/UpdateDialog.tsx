import { Fragment, useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { Check, Copy, Download, ExternalLink, X } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import {
  UPD_AUTO_DELAY_MS,
  UPD_PAGE,
  buildReleaseNoteGroups,
  currentVersion,
  isNewer,
  ownReleaseUrl,
  runAutoUpdateCheck,
  skipVersion,
  useUpdateStore,
} from "@/utils/updateCheck";
import { openExternalUrl } from "@/ws/nativeBridge";
import { sendEngineMessage } from "@/ws/session";

// A motor fázisai (windows/engine/updater.hpp, macos/app/mac_updater.hpp), amíg a frissítés tart
const PHASE_KEYS: Record<string, string> = {
  download: "upd.downloadingStart",
  verify: "upd.verifying",
  launch: "upd.launching",
  installing: "upd.installing",
  open: "upd.opening",
  opened: "upd.opened",
};

const ERROR_KEYS: Record<string, string> = {
  download: "upd.errDownload",
  checksum: "upd.errChecksum",
  uac: "upd.errUac",
  launch: "upd.errLaunch",
  open: "upd.errOpen",
  busy: "upd.errBusy",
};

/**
 * Frissítés dialógus (F-083). Itt indul a napi automatikus keresés is, mert az ablak mindig fel van csatolva.
 * - R12: A `update_install` kizárólag AlertDialog megerősítés után küldhető el.
 * - F-022: Távoli gépnél letiltva.
 */
export function UpdateDialog() {
  const lang = useAppStore((s) => s.lang);
  const engineVersion = useAppStore((s) => s.engineVersion);
  const activeTargetId = useAppStore((s) => s.activeTargetId);

  const activeModal = useSystemStore((s) => s.activeModal);
  const openModal = useSystemStore((s) => s.openModal);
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

  // A felület saját keresésének eredménye csak a helyi gépre vonatkozik; a motor 6 óránként néz, ezért ez frissebb lehet
  const checked = useUpdateStore((s) => s.latest);
  const popupPending = useUpdateStore((s) => s.popupPending);
  const rawNotes = useUpdateStore((s) => s.notes);
  const notesTag = useUpdateStore((s) => s.notesTag);
  const current = currentVersion(engineVersion);
  const own = !isRemote && checked && isNewer(checked.ver, current) ? checked : null;
  const newVer =
    own && (!avail?.ver || isNewer(own.ver, avail.ver)) ? own.ver : avail?.ver || progress?.version || "";
  const releaseUrl = (own?.ver === newVer && own.url) || ownReleaseUrl(avail?.url) || UPD_PAGE;
  const matchingNotes = !isRemote && own && own.ver === newVer && notesTag === own.tag ? rawNotes : null;
  const noteGroups = matchingNotes ? buildReleaseNoteGroups(matchingNotes, current, newVer, lang) : [];
  const hiddenNotes = noteGroups.reduce((sum, g) => sum + g.hidden, 0);

  const job = progress && (!progress.version || progress.version === newVer) ? progress : undefined;
  const errorCode = job?.phase === "error" ? job.error || "other" : updateResultError;
  const running = Boolean(job?.phase && PHASE_KEYS[job.phase]);
  // Sikertelen telepítés után a gomb a kiadás oldalát nyitja meg (kézi letöltés); a „már fut” nem hiba
  const installFailed = Boolean(errorCode) && errorCode !== "busy";

  useEffect(() => {
    const timer = window.setTimeout(() => void runAutoUpdateCheck(), UPD_AUTO_DELAY_MS);
    return () => window.clearTimeout(timer);
  }, []);

  // Más nyitott ablak fölé nem ugrik fel: megvárja, amíg az bezárul
  useEffect(() => {
    if (!popupPending || (activeModal !== null && activeModal !== "update")) return;
    useUpdateStore.setState({ popupPending: false });
    if (activeModal === null && !isRemote) openModal("update");
  }, [popupPending, activeModal, isRemote, openModal]);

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
    job && job.total && job.total > 0 && typeof job.got === "number"
      ? Math.min(100, Math.round((job.got / job.total) * 100))
      : null;
  const statusText = !running
    ? ""
    : job?.phase === "download" && pct !== null
      ? t("upd.downloading", { pct })
      : t(PHASE_KEYS[job!.phase!]!);

  const canAutoInstall =
    !isRemote && !installFailed && Boolean(newVer) && (platform === "windows" || platform === "macos");

  const handleInstallConfirmed = () => {
    if (!newVer) return;
    sendEngineMessage({ type: "update_install", version: newVer });
  };

  const handleSkip = () => {
    if (newVer) skipVersion(newVer);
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

            {noteGroups.length > 0 ? (
              <ul
                className="m-0 pl-5 max-h-[55vh] overflow-y-auto flex flex-col gap-1.5 text-[12px] text-ink leading-[1.45]"
                data-testid="update-notes"
              >
                {noteGroups.map((g) => (
                  <Fragment key={g.version}>
                    {noteGroups.length > 1 && (
                      <li className="list-none -ml-5 mt-1.5 first:mt-0 font-semibold font-mono text-[11px] text-ink-muted">
                        {g.version}
                      </li>
                    )}
                    {g.notes.map((line, idx) => (
                      <li key={`${g.version}-${idx}`}>{line}</li>
                    ))}
                  </Fragment>
                ))}
                {hiddenNotes > 0 && (
                  <li className="list-none -ml-5 mt-1 text-ink-muted" data-testid="update-notes-more">
                    {t("upd.more", { n: hiddenNotes })}
                  </li>
                )}
              </ul>
            ) : (
              <p className="m-0 text-ink-muted">{t("upd.noNotes")}</p>
            )}

            {/* Letöltési / telepítési állapot */}
            {statusText && (
              <div
                className="p-2.5 rounded-sm border border-border bg-surface-0 font-mono text-[11px] text-ink"
                data-testid="update-status"
              >
                {statusText}
              </div>
            )}

            {errorCode && (
              <div
                className="p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink"
                data-testid="update-error"
              >
                {t(ERROR_KEYS[errorCode] ?? "upd.errOther")} {installFailed && t("upd.errHint")}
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
                  disabled={running}
                  aria-disabled={running || undefined}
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
                  data-testid="btn-update-page"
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
        // macOS-en a motor csak letölti és megnyitja a lemezképet, a telepítést a felhasználó végzi
        description={t(platform === "macos" ? "upd.confirmMac" : "upd.confirm", { ver: newVer })}
        confirmLabel={t("upd.update")}
        danger={false}
        onConfirm={handleInstallConfirmed}
      />
    </Dialog.Root>
  );
}
