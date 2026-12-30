import { memo, useEffect, useLayoutEffect, useMemo, useRef, useState, type Ref } from "react";
import {
  ArrowDown,
  ArrowUp,
  ListPlus,
  Play,
  Repeat,
  Repeat1,
  Save,
  Shuffle,
  Trash2,
  X,
} from "lucide-react";
import { contextMenuProps, type ActionMenuEntry } from "@/components/ActionMenu";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { formatDuration } from "@/components/PlayerBar";
import { PromptDialog } from "@/components/PromptDialog";
import { translate, type LangCode } from "@/i18n";
import { ReasonButton } from "@/components/ReasonButton";
import { useAppStore } from "@/store/appStore";
import { itemTarget } from "@/store/libraryTargets";
import { usePlayerStore, type QueueItem } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { Cover } from "./AlbumsPane";
import { listEntries, useMenuCtx } from "./libraryMenu";
import { LongList, rowAttrs, type RowSlot } from "./LongList";

/** A sorok magassága (px), a zenetar.css szerint: .aq-zt-szam-nagy, illetve a szóló szám 72 px-es sora 4 px margóval. */
const ROW_H = 42;
const NOW_H = 72;
const NOW_MARGIN = 4;

/** Ennyi számig áll a szalag alatt minden szám sorszáma; fölötte csak az, hogy hányadik szól a hányból. */
const STRIP_NUMBERS_MAX = 30;

/**
 * Az időszalag súlyai: minden szám a hosszával arányos darabot kap. Az ismeretlen hosszúságú szám az ismert hosszak
 * átlagát kapja (ha egy hossz sem ismert, minden darab egyforma), és a rajzon külön jelet visel: a szélessége ott
 * nem időt mutat.
 */
export function stripWeights(items: readonly QueueItem[]): Array<{ weight: number; known: boolean }> {
  const known = items.map((it) => (typeof it.duration === "number" && it.duration > 0 ? it.duration : 0));
  const n = known.filter((d) => d > 0).length;
  const avg = n > 0 ? known.reduce((a, b) => a + b, 0) / n : 1;
  return known.map((d) => ({ weight: d > 0 ? d : avg, known: d > 0 }));
}

/** A beépített lejátszó szól-e (nem élő adás és nem külső program): csak ekkor tartozik a hang a sor aktuális számához. */
function useQueueIsSounding(): boolean {
  return usePlayerStore((s) => s.media.available && !s.media.live && (!s.media.app || s.media.app === "Aqulify"));
}

/**
 * A szóló szám kitöltése a szalagon. Külön elem, hogy a másodpercenkénti frissítés csak ezt rajzolja újra, a több
 * száz soros listát ne. Ha a hossz ismeretlen vagy nem a sor szól, nincs kitöltés (a darab kerete jelzi a helyet).
 */
function StripFill() {
  const sounding = useQueueIsSounding();
  const playing = usePlayerStore((s) => s.media.playing);
  const position = usePlayerStore((s) => s.media.position);
  const positionAtMs = usePlayerStore((s) => s.media.positionAtMs);
  const duration = usePlayerStore((s) => s.media.duration);
  const [pos, setPos] = useState(position);

  useEffect(() => {
    setPos(position);
    if (!sounding || !playing || duration <= 0) return;
    const tick = () => {
      if (typeof document !== "undefined" && document.hidden) return;
      setPos(Math.min(duration, position + Math.max(0, (Date.now() - positionAtMs) / 1000)));
    };
    tick();
    const id = window.setInterval(tick, 1000);
    return () => window.clearInterval(id);
  }, [sounding, playing, position, positionAtMs, duration]);

  if (!sounding || duration <= 0) return null;
  const pct = Math.max(0, Math.min(100, (pos / duration) * 100));
  return <i style={{ width: `${pct}%` }} />;
}

/**
 * Időszalag a sor fölött: számonként egy darab, a hosszával arányos szélességgel; az elhangzottak halkan kitöltve,
 * a szóló kiemelve. Kijelzés (a sor elemei alatta a gombok), ezért a képernyőolvasó elől rejtve van: ugyanazt a
 * sorrendet és a szóló számot a lista is megadja.
 */
function QueueStrip({ items, index }: { items: readonly QueueItem[]; index: number }) {
  const weights = useMemo(() => stripWeights(items), [items]);
  const density = items.length > 120 ? "dense" : items.length > 40 ? "mid" : undefined;
  // Rés nélküli szalagon a szomszédos egyforma darabok amúgy is összeérnek: az elhangzottak, a szóló szám és a
  // hátralévők egy-egy darabbal ugyanazt a képet adják, a sor hosszától függetlenül
  const parts = useMemo(() => {
    if (density !== "dense") return weights.map((w, i) => ({ ...w, i }));
    const sum = (from: number, to: number) => weights.slice(from, to).reduce((a, w) => a + w.weight, 0);
    const now = weights[index];
    if (!now) return [{ weight: sum(0, weights.length), known: true, i: weights.length }];
    return [
      { weight: sum(0, index), known: true, i: index - 1 },
      { ...now, i: index },
      { weight: sum(index + 1, weights.length), known: true, i: index + 1 },
    ].filter((p) => p.weight > 0);
  }, [weights, density, index]);

  return (
    <div className="aq-zt-szalag" aria-hidden="true" data-density={density} data-testid="queue-strip">
      <div className="aq-zt-szalag-csik">
        {parts.map((w) => (
          <span
            key={w.i}
            data-state={w.i < index ? "past" : w.i === index ? "now" : undefined}
            data-known={w.known ? undefined : "false"}
            style={{ flexGrow: w.weight }}
          >
            {w.i === index && w.known && <StripFill />}
          </span>
        ))}
      </div>
      {items.length <= STRIP_NUMBERS_MAX ? (
        <div className="aq-zt-szalag-szamok">
          {weights.map((w, i) => (
            <span key={i} data-state={i === index ? "now" : undefined} style={{ flexGrow: w.weight }}>
              {i + 1}
            </span>
          ))}
        </div>
      ) : (
        <div className="aq-zt-szalag-hely">{index >= 0 ? `${index + 1} / ${items.length}` : items.length}</div>
      )}
    </div>
  );
}

/** A Sor egy sora. Saját elem, hogy görgetéskor csak az újonnan látható sorok rajzolódjanak. */
const QueueRow = memo(function QueueRow({
  item,
  lang,
  state,
  art,
  rowRef,
  onJump,
  onMove,
  onRemove,
  ...slot
}: RowSlot & {
  item: QueueItem;
  lang: LangCode;
  state?: "now" | "past";
  art: string | null;
  rowRef?: Ref<HTMLDivElement>;
  onJump: (index: number) => void;
  onMove: (from: number, to: number) => void;
  onRemove: (index: number) => void;
}) {
  const t = (key: string) => translate(lang, key);
  const idx = slot.index;
  const isCurrent = state === "now";
  const ctx = useMenuCtx();
  const entries = (): ActionMenuEntry[] => {
    const tg = itemTarget(item);
    return [
      { id: "play", label: t("lib.play"), icon: <Play size={13} />, onSelect: () => onJump(idx) },
      ...(tg ? [{ id: "addlist", label: t("lib.addTo"), icon: <ListPlus size={13} />, separatorBefore: true, children: listEntries([tg], ctx) }] : []),
      { id: "up", label: t("lib.moveUp"), icon: <ArrowUp size={13} />, separatorBefore: true, disabled: idx === 0, onSelect: () => onMove(idx, idx - 1) },
      { id: "down", label: t("lib.moveDown"), icon: <ArrowDown size={13} />, disabled: idx === slot.size - 1, onSelect: () => onMove(idx, idx + 1) },
      { id: "remove", label: t("lib.remove"), icon: <X size={13} />, separatorBefore: true, onSelect: () => onRemove(idx) },
    ];
  };
  const sub = [item.artist, item.album].filter(Boolean).join(" — ");
  return (
    <div
      ref={rowRef}
      className="aq-zt-szam aq-zt-szam-nagy aq-zt-ssor aq-zt-ramutato"
      data-state={state}
      {...contextMenuProps(t("lib.more"), entries)}
      {...rowAttrs(slot)}
    >
      <button
        type="button"
        className="aq-zt-szam-fo"
        aria-current={isCurrent ? "true" : undefined}
        onClick={() => onJump(idx)}
      >
        <span className="aq-zt-szam-n">
          {isCurrent ? <Play size={12} fill="currentColor" aria-hidden="true" /> : idx + 1}
        </span>
        {isCurrent && <Cover src={art} title={item.title} className="aq-zt-borito-sor" />}
        <span className="aq-zt-szam-cim">
          <span>{item.title}</span>
          {sub && <small>{sub}</small>}
        </span>
      </button>
      <div className="aq-zt-muv aq-zt-rejtett">
        <button
          type="button"
          className="aq-btn"
          data-muv="up"
          disabled={idx === 0}
          onClick={() => onMove(idx, idx - 1)}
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
          onClick={() => onMove(idx, idx + 1)}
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
          onClick={() => onRemove(idx)}
          aria-label={t("lib.remove")}
          title={t("lib.remove")}
        >
          <X size={12} aria-hidden="true" />
          <span aria-hidden="true">{t("lib.remove")}</span>
        </button>
      </div>
      {/* ismeretlen hossznál a hely üresen megmarad, hogy a műveletek oszlopa ne csússzon el */}
      <span className="aq-zt-szam-hossz">
        {typeof item.duration === "number" ? formatDuration(item.duration) : ""}
      </span>
    </div>
  );
});

/**
 * Zenetár → Sor (F-055), az elfogadott rajz szerint (zenetar-sor, 2026-12-24): egy széles kártya. Fent a darabszám
 * és a műveletek (keverés, ismétlés, mentés listaként, ürítés), alatta az időszalag, majd a sor. Az elhangzott
 * számok halványabbak, a szóló sor nagyobb, borítóval. A sor műveletei (Feljebb, Lejjebb, Eltávolítás) rámutatásra
 * és billentyűzet-fókuszra jelennek meg, felirattal.
 */
export function QueueFullPane() {
  const lang = useAppStore((s) => s.lang);
  const queueItems = usePlayerStore((s) => s.queueItems);
  const queueIndex = usePlayerStore((s) => s.queueIndex);
  const queueRepeat = usePlayerStore((s) => s.queueRepeat);
  const queueShuffle = usePlayerStore((s) => s.queueShuffle);
  // A szóló szám borítója ugyanaz, mint a lejátszósávban; ha más forrás szól (rádió, külső program), nincs kép
  const sounding = useQueueIsSounding();
  const artSrc = usePlayerStore((s) => s.mediaArtUrl || (s.media.artId ? (s.artCache[s.media.artId] ?? null) : null));

  const queueJump = usePlayerStore((s) => s.queueJump);
  const queueMove = usePlayerStore((s) => s.queueMove);
  const queueRemove = usePlayerStore((s) => s.queueRemove);
  const queueClear = usePlayerStore((s) => s.queueClear);
  const cycleRepeat = usePlayerStore((s) => s.cycleRepeat);
  const toggleShuffle = usePlayerStore((s) => s.toggleShuffle);
  const createPlaylist = usePlayerStore((s) => s.createPlaylist);
  const showToast = useSystemStore((s) => s.showToast);

  const [savePromptOpen, setSavePromptOpen] = useState(false);
  const [clearConfirmOpen, setClearConfirmOpen] = useState(false);
  const currentRowRef = useRef<HTMLDivElement | null>(null);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Hosszú sornál a megnyitáskor a szóló szám kerül a látható részre (egyszer; utána a görgetés a felhasználóé)
  // A sor a nézet megnyitása után is megérkezhet a motortól: az első olyan alkalomra várunk, amikor már van szóló sor.
  const scrolledRef = useRef(false);
  const hasCurrent = queueIndex >= 0 && queueIndex < queueItems.length;
  useLayoutEffect(() => {
    if (scrolledRef.current || !hasCurrent || !currentRowRef.current) return;
    scrolledRef.current = true;
    currentRowRef.current.scrollIntoView?.({ block: "center" });
  }, [hasCurrent]);

  const repeatLabel =
    queueRepeat === "one"
      ? t("lib.repeatOne")
      : queueRepeat === "all"
        ? t("lib.repeatAll")
        : t("lib.repeatOff");
  const empty = queueItems.length === 0;

  return (
    <div className="aq-zt-kartya aq-zt-sorkartya" data-testid="queue-full-pane">
      <div className="aq-zt-sfej">
        <h2 className="aq-zt-sfej-cim">{t("lib.tracks", { n: queueItems.length })}</h2>
        <button
          type="button"
          className={`aq-btn ${queueShuffle ? "aq-btn-active" : ""}`}
          onClick={toggleShuffle}
          aria-pressed={queueShuffle}
        >
          <Shuffle size={13} aria-hidden="true" />
          <span>{queueShuffle ? t("lib.shuffleOn") : t("lib.shuffleOff")}</span>
        </button>
        <button type="button" className={`aq-btn ${queueRepeat !== "off" ? "aq-btn-active" : ""}`} onClick={cycleRepeat}>
          {queueRepeat === "one" ? <Repeat1 size={13} aria-hidden="true" /> : <Repeat size={13} aria-hidden="true" />}
          <span>{repeatLabel}</span>
        </button>
        <span className="aq-zt-sfej-koz" aria-hidden="true" />
        <ReasonButton
          className="aq-btn"
          reason={empty ? t("why.queueSave") : null}
          onClick={() => setSavePromptOpen(true)}
          data-testid="btn-queue-save-list"
        >
          <Save size={13} aria-hidden="true" />
          <span>{t("lib.saveAsList")}</span>
        </ReasonButton>
        <ReasonButton
          className="aq-btn"
          reason={empty ? t("why.queueClear") : null}
          onClick={() => setClearConfirmOpen(true)}
          data-testid="btn-queue-full-clear"
        >
          <Trash2 size={13} aria-hidden="true" />
          <span>{t("lib.clear")}</span>
        </ReasonButton>
      </div>

      {empty ? (
        <p className="aq-zt-ures">{t("lib.queueEmpty")}</p>
      ) : (
        <>
          <QueueStrip items={queueItems} index={queueIndex} />
          <LongList
            className="aq-zt-slista aq-zt-hosszu"
            items={queueItems}
            rowHeight={ROW_H}
            tall={hasCurrent ? { index: queueIndex, height: NOW_H, margin: NOW_MARGIN } : null}
            current={hasCurrent ? queueIndex : -1}
          >
            {(item, slot) => {
              const isCurrent = slot.index === queueIndex;
              return (
                <QueueRow
                  key={`${item.id}-${slot.index}`}
                  {...slot}
                  item={item}
                  lang={lang}
                  state={isCurrent ? "now" : slot.index < queueIndex ? "past" : undefined}
                  art={isCurrent && sounding ? artSrc : null}
                  rowRef={isCurrent ? currentRowRef : undefined}
                  onJump={queueJump}
                  onMove={queueMove}
                  onRemove={queueRemove}
                />
              );
            }}
          </LongList>
        </>
      )}

      <PromptDialog
        open={savePromptOpen}
        onOpenChange={setSavePromptOpen}
        title={t("lib.saveAsList")}
        description={t("lib.listName")}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => {
          createPlaylist({ name, source: "queue" });
          showToast(t("lib.saved", { name }), "ok");
        }}
      />

      <ConfirmDialog
        open={clearConfirmOpen}
        onOpenChange={setClearConfirmOpen}
        title={t("lib.clear")}
        description={t(queueItems.some((i) => i.kind === "video") ? "queue.itemsCount" : "queue.tracksCount", { n: queueItems.length })}
        confirmLabel={t("lib.clear")}
        danger
        onConfirm={queueClear}
      />
    </div>
  );
}
