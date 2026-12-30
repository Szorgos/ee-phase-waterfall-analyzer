import { useCallback, useEffect, useMemo, type MouseEvent } from "react";
import { Menu } from "@base-ui/react/menu";
import { Check, ListEnd, ListMusic, ListPlus, ListStart, Play, Plus, Shuffle, Trash2 } from "lucide-react";
import { ActionItems, ContextMenuHost, type ActionMenuEntry } from "@/components/ActionMenu";
import { PromptDialog } from "@/components/PromptDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import {
  addTargetsToList,
  canAddToList,
  canCreateList,
  canPlay,
  clearSelection,
  createListFrom,
  playTargets,
  queueTargets,
  selectRange,
  targetCounts,
  targetKey,
  toggleSelected,
  useLibrarySelection,
  useNewListPrompt,
  type LibraryTarget,
} from "@/store/libraryTargets";
import { usePlayerStore, type PlaylistSummary } from "@/store/playerStore";

const IK = 13;

interface MenuCtx {
  lang: LangCode;
  playlists: readonly PlaylistSummary[];
  caps: readonly string[];
}

/** A „Hozzáadás listához” pontjai: új lista, alatta a saját listák. Okos lista nincs köztük: azt a szabályai töltik. */
export function listEntries(targets: readonly LibraryTarget[], ctx: MenuCtx, done?: () => void): ActionMenuEntry[] {
  const t = (key: string) => translate(ctx.lang, key);
  const add = canAddToList(targets, ctx.caps);
  return [
    {
      id: "newlist",
      label: `${t("lib.newList")}…`,
      icon: <Plus size={IK} />,
      disabled: !canCreateList(targets, ctx.caps),
      reason: t("why.oldEngine"),
      onSelect: () => useNewListPrompt.setState({ targets, done }),
    },
    ...ctx.playlists.filter((p) => !p.smart).map((p, i): ActionMenuEntry => ({
      id: `list-${p.id}`,
      label: p.name,
      icon: <ListMusic size={IK} />,
      hint: typeof p.count === "number" ? String(p.count) : undefined,
      disabled: !add,
      reason: t("why.oldEngine"),
      separatorBefore: i === 0,
      heading: i === 0 ? t("lib.yourLists") : undefined,
      onSelect: () => { addTargetsToList(p, targets); done?.(); },
    })),
  ];
}

export interface TargetMenuOptions {
  /** A „Lejátszás” helyett ez fut (pl. az album a kattintott számtól) */
  play?: () => void;
  shuffle?: boolean;
  /** A listás pont felirata, ha nem a szokásos (lista elemén: másik listához) */
  listLabel?: string;
  onSelect?: () => void;
}

/** A Zenetár közös műveletei: Lejátszás, (Keverve), Következőként, A sor végére, Hozzáadás listához, Kijelölés. */
export function targetEntries(targets: readonly LibraryTarget[], ctx: MenuCtx, o: TargetMenuOptions = {}): ActionMenuEntry[] {
  const t = (key: string) => translate(ctx.lang, key);
  const no = canPlay(targets, ctx.caps) ? {} : { disabled: true, reason: t("why.oldEngine") };
  const out: ActionMenuEntry[] = [
    { id: "play", label: t("lib.play"), icon: <Play size={IK} />, ...no, onSelect: o.play ?? (() => playTargets(targets)) },
  ];
  if (o.shuffle) out.push({ id: "shuffle", label: t("lib.shuffle"), icon: <Shuffle size={IK} />, ...no, onSelect: () => playTargets(targets, true) });
  out.push(
    { id: "next", label: t("lib.playNext"), icon: <ListStart size={IK} />, ...no, onSelect: () => queueTargets(targets, true) },
    { id: "last", label: t("lib.playLast"), icon: <ListEnd size={IK} />, ...no, onSelect: () => queueTargets(targets, false) },
    { id: "addlist", label: o.listLabel ?? t("lib.addTo"), icon: <ListPlus size={IK} />, separatorBefore: true, children: listEntries(targets, ctx) },
  );
  if (o.onSelect) out.push({ id: "select", label: t("lib.select"), icon: <Check size={IK} />, hint: t("lib.ctrlClick"), separatorBefore: true, onSelect: o.onSelect });
  return out;
}

/** A menükhöz kellő közös adat egy helyről. */
export function useMenuCtx(): MenuCtx {
  const lang = useAppStore((s) => s.lang);
  const playlists = usePlayerStore((s) => s.playlists);
  const caps = useDspStore((s) => s.caps);
  return useMemo(() => ({ lang, playlists, caps }), [lang, playlists, caps]);
}

/* ---- Kijelölés ---- */

export interface Selection {
  active: boolean;
  has: (t: LibraryTarget) => boolean;
  /** A kijelöltek a képernyő sorrendjében */
  picked: LibraryTarget[];
  /** A kijelöltek sorszámai a listában, növekvő sorrendben */
  indices: () => number[];
  toggle: (t: LibraryTarget) => void;
  /** Kattintás az elemen. Igaz, ha a kijelölésé volt, és az elem saját művelete nem futhat le. */
  click: (e: MouseEvent, t: LibraryTarget) => boolean;
}

/**
 * Több elem kijelölése egy listában (`scope`): Ctrl + kattintás egyenként, Shift + kattintás tartományt, kijelölés
 * közben a sima kattintás is jelöl; Esc kilép. A lista cseréjekor (másik mappa) és bezárásakor megszűnik.
 */
export function useSelection(scope: string, items: readonly LibraryTarget[]): Selection {
  const keys = useLibrarySelection((s) => (s.scope === scope ? s.keys : null));
  const order = useMemo(() => items.map(targetKey), [items]);
  const picked = useMemo(() => (keys ? items.filter((t) => keys.has(targetKey(t))) : []), [items, keys]);
  const active = keys !== null;

  useEffect(() => () => { if (useLibrarySelection.getState().scope === scope) clearSelection(); }, [scope]);

  // Ami közben eltűnt a listából (új bejárás), az ne maradjon láthatatlanul kijelölve
  useEffect(() => {
    if (!keys || picked.length === keys.size) return;   // üres kijelölés mód (a „Kijelölés” gombról) maradhat
    if (picked.length === 0) clearSelection();
    else useLibrarySelection.setState({ keys: new Set(picked.map(targetKey)) });
  }, [keys, picked]);

  useEffect(() => {
    if (!active) return;
    const onKey = (e: KeyboardEvent) => {
      // Nyitott menünél és ablaknál az Esc azt zárja be
      if (e.key === "Escape" && !e.defaultPrevented && !document.querySelector('[role="menu"], [role="dialog"], [role="alertdialog"]')) clearSelection();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [active]);

  const toggle = useCallback((t: LibraryTarget) => toggleSelected(scope, targetKey(t)), [scope]);
  const click = useCallback((e: MouseEvent, t: LibraryTarget) => {
    if (e.shiftKey) { e.preventDefault(); selectRange(scope, targetKey(t), order); return true; }
    if (e.ctrlKey || e.metaKey || active) { toggleSelected(scope, targetKey(t)); return true; }
    return false;
  }, [scope, order, active]);
  const has = useCallback((t: LibraryTarget) => keys?.has(targetKey(t)) ?? false, [keys]);
  const indices = useCallback(() => items.flatMap((t, i) => (keys?.has(targetKey(t)) ? [i] : [])), [items, keys]);
  return useMemo(() => ({ active, has, picked, indices, toggle, click }), [active, has, picked, indices, toggle, click]);
}

/** Jobb gomb kijelölés közben: a kijelöltekre hat, ha a kattintott elem köztük van; egyébként csak arra az egyre. */
export const menuTargets = (sel: Selection, t: LibraryTarget): LibraryTarget[] => (sel.has(t) ? sel.picked : [t]);

/** Pipa az elemen: rámutatásra, fókuszban és kijelölés közben látszik. */
export function SelectBox({ selection, target }: { selection: Selection; target: LibraryTarget }) {
  const lang = useAppStore((s) => s.lang);
  const on = selection.has(target);
  return (
    <button
      type="button"
      role="checkbox"
      aria-checked={on}
      aria-label={translate(lang, "lib.selectItem", { name: target.title })}
      className="aq-zt-pipa"
      data-shown={selection.active || undefined}
      onClick={(e) => { e.stopPropagation(); if (!e.shiftKey || !selection.click(e, target)) selection.toggle(target); }}
    >
      {on && <Check size={12} strokeWidth={3.5} aria-hidden="true" />}
    </button>
  );
}

/**
 * A kijelölés sávja a lista alján: hány elem, Lejátszás, A sor végére, Listához adás, Mégse. Lejátszási listában
 * (`onRemove`) „Másik listához” és „Törlés a listából”; ott a nem elérhető elem is kijelölhető, de csak törölni lehet.
 */
export function SelectionBar({ selection, onRemove }: { selection: Selection; onRemove?: () => void }) {
  const ctx = useMenuCtx();
  if (!selection.active) return null;
  const all = selection.picked;
  const picked = all.filter((p) => (p as { live?: boolean }).live !== false);
  const t = (key: string, vars?: Record<string, string | number>) => translate(ctx.lang, key, vars);
  // Darabszám csak ott kell a sorban, ahol mappa van a kijelöltek közt: a számok és filmek számát a felső sor mondja
  const mixed = all.some((p) => p.kind === "folder") || (all.some((p) => p.kind === "video") && all.some((p) => p.kind === "track"));
  const counts = mixed ? targetCounts(all) : null;
  const sub = counts && [counts.tracks > 0 || counts.films === 0 ? t("lib.tracks", { n: counts.tracks }) : "", counts.films > 0 ? t("lib.films", { n: counts.films }) : ""].filter(Boolean).join(" · ");
  const none = picked.length === 0;
  const why = none ? t("lib.selCount", { n: 0 }) : canPlay(picked, ctx.caps) ? null : t("why.oldEngine");
  return (
    <div className="aq-zt-kijsav" role="toolbar" aria-label={t("lib.select")} data-testid="selection-bar">
      <span className="aq-zt-kijsav-db" role="status">
        <b>{t("lib.selCount", { n: all.length })}</b>
        {sub && <small>{sub}</small>}
      </span>
      {/* A megnyitott lista fejlécében már áll egy telt Lejátszás: nézetenként egy telt gomb van */}
      <ReasonButton className={`aq-btn${onRemove ? "" : " aq-btn-primary"}`} reason={why} onClick={() => { playTargets(picked); clearSelection(); }}>
        <Play size={IK} aria-hidden="true" /><span>{t("lib.play")}</span>
      </ReasonButton>
      <ReasonButton className="aq-btn" reason={why} onClick={() => { queueTargets(picked, false); clearSelection(); }}>
        <ListEnd size={IK} aria-hidden="true" /><span>{t("lib.playLast")}</span>
      </ReasonButton>
      <Menu.Root>
        <Menu.Trigger className="aq-btn aq-zt-kijsav-lista" disabled={none}>
          <ListPlus size={IK} aria-hidden="true" /><span>{t(onRemove ? "lib.addToOther" : "lib.addTo")}</span>
        </Menu.Trigger>
        <Menu.Portal>
          <Menu.Positioner className="aq-popover-positioner" side="top" align="start" sideOffset={8}>
            <Menu.Popup className="aq-menu-popup aq-menu-hosszu"><ActionItems entries={listEntries(picked, ctx, clearSelection)} /></Menu.Popup>
          </Menu.Positioner>
        </Menu.Portal>
      </Menu.Root>
      {onRemove && (
        <ReasonButton className="aq-btn aq-zt-kijsav-torol" reason={all.length === 0 ? t("lib.selCount", { n: 0 }) : null} onClick={() => { onRemove(); clearSelection(); }}>
          <Trash2 size={IK} aria-hidden="true" /><span>{t("lib.removeFromList")}</span>
        </ReasonButton>
      )}
      <button type="button" className="aq-btn aq-btn-ghost" onClick={clearSelection}>{t("lib.cancel")}</button>
    </div>
  );
}

/** A Zenetár közös felugrói: a jobb gombos menü és az „Új lista…” névkérője. A nézetben egyszer áll. */
export function LibraryMenuHost() {
  const lang = useAppStore((s) => s.lang);
  const { targets, done } = useNewListPrompt();
  return (
    <>
      <ContextMenuHost />
      <PromptDialog
        open={targets !== null}
        onOpenChange={(o) => { if (!o) useNewListPrompt.setState({ targets: null, done: undefined }); }}
        title={translate(lang, "lib.newList")}
        description={translate(lang, "lib.listName")}
        confirmLabel={translate(lang, "lib.save")}
        onSubmit={(name) => { if (targets) { createListFrom(name, targets); done?.(); } }}
      />
    </>
  );
}
