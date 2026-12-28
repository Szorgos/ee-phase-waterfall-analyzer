import { useEffect, useLayoutEffect, useState } from "react";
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
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { radioErrorText, usePlayerStore, type RadioStation, type RadioStatus } from "@/store/playerStore";
import { useRadioBrowse } from "@/store/radioBrowseStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { albumMonogram } from "./AlbumsPane";
import { bitrateText, RadioDiscover } from "./RadioDiscover";
import { useRadioViewStore } from "./radioViewStore";

/** Az állomás jelvényének színe a névből adódik (kilenc tompa szín a stílusban), így ugyanaz az állomás mindig ugyanolyan. */
const BADGE_TONES = 9;

export function stationTone(name: string): number {
  let h = 0;
  for (const ch of name) h = (Math.imul(h, 31) + ch.charCodeAt(0)) >>> 0;
  return h % BADGE_TONES;
}

/** Gépelés közben ennyi betűtől és ennyi szünet után keres magától (a katalógus közösségi szolgáltatás: nem minden betűre). */
export const RADIO_TYPE_MIN = 2;
export const RADIO_TYPE_DELAY_MS = 450;

/** Szól-e (vagy éppen kapcsolódik) valamelyik állomás: ekkor van mit leállítani. */
function radioIsActive(status: RadioStatus): boolean {
  const state = status.state ?? "";
  return (
    Boolean(status.station) &&
    (state === "playing" || state === "connecting" || state === "buffering" || state === "reconnecting")
  );
}

/**
 * A Rádió alnézet eszközei a nézet felső sorában (az elfogadott rajz szerint): „Új állomás”, és amíg szól a rádió,
 * a „Leállítás”. Az állomás ablaka a színpadon nyílik (`radioViewStore`).
 */
export function RadioTools() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const active = usePlayerStore((s) => radioIsActive(s.radioStatus));
  const stopRadio = usePlayerStore((s) => s.stopRadio);
  const openAdd = useRadioViewStore((s) => s.openAdd);
  const t = (key: string) => translate(lang, key);

  return (
    <>
      <button
        type="button"
        className="aq-btn"
        disabled={offline}
        aria-disabled={offline || undefined}
        onClick={openAdd}
        data-testid="btn-radio-add"
      >
        <Plus size={13} aria-hidden="true" />
        <span>{t("lib.radioAdd")}</span>
      </button>
      {active && (
        <button
          type="button"
          className="aq-btn"
          disabled={offline}
          aria-disabled={offline || undefined}
          onClick={stopRadio}
          data-testid="btn-radio-stop"
        >
          <Square size={11} fill="currentColor" aria-hidden="true" />
          <span>{t("lib.radioStop")}</span>
        </button>
      )}
    </>
  );
}

/**
 * Internetes Rádió alnézet (F-056), az elfogadott rajz szerint (zenetar-radio, 2026-12-24):
 * - balra az állomások fala egy kártyában: állomásonként egy csempe (jelvény, sorszám, név, cím, indító gomb); a
 *   szóló állomás csempéje kiemelt, rajta az állapot és az adás adatai. A sorrend, a cím módosítása és a törlés a
 *   csempe „Továbbiak” menüjében van (a törlés megerősítéssel, R12);
 * - jobbra az állomáskereső kártyája: kikapcsolva csak a bekapcsoló gomb (hozzájárulási ablakkal, R12), bekapcsolva
 *   a keresőmező, a találatok és alul a kikapcsolás.
 * Az „Új állomás” és a „Leállítás” a nézet felső sorában áll (`RadioTools`).
 *
 * Ha a motor böngészni is tud (`radio.browse`, 5.5.1), a kereső kártyája helyett két fül van egy kártyában: „Saját
 * állomásaim” (a fenti fal) és „Felfedezés” (`RadioDiscover`). Régebbi motornál (másik gép) a fenti elrendezés marad.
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
  const radioSearchQ = usePlayerStore((s) => s.radioSearchQ);
  const radioSearchedQ = usePlayerStore((s) => s.radioSearchedQ);

  const requestRadioList = usePlayerStore((s) => s.requestRadioList);
  const playRadio = usePlayerStore((s) => s.playRadio);
  const stopRadio = usePlayerStore((s) => s.stopRadio);
  const setRadioCatalog = usePlayerStore((s) => s.setRadioCatalog);
  const searchRadio = usePlayerStore((s) => s.searchRadio);
  const clearRadioSearch = usePlayerStore((s) => s.clearRadioSearch);
  const addRadioStation = usePlayerStore((s) => s.addRadioStation);
  const updateRadioStation = usePlayerStore((s) => s.updateRadioStation);
  const removeRadioStation = usePlayerStore((s) => s.removeRadioStation);
  const moveRadioStation = usePlayerStore((s) => s.moveRadioStation);
  const showToast = useSystemStore((s) => s.showToast);
  const streaming = useStreamerStore((s) => isStreaming(s.target));

  const stationModal = useRadioViewStore((s) => s.stationModal);
  const openAdd = useRadioViewStore((s) => s.openAdd);
  const openEdit = useRadioViewStore((s) => s.openEdit);
  const patchModal = useRadioViewStore((s) => s.patchModal);
  const closeModal = useRadioViewStore((s) => s.closeModal);

  const [deleteTarget, setDeleteTarget] = useState<RadioStation | null>(null);
  const [catalogConfirmOpen, setCatalogConfirmOpen] = useState(false);
  // Visszatéréskor a mező a látható találatok szövegével indul
  const [searchQuery, setSearchQuery] = useState(() => usePlayerStore.getState().radioSearchQ);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Az alnézet megnyitásakor nincs nyitott állomásablak (festés előtt, villanás nélkül)
  useLayoutEffect(() => {
    useRadioViewStore.getState().closeModal();
  }, []);

  useEffect(() => {
    if (connected) requestRadioList();
  }, [connected, requestRadioList]);

  const browse = radioStatus.browse === true;
  // Gépelés közbeni keresés. Egyszerre egy kérés fut: amíg válaszra várunk, nem indul új, utána a mező akkori szövege megy.
  const typed = searchQuery.trim();
  useEffect(() => {
    if (!radioCatalog || !connected || browse) return;
    if (!typed) {
      if (usePlayerStore.getState().radioSearchQ) clearRadioSearch();
      return;
    }
    if (radioSearching || typed.length < RADIO_TYPE_MIN || typed === radioSearchQ) return;
    const timer = setTimeout(() => searchRadio(typed), RADIO_TYPE_DELAY_MS);
    return () => clearTimeout(timer);
  }, [typed, radioCatalog, connected, browse, radioSearching, radioSearchQ, searchRadio, clearRadioSearch]);

  const chosen = useRadioBrowse((s) => s.view);
  const setView = useRadioBrowse((s) => s.setView);
  const view = chosen ?? (radioItems.length === 0 ? "discover" : "own");

  const activeStationId = radioStatus.station ?? "";
  const isPlayingRadio = radioIsActive(radioStatus);

  const statusTextFor = (state?: string, err?: string) => {
    if (!state || state === "idle") return null;
    if (state === "error") {
      return t("lib.rs_error", { e: radioErrorText(lang, err) });
    }
    return t(`lib.rs_${state}`);
  };

  return (
    <div className="aq-zt-ket aq-zt-radio" data-testid="radio-pane" data-browse={browse ? "true" : undefined}>
      {/* Az állomások fala; böngészni tudó motornál fölötte a két fül */}
      <div className="aq-zt-kartya aq-zt-rfal">
        {browse && (
          <div className="aq-rf-fej">
            <div className="aq-seg" role="group" aria-label={t("lib.radio")}>
              {(["own", "discover"] as const).map((v) => (
                <button key={v} type="button" aria-pressed={view === v} data-active={view === v ? "true" : "false"} onClick={() => setView(v)} data-testid={`radio-view-${v}`}>
                  {t(v === "own" ? "radio.own" : "radio.discover")}
                  {v === "own" && radioItems.length > 0 && <small className="aq-lib-count">{radioItems.length}</small>}
                </button>
              ))}
            </div>
          </div>
        )}
        {browse && view === "discover" ? (
          <RadioDiscover onEnableCatalog={() => setCatalogConfirmOpen(true)} />
        ) : (
          <>
            <div className="aq-zt-rfal-gorg">
              {streaming && (
                <div className="aq-zt-rjegyzet" role="status" data-testid="radio-streamer-note">
                  {t("streamer.radioBlocked")}
                </div>
              )}

              {radioItems.length === 0 ? (
                <div className="aq-zt-rures">
                  <Radio size={32} aria-hidden="true" />
                  <p>{t("lib.radioEmpty")}</p>
                  <button type="button" className="aq-btn aq-btn-primary" onClick={openAdd}>
                    <Plus size={13} aria-hidden="true" />
                    <span>{t("lib.radioAdd")}</span>
                  </button>
                </div>
              ) : (
                <div className="aq-zt-allomasok">
                  {radioItems.map((st, idx) => {
                    const isActive = st.id === activeStationId;
                    const on = isActive && isPlayingRadio;
                    const stText = isActive ? statusTextFor(radioStatus.state, radioStatus.error) : null;
                    const streamMeta =
                      isActive && (radioStatus.codec || radioStatus.bitrate)
                        ? [radioStatus.codec, bitrateText(radioStatus.codec, radioStatus.bitrate)]
                            .filter(Boolean)
                            .join(" · ")
                        : null;
                    const entries: ActionMenuEntry[] = [
                      {
                        id: "up",
                        label: t("lib.moveUp"),
                        icon: <ArrowUp size={13} />,
                        disabled: idx === 0,
                        onSelect: () => moveRadioStation(idx, idx - 1),
                      },
                      {
                        id: "down",
                        label: t("lib.moveDown"),
                        icon: <ArrowDown size={13} />,
                        disabled: idx === radioItems.length - 1,
                        onSelect: () => moveRadioStation(idx, idx + 1),
                      },
                      {
                        id: "edit",
                        label: t("lib.radioEditUrl"),
                        icon: <Pencil size={13} />,
                        separatorBefore: true,
                        onSelect: () => openEdit(st),
                      },
                      {
                        id: "delete",
                        label: t("lib.delete"),
                        icon: <Trash2 size={13} />,
                        danger: true,
                        onSelect: () => setDeleteTarget(st),
                      },
                    ];
                    return (
                      <div
                        key={st.id}
                        className="aq-zt-allomas"
                        data-on={on ? "true" : undefined}
                        data-testid={`radio-row-${st.id}`}
                      >
                        <div className="aq-zt-allomas-fent">
                          {/* A jelvény dísz: a betűjel a stílusból jelenik meg, a név alatta áll */}
                          <span
                            className="aq-zt-jelveny"
                            aria-hidden="true"
                            data-tone={stationTone(st.name)}
                            data-jel={albumMonogram(st.name)}
                          />
                          <div className="aq-zt-allomas-allapot">
                            {stText && (
                              <span className="aq-zt-jelzo" data-state={radioStatus.state === "error" ? "error" : "on"}>
                                {stText}
                              </span>
                            )}
                            {streamMeta && <span className="aq-zt-allomas-adat">{streamMeta}</span>}
                          </div>
                          <span className="aq-zt-allomas-hely">{idx + 1}</span>
                          <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
                        </div>
                        <div className="aq-zt-allomas-nev" title={st.name}>
                          {st.name}
                        </div>
                        <div className="aq-zt-allomas-url" title={st.url}>
                          {st.url}
                        </div>
                        <button
                          type="button"
                          className={`aq-btn aq-zt-indit ${on ? "aq-btn-primary" : ""}`}
                          onClick={() => (on ? stopRadio() : playRadio(st.id))}
                          aria-label={on ? t("lib.radioStop") : t("lib.radioPlay")}
                          // Lejátszó-célnál a rádió nem indítható (ezen a gépen szólna); a leállítás megmarad.
                          disabled={streaming && !on}
                          title={streaming ? t("streamer.radioBlocked") : undefined}
                          data-testid={`radio-play-${st.id}`}
                        >
                          {on ? (
                            <Square size={12} fill="currentColor" aria-hidden="true" />
                          ) : (
                            <Play size={14} fill="currentColor" aria-hidden="true" />
                          )}
                        </button>
                      </div>
                    );
                  })}
                </div>
              )}
            </div>
            <p className="aq-zt-labjegyzet">{t("lib.radioNote")}</p>
          </>
        )}
      </div>

      {/* Az állomáskereső kártyája (közösségi katalógus; csak hozzájárulás után keres) */}
      {!browse && (
        <section className="aq-zt-kartya aq-zt-rkereso" aria-label={t("lib.radioSearch")}>
          {radioCatalog ? (
            <>
              <div className="aq-zt-rkereso-torzs" data-testid="radio-catalog-search">
                <form
                  className="aq-zt-rkereso-urlap"
                  onSubmit={(e) => {
                    e.preventDefault();
                    if (typed) searchRadio(typed);
                  }}
                >
                  <label className="aq-zt-kereso">
                    <Search size={14} aria-hidden="true" />
                    <input
                      type="text"
                      value={searchQuery}
                      onChange={(e) => setSearchQuery(e.target.value)}
                      placeholder={t("lib.radioSearchQ")}
                      aria-label={t("lib.radioSearch")}
                    />
                  </label>
                  <ReasonButton type="submit" className="aq-btn" reason={!typed ? t("why.valueEmpty") : null}>
                    {radioSearching ? t("lib.radioSearching") : t("lib.radioSearch")}
                  </ReasonButton>
                </form>

                {radioSearchError && (
                  <div className="aq-zt-rkereso-hiba" role="alert">
                    {t("lib.error", { e: radioErrorText(lang, radioSearchError) })}
                  </div>
                )}

                {radioSearchedQ && !radioSearchError && (
                  <>
                    <div className="aq-zt-talalat-cim">{t("lib.radioResults", { q: radioSearchedQ })}</div>
                    {radioSearchResults.length === 0 ? (
                      <div className="aq-zt-talalat-nincs" role="status">{t("lib.radioNoResults")}</div>
                    ) : (
                      <div className="aq-zt-talalatok" aria-busy={radioSearching || undefined}>
                        {radioSearchResults.map((hit, idx) => (
                          <div key={`${hit.url}-${idx}`} className="aq-zt-talalat">
                            <div className="aq-zt-talalat-szoveg">
                              <b title={hit.name}>{hit.name}</b>
                              <small>
                                {[hit.codec, bitrateText(hit.codec, hit.bitrate), hit.country]
                                  .filter(Boolean)
                                  .join(" · ")}
                              </small>
                            </div>
                            <button
                              type="button"
                              className="aq-btn aq-zt-kisgomb"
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
                  </>
                )}
              </div>
              <div className="aq-zt-rkereso-lab">
                <button
                  type="button"
                  className="aq-btn aq-btn-ghost"
                  onClick={() => setRadioCatalog(false)}
                  data-testid="btn-radio-catalog-toggle"
                >
                  <Globe size={13} aria-hidden="true" />
                  <span>{t("lib.radioCatalogOff")}</span>
                </button>
              </div>
            </>
          ) : (
            <div className="aq-zt-rkereso-ki">
              <Globe size={28} aria-hidden="true" />
              <button
                type="button"
                className="aq-btn"
                onClick={() => setCatalogConfirmOpen(true)}
                data-testid="btn-radio-catalog-toggle"
              >
                <span>{t("lib.radioCatalogOn")}</span>
              </button>
            </div>
          )}
        </section>
      )}

      {/* Állomás hozzáadás / szerkesztés dialógus */}
      <Dialog.Root open={stationModal !== null} onOpenChange={(o) => !o && closeModal()}>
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
                  closeModal();
                }}
              >
                <label className="flex flex-col gap-1 text-[12px]">
                  <span className="text-ink-muted">{t("lib.radioName")}</span>
                  <input
                    type="text"
                    className="aq-text-input w-full"
                    value={stationModal.name}
                    onChange={(e) => patchModal({ name: e.target.value })}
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
                    onChange={(e) => patchModal({ url: e.target.value })}
                    placeholder="https://..."
                    required
                  />
                </label>
                <div className="flex justify-end gap-2 aq-actions pt-2">
                  <Dialog.Close className="aq-btn">{t("lib.cancel")}</Dialog.Close>
                  <ReasonButton
                    type="submit"
                    className="aq-btn aq-btn-primary"
                    reason={stationModal.name.trim() && stationModal.url.trim() ? null : t("why.station")}
                  >
                    {t("lib.save")}
                  </ReasonButton>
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
