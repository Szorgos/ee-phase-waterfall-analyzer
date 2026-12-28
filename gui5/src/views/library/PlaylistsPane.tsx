import { memo, useEffect, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import {
  ArrowDown,
  ArrowLeft,
  ArrowUp,
  ListMusic,
  Pencil,
  Play,
  Plus,
  Shuffle,
  Sliders,
  Sparkles,
  Trash2,
  X,
} from "lucide-react";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { formatDuration } from "@/components/PlayerBar";
import { PromptDialog } from "@/components/PromptDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore, type PlaylistSummary, type QueueItem } from "@/store/playerStore";
import type { SmartPlaylistRules, SmartRuleCondition } from "@/ws/protocol";
import { LongList, rowAttrs, type RowSlot } from "./LongList";

/** A számtábla sorának magassága (px), a zenetar.css szerint (.aq-zt-tsor). */
const ROW_H = 40;

const TEXT_FIELDS = ["artist", "album", "title", "genre"] as const;
const NUM_FIELDS = ["year", "duration", "plays"] as const;
const DATE_FIELDS = ["added", "lastPlayed"] as const;
const ALL_FIELDS = [...TEXT_FIELDS, ...NUM_FIELDS, ...DATE_FIELDS] as const;

const TEXT_OPS = ["contains", "notContains", "is", "isNot", "startsWith"] as const;
const NUM_OPS = ["eq", "ne", "gt", "ge", "lt", "le"] as const;
const DATE_OPS = ["inLast", "notInLast", "never"] as const;

const SORT_OPTIONS = [
  "added",
  "lastPlayed",
  "plays",
  "year",
  "artist",
  "album",
  "title",
  "duration",
  "random",
] as const;

function opsForField(field: SmartRuleCondition["field"]): readonly SmartRuleCondition["op"][] {
  if ((TEXT_FIELDS as readonly string[]).includes(field)) return TEXT_OPS;
  if ((NUM_FIELDS as readonly string[]).includes(field)) return NUM_OPS;
  return DATE_OPS;
}

function defaultRules(): SmartPlaylistRules {
  return {
    match: "all",
    sort: "added",
    desc: true,
    limit: 50,
    conditions: [{ field: "artist", op: "contains", value: "" }],
  };
}

/** A megnyitott lista egy sora. Saját elem, hogy görgetéskor csak az újonnan látható sorok rajzolódjanak. */
const TrackRow = memo(function TrackRow({
  item,
  lang,
  playlistId,
  playing,
  editable,
  onPlay,
  onMove,
  onRemove,
  ...slot
}: RowSlot & {
  item: Pick<QueueItem, "id" | "title" | "artist" | "duration">;
  lang: LangCode;
  playlistId: string;
  playing: boolean;
  editable: boolean;
  onPlay: (source: "playlist", opts: { id: string; start: string }) => void;
  onMove: (playlistId: string, from: number, to: number) => void;
  onRemove: (playlistId: string, index: number) => void;
}) {
  const t = (key: string) => translate(lang, key);
  const idx = slot.index;
  return (
    <div className="aq-zt-szam aq-zt-tsor aq-zt-ramutato" data-playing={playing ? "true" : undefined} {...rowAttrs(slot)}>
      <button
        type="button"
        className="aq-zt-szam-fo"
        aria-current={playing ? "true" : undefined}
        onClick={() => onPlay("playlist", { id: playlistId, start: item.id })}
      >
        <span className="aq-zt-szam-n">{idx + 1}</span>
        <span className="aq-zt-tcim">{item.title}</span>
        <span className="aq-zt-teloado">{item.artist ?? ""}</span>
      </button>
      {editable && (
        <div className="aq-zt-muv aq-zt-rejtett">
          <button
            type="button"
            className="aq-btn"
            data-muv="up"
            disabled={idx === 0}
            onClick={() => onMove(playlistId, idx, idx - 1)}
            aria-label={t("lib.moveUp")}
            title={t("lib.moveUp")}
          >
            <ArrowUp size={12} aria-hidden="true" />
            <span aria-hidden="true">{t("lib.moveUp")}</span>
          </button>
          <button
            type="button"
            className="aq-btn"
            data-muv="down"
            disabled={idx === slot.size - 1}
            onClick={() => onMove(playlistId, idx, idx + 1)}
            aria-label={t("lib.moveDown")}
            title={t("lib.moveDown")}
          >
            <ArrowDown size={12} aria-hidden="true" />
            <span aria-hidden="true">{t("lib.moveDown")}</span>
          </button>
          <button
            type="button"
            className="aq-btn"
            data-muv="remove"
            onClick={() => onRemove(playlistId, idx)}
            aria-label={t("lib.removeFromList")}
            title={t("lib.removeFromList")}
          >
            <X size={12} aria-hidden="true" />
            <span aria-hidden="true">{t("lib.removeFromList")}</span>
          </button>
        </div>
      )}
      <span className="aq-zt-szam-hossz">
        {typeof item.duration === "number" ? formatDuration(item.duration) : ""}
      </span>
    </div>
  );
});

/**
 * Lejátszási listák és okos listák alnézet (F-054), az elfogadott rajz szerint (zenetar-listak, 2026-12-24):
 * - balra a listák polca egy kártyában: fent az okos listák csempéi, alattuk a saját listák sorai (a „Továbbiak”
 *   menüben: lejátszás, keverve, átnevezés `playlist_update`-tel, törlés megerősítéssel, R12), alul az „Új lista” és
 *   az „Új okos lista”;
 * - jobbra a megnyitott lista kártyája: név, darabszám, a telt „Lejátszás”, „Keverve” (okos listánál „Szabályok”),
 *   és a számok táblázata. A saját lista sorainál a „Feljebb”, „Lejjebb”, „Törlés a listából” rámutatásra és
 *   billentyűzet-fókuszra jelenik meg. Amíg nincs megnyitott lista, a polc a teljes szélességet kapja.
 * - Az okos lista szabály-szerkesztője Base UI Dialogban nyílik (a tartalma változatlan).
 */
export function PlaylistsPane() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const playlists = usePlayerStore((s) => s.playlists);
  const currentPlaylist = usePlayerStore((s) => s.currentPlaylist);
  const requestPlaylists = usePlayerStore((s) => s.requestPlaylists);
  const openPlaylist = usePlayerStore((s) => s.openPlaylist);
  const closePlaylist = usePlayerStore((s) => s.closePlaylist);
  const createPlaylist = usePlayerStore((s) => s.createPlaylist);
  const updatePlaylist = usePlayerStore((s) => s.updatePlaylist);
  const deletePlaylist = usePlayerStore((s) => s.deletePlaylist);
  const removeFromPlaylist = usePlayerStore((s) => s.removeFromPlaylist);
  const moveInPlaylist = usePlayerStore((s) => s.moveInPlaylist);
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  // A szóló szám kiemelése a megnyitott listában, ugyanúgy, mint az album kártyáján
  const playingTrackId = usePlayerStore((s) =>
    s.media.available && s.queueIndex >= 0 ? (s.queueItems[s.queueIndex]?.id ?? null) : null
  );

  const [newListOpen, setNewListOpen] = useState(false);
  const [renameTarget, setRenameTarget] = useState<PlaylistSummary | null>(null);
  const [deleteTarget, setDeleteTarget] = useState<PlaylistSummary | null>(null);
  const [smartDialog, setSmartDialog] = useState<{
    mode: "create" | "edit";
    id?: string;
    name: string;
    rules: SmartPlaylistRules;
  } | null>(null);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (connected) requestPlaylists();
  }, [connected, requestPlaylists]);

  const handleSaveSmart = (name: string, rules: SmartPlaylistRules) => {
    if (!smartDialog) return;
    const cleaned: SmartPlaylistRules = {
      match: rules.match === "any" ? "any" : "all",
      sort: rules.sort || "added",
      desc: Boolean(rules.desc),
      limit: Math.max(0, Math.floor(Number(rules.limit) || 0)),
      conditions: rules.conditions.map((c) => {
        if (c.op === "never") {
          return { field: c.field, op: c.op };
        }
        const isNum =
          (NUM_FIELDS as readonly string[]).includes(c.field) ||
          (DATE_FIELDS as readonly string[]).includes(c.field);
        return {
          field: c.field,
          op: c.op,
          value: isNum ? Number(c.value ?? 0) : String(c.value ?? ""),
        };
      }),
    };
    if (smartDialog.mode === "create") {
      createPlaylist({ name, rules: cleaned });
    } else if (smartDialog.id) {
      updatePlaylist(smartDialog.id, { name, rules: cleaned });
    }
    setSmartDialog(null);
  };

  const menuFor = (pl: PlaylistSummary): ActionMenuEntry[] => [
    {
      id: "play",
      label: t("lib.play"),
      icon: <Play size={13} />,
      onSelect: () => queuePlaySource("playlist", { id: pl.id }),
    },
    {
      id: "shuffle",
      label: t("lib.shuffle"),
      icon: <Shuffle size={13} />,
      onSelect: () => queuePlaySource("playlist", { id: pl.id, shuffle: true }),
    },
    {
      id: "rename",
      label: t("lib.rename"),
      icon: <Pencil size={13} />,
      separatorBefore: true,
      onSelect: () => setRenameTarget(pl),
    },
    {
      id: "delete",
      label: t("lib.delete"),
      icon: <Trash2 size={13} />,
      danger: true,
      onSelect: () => setDeleteTarget(pl),
    },
  ];

  const smartLists = playlists.filter((pl) => pl.smart);
  const ownLists = playlists.filter((pl) => !pl.smart);
  const openId = currentPlaylist?.id ?? null;
  const isSmart = Boolean(currentPlaylist?.smart);

  return (
    <div className="aq-zt-ket aq-zt-listak" data-open={currentPlaylist ? "true" : "false"}>
      {/* A listák polca: fent az okos listák csempéi, alattuk a saját listák, alul az új lista gombjai */}
      <div className="aq-zt-kartya aq-zt-polc" data-testid="playlists-pane">
        <div className="aq-zt-polc-gorg">
          {playlists.length === 0 ? (
            <p className="aq-zt-ures">{t("lib.noLists")}</p>
          ) : (
            <>
              {smartLists.length > 0 && (
                <div className="aq-zt-okosak">
                  {smartLists.map((pl) => (
                    <div
                      key={pl.id}
                      className="aq-zt-okos aq-zt-ramutato"
                      data-selected={openId === pl.id ? "true" : undefined}
                      data-testid={`playlist-row-${pl.id}`}
                    >
                      <button
                        type="button"
                        className="aq-zt-okos-fo"
                        aria-current={openId === pl.id ? "true" : undefined}
                        title={pl.name}
                        onClick={() => openPlaylist(pl.id)}
                      >
                        <span className="aq-zt-okos-jel" aria-hidden="true">
                          <Sparkles size={14} />
                        </span>
                        <span className="aq-zt-okos-nev">{pl.name}</span>
                        {typeof pl.count === "number" && (
                          <span className="aq-zt-okos-db">{t("lib.tracks", { n: pl.count })}</span>
                        )}
                      </button>
                      <span className="aq-zt-okos-menu aq-zt-rejtett">
                        <ActionMenu ariaLabel={t("lib.more")} entries={menuFor(pl)} />
                      </span>
                    </div>
                  ))}
                </div>
              )}
              {ownLists.length > 0 && (
                <div className="aq-zt-lsorok">
                  {ownLists.map((pl) => (
                    <div
                      key={pl.id}
                      className="aq-zt-lsor aq-zt-ramutato"
                      data-selected={openId === pl.id ? "true" : undefined}
                      data-testid={`playlist-row-${pl.id}`}
                    >
                      <button
                        type="button"
                        className="aq-zt-lsor-fo"
                        aria-current={openId === pl.id ? "true" : undefined}
                        title={pl.name}
                        onClick={() => openPlaylist(pl.id)}
                      >
                        <span className="aq-zt-lsor-jel" aria-hidden="true">
                          <ListMusic size={14} />
                        </span>
                        <span className="aq-zt-lsor-nev">{pl.name}</span>
                        {typeof pl.count === "number" && (
                          <span className="aq-zt-lsor-db">{t("lib.tracks", { n: pl.count })}</span>
                        )}
                      </button>
                      <span className="aq-zt-rejtett">
                        <ActionMenu ariaLabel={t("lib.more")} entries={menuFor(pl)} />
                      </span>
                    </div>
                  ))}
                </div>
              )}
            </>
          )}
        </div>
        <div className="aq-zt-polc-lab">
          {/* Nézetenként egy telt gomb: amíg nincs lista, az „Új lista” az; megnyitott listánál a „Lejátszás” */}
          <button
            type="button"
            className={`aq-btn ${playlists.length === 0 ? "aq-btn-primary" : ""}`}
            onClick={() => setNewListOpen(true)}
            data-testid="btn-playlist-new"
          >
            <Plus size={13} aria-hidden="true" />
            <span>{t("lib.newList")}</span>
          </button>
          <button
            type="button"
            className="aq-btn"
            onClick={() =>
              setSmartDialog({
                mode: "create",
                name: "",
                rules: defaultRules(),
              })
            }
            data-testid="btn-playlist-new-smart"
          >
            <Sparkles size={13} aria-hidden="true" />
            <span>{t("lib.newSmart")}</span>
          </button>
        </div>
      </div>

      {/* A megnyitott lista kártyája */}
      {currentPlaylist && (
        <section className="aq-zt-kartya aq-zt-ltabla" data-testid="playlist-detail-view" aria-label={currentPlaylist.name}>
          <div className="aq-zt-album-fej">
            <button
              type="button"
              className="aq-btn aq-btn-ghost aq-zt-vissza"
              onClick={closePlaylist}
              data-testid="btn-playlist-back"
            >
              <ArrowLeft size={13} aria-hidden="true" />
              <span>{t("lib.back")}</span>
            </button>
          </div>

          <div className="aq-zt-lfej">
            <span className="aq-zt-lembl" aria-hidden="true">
              {isSmart ? <Sparkles size={30} /> : <ListMusic size={30} />}
            </span>
            <div className="aq-zt-lfej-szoveg">
              <h2>{currentPlaylist.name}</h2>
              <div>{t("lib.tracks", { n: currentPlaylist.items.length })}</div>
            </div>
            <div className="aq-zt-lfej-gombok">
              <ReasonButton
                className="aq-btn aq-btn-primary aq-zt-lejatszas"
                reason={currentPlaylist.items.length === 0 ? t("why.listEmpty") : null}
                onClick={() => queuePlaySource("playlist", { id: currentPlaylist.id })}
              >
                <Play size={13} aria-hidden="true" />
                <span>{t("lib.play")}</span>
              </ReasonButton>
              <ReasonButton
                className="aq-btn"
                reason={currentPlaylist.items.length === 0 ? t("why.listEmpty") : null}
                onClick={() => queuePlaySource("playlist", { id: currentPlaylist.id, shuffle: true })}
              >
                <Shuffle size={13} aria-hidden="true" />
                <span>{t("lib.shuffle")}</span>
              </ReasonButton>
              {isSmart && (
                <button
                  type="button"
                  className="aq-btn"
                  onClick={() =>
                    setSmartDialog({
                      mode: "edit",
                      id: currentPlaylist.id,
                      name: currentPlaylist.name,
                      rules: currentPlaylist.rules ?? defaultRules(),
                    })
                  }
                >
                  <Sliders size={13} aria-hidden="true" />
                  <span>{t("lib.editRules")}</span>
                </button>
              )}
            </div>
          </div>

          {isSmart && <p className="aq-zt-okos-megj">{t("lib.smartNote")}</p>}

          {currentPlaylist.items.length === 0 ? (
            <p className="aq-zt-ures">{t("lib.noLists")}</p>
          ) : (
            <>
              {/* Oszlopfejléc: csak a szemnek; a sorok gombok, a saját szövegükkel */}
              <div className="aq-zt-tfej" aria-hidden="true">
                <span className="aq-zt-tfej-fo">
                  <span>#</span>
                  <span>{t("lib.s_title")}</span>
                  <span>{t("lib.s_artist")}</span>
                </span>
                {!isSmart && <span className="aq-zt-muv" />}
                <span className="aq-zt-szam-hossz">{t("lib.s_duration")}</span>
              </div>
              <LongList key={currentPlaylist.id} className="aq-zt-tabla aq-zt-hosszu" items={currentPlaylist.items} rowHeight={ROW_H}>
                {(item, slot) => (
                  <TrackRow
                    key={`${item.id}-${slot.index}`}
                    {...slot}
                    item={item}
                    lang={lang}
                    playlistId={currentPlaylist.id}
                    playing={item.id === playingTrackId}
                    editable={!isSmart}
                    onPlay={queuePlaySource}
                    onMove={moveInPlaylist}
                    onRemove={removeFromPlaylist}
                  />
                )}
              </LongList>
            </>
          )}
        </section>
      )}

      <PromptDialog
        open={newListOpen}
        onOpenChange={setNewListOpen}
        title={t("lib.newList")}
        description={t("lib.listName")}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => createPlaylist({ name })}
      />

      <PromptDialog
        open={renameTarget !== null}
        onOpenChange={(o) => !o && setRenameTarget(null)}
        title={t("lib.rename")}
        description={t("lib.listName")}
        initialValue={renameTarget?.name ?? ""}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => {
          if (renameTarget) updatePlaylist(renameTarget.id, { name });
        }}
      />

      {/* R12: Lista törlése megerősítéssel */}
      <ConfirmDialog
        open={deleteTarget !== null}
        onOpenChange={(o) => !o && setDeleteTarget(null)}
        title={t("lib.delete")}
        description={t("lib.deleteConfirm", { name: deleteTarget?.name ?? "" })}
        confirmLabel={t("lib.delete")}
        danger
        onConfirm={() => {
          if (deleteTarget) deletePlaylist(deleteTarget.id);
        }}
      />

      {smartDialog && (
        <SmartPlaylistDialog
          open
          initialName={smartDialog.name}
          initialRules={smartDialog.rules}
          onClose={() => setSmartDialog(null)}
          onSave={handleSaveSmart}
        />
      )}
    </div>
  );
}

function SmartPlaylistDialog({
  open,
  initialName,
  initialRules,
  onClose,
  onSave,
}: {
  open: boolean;
  initialName: string;
  initialRules: SmartPlaylistRules;
  onClose: () => void;
  onSave: (name: string, rules: SmartPlaylistRules) => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string) => translate(lang, key);

  const [name, setName] = useState(initialName);
  const [match, setMatch] = useState<"all" | "any">(initialRules.match ?? "all");
  const [sort, setSort] = useState(initialRules.sort ?? "added");
  const [desc, setDesc] = useState(Boolean(initialRules.desc ?? true));
  const [limit, setLimit] = useState(initialRules.limit ?? 50);
  const [conditions, setConditions] = useState<SmartRuleCondition[]>(
    initialRules.conditions.length > 0
      ? initialRules.conditions
      : [{ field: "artist", op: "contains", value: "" }]
  );

  const updateCond = (idx: number, patch: Partial<SmartRuleCondition>) => {
    setConditions((prev) =>
      prev.map((c, i) => {
        if (i !== idx) return c;
        const next = { ...c, ...patch };
        if (patch.field && patch.field !== c.field) {
          const allowed = opsForField(patch.field);
          if (!allowed.includes(next.op)) {
            next.op = allowed[0] ?? "contains";
          }
        }
        return next;
      })
    );
  };

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && onClose()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup aq-dialog-popup-wide">
          <div className="flex items-center justify-between gap-2 mb-3">
            <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">
              {t("lib.smartEditor")}
            </Dialog.Title>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          <form
            className="flex flex-col gap-3"
            onSubmit={(e) => {
              e.preventDefault();
              if (!name.trim()) return;
              onSave(name.trim(), { match, sort, desc, limit, conditions });
            }}
          >
            <div className="grid grid-cols-1 sm:grid-cols-2 gap-3">
              <label className="flex flex-col gap-1 text-[12px]">
                <span className="text-ink-muted">{t("lib.name")}</span>
                <input
                  type="text"
                  className="aq-text-input w-full"
                  value={name}
                  onChange={(e) => setName(e.target.value)}
                  required
                />
              </label>

              <label className="flex flex-col gap-1 text-[12px]">
                <span className="text-ink-muted">{t("lib.match")}</span>
                <select
                  className="aq-select w-full"
                  value={match}
                  onChange={(e) => setMatch(e.target.value === "any" ? "any" : "all")}
                >
                  <option value="all">{t("lib.matchAll")}</option>
                  <option value="any">{t("lib.matchAny")}</option>
                </select>
              </label>
            </div>

            <div className="flex flex-col gap-2">
              {conditions.map((cond, idx) => {
                const ops = opsForField(cond.field);
                const isDate = (DATE_FIELDS as readonly string[]).includes(cond.field);
                const isNum = (NUM_FIELDS as readonly string[]).includes(cond.field);
                const hideValue = cond.op === "never";
                return (
                  <div key={idx} className="flex flex-wrap items-center gap-2">
                    <select
                      className="aq-select flex-1 min-w-[120px]"
                      value={cond.field}
                      onChange={(e) =>
                        updateCond(idx, { field: e.target.value as SmartRuleCondition["field"] })
                      }
                    >
                      {ALL_FIELDS.map((f) => (
                        <option key={f} value={f}>
                          {t(`lib.f_${f}`)}
                        </option>
                      ))}
                    </select>

                    <select
                      className="aq-select flex-1 min-w-[120px]"
                      value={cond.op}
                      onChange={(e) =>
                        updateCond(idx, { op: e.target.value as SmartRuleCondition["op"] })
                      }
                    >
                      {ops.map((op) => (
                        <option key={op} value={op}>
                          {t(`lib.o_${op}`)}
                        </option>
                      ))}
                    </select>

                    {!hideValue && (
                      <div className="flex items-center gap-1 flex-1 min-w-[120px]">
                        <input
                          type={isNum || isDate ? "number" : "text"}
                          className={isNum || isDate ? "aq-num-input w-full" : "aq-text-input w-full"}
                          value={String(cond.value ?? "")}
                          onChange={(e) => updateCond(idx, { value: e.target.value })}
                        />
                        {isDate && <span className="text-[11px] text-ink-muted">{t("lib.days")}</span>}
                      </div>
                    )}

                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost h-7 w-7 p-0"
                      disabled={conditions.length <= 1}
                      onClick={() => setConditions((prev) => prev.filter((_, i) => i !== idx))}
                      aria-label={t("lib.remove")}
                    >
                      <X size={13} aria-hidden="true" />
                    </button>
                  </div>
                );
              })}

              <button
                type="button"
                className="aq-btn h-[28px] text-[12px] w-fit"
                onClick={() =>
                  setConditions((prev) => [...prev, { field: "artist", op: "contains", value: "" }])
                }
              >
                {t("lib.addCondition")}
              </button>
            </div>

            <div className="grid grid-cols-1 sm:grid-cols-3 gap-3 pt-2 border-t border-border">
              <label className="flex flex-col gap-1 text-[12px]">
                <span className="text-ink-muted">{t("lib.sort")}</span>
                <select
                  className="aq-select w-full"
                  value={sort}
                  onChange={(e) => setSort(e.target.value as SmartPlaylistRules["sort"])}
                >
                  {SORT_OPTIONS.map((s) => (
                    <option key={s} value={s}>
                      {t(`lib.s_${s}`)}
                    </option>
                  ))}
                </select>
              </label>

              <label className="flex flex-col gap-1 text-[12px]">
                <span className="text-ink-muted">{t("lib.limit")}</span>
                <input
                  type="number"
                  min={0}
                  max={5000}
                  className="aq-num-input w-full"
                  value={limit}
                  onChange={(e) => setLimit(Number(e.target.value) || 0)}
                />
              </label>

              <label className="flex items-center gap-2 text-[12px] pt-5 cursor-pointer">
                <input
                  type="checkbox"
                  checked={desc}
                  onChange={(e) => setDesc(e.target.checked)}
                />
                <span>{t("lib.desc")}</span>
              </label>
            </div>

            <div className="flex justify-end gap-2 aq-actions pt-2">
              <Dialog.Close className="aq-btn">{t("lib.cancel")}</Dialog.Close>
              <ReasonButton type="submit" className="aq-btn aq-btn-primary" reason={!name.trim() ? t("why.nameEmpty") : null}>
                {t("lib.save")}
              </ReasonButton>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
