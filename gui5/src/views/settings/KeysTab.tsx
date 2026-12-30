import { type KeyboardEvent as ReactKeyboardEvent, useEffect, useLayoutEffect, useRef, useState } from "react";
import { CircleAlert, RotateCcw, Search, X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { assignable, changedCount, comboOf, isListed, KEY_DEFAULTS, type KeyAction, keyLabel, ownerOf, useKeysStore } from "@/store/keysStore";
import { useSystemStore } from "@/store/systemStore";
import { SetCard } from "./SettingsRows";

interface KeyRow {
  label: string;
  /** A billentyűk sorrendje; kettőnél a `parts` nevezi meg őket a felolvasónak */
  actions: readonly KeyAction[];
  parts?: readonly string[];
  film?: boolean;
}

/** Mi történik éppen: billentyűre várunk, nem kiosztható volt, vagy foglalt a választott. */
interface Editing {
  action: KeyAction;
  combo: string;
  state: "wait" | "reserved" | "taken";
}

/**
 * Beállítások → Billentyűk (elfogadott rajz: _eszkozok/rajzok-2026-12-29-video2/7-billentyuk.png): a műveletek
 * billentyűi kereshetően, átírhatóan. Csak a ma is létező műveletek vannak benne; az új művelet a saját sorával jön.
 */
export function KeysTab() {
  const lang = useAppStore((s) => s.lang);
  const keys = useKeysStore((s) => s.keys);
  const optional = useKeysStore((s) => s.optional);
  const changed = useKeysStore(changedCount);
  const assign = useKeysStore((s) => s.assign);
  const resetAll = useKeysStore((s) => s.resetAll);
  const mac = useSystemStore((s) => s.lastStatus?.platform === "macos");   // ott a rendszer nem adja át a médiagombokat az ablaknak
  const [query, setQuery] = useState("");
  const [edit, setEdit] = useState<Editing | null>(null);
  const boxRef = useRef<HTMLDivElement | null>(null);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const label = (combo: string) => keyLabel(combo, t("key.space")) || t("keys.none");

  const columns: ReadonlyArray<ReadonlyArray<{ title: string; film?: boolean; rows: KeyRow[] }>> = [
    [
      {
        title: t("np.play"),
        rows: [
          { label: t("keys.play"), actions: ["play"] },
          { label: t("keys.queue"), actions: ["queuePrev", "queueNext"], parts: [t("np.prev"), t("np.next")] },
          { label: t("video.open"), actions: ["open"] },
          { label: t("keys.seek"), actions: ["seekBack", "seekForward"], parts: [t("keys.back"), t("keys.forward")], film: true },
          { label: t("np.volume"), actions: ["volumeUp", "volumeDown"], parts: [t("keys.up"), t("keys.down")], film: true },
          { label: t("np.mute"), actions: ["mute"], film: true },
        ],
      },
      {
        title: t("video.pic"),
        film: true,
        rows: [
          { label: t("analog.fullscreen.enter"), actions: ["fullscreen"], film: true },
          ...(isListed("mini", optional) ? [{ label: t("video.mini"), actions: ["mini"], film: true } satisfies KeyRow] : []),
          { label: t("video.snapshot"), actions: ["snapshot"], film: true },
          ...(isListed("compare", optional) ? [{ label: t("video.compare"), actions: ["compare"], film: true } satisfies KeyRow] : []),
          { label: t("keys.frames"), actions: ["framePrev", "frameNext"], parts: [t("video.framePrev"), t("video.frameNext")], film: true },
        ],
      },
    ],
    [
      {
        title: isListed("night", optional) ? t("keys.sound") : t("video.subtitles"),
        film: true,
        rows: [
          ...(isListed("night", optional) ? [{ label: t("video.night"), actions: ["night"], film: true } satisfies KeyRow] : []),
          { label: t("keys.subs"), actions: ["subtitles"], film: true },
          ...(isListed("sub2", optional) ? [{ label: t("video.sub2"), actions: ["sub2"], film: true } satisfies KeyRow] : []),
          ...(isListed("read", optional) ? [{ label: t("video.read"), actions: ["read"], film: true } satisfies KeyRow] : []),
        ],
      },
      ...(isListed("mark", optional) || isListed("loop", optional)
        ? [{
            title: t("keys.marks"),
            rows: [
              ...(isListed("mark", optional) ? [{ label: t("video.markHere"), actions: ["mark"] } satisfies KeyRow] : []),
              ...(isListed("loop", optional) ? [{ label: t("video.loop"), actions: ["loop"] } satisfies KeyRow] : []),
            ],
          }]
        : []),
      {
        title: t("keys.views"),
        rows: [
          { label: t("view.sound"), actions: ["viewSound"] },
          { label: t("view.library"), actions: ["viewLibrary"] },
          { label: t("nav.cover"), actions: ["viewCover"] },
          { label: t("nav.tools"), actions: ["viewTools"] },
          { label: t("nav.settings"), actions: ["viewSettings"] },
        ],
      },
    ],
  ];
  const rows = columns.flat().flatMap((g) => g.rows);
  const nameOf = (a: KeyAction) => {
    const r = rows.find((x) => x.actions.includes(a))!;
    const part = r.parts?.[r.actions.indexOf(a)];
    return part ? `${r.label} (${part})` : r.label;
  };

  const needle = query.trim().toLocaleLowerCase(lang);
  const found = needle
    ? rows.filter((r) => r.label.toLocaleLowerCase(lang).includes(needle) || r.actions.some((a) => keys[a] && keyLabel(keys[a], t("key.space")).toLocaleLowerCase(lang).split("+").includes(needle)) || r.actions.some((a) => keys[a] && keyLabel(keys[a], t("key.space")).toLocaleLowerCase(lang) === needle))
    : null;

  // Várakozás a leütésre: a figyelő mindenki előtt áll, így közben egyetlen művelet sem indul el
  const waiting = edit !== null && edit.state !== "taken";
  const action = edit?.action;
  useEffect(() => {
    if (!waiting || !action) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Tab" && !e.ctrlKey && !e.altKey && !e.metaKey) {   // a billentyűzettel lépkedő tovább tudjon menni
        setEdit(null);
        return;
      }
      e.preventDefault();
      e.stopImmediatePropagation();
      if (e.key === "Escape") {
        setEdit(null);
        return;
      }
      const combo = comboOf(e);
      if (!combo || e.repeat) return;
      if (!assignable(combo)) setEdit({ action, combo, state: "reserved" });
      else if (ownerOf(combo, action)) setEdit({ action, combo, state: "taken" });
      else {
        assign(action, combo);
        setEdit(null);
      }
    };
    window.addEventListener("keydown", onKey, true);
    return () => window.removeEventListener("keydown", onKey, true);
  }, [waiting, action, assign]);

  // A fókusz követi a lépéseket: a kérdés gombjára, majd vissza a billentyűre
  const last = useRef<KeyAction | null>(null);
  useLayoutEffect(() => {
    const at = (id: string) => boxRef.current?.querySelector<HTMLElement>(`[data-testid="${id}"]`);
    if (edit?.state === "taken") at("keys-other")?.focus();
    else if (edit) at(`key-${edit.action}`)?.focus();
    else if (last.current && (document.activeElement === document.body || boxRef.current?.contains(document.activeElement))) at(`key-${last.current}`)?.focus();
    last.current = edit?.action ?? null;
  }, [edit]);

  const choose = (a: KeyAction, combo: string) => {
    if (ownerOf(combo, a)) setEdit({ action: a, combo, state: "taken" });
    else assign(a, combo);
  };
  const cancelOnEsc = (e: ReactKeyboardEvent) => {
    if (e.key !== "Escape" || !edit) return;
    e.preventDefault();
    e.stopPropagation();
    setEdit(null);
  };

  const row = (r: KeyRow, tag: boolean) => {
    const mine = edit && r.actions.includes(edit.action) ? edit : null;
    const owner = mine?.state === "taken" ? ownerOf(mine.combo, mine.action) : null;
    return (
      <li key={r.actions[0]} className="aq-key-row" data-edit={mine ? mine.state : undefined} data-testid={`key-row-${r.actions[0]}`}>
        <div className="aq-key-line">
          <span className="aq-key-name">
            {r.label}
            {tag && r.film && <small>{t("keys.film")}</small>}
          </span>
          {!mine && r.actions.filter((a) => keys[a] !== KEY_DEFAULTS[a]).map((a) => (
            <button key={a} type="button" className="aq-btn aq-btn-ghost aq-key-orig" onClick={() => choose(a, KEY_DEFAULTS[a])} data-testid={`key-orig-${a}`}>
              {t("keys.original", { k: label(KEY_DEFAULTS[a]) })}
            </button>
          ))}
          {r.actions.map((a) => {
            const now = mine?.action === a;
            const text = now && mine.state !== "wait" ? label(mine.combo) : now ? t("keys.press") : keys[a] ? label(keys[a]) : "—";
            return (
              <button
                key={a}
                type="button"
                className="aq-key"
                data-own={keys[a] !== KEY_DEFAULTS[a] || undefined}
                data-now={now || undefined}
                aria-pressed={now}
                aria-label={now ? t("keys.press") : `${nameOf(a)}: ${label(keys[a])}`}
                onClick={() => setEdit(now && mine.state === "wait" ? null : { action: a, combo: "", state: "wait" })}
                onBlur={() => { if (now && mine.state !== "taken") setEdit((e) => (e?.action === a && e.state !== "taken" ? null : e)); }}
                data-testid={`key-${a}`}
              >
                {text}
              </button>
            );
          })}
        </div>
        {mine?.state === "reserved" && (
          <p className="aq-key-warn" role="alert"><CircleAlert size={16} aria-hidden="true" /><span>{t("keys.reserved")}</span></p>
        )}
        {mine && owner && (
          <div onKeyDown={cancelOnEsc}>
            <div className="aq-key-warn" role="alert">
              <CircleAlert size={16} aria-hidden="true" />
              <span>{t("keys.taken", { k: label(mine.combo), name: nameOf(owner) })}</span>
              <button type="button" className="aq-btn" onClick={() => setEdit({ action: mine.action, combo: "", state: "wait" })} data-testid="keys-other">{t("keys.other")}</button>
              <button type="button" className="aq-btn aq-btn-primary" onClick={() => { assign(mine.action, mine.combo); setEdit(null); }} data-testid="keys-take">{t("keys.take")}</button>
            </div>
            <p className="aq-key-note">{t("keys.takeNote", { name: nameOf(owner) })}</p>
          </div>
        )}
      </li>
    );
  };

  return (
    <div className="aq-set-page" data-testid="settings-tab-keys" ref={boxRef}>
      <SetCard
        title={t("keys.title")}
        aside={
          <button type="button" className="aq-btn" disabled={changed === 0} onClick={() => { setEdit(null); resetAll(); }} data-testid="keys-reset-all">
            <RotateCcw size={13} aria-hidden="true" />
            <span>{t("keys.resetAll")}</span>
          </button>
        }
      >
        <div className="aq-set-search aq-key-search">
          <Search size={14} aria-hidden="true" />
          <input type="text" spellCheck={false} value={query} onChange={(e) => { setEdit(null); setQuery(e.target.value); }} placeholder={t("keys.search")} aria-label={t("keys.search")} data-testid="keys-search" />
          {query && (
            <button type="button" className="aq-key-clear" aria-label={t("keys.clear")} title={t("keys.clear")} onClick={() => setQuery("")} data-testid="keys-search-clear">
              <X size={14} aria-hidden="true" />
            </button>
          )}
        </div>
        {found ? (
          <ul className="aq-key-list aq-key-found">{found.map((r) => row(r, true))}</ul>
        ) : (
          <div className="aq-key-cols">
            {columns.map((groups, i) => (
              <div key={i}>
                {groups.map((g) => (
                  <section key={g.title} aria-label={g.title}>
                    <h3>{g.title}{g.film && <small>{t("keys.film")}</small>}</h3>
                    <ul className="aq-key-list">{g.rows.map((r) => row(r, !g.film))}</ul>
                  </section>
                ))}
              </div>
            ))}
          </div>
        )}
        <p className="aq-set-note aq-key-foot" role="status" data-testid="keys-foot">{found ? t("keys.found", { n: found.length }) : t("keys.hint")}</p>
        {!found && !mac && <p className="aq-set-note aq-key-foot" data-testid="keys-media">{t("keys.media")}</p>}
      </SetCard>
    </div>
  );
}
