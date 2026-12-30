import { useEffect, useMemo, useState } from "react";
import { ArrowLeft, Check, ChevronRight, Clapperboard, Folder, Music, Plus, Search, X } from "lucide-react";
import { formatDuration } from "@/components/PlayerBar";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { addTargetsToList, canAddToList, targetCounts, targetKey, type LibraryTarget } from "@/store/libraryTargets";
import { usePlayerStore } from "@/store/playerStore";

/** Egyszerre ennyi sor épül fel; a többit a „Továbbiak” hozza. */
const PAGE = 300;

interface Row extends LibraryTarget {
  info: string;
}

/**
 * Hozzáadás a megnyitott listához mappából (elfogadott rajz: lista-4-hozzaadas-mappabol). A mappák közt lépkedve a
 * pipák megmaradnak. Ugyanazt a mappaböngészést használja, mint a Mappák fül. A szűrő csak a nyitott mappában keres:
 * a motornak nincs kereső üzenete, és a felirat is ezt mondja.
 */
export function AddToListPanel({ list, onClose }: { list: { id: string; name: string }; onClose: () => void }) {
  const lang = useAppStore((s) => s.lang);
  const caps = useDspStore((s) => s.caps);
  const folder = usePlayerStore((s) => s.currentFolder);
  const trail = usePlayerStore((s) => s.folderTrail);
  const openFolder = usePlayerStore((s) => s.openFolder);
  const goFolderUp = usePlayerStore((s) => s.goFolderUp);
  const [picked, setPicked] = useState<ReadonlyMap<string, LibraryTarget>>(new Map());
  const [query, setQuery] = useState("");
  const [shown, setShown] = useState(PAGE);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => { openFolder(""); }, [openFolder]);
  useEffect(() => { setQuery(""); setShown(PAGE); }, [folder?.id]);

  const rows = useMemo<Row[]>(() => {
    const n = (tracks: number | undefined, films: number | undefined) =>
      [tracks || !films ? translate(lang, "lib.tracks", { n: tracks ?? 0 }) : "", films ? translate(lang, "lib.films", { n: films }) : ""].filter(Boolean).join(" · ");
    const time = (d: number | undefined) => (d ? formatDuration(d) : "");
    return [
      ...(folder?.folders ?? []).map((f): Row => ({ kind: "folder", id: f.id, title: f.name, tracks: f.tracks, films: f.videos, info: typeof f.tracks === "number" ? n(f.tracks, f.videos) : "" })),
      ...(folder?.videos ?? []).map((v): Row => ({ kind: "video", id: v.id, title: v.title, info: time(v.duration) })),
      ...(folder?.tracks ?? []).map((x): Row => ({ kind: "track", id: x.id, title: x.title, info: time(x.duration) })),
    ];
  }, [folder, lang]);
  const needle = query.trim().toLocaleLowerCase(lang);
  const found = needle ? rows.filter((r) => r.title.toLocaleLowerCase(lang).includes(needle)) : rows;

  const toggle = (r: LibraryTarget) => setPicked((prev) => {
    const next = new Map(prev);
    if (!next.delete(targetKey(r))) next.set(targetKey(r), r);
    return next;
  });
  const chosen = [...picked.values()];
  const counts = chosen.length > 0 ? targetCounts(chosen) : null;

  return (
    <div className="aq-zt-kartya aq-zt-polc aq-zt-hozza" data-testid="playlist-add-panel" role="region" aria-label={t("lib.addTitle", { name: list.name })}>
      <div className="aq-zt-hozza-fej">
        <h3>{t("lib.addTitle", { name: list.name })}</h3>
        <button type="button" className="aq-btn aq-btn-ghost" onClick={onClose} aria-label={t("np.close")} title={t("np.close")} data-testid="btn-playlist-add-close">
          <X size={14} aria-hidden="true" />
        </button>
      </div>
      <label className="aq-zt-kereso">
        <Search size={14} aria-hidden="true" />
        <input type="search" value={query} onChange={(e) => setQuery(e.target.value)} placeholder={t("lib.filterHere")} aria-label={t("lib.filterHere")} />
      </label>
      <div className="aq-zt-hozza-ut">
        <button type="button" className="aq-btn aq-btn-ghost" disabled={trail.length === 0} onClick={goFolderUp} aria-label={t("lib.back")} title={t("lib.back")}>
          <ArrowLeft size={13} aria-hidden="true" />
        </button>
        <span>{[t("lib.folders"), ...trail.map((s) => s.name)].slice(-2).join(" › ")}</span>
      </div>
      <div className="aq-zt-polc-gorg">
        {found.length === 0 && <p className="aq-zt-ures">{t(needle ? "lib.filterNone" : "lib.folderEmpty")}</p>}
        {found.slice(0, shown).map((r) => {
          const on = picked.has(targetKey(r));
          const no = canAddToList([r], caps) ? null : t("why.oldEngine");
          const Icon = r.kind === "folder" ? Folder : r.kind === "video" ? Clapperboard : Music;
          return (
            <div key={targetKey(r)} className="aq-zt-hsor" data-picked={on || undefined}>
              <button
                type="button"
                role="checkbox"
                aria-checked={on}
                aria-disabled={no ? true : undefined}
                aria-label={t("lib.selectItem", { name: r.title })}
                title={no ?? undefined}
                className="aq-zt-pipa"
                data-shown="true"
                onClick={() => { if (!no) toggle(r); }}
              >
                {on && <Check size={12} strokeWidth={3.5} aria-hidden="true" />}
              </button>
              {/* A mappa neve belép a mappába, a számé és a filmé jelöl */}
              <button type="button" className="aq-zt-hsor-fo" title={r.title} onClick={() => { if (r.kind === "folder") openFolder(r.id, r.title); else if (!no) toggle(r); }}>
                <Icon size={15} aria-hidden="true" />
                <span>{r.title}</span>
                <small>{r.info}</small>
                {r.kind === "folder" && <ChevronRight size={14} aria-hidden="true" className="aq-menu-nyil" />}
              </button>
            </div>
          );
        })}
        {found.length > shown && <button type="button" className="aq-btn aq-zt-hozza-tobb" onClick={() => setShown((n) => n + PAGE)}>{t("lib.more")}</button>}
      </div>
      <div className="aq-zt-polc-lab">
        <span className="aq-zt-kijsav-db" role="status">
          <b>{t("lib.selCount", { n: chosen.length })}</b>
          {counts && <small>{[counts.tracks > 0 && t("lib.tracks", { n: counts.tracks }), counts.films > 0 && t("lib.films", { n: counts.films })].filter(Boolean).join(" · ")}</small>}
        </span>
        <ReasonButton
          className="aq-btn aq-btn-primary"
          reason={chosen.length === 0 ? t("lib.selCount", { n: 0 }) : null}
          onClick={() => { addTargetsToList(list, chosen); setPicked(new Map()); }}
          data-testid="btn-playlist-add-go"
        >
          <Plus size={13} aria-hidden="true" />
          <span>{t("lib.addGo")}</span>
        </ReasonButton>
      </div>
    </div>
  );
}
