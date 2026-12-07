import { useEffect, useState } from "react";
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
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { usePlayerStore, type PlaylistSummary } from "@/store/playerStore";
import type { SmartPlaylistRules, SmartRuleCondition } from "@/ws/protocol";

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

/**
 * Lejátszási listák és okos listák alnézet (F-054):
 * - Listák CRUD, átnevezés (`playlist_update`), törlés (`ConfirmDialog` R12)
 * - Okos lista szabály-szerkesztő Base UI Dialogban
 * - Lista megnyitása, sorszám fel/le, szám eltávolítása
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

  // Lista részletnézet
  if (currentPlaylist) {
    const isSmart = Boolean(currentPlaylist.smart);
    return (
      <div className="flex flex-col gap-3" data-testid="playlist-detail-view">
        <div className="flex flex-wrap items-center justify-between gap-2 p-2.5 rounded-md border border-border bg-surface-1">
          <div className="flex items-center gap-2 min-w-0">
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px]"
              onClick={closePlaylist}
              data-testid="btn-playlist-back"
            >
              <ArrowLeft size={13} aria-hidden="true" />
              <span>{t("lib.back")}</span>
            </button>
            {isSmart ? (
              <Sparkles size={14} className="text-accent shrink-0" aria-hidden="true" />
            ) : (
              <ListMusic size={14} className="text-ink-muted shrink-0" aria-hidden="true" />
            )}
            <span className="text-[14px] font-semibold text-ink truncate">
              {currentPlaylist.name}
            </span>
            <span className="font-mono text-[11px] text-ink-subtle shrink-0">
              {t("lib.tracks", { n: currentPlaylist.items.length })}
            </span>
          </div>

          <div className="flex items-center gap-1.5">
            <button
              type="button"
              className="aq-btn aq-btn-primary h-[28px] text-[12px]"
              disabled={currentPlaylist.items.length === 0}
              onClick={() => queuePlaySource("playlist", { id: currentPlaylist.id })}
            >
              <Play size={12} aria-hidden="true" />
              <span>{t("lib.play")}</span>
            </button>
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px]"
              disabled={currentPlaylist.items.length === 0}
              onClick={() => queuePlaySource("playlist", { id: currentPlaylist.id, shuffle: true })}
            >
              <Shuffle size={12} aria-hidden="true" />
              <span>{t("lib.shuffle")}</span>
            </button>
            {isSmart && (
              <button
                type="button"
                className="aq-btn h-[28px] text-[12px]"
                onClick={() =>
                  setSmartDialog({
                    mode: "edit",
                    id: currentPlaylist.id,
                    name: currentPlaylist.name,
                    rules: currentPlaylist.rules ?? defaultRules(),
                  })
                }
              >
                <Sliders size={12} aria-hidden="true" />
                <span>{t("lib.editRules")}</span>
              </button>
            )}
          </div>
        </div>

        {isSmart && (
          <div className="text-[12px] text-ink-muted px-1">{t("lib.smartNote")}</div>
        )}

        {currentPlaylist.items.length === 0 ? (
          <div className="py-10 text-center text-[13px] text-ink-muted">{t("lib.noLists")}</div>
        ) : (
          <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
            {currentPlaylist.items.map((item, idx) => (
              <div
                key={`${item.id}-${idx}`}
                className="flex items-center gap-3 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
              >
                <button
                  type="button"
                  className="flex items-center gap-3 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() =>
                    queuePlaySource("playlist", { id: currentPlaylist.id, start: item.id })
                  }
                >
                  <span className="w-6 font-mono text-[11px] text-ink-subtle tabular-nums text-end shrink-0">
                    {idx + 1}
                  </span>
                  <div className="min-w-0 flex-1">
                    <div className="truncate font-medium text-ink">{item.title}</div>
                    {item.artist && (
                      <div className="truncate text-[11px] text-ink-muted">{item.artist}</div>
                    )}
                  </div>
                </button>
                {typeof item.duration === "number" && (
                  <span className="font-mono text-[11px] text-ink-subtle tabular-nums shrink-0">
                    {formatDuration(item.duration)}
                  </span>
                )}
                {!isSmart && (
                  <div className="flex items-center gap-0.5 shrink-0">
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                      disabled={idx === 0}
                      onClick={() => moveInPlaylist(currentPlaylist.id, idx, idx - 1)}
                      aria-label={t("lib.moveUp")}
                    >
                      <ArrowUp size={12} aria-hidden="true" />
                    </button>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                      disabled={idx === currentPlaylist.items.length - 1}
                      onClick={() => moveInPlaylist(currentPlaylist.id, idx, idx + 1)}
                      aria-label={t("lib.moveDown")}
                    >
                      <ArrowDown size={12} aria-hidden="true" />
                    </button>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                      onClick={() => removeFromPlaylist(currentPlaylist.id, idx)}
                      aria-label={t("lib.removeFromList")}
                    >
                      <X size={12} aria-hidden="true" />
                    </button>
                  </div>
                )}
              </div>
            ))}
          </div>
        )}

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

  // Listák áttekintő
  return (
    <div className="flex flex-col gap-3" data-testid="playlists-pane">
      <div className="flex flex-wrap items-center gap-2">
        <button
          type="button"
          className="aq-btn aq-btn-primary h-[30px] text-[12px]"
          onClick={() => setNewListOpen(true)}
          data-testid="btn-playlist-new"
        >
          <Plus size={13} aria-hidden="true" />
          <span>{t("lib.newList")}</span>
        </button>
        <button
          type="button"
          className="aq-btn h-[30px] text-[12px]"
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

      {playlists.length === 0 ? (
        <div className="py-12 text-center text-[13px] text-ink-muted">{t("lib.noLists")}</div>
      ) : (
        <div className="rounded-md border border-border bg-surface-1 overflow-hidden">
          {playlists.map((pl) => {
            const entries: ActionMenuEntry[] = [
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

            return (
              <div
                key={pl.id}
                className="flex items-center gap-3 px-3 py-2.5 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
                data-testid={`playlist-row-${pl.id}`}
              >
                <button
                  type="button"
                  className="flex items-center gap-2.5 min-w-0 flex-1 text-start bg-transparent border-0 p-0 cursor-pointer text-inherit"
                  onClick={() => openPlaylist(pl.id)}
                >
                  {pl.smart ? (
                    <Sparkles size={15} className="text-accent shrink-0" aria-hidden="true" />
                  ) : (
                    <ListMusic size={15} className="text-ink-muted shrink-0" aria-hidden="true" />
                  )}
                  <span className="truncate font-medium text-ink">{pl.name}</span>
                  {typeof pl.count === "number" && (
                    <span className="font-mono text-[11px] text-ink-subtle shrink-0">
                      {t("lib.tracks", { n: pl.count })}
                    </span>
                  )}
                </button>
                <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
              </div>
            );
          })}
        </div>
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
              <button type="submit" className="aq-btn aq-btn-primary" disabled={!name.trim()}>
                {t("lib.save")}
              </button>
            </div>
          </form>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
