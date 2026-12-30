import { memo, useCallback, useEffect, useMemo, useRef, useState, type KeyboardEvent, type PointerEvent as ReactPointerEvent } from "react";
import { ArrowDown, ArrowLeft, ArrowUp, GripVertical, ListMusic, Music, Pencil, Play, Plus, Shuffle, Sliders, Sparkles, Trash2, TriangleAlert } from "lucide-react";
import { ActionMenu, contextMenuProps, type ActionMenuEntry } from "@/components/ActionMenu";
import { formatDuration } from "@/components/PlayerBar";
import { ReasonButton } from "@/components/ReasonButton";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { isMissing, listRows, moveListItems, onPhone, removeListItems, undoListChange, type ListRow } from "@/store/playlistEdit";
import { usePlayerStore, type PlaylistDetail, type QueueItem } from "@/store/playerStore";
import { filmLeftText } from "@/utils/filmLeft";
import { LibraryThumb } from "./FolderFilms";
import { menuTargets, SelectBox, SelectionBar, targetEntries, useMenuCtx, useSelection, type Selection } from "./libraryMenu";
import { LongList, rowAttrs, type RowAction, type RowSlot } from "./LongList";

/** A számtábla sorának magassága (px), a zenetar.css szerint (.aq-zt-tsor), és a sorok közti réssel együtt. */
const ROW_H = 40;
const PITCH = ROW_H + 1;
/** Ennyi képpontnál rövidebb mozdulat még nem áthúzás. */
const DRAG_START = 4;
/** A lista szélétől ennyire kezd áthúzás közben görgetni. */
const EDGE = 36;

/** „3 óra 48 perc”, „12 perc”; percre kerekítve. */
export function lengthText(lang: LangCode, seconds: number): string {
  const min = Math.max(1, Math.round(seconds / 60));
  const h = Math.floor(min / 60), m = min % 60;
  return h > 0 ? translate(lang, "lib.durHM", { h, m }) : translate(lang, "lib.durM", { m });
}

/** A lista összegzése: elemek, számok és filmek, összes idő („legalább”, ha van ismeretlen hosszú). */
export function listSummary(lang: LangCode, items: readonly QueueItem[]): string {
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const films = items.filter((i) => i.kind === "video").length, tracks = items.length - films;
  const count = films === 0
    ? t("lib.tracks", { n: tracks })
    : [t("lib.items", { n: items.length }), [tracks > 0 && t("lib.tracks", { n: tracks }), t("lib.films", { n: films })].filter(Boolean).join(", ")].join(" · ");
  const sum = items.reduce((a, i) => a + (i.duration || 0), 0);
  if (sum <= 0) return count;
  // A hiányzó fájl lejátszáskor kimarad: az ismeretlen hossza nem teszi bizonytalanná az összeget
  const known = items.every((i) => (i.duration ?? 0) > 0 || i.available === false);
  return `${count} · ${known ? lengthText(lang, sum) : t("lib.atLeast", { t: lengthText(lang, sum) })}`;
}

interface RowActions {
  play: (row: ListRow) => void;
  grab: (e: ReactPointerEvent, index: number) => void;
}

/** A megnyitott lista egy sora. Saját elem, hogy görgetéskor csak az újonnan látható sorok rajzolódjanak. */
const ItemRow = memo(function ItemRow({ item, row, lang, playing, editable, selection, dragged, scanning, actions, ...slot }: RowSlot & {
  item: QueueItem;
  row: ListRow;
  lang: LangCode;
  playing: boolean;
  editable: boolean;
  selection: Selection;
  dragged: boolean;
  /** Bejárás közben a zenetár hiányos lehet: ilyenkor egyik fájlról sem állítjuk, hogy nincs meg */
  scanning: boolean;
  actions: RowActions;
}) {
  const t = (key: string) => translate(lang, key);
  const ctx = useMenuCtx();
  const idx = slot.index;
  const missing = !scanning && isMissing(item);
  const away = item.available === false && onPhone(item);
  const film = row.kind === "video";
  const entries = (): ActionMenuEntry[] => {
    const many = menuTargets(selection, row) as ListRow[];
    const live = many.filter((r) => r.live), one = many.length === 1;
    const at = one ? [idx] : null;
    return [
      ...(live.length > 0
        ? targetEntries(live, ctx, { play: one ? () => actions.play(row) : undefined, listLabel: t("lib.addToOther"), onSelect: editable && one ? () => selection.toggle(row) : undefined })
        : []),
      ...(editable
        ? [
            ...(at
              ? [
                  { id: "up", label: t("lib.moveUp"), icon: <ArrowUp size={13} />, hint: "Alt ↑", separatorBefore: live.length > 0, disabled: idx === 0, onSelect: () => moveListItems(at, idx - 1) },
                  { id: "down", label: t("lib.moveDown"), icon: <ArrowDown size={13} />, hint: "Alt ↓", disabled: idx === slot.size - 1, onSelect: () => moveListItems(at, idx + 2) },
                ]
              : []),
            { id: "remove", label: t("lib.removeFromList"), icon: <Trash2 size={13} />, hint: "Del", danger: true, separatorBefore: true, onSelect: () => removeListItems(at ?? selection.indices()) },
          ]
        : []),
    ];
  };
  const artist = missing
    ? t("lib.missing")
    : away
      ? t("lib.onPhone")
    : film
      ? [t("lib.film"), item.position && item.duration ? filmLeftText(lang, item.duration, item.position) : ""].filter(Boolean).join(" · ")
      : item.artist ?? "";
  return (
    <div
      className={`aq-zt-szam aq-zt-tsor aq-zt-esor${editable ? " aq-zt-jelolheto" : ""}`}
      data-playing={playing ? "true" : undefined}
      data-picked={selection.has(row) || undefined}
      data-missing={missing || undefined}
      data-dragged={dragged || undefined}
      {...contextMenuProps(t("lib.more"), entries)}
      {...rowAttrs(slot)}
    >
      {/* A fogó az egéré és az érintésé; billentyűről az Alt + nyíl és a menü ugyanezt tudja */}
      {editable && (
        <span className="aq-zt-fogo" aria-hidden="true" onPointerDown={(e) => actions.grab(e, idx)}>
          <GripVertical size={15} />
        </span>
      )}
      <button
        type="button"
        className="aq-zt-szam-fo"
        aria-current={playing ? "true" : undefined}
        aria-disabled={missing || away || undefined}
        aria-keyshortcuts={editable ? "Alt+ArrowUp Alt+ArrowDown Delete" : undefined}
        onClick={(e) => { if (!(editable && selection.click(e, row)) && !missing && !away) actions.play(row); }}
      >
        <span className="aq-zt-szam-n">{idx + 1}</span>
        <span className="aq-zt-ejel" aria-hidden="true">
          {missing ? <TriangleAlert size={14} /> : film ? <LibraryThumb id={item.id} /> : <Music size={14} />}
        </span>
        <span className="aq-zt-tcim">{item.title}</span>
        <span className="aq-zt-teloado">{artist}</span>
      </button>
      {editable && <SelectBox selection={selection} target={row} />}
      <span className="aq-zt-szam-hossz">{item.duration ? formatDuration(item.duration) : ""}</span>
      <ActionMenu ariaLabel={t("lib.more")} entries={entries} />
    </div>
  );
});

interface Drag {
  indices: number[];
  /** Ide kerülnek: ez elé a (mozgatás előtti) sorszám elé */
  before: number;
  title: string;
  x: number;
  y: number;
  line: number;
}

/**
 * A megnyitott lista kártyája (elfogadott rajz: filmek-listak-580, 2026-12-30). A saját lista mindig szerkeszthető, külön
 * szerkesztő mód nélkül: áthúzás a fogónál, kijelölés, törlés visszavonással, hozzáadás a mellette nyíló sávból.
 * Az okos lista tartalmát a szabályai adják, ott a „Szabályok” gomb áll.
 */
export function PlaylistEditor({ list, playingId, adding, onAdd, onRename, onDelete, onRules }: {
  list: PlaylistDetail;
  playingId: string | null;
  adding: boolean;
  onAdd: () => void;
  onRename: () => void;
  onDelete: () => void;
  onRules: () => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const queuePlaySource = usePlayerStore((s) => s.queuePlaySource);
  const closePlaylist = usePlayerStore((s) => s.closePlaylist);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const { id, items } = list;
  const smart = Boolean(list.smart);
  const empty = items.length === 0;

  const rows = useMemo(() => listRows(items), [items]);
  const selection = useSelection(`list:${id}`, rows);
  // Bejárás közben a zenetár még hiányos lehet: akkor nem mondjuk, hogy a fájl hiányzik
  const missing = useMemo(() => (list.scanning ? [] : items.flatMap((it, i) => (isMissing(it) ? [i] : []))), [items, list.scanning]);
  const [askMissing, setAskMissing] = useState(false);

  /* ---- Áthúzás ---- */
  const area = useRef<HTMLDivElement | null>(null);
  const [drag, setDrag] = useState<Drag | null>(null);
  const stop = useRef<(() => void) | null>(null);
  useEffect(() => () => stop.current?.(), []);
  // A lista cseréje közben elengedett elem rossz helyre kerülne
  useEffect(() => { stop.current?.(); }, [items]);

  const pickedRef = useRef(selection);
  pickedRef.current = selection;
  const grab = useCallback((e: ReactPointerEvent, index: number) => {
    if (e.button !== 0 || !area.current) return;
    e.preventDefault();
    stop.current?.();
    const box = area.current, scroller = box.querySelector<HTMLElement>(".aq-zt-tabla")!;
    const sel = pickedRef.current;
    const indices = sel.has(rows[index]!) ? sel.indices() : [index];
    const from = { x: e.clientX, y: e.clientY };
    let at = from, before = -1, frame = 0;
    const place = () => {
      const first = scroller.querySelector<HTMLElement>("[data-sor]");
      if (!first) return;
      const top = first.getBoundingClientRect().top - Number(first.dataset.sor) * PITCH;   // a lista első sorának helye
      const b = box.getBoundingClientRect();
      before = Math.max(0, Math.min(rows.length, Math.round((at.y - top) / PITCH)));
      setDrag({ indices, before, title: rows[index]!.title, x: at.x - b.left, y: at.y - b.top, line: top + before * PITCH - b.top });
    };
    const scroll = () => {
      const b = scroller.getBoundingClientRect();
      const by = at.y < b.top + EDGE ? at.y - (b.top + EDGE) : at.y > b.bottom - EDGE ? at.y - (b.bottom - EDGE) : 0;
      if (by !== 0 && before >= 0) { scroller.scrollTop += by / 3; place(); }
      frame = requestAnimationFrame(scroll);
    };
    const move = (ev: PointerEvent) => {
      at = { x: ev.clientX, y: ev.clientY };
      if (before < 0 && Math.hypot(at.x - from.x, at.y - from.y) < DRAG_START) return;
      place();
    };
    const end = (drop: boolean) => {
      window.removeEventListener("pointermove", move);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", cancel);
      window.removeEventListener("keydown", key, true);
      cancelAnimationFrame(frame);
      stop.current = null;
      setDrag(null);
      if (drop && before >= 0) moveListItems(indices, before);
    };
    const up = () => end(true), cancel = () => end(false);
    const key = (ev: globalThis.KeyboardEvent) => { if (ev.key === "Escape") { ev.preventDefault(); ev.stopPropagation(); end(false); } };
    window.addEventListener("pointermove", move);
    window.addEventListener("pointerup", up);
    window.addEventListener("pointercancel", cancel);
    window.addEventListener("keydown", key, true);
    frame = requestAnimationFrame(scroll);
    stop.current = cancel;
  }, [rows]);

  const play = useCallback((row: ListRow) => queuePlaySource("playlist", { id, start: row.id }), [id, queuePlaySource]);
  const actions = useMemo<RowActions>(() => ({ play, grab }), [play, grab]);

  /* ---- Billentyűk ---- */
  const rowKey = (index: number, action: RowAction): boolean => {
    if (smart) return false;
    const at = selection.has(rows[index]!) ? selection.indices() : [index];
    const lo = at[0]!, hi = at[at.length - 1]!;
    if (action === "remove") return removeListItems(at);
    if (action === "up") return lo > 0 && moveListItems(at, lo - 1);
    return hi < rows.length - 1 && moveListItems(at, hi + 2);
  };
  const onKeyDown = (e: KeyboardEvent) => {
    if ((e.ctrlKey || e.metaKey) && !e.shiftKey && !e.altKey && e.key.toLowerCase() === "z" && !(e.target as Element).closest("input, textarea")) {
      if (undoListChange()) e.preventDefault();
    }
  };

  const more: ActionMenuEntry[] = [
    { id: "rename", label: t("lib.rename"), icon: <Pencil size={13} />, onSelect: onRename },
    { id: "delete", label: t("lib.delete"), icon: <Trash2 size={13} />, danger: true, onSelect: onDelete },
  ];

  return (
    <section className="aq-zt-kartya aq-zt-ltabla" data-testid="playlist-detail-view" aria-label={list.name} data-editable={!smart || undefined} onKeyDown={onKeyDown}>
      <div className="aq-zt-album-fej">
        <button type="button" className="aq-btn aq-btn-ghost aq-zt-vissza" onClick={closePlaylist} data-testid="btn-playlist-back">
          <ArrowLeft size={13} aria-hidden="true" />
          <span>{t("lib.back")}</span>
        </button>
      </div>

      <div className="aq-zt-lfej">
        <span className="aq-zt-lembl" aria-hidden="true">{smart ? <Sparkles size={30} /> : <ListMusic size={30} />}</span>
        <div className="aq-zt-lfej-szoveg">
          <div className="aq-zt-lnev">
            <h2>{list.name}</h2>
            <button type="button" className="aq-btn aq-btn-ghost" onClick={onRename} aria-label={t("lib.rename")} title={t("lib.rename")}>
              <Pencil size={14} aria-hidden="true" />
            </button>
          </div>
          <p data-testid="playlist-summary">{listSummary(lang, items)}</p>
        </div>
        <div className="aq-zt-lfej-gombok">
          <ReasonButton className="aq-btn aq-btn-primary aq-zt-lejatszas" reason={empty ? t("why.listEmpty") : null} onClick={() => queuePlaySource("playlist", { id })}>
            <Play size={13} aria-hidden="true" />
            <span>{t("lib.play")}</span>
          </ReasonButton>
          <ReasonButton className="aq-btn" reason={empty ? t("why.listEmpty") : null} onClick={() => queuePlaySource("playlist", { id, shuffle: true })}>
            <Shuffle size={13} aria-hidden="true" />
            <span>{t("lib.shuffle")}</span>
          </ReasonButton>
          {smart ? (
            <button type="button" className="aq-btn" onClick={onRules}>
              <Sliders size={13} aria-hidden="true" />
              <span>{t("lib.editRules")}</span>
            </button>
          ) : (
            <button type="button" className="aq-btn aq-zt-hozza-gomb" aria-expanded={adding} onClick={onAdd} data-testid="btn-playlist-add">
              <Plus size={13} aria-hidden="true" />
              <span>{t("lib.addItems")}</span>
            </button>
          )}
          <ActionMenu ariaLabel={t("lib.more")} entries={more} triggerClassName="aq-btn" testId="btn-playlist-more" />
        </div>
      </div>

      {smart && <p className="aq-zt-okos-megj">{t("lib.smartNote")}</p>}
      {!smart && missing.length > 0 && (
        <div className="aq-zt-hianyzik" role="status">
          <TriangleAlert size={14} aria-hidden="true" />
          <span>{t("lib.missingNote", { n: missing.length })}</span>
          <button type="button" className="aq-btn aq-btn-ghost" onClick={() => setAskMissing(true)}>{t("lib.missingRemove")}</button>
        </div>
      )}
      {/* Kihúzott meghajtónál a fél lista hiányzónak látszhat, ezért ez a törlés rákérdez */}
      <ConfirmDialog
        open={askMissing}
        onOpenChange={setAskMissing}
        title={t("lib.missingRemove")}
        description={t("lib.missingConfirm", { n: missing.length })}
        confirmLabel={t("lib.missingRemove")}
        danger
        onConfirm={() => { removeListItems(missing); }}
      />

      {empty ? (
        <p className="aq-zt-ures">{t("why.listEmpty")}</p>
      ) : (
        <>
          {/* Oszlopfejléc: csak a szemnek; a sorok gombok, a saját szövegükkel */}
          <div className="aq-zt-tfej" aria-hidden="true">
            <span className="aq-zt-tfej-fo">
              <span>#</span>
              <span />
              <span>{t("lib.s_title")}</span>
              <span>{t("lib.s_artist")}</span>
            </span>
            <span className="aq-zt-szam-hossz">{t("lib.s_duration")}</span>
          </div>
          <div ref={area} className="aq-zt-ltest" data-drag={drag !== null || undefined} data-selecting={selection.active || undefined}>
            <LongList key={id} className="aq-zt-tabla aq-zt-hosszu" items={items} rowHeight={ROW_H} onRowKey={rowKey}>
              {(item, slot) => (
                <ItemRow
                  key={rows[slot.index]!.key}
                  {...slot}
                  item={item}
                  row={rows[slot.index]!}
                  lang={lang}
                  playing={item.id === playingId}
                  editable={!smart}
                  selection={selection}
                  dragged={drag?.indices.includes(slot.index) ?? false}
                  scanning={Boolean(list.scanning)}
                  actions={actions}
                />
              )}
            </LongList>
            {drag && (
              <>
                <div className="aq-zt-ide" style={{ top: drag.line }} aria-hidden="true" />
                <div className="aq-zt-viszi" style={{ top: drag.y }} aria-hidden="true">
                  <GripVertical size={15} />
                  <b>{drag.title}</b>
                  {drag.indices.length > 1 && <small>+{drag.indices.length - 1}</small>}
                </div>
              </>
            )}
            {!smart && <SelectionBar selection={selection} onRemove={() => { removeListItems(selection.indices()); }} />}
          </div>
        </>
      )}
    </section>
  );
}
