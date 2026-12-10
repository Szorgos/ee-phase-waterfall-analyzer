import { useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import {
  ArrowDown,
  ArrowUp,
  Globe,
  Pencil,
  Play,
  Plus,
  Radio,
  Search,
  Square,
  Trash2,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore, type RadioStation } from "@/store/playerStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";

/**
 * Internetes Rádió alnézet (F-056):
 * - Állomások listája, lejátszás/leállítás, élő állapot/codec/bitráta/hiba
 * - Állomás hozzáadása, szerkesztése, sorrend (fel/le), törlése (ConfirmDialog R12)
 * - Opt-in közösségi katalógus (radio-browser.info) hozzájárulási dialógussal (R12) + keresés
 */
export function RadioPane() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const radioItems = usePlayerStore((s) => s.radioItems);
  const radioStatus = usePlayerStore((s) => s.radioStatus);
  const radioCatalog = usePlayerStore((s) => s.radioCatalog);
  const radioSearching = usePlayerStore((s) => s.radioSearching);
  const radioSearchError = usePlayerStore((s) => s.radioSearchError);
  const radioSearchResults = usePlayerStore((s) => s.radioSearchResults);

  const requestRadioList = usePlayerStore((s) => s.requestRadioList);
  const playRadio = usePlayerStore((s) => s.playRadio);
  const stopRadio = usePlayerStore((s) => s.stopRadio);
  const setRadioCatalog = usePlayerStore((s) => s.setRadioCatalog);
  const searchRadio = usePlayerStore((s) => s.searchRadio);
  const addRadioStation = usePlayerStore((s) => s.addRadioStation);
  const updateRadioStation = usePlayerStore((s) => s.updateRadioStation);
  const removeRadioStation = usePlayerStore((s) => s.removeRadioStation);
  const moveRadioStation = usePlayerStore((s) => s.moveRadioStation);
  const showToast = useSystemStore((s) => s.showToast);
  const streaming = useStreamerStore((s) => isStreaming(s.target));

  const [stationModal, setStationModal] = useState<{
    mode: "add" | "edit";
    id?: string;
    name: string;
    url: string;
  } | null>(null);
  const [deleteTarget, setDeleteTarget] = useState<RadioStation | null>(null);
  const [catalogConfirmOpen, setCatalogConfirmOpen] = useState(false);
  const [searchQuery, setSearchQuery] = useState("");
  const [lastSearched, setLastSearched] = useState("");

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (connected) requestRadioList();
  }, [connected, requestRadioList]);

  const activeStationId = radioStatus.station ?? "";
  const activeState = radioStatus.state ?? "";
  const isPlayingRadio =
    Boolean(activeStationId) &&
    (activeState === "playing" || activeState === "connecting" || activeState === "buffering" || activeState === "reconnecting");

  const statusTextFor = (state?: string, err?: string) => {
    if (!state || state === "idle") return null;
    if (state === "error") {
      const errMsg = err ? translate(lang, `lib.r_${err}`) : "";
      return t("lib.rs_error", { e: errMsg || err || "?" });
    }
    return t(`lib.rs_${state}`);
  };

  return (
    <div className="flex flex-col gap-4" data-testid="radio-pane">
      {/* Eszköztár */}
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[30px] text-[12px]"
            onClick={() => setStationModal({ mode: "add", name: "", url: "https://" })}
            data-testid="btn-radio-add"
          >
            <Plus size={13} aria-hidden="true" />
            <span>{t("lib.radioAdd")}</span>
          </button>

          {isPlayingRadio && (
            <button
              type="button"
              className="aq-btn h-[30px] text-[12px]"
              onClick={stopRadio}
              data-testid="btn-radio-stop"
            >
              <Square size={11} aria-hidden="true" />
              <span>{t("lib.radioStop")}</span>
            </button>
          )}
        </div>

        <button
          type="button"
          className={`aq-btn h-[30px] text-[12px] ${radioCatalog ? "aq-btn-active" : ""}`}
          onClick={() => {
            if (radioCatalog) {
              setRadioCatalog(false);
            } else {
              setCatalogConfirmOpen(true);
            }
          }}
          data-testid="btn-radio-catalog-toggle"
        >
          <Globe size={13} aria-hidden="true" />
          <span>{radioCatalog ? t("lib.radioCatalogOff") : t("lib.radioCatalogOn")}</span>
        </button>
      </div>

      {streaming && (
        <div className="rounded-md border border-border bg-surface-1 px-3 py-2 text-[12px] text-ink-muted" role="status" data-testid="radio-streamer-note">
          {t("streamer.radioBlocked")}
        </div>
      )}

      {/* Közösségi katalógus kereső (csak ha opt-in bekapcsolva) */}
      {radioCatalog && (
        <section
          className="rounded-md border border-border bg-surface-1 p-3 flex flex-col gap-2.5"
          data-testid="radio-catalog-search"
        >
          <form
            className="flex items-center gap-2"
            onSubmit={(e) => {
              e.preventDefault();
              if (!searchQuery.trim()) return;
              setLastSearched(searchQuery.trim());
              searchRadio(searchQuery.trim());
            }}
          >
            <input
              type="text"
              className="aq-text-input flex-1"
              value={searchQuery}
              onChange={(e) => setSearchQuery(e.target.value)}
              placeholder={t("lib.radioSearchQ")}
              aria-label={t("lib.radioSearch")}
            />
            <button
              type="submit"
              className="aq-btn aq-btn-primary h-[30px] text-[12px]"
              disabled={radioSearching || !searchQuery.trim()}
            >
              <Search size={13} aria-hidden="true" />
              <span>{radioSearching ? t("lib.radioSearching") : t("lib.radioSearch")}</span>
            </button>
          </form>

          {radioSearchError && (
            <div className="text-[12px] text-danger">
              {t("lib.error", { e: translate(lang, `lib.r_${radioSearchError}`) || radioSearchError })}
            </div>
          )}

          {lastSearched && !radioSearching && !radioSearchError && (
            <div className="flex flex-col gap-1">
              <div className="text-[11px] font-mono text-ink-subtle">
                {t("lib.radioResults", { q: lastSearched })}
              </div>
              {radioSearchResults.length === 0 ? (
                <div className="text-[12px] text-ink-muted py-2">{t("lib.radioNoResults")}</div>
              ) : (
                <div className="max-h-[220px] overflow-y-auto rounded-sm border border-border bg-surface-0">
                  {radioSearchResults.map((hit, idx) => (
                    <div
                      key={`${hit.url}-${idx}`}
                      className="flex items-center justify-between gap-2 px-2.5 py-1.5 border-b border-border last:border-b-0 text-[12px]"
                    >
                      <div className="min-w-0 flex-1">
                        <div className="truncate font-medium text-ink">{hit.name}</div>
                        <div className="truncate font-mono text-[10px] text-ink-muted">
                          {[hit.codec, hit.bitrate ? `${hit.bitrate} kbps` : "", hit.country]
                            .filter(Boolean)
                            .join(" · ")}
                        </div>
                      </div>
                      <button
                        type="button"
                        className="aq-btn h-[26px] text-[11px] shrink-0"
                        onClick={() => {
                          addRadioStation(hit.name, hit.url);
                          showToast(t("lib.radioAdded", { name: hit.name }), "ok");
                        }}
                      >
                        <Plus size={12} aria-hidden="true" />
                        <span>{t("lib.radioAddThis")}</span>
                      </button>
                    </div>
                  ))}
                </div>
              )}
            </div>
          )}
        </section>
      )}

      {/* Mentett állomások listája */}
      {radioItems.length === 0 ? (
        <div className="rounded-md border border-border bg-surface-1 p-6 text-center text-[13px] text-ink-muted flex flex-col items-center gap-2">
          <Radio size={32} className="opacity-40" aria-hidden="true" />
          <p className="m-0 max-w-[520px]">{t("lib.radioEmpty")}</p>
        </div>
      ) : (
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
          {radioItems.map((st, idx) => {
            const isActive = st.id === activeStationId;
            const stText = isActive ? statusTextFor(radioStatus.state, radioStatus.error) : null;
            const streamMeta =
              isActive && (radioStatus.codec || radioStatus.bitrate)
                ? [radioStatus.codec, radioStatus.bitrate ? `${radioStatus.bitrate} kbps` : ""]
                    .filter(Boolean)
                    .join(" · ")
                : null;
            return (
              <div
                key={st.id}
                className={`flex items-center gap-3 px-3 py-2.5 border-b border-border last:border-b-0 text-[12px] ${
                  isActive ? "bg-accent/12" : "hover:bg-surface-2"
                }`}
                data-testid={`radio-row-${st.id}`}
              >
                <button
                  type="button"
                  className={`aq-btn h-7 w-7 p-0 shrink-0 ${isActive && isPlayingRadio ? "aq-btn-primary" : ""}`}
                  onClick={() => (isActive && isPlayingRadio ? stopRadio() : playRadio(st.id))}
                  aria-label={isActive && isPlayingRadio ? t("lib.radioStop") : t("lib.radioPlay")}
                  // Lejátszó-célnál a rádió nem indítható (ezen a gépen szólna); a leállítás megmarad.
                  disabled={streaming && !(isActive && isPlayingRadio)}
                  title={streaming ? t("streamer.radioBlocked") : undefined}
                  data-testid={`radio-play-${st.id}`}
                >
                  {isActive && isPlayingRadio ? (
                    <Square size={11} aria-hidden="true" />
                  ) : (
                    <Play size={12} aria-hidden="true" />
                  )}
                </button>

                <div className="min-w-0 flex-1">
                  <div className="flex items-center gap-2 min-w-0">
                    <span className="truncate font-medium text-ink">{st.name}</span>
                    {stText && (
                      <span
                        className={`px-1.5 py-0.5 rounded-sm font-mono text-[10px] border shrink-0 ${
                          radioStatus.state === "error"
                            ? "border-danger/60 bg-danger/15 text-ink"
                            : "border-accent/60 bg-accent/15 text-ink"
                        }`}
                      >
                        {stText}
                      </span>
                    )}
                    {streamMeta && (
                      <span className="font-mono text-[10px] text-ink-subtle shrink-0">
                        {streamMeta}
                      </span>
                    )}
                  </div>
                  <div className="truncate font-mono text-[11px] text-ink-muted">{st.url}</div>
                </div>

                <div className="flex items-center gap-1 shrink-0">
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    disabled={idx === 0}
                    onClick={() => moveRadioStation(idx, idx - 1)}
                    aria-label={t("lib.moveUp")}
                  >
                    <ArrowUp size={12} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    disabled={idx === radioItems.length - 1}
                    onClick={() => moveRadioStation(idx, idx + 1)}
                    aria-label={t("lib.moveDown")}
                  >
                    <ArrowDown size={12} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    onClick={() =>
                      setStationModal({ mode: "edit", id: st.id, name: st.name, url: st.url })
                    }
                    aria-label={t("lib.radioEditUrl")}
                    title={t("lib.radioEditUrl")}
                  >
                    <Pencil size={12} aria-hidden="true" />
                  </button>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                    onClick={() => setDeleteTarget(st)}
                    aria-label={t("lib.delete")}
                    title={t("lib.delete")}
                  >
                    <Trash2 size={12} aria-hidden="true" />
                  </button>
                </div>
              </div>
            );
          })}
        </div>
      )}

      <p className="m-0 text-[11px] text-ink-subtle">{t("lib.radioNote")}</p>

      {/* Állomás hozzáadás / szerkesztés dialógus */}
      <Dialog.Root open={stationModal !== null} onOpenChange={(o) => !o && setStationModal(null)}>
        <Dialog.Portal>
          <Dialog.Backdrop className="aq-dialog-backdrop" />
          <Dialog.Popup className="aq-dialog-popup">
            <div className="flex items-center justify-between gap-2 mb-3">
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
                {stationModal?.mode === "edit" ? t("lib.radioEditUrl") : t("lib.radioAdd")}
              </Dialog.Title>
              <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
                <X size={14} aria-hidden="true" />
              </Dialog.Close>
            </div>
            {stationModal && (
              <form
                className="flex flex-col gap-3"
                onSubmit={(e) => {
                  e.preventDefault();
                  const name = stationModal.name.trim();
                  const url = stationModal.url.trim();
                  if (!name || !url) return;
                  if (stationModal.mode === "add") {
                    addRadioStation(name, url);
                  } else if (stationModal.id) {
                    updateRadioStation(stationModal.id, { name, url });
                  }
                  setStationModal(null);
                }}
              >
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("lib.radioName")}</span>
                  <input
                    type="text"
                    className="aq-text-input w-full"
                    value={stationModal.name}
                    onChange={(e) =>
                      setStationModal((prev) => (prev ? { ...prev, name: e.target.value } : null))
                    }
                    required
                    autoFocus
                  />
                </label>
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("lib.radioUrl")}</span>
                  <input
                    type="url"
                    className="aq-text-input w-full font-mono"
                    value={stationModal.url}
                    onChange={(e) =>
                      setStationModal((prev) => (prev ? { ...prev, url: e.target.value } : null))
                    }
                    placeholder="https://..."
                    required
                  />
                </label>
                <div className="flex justify-end gap-2 aq-actions pt-2">
                  <Dialog.Close className="aq-btn">{t("lib.cancel")}</Dialog.Close>
                  <button
                    type="submit"
                    className="aq-btn aq-btn-primary"
                    disabled={!stationModal.name.trim() || !stationModal.url.trim()}
                  >
                    {t("lib.save")}
                  </button>
                </div>
              </form>
            )}
          </Dialog.Popup>
        </Dialog.Portal>
      </Dialog.Root>

      {/* R12: Állomás törlés megerősítés */}
      <ConfirmDialog
        open={deleteTarget !== null}
        onOpenChange={(o) => !o && setDeleteTarget(null)}
        title={t("lib.delete")}
        description={deleteTarget ? `${deleteTarget.name} (${deleteTarget.url})` : ""}
        confirmLabel={t("lib.delete")}
        danger
        onConfirm={() => {
          if (deleteTarget) removeRadioStation(deleteTarget.id);
        }}
      />

      {/* R12: Közösségi katalógus adatvédelmi hozzájárulás */}
      <ConfirmDialog
        open={catalogConfirmOpen}
        onOpenChange={setCatalogConfirmOpen}
        title={t("lib.radioCatalogOn")}
        description={t("lib.radioCatalogText")}
        confirmLabel={t("lib.radioCatalogOk")}
        danger={false}
        onConfirm={() => setRadioCatalog(true)}
      />
    </div>
  );
}
