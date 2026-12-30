import { useEffect, useRef, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import {
  AlertTriangle,
  ArrowUp,
  Clipboard,
  FileAudio,
  Folder,
  FolderOpen,
  FolderPlus,
  Network,
  RefreshCw,
  Trash2,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { ReasonButton } from "@/components/ReasonButton";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { libraryErrorText } from "@/utils/libraryErrors";
import { normalizeLibraryRootPath } from "@/utils/libraryRootPath";
import {
  hasNativeAudioFilePicker,
  hasNativeFolderPicker,
  pickNativeAudioFile,
  pickNativeFolder,
} from "@/ws/nativeBridge";

function dirnameOf(filePath: string): string {
  const idx = Math.max(filePath.lastIndexOf("/"), filePath.lastIndexOf("\\"));
  return idx > 0 ? filePath.slice(0, idx) : filePath;
}

function rootsEqual(a: readonly string[], b: readonly string[]): boolean {
  return a.length === b.length && a.every((v, i) => v === b[i]);
}

/**
 * Zenei mappák (Library Roots) és motor-oldali mappatallózó dialógus (F-058, F-059).
 * - Base UI Dialog (R11)
 * - Gyökérmappa törlés AlertDialog megerősítéssel (R12)
 * - Távoli nem-admin korlátozás (F-022)
 */
export function LibraryRootsDialog() {
  const lang = useAppStore((s) => s.lang);
  const activeTargetId = useAppStore((s) => s.activeTargetId);
  const admin = useDspStore((s) => s.admin);

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const lastStatus = useSystemStore((s) => s.lastStatus);

  const libraryInfo = usePlayerStore((s) => s.libraryInfo);
  const browsePath = usePlayerStore((s) => s.browsePath);
  const browseFolders = usePlayerStore((s) => s.browseFolders);
  const browseLoading = usePlayerStore((s) => s.browseLoading);
  const browseError = usePlayerStore((s) => s.browseError);

  const saveLibraryRoots = usePlayerStore((s) => s.saveLibraryRoots);
  const rescanLibrary = usePlayerStore((s) => s.rescanLibrary);
  const browseServerPath = usePlayerStore((s) => s.browseServerPath);

  const [draftRoots, setDraftRoots] = useState<string[]>([]);
  const [newPath, setNewPath] = useState("");
  const [removeTarget, setRemoveTarget] = useState<string | null>(null);
  const [serverBrowserOpen, setServerBrowserOpen] = useState(false);
  const [networkHintOpen, setNetworkHintOpen] = useState(false);
  const [confirmCloseOpen, setConfirmCloseOpen] = useState(false);
  const pathInputRef = useRef<HTMLInputElement | null>(null);
  const wasOpenRef = useRef(false);
  const syncedRootsRef = useRef<string[]>(libraryInfo.roots);

  const open = activeModal === "libraryRoots";
  const isRemoteNonAdmin = activeTargetId !== "local" && !admin;
  const platform = lastStatus?.platform ?? "";

  useEffect(() => {
    if (!open) {
      wasOpenRef.current = false;
      return;
    }
    if (!wasOpenRef.current) {
      wasOpenRef.current = true;
      syncedRootsRef.current = libraryInfo.roots;
      setDraftRoots(libraryInfo.roots);
      setNewPath("");
      setServerBrowserOpen(false);
      setNetworkHintOpen(false);
      setConfirmCloseOpen(false);
      return;
    }
    // Nyitott ablak közben érkező motorüzenet: csak akkor frissítünk, ha a tartalom tényleg más és nincs el nem mentett változás
    if (
      !rootsEqual(libraryInfo.roots, syncedRootsRef.current) &&
      rootsEqual(draftRoots, syncedRootsRef.current) &&
      newPath.trim() === ""
    ) {
      syncedRootsRef.current = libraryInfo.roots;
      setDraftRoots(libraryInfo.roots);
    }
  }, [open, libraryInfo.roots, draftRoots, newPath]);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const normalizedInput = normalizeLibraryRootPath(newPath, platform);
  const inputError =
    !normalizedInput.ok && normalizedInput.error === "uncShareMissing"
      ? t("library.errUncShareMissing")
      : null;

  const hasPendingNewRoot = normalizedInput.ok && !draftRoots.includes(normalizedInput.path);
  const hasUnsavedChanges =
    !isRemoteNonAdmin &&
    (!rootsEqual(draftRoots, libraryInfo.roots) || hasPendingNewRoot);

  const placeholderText =
    platform === "windows"
      ? t("library.addPathPlaceholderWin")
      : platform === "macos"
        ? t("library.addPathPlaceholderMac")
        : t("library.addPathPlaceholderLinux");

  const addRootPath = (raw: string) => {
    const res = normalizeLibraryRootPath(raw, platform);
    if (!res.ok) return;
    setDraftRoots((prev) => (prev.includes(res.path) ? prev : [...prev, res.path]));
    setNewPath("");
  };

  const handleSave = () => {
    if (inputError) {
      // Hibás beírt útvonal (pl. csak gépnév): nem zárjuk be az ablakot, a mező fókuszt kap
      pathInputRef.current?.focus();
      return;
    }
    const nextRoots =
      normalizedInput.ok && !draftRoots.includes(normalizedInput.path)
        ? [...draftRoots, normalizedInput.path]
        : draftRoots;
    // A „Mentve” üzenet a motor válaszára jelenik meg (playerStore: library / library_error)
    saveLibraryRoots(nextRoots);
    closeModal();
  };

  const requestClose = () => {
    if (hasUnsavedChanges) {
      setConfirmCloseOpen(true);
      return;
    }
    closeModal();
  };

  const handleNetworkButton = () => {
    setNetworkHintOpen(true);
    pathInputRef.current?.focus();
  };

  const handleNativeFolder = async () => {
    const p = await pickNativeFolder();
    if (p) addRootPath(p);
  };

  const handleNativeFile = async () => {
    const p = await pickNativeAudioFile();
    if (p) addRootPath(dirnameOf(p));
  };

  const handlePaste = async () => {
    try {
      const txt = await navigator.clipboard?.readText();
      if (txt?.trim()) setNewPath(txt.trim());
    } catch {
      // Vágólap nem elérhető
    }
  };

  const openServerBrowse = () => {
    setServerBrowserOpen(true);
    browseServerPath("");
  };

  const goParentBrowse = () => {
    if (!browsePath) return;
    const trimmed = browsePath.replace(/[\\/]+$/, "");
    const idx = Math.max(trimmed.lastIndexOf("/"), trimmed.lastIndexOf("\\"));
    const parent = idx > 0 ? trimmed.slice(0, idx) : idx === 0 ? "/" : "";
    browseServerPath(parent);
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && requestClose()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide"
          data-testid="dialog-library-roots"
        >
          <div className="flex items-center justify-between gap-2 mb-2">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {t("library.modalTitle")}
            </Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <Dialog.Description className="m-0 text-[12px] text-ink-muted mb-3">
            {t("library.desc")}
          </Dialog.Description>

          {/* Statisztika és hibaösszesítő */}
          <div className="flex flex-wrap items-center justify-between gap-2 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[12px] mb-3">
            <span className="font-mono text-ink">
              {libraryInfo.scanning
                ? t("library.scanning", { scanned: libraryInfo.scanned })
                : t("library.stat", {
                    tracks: libraryInfo.tracks,
                    albums: libraryInfo.albums,
                    folders: libraryInfo.folders,
                  })}
              {!libraryInfo.scanning && libraryInfo.videos ? ` · ${t("lib.films", { n: libraryInfo.videos })}` : ""}
            </span>
            <ReasonButton
              className="aq-btn h-[26px] text-[11px]"
              reason={isRemoteNonAdmin ? t("why.readOnly") : libraryInfo.scanning ? t("why.scanning") : null}
              onClick={rescanLibrary}
              data-testid="btn-library-rescan"
            >
              <RefreshCw size={12} aria-hidden="true" />
              <span>{t("library.btnRescan")}</span>
            </ReasonButton>
          </div>

          {libraryInfo.errors.length > 0 && (
            <div className="mb-3 p-2.5 rounded-sm border border-warn/60 bg-warn/10 text-[12px] flex flex-col gap-1">
              {libraryInfo.errors.map((err, idx) => (
                <div key={idx} className="flex items-center gap-2 text-ink" data-testid={`library-root-error-${idx}`}>
                  <AlertTriangle size={13} className="text-warn shrink-0" aria-hidden="true" />
                  <span className="font-mono truncate">{err.path}</span>
                  <span className="text-ink-muted">— {libraryErrorText(err.error, t)}</span>
                </div>
              ))}
            </div>
          )}

          {isRemoteNonAdmin && (
            <div className="mb-3 p-2.5 rounded-sm border border-border bg-surface-2 text-[12px] text-ink-muted">
              {t("ao.adminRequired")}
            </div>
          )}

          {/* Szerver-oldali mappatallózó nézet (F-059) */}
          {serverBrowserOpen ? (
            <div className="flex flex-col gap-2.5 border border-border rounded-md p-3 bg-surface-0 mb-3">
              <div className="flex items-center justify-between gap-2">
                <div className="flex items-center gap-2 min-w-0">
                  <ReasonButton
                    className="aq-btn h-[26px] text-[11px]"
                    reason={!browsePath ? t("why.atRoot") : browseLoading ? t("why.busy") : null}
                    onClick={goParentBrowse}
                  >
                    <ArrowUp size={12} aria-hidden="true" />
                    <span>{t("library.browseUp")}</span>
                  </ReasonButton>
                  <span className="font-mono text-[11px] text-ink truncate">
                    {browsePath || "/"}
                  </span>
                </div>
                <div className="flex items-center gap-1.5 shrink-0">
                  <ReasonButton
                    className="aq-btn aq-btn-primary h-[26px] text-[11px]"
                    reason={!browsePath ? t("why.pickFolder") : null}
                    onClick={() => {
                      addRootPath(browsePath);
                      setServerBrowserOpen(false);
                    }}
                  >
                    {t("library.browseSelect")}
                  </ReasonButton>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-[26px] text-[11px]"
                    onClick={() => setServerBrowserOpen(false)}
                  >
                    {t("lib.cancel")}
                  </button>
                </div>
              </div>

              {browseError && (
                <div className="text-[12px] text-danger">{libraryErrorText(browseError, t)}</div>
              )}

              <div className="max-h-[220px] overflow-y-auto flex flex-col gap-0.5">
                {browseLoading ? (
                  <div className="py-4 text-center text-[12px] text-ink-muted">{t("lib.loading")}</div>
                ) : browseFolders.length === 0 ? (
                  <div className="py-4 text-center text-[12px] text-ink-muted">
                    {t("library.noSubfolders")}
                  </div>
                ) : (
                  browseFolders.map((entry) => (
                    <button
                      key={entry.path}
                      type="button"
                      className="flex items-center gap-2 px-2 py-1.5 rounded-sm hover:bg-surface-2 text-start text-[12px] bg-transparent border-0 text-ink cursor-pointer"
                      onClick={() => browseServerPath(entry.path)}
                    >
                      <Folder size={14} className="text-accent shrink-0" aria-hidden="true" />
                      <span className="truncate">{entry.name}</span>
                    </button>
                  ))
                )}
              </div>
            </div>
          ) : (
            <>
              {/* Aktuális gyökérmappák */}
              <div className="max-h-[200px] overflow-y-auto rounded-md border border-border bg-surface-0 mb-3">
                {draftRoots.length === 0 ? (
                  <div className="p-4 text-center text-[12px] text-ink-muted">
                    {t("library.emptyList")}
                  </div>
                ) : (
                  draftRoots.map((root) => (
                    <div
                      key={root}
                      className="flex items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 text-[12px]"
                    >
                      <div className="flex items-center gap-2 min-w-0">
                        <FolderOpen size={14} className="text-accent shrink-0" aria-hidden="true" />
                        <span className="font-mono truncate text-ink">{root}</span>
                      </div>
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost h-6 w-6 p-0 shrink-0"
                        disabled={isRemoteNonAdmin}
                        onClick={() => setRemoveTarget(root)}
                        aria-label={t("library.remove")}
                        title={t("library.remove")}
                      >
                        <Trash2 size={12} aria-hidden="true" />
                      </button>
                    </div>
                  ))
                )}
              </div>

              {/* Hozzáadás sor + tallózó gombok */}
              <div className="flex flex-col gap-2 mb-3">
                <div className="flex items-center gap-1.5">
                  <input
                    ref={pathInputRef}
                    type="text"
                    className="aq-text-input flex-1 font-mono text-[12px]"
                    value={newPath}
                    disabled={isRemoteNonAdmin}
                    aria-invalid={inputError ? "true" : undefined}
                    onChange={(e) => setNewPath(e.target.value)}
                    placeholder={placeholderText}
                    onKeyDown={(e) => {
                      if (e.key === "Enter") {
                        e.preventDefault();
                        addRootPath(newPath);
                      }
                    }}
                  />
                  <button
                    type="button"
                    className="aq-btn h-[30px] text-[12px]"
                    disabled={isRemoteNonAdmin}
                    onClick={handlePaste}
                    title={t("library.btnPasteTitle")}
                  >
                    <Clipboard size={12} aria-hidden="true" />
                    <span>{t("library.btnPaste")}</span>
                  </button>
                  <ReasonButton
                    className="aq-btn aq-btn-primary h-[30px] text-[12px]"
                    reason={
                      isRemoteNonAdmin
                        ? t("mcal.err.unauthorized")
                        : inputError
                          ? inputError
                          : !normalizedInput.ok
                            ? t("why.folder")
                            : null
                    }
                    onClick={() => addRootPath(newPath)}
                  >
                    <FolderPlus size={12} aria-hidden="true" />
                    <span>{t("library.btnAdd")}</span>
                  </ReasonButton>
                </div>

                {inputError && (
                  <div
                    role="alert"
                    className="text-[12px] text-danger-text"
                    data-testid="library-path-error"
                  >
                    {inputError}
                  </div>
                )}

                {networkHintOpen && (
                  <div
                    className="p-2.5 rounded-md border border-border bg-surface-0 text-[12px] text-ink-muted flex flex-col gap-1"
                    data-testid="library-network-hint"
                  >
                    {platform === "windows" ? (
                      <>
                        <div>
                          {t("library.netHintWinPrefix")}{" "}
                          <code className="font-mono text-ink">{t("library.netExampleWin")}</code>
                        </div>
                        <div className="text-[11px] text-ink-subtle">{t("library.netHintWinLogin")}</div>
                      </>
                    ) : platform === "macos" ? (
                      <div>
                        {t("library.netHintMacPrefix")}{" "}
                        <code className="font-mono text-ink">/Volumes/…</code>
                      </div>
                    ) : (
                      <div>
                        {t("library.netHintLinuxPrefix")}{" "}
                        <code className="font-mono text-ink">/run/media/…</code>,{" "}
                        <code className="font-mono text-ink">/mnt/…</code>
                      </div>
                    )}
                  </div>
                )}

                <div className="flex flex-wrap items-center gap-2">
                  {hasNativeFolderPicker() && (
                    <button
                      type="button"
                      className="aq-btn h-[28px] text-[12px]"
                      disabled={isRemoteNonAdmin}
                      onClick={handleNativeFolder}
                      title={t("library.btnBrowseFolderTitle")}
                    >
                      <FolderOpen size={12} aria-hidden="true" />
                      <span>{t("library.btnBrowseFolder")}</span>
                    </button>
                  )}
                  {hasNativeAudioFilePicker() && (
                    <button
                      type="button"
                      className="aq-btn h-[28px] text-[12px]"
                      disabled={isRemoteNonAdmin}
                      onClick={handleNativeFile}
                      title={t("library.btnBrowseFilesTitle")}
                    >
                      <FileAudio size={12} aria-hidden="true" />
                      <span>{t("library.btnBrowseFiles")}</span>
                    </button>
                  )}
                  <button
                    type="button"
                    className="aq-btn h-[28px] text-[12px]"
                    disabled={isRemoteNonAdmin}
                    onClick={openServerBrowse}
                    title={t("library.browseBtnTitle")}
                    data-testid="btn-library-server-browse"
                  >
                    <Folder size={12} aria-hidden="true" />
                    <span>{t("library.browseBtn")}</span>
                  </button>
                  <button
                    type="button"
                    className="aq-btn h-[28px] text-[12px]"
                    disabled={isRemoteNonAdmin}
                    aria-expanded={networkHintOpen}
                    onClick={handleNetworkButton}
                    data-testid="btn-library-network-folder"
                  >
                    <Network size={12} aria-hidden="true" />
                    <span>{t("library.btnNetwork")}</span>
                  </button>
                </div>
              </div>

              <p className="m-0 text-[11px] text-ink-subtle mb-3">
                {t("library.defaultNote")} {t("library.nasHint")}
              </p>
            </>
          )}

          <div className="flex items-center justify-between gap-2 aq-actions pt-2 border-t border-border">
            <div className="min-w-0">
              {hasUnsavedChanges && (
                <span
                  className="inline-flex items-center gap-1.5 text-[12px] font-medium text-warn-text"
                  data-testid="library-unsaved-badge"
                >
                  <AlertTriangle size={12} aria-hidden="true" />
                  <span>{t("library.unsavedChanges")}</span>
                </span>
              )}
            </div>
            <div className="flex items-center gap-2 shrink-0">
              <Dialog.Close className="aq-btn">{t("lib.cancel")}</Dialog.Close>
              <button
                type="button"
                className="aq-btn aq-btn-primary"
                disabled={isRemoteNonAdmin}
                onClick={handleSave}
                data-testid="btn-library-roots-save"
              >
                {t("library.btnSave")}
              </button>
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>

      {/* R12: Gyökérmappa törlés megerősítés */}
      <ConfirmDialog
        open={removeTarget !== null}
        onOpenChange={(o) => !o && setRemoveTarget(null)}
        title={t("library.remove")}
        description={removeTarget ?? ""}
        confirmLabel={t("library.remove")}
        danger
        onConfirm={() => {
          if (removeTarget) {
            setDraftRoots((prev) => prev.filter((r) => r !== removeTarget));
          }
        }}
      />

      {/* El nem mentett változások bezáráskori rákérdezése */}
      <ConfirmDialog
        open={confirmCloseOpen}
        onOpenChange={setConfirmCloseOpen}
        title={t("library.unsavedTitle")}
        description={t("library.unsavedDesc")}
        confirmLabel={t("library.btnSave")}
        cancelLabel={t("library.unsavedDiscard")}
        danger={false}
        onConfirm={handleSave}
        onCancel={() => {
          closeModal();
        }}
      />
    </Dialog.Root>
  );
}
