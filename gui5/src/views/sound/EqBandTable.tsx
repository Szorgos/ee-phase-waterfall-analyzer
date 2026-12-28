import {
  useCallback,
  useEffect,
  useRef,
  useState,
  type KeyboardEvent,
  type PointerEvent as ReactPointerEvent,
} from "react";
import { ChevronDown, ChevronUp, Plus, X } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { EQ_FILTER_TYPES, bandHasGain } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_PALETTE, useDspStore } from "@/store/dspStore";
import { deleteSelectedBandWithUndo } from "./deleteBandWithUndo";

type Ch = "L" | "R";

/**
 * A felhasználó választása: nyitva vagy zárva (csak megjelenítés; a motorhoz nem megy). Amíg nem nyúlt hozzá, a táblázat
 * magától igazodik: sáv nélkül összecsukva, az első sávnál kinyílik.
 */
export const EQ_BAND_TABLE_OPEN_KEY = "aqulify_eq_band_table_open";

function readChoice(): boolean | null {
  try {
    const raw = localStorage.getItem(EQ_BAND_TABLE_OPEN_KEY);
    return raw === null ? null : raw !== "0";
  } catch {
    return null;
  }
}

/**
 * P2 (2026-12-24, a tulajdonos kérése: „Ide vízszintes átméretezhetőség kell, mint oldalt.”): a táblázat magassága
 * a grafikon és a táblázat közti elválasztóval állítható. Csak megjelenítés; a motorhoz nem megy.
 */
export const EQ_BAND_TABLE_H_KEY = "aqulify_eq_band_table_h";
/** Alapméret (a felhasználó nem állított): a tartalomhoz igazodik, legfeljebb ennyi (a CSS `max-height`-je). */
export const EQ_BAND_TABLE_H_DEFAULT = 176;
/** Legkisebb: a fejléc és két sor még látszik. */
export const EQ_BAND_TABLE_H_MIN = 84;
/** A grafikonnak legalább ennyi marad; a legnagyobb táblázatmagasság ebből adódik. */
export const EQ_BAND_TABLE_CHART_MIN = 200;
/** Legnagyobb, ha az elrendezés nem mérhető (pl. még nincs kirajzolva). */
export const EQ_BAND_TABLE_H_MAX_FALLBACK = 480;
const RESIZE_STEP = 16;
const RESIZE_STEP_BIG = 64;

function readHeight(): number | null {
  try {
    const raw = localStorage.getItem(EQ_BAND_TABLE_H_KEY);
    if (raw === null) return null;
    const v = Number.parseInt(raw, 10);
    return Number.isFinite(v) && v >= EQ_BAND_TABLE_H_MIN ? v : null;
  } catch {
    return null;
  }
}

function storeHeight(h: number | null) {
  try {
    if (h === null) localStorage.removeItem(EQ_BAND_TABLE_H_KEY);
    else localStorage.setItem(EQ_BAND_TABLE_H_KEY, String(h));
  } catch {
    /* a tároló nem elérhető: a méret csak erre a munkamenetre szól */
  }
}

export function clampBandTableHeight(h: number, max: number): number {
  return Math.round(Math.min(Math.max(h, EQ_BAND_TABLE_H_MIN), Math.max(EQ_BAND_TABLE_H_MIN, max)));
}

/**
 * Szerkeszthető sávtáblázat a grafikon alatt (G3c): frekvencia, erősítés, Q és típus soronként; külön bal / jobb
 * szerkesztésnél a két oldal egymás mellett.
 *
 * - Ugyanazokat a store-műveleteket hívja, mint az oldalsó egysávos szerkesztő és a görbén húzás
 *   (`setEqActiveChannel`, `setSelectedBandIndex`, `updateActiveBands`), új motorüzenet nincs.
 * - Sortörlés és új sáv: az oldalsó panel műveletei (`deleteSelectedBand` visszavonással, `addEqBand`).
 * - Tab a következő mezőre lép (a böngésző rendje), Enter ugyanabban az oszlopban a következő sorra.
 * - A sor fókuszba kerülésekor az a sáv lesz a kiválasztott: a pötty, az oldalsó panel és a sor együtt mozog.
 */
export function EqBandTable() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const eqOn = useDspStore((s) => s.modules.eq);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const bands = useDspStore((s) => s.bands);
  const bandsR = useDspStore((s) => s.bandsR);
  const selectedBandIndex = useDspStore((s) => s.selectedBandIndex);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const hasEngineState = useDspStore((s) => s.hasEngineState);
  const [choice, setChoice] = useState(readChoice);
  const empty = bands.length === 0 && (!eqSplit || bandsR.length === 0);
  const open = choice ?? !empty;

  // P2: a felhasználó által állított magasság (null = alapméret) és a húzás állapota
  const [userH, setUserH] = useState<number | null>(readHeight);
  const [limit, setLimit] = useState<number | null>(null);
  const [resizing, setResizing] = useState(false);
  const sectionRef = useRef<HTMLElement | null>(null);
  const bodyRef = useRef<HTMLFieldSetElement | null>(null);
  const drag = useRef<{ y: number; h: number; max: number } | null>(null);
  const frame = useRef<number | null>(null);
  const pending = useRef<number | null>(null);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  /** A táblázat mostani magassága (mérve; ha nincs elrendezés, a beállított vagy az alapméret). */
  const currentHeight = (): number => {
    const measured = bodyRef.current?.getBoundingClientRect().height ?? 0;
    return measured > 0 ? Math.round(measured) : (userH ?? EQ_BAND_TABLE_H_DEFAULT);
  };

  /** A legnagyobb magasság: a táblázat addig nőhet, amíg a grafikonnak marad EQ_BAND_TABLE_CHART_MIN. */
  const maxHeight = useCallback((): number => {
    const body = bodyRef.current?.getBoundingClientRect().height ?? 0;
    const card = sectionRef.current?.closest(".aq-sound-stage-card");
    const chart =
      card?.querySelector<HTMLElement>('[data-testid="eq-spectrum-canvas"]')?.parentElement?.getBoundingClientRect()
        .height ?? 0;
    if (!(body > 0) || !(chart > 0)) return EQ_BAND_TABLE_H_MAX_FALLBACK;
    return Math.max(EQ_BAND_TABLE_H_MIN, Math.round(body + chart - EQ_BAND_TABLE_CHART_MIN));
  }, []);

  // Ha az ablak kisebb lett, a megjegyzett magasság a megjelenítésben a mostani legnagyobbra szorul
  // (a megjegyzett érték megmarad, nagyobb ablakban visszajön).
  useEffect(() => {
    if (!open || userH === null) {
      setLimit(null);
      return;
    }
    const update = () => {
      const max = maxHeight();
      setLimit(max < userH ? max : null);
    };
    update();
    window.addEventListener("resize", update);
    return () => window.removeEventListener("resize", update);
  }, [open, userH, maxHeight]);

  useEffect(
    () => () => {
      if (frame.current !== null) cancelAnimationFrame(frame.current);
      document.documentElement.classList.remove("e2-resizing", "e2-resizing-y");
    },
    []
  );

  const applyHeight = (h: number | null, persist: boolean) => {
    setUserH(h);
    if (persist) storeHeight(h);
  };

  const onResizePointerDown = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (e.button !== 0) return;
    e.preventDefault();
    drag.current = { y: e.clientY, h: currentHeight(), max: maxHeight() };
    setResizing(true);
    e.currentTarget.setPointerCapture?.(e.pointerId);
    document.documentElement.classList.add("e2-resizing", "e2-resizing-y");
  };

  const onResizePointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
    const d = drag.current;
    if (!d) return;
    // felfelé húzva nő a táblázat (a grafikon rovására), lefelé húzva csökken
    pending.current = clampBandTableHeight(d.h + (d.y - e.clientY), d.max);
    // legfeljebb képkockánként egy átméretezés (a vászon ResizeObserverrel követi)
    if (frame.current === null) {
      frame.current = requestAnimationFrame(() => {
        frame.current = null;
        if (pending.current !== null) applyHeight(pending.current, false);
      });
    }
  };

  const endResize = (e: ReactPointerEvent<HTMLDivElement>) => {
    if (!drag.current) return;
    drag.current = null;
    setResizing(false);
    e.currentTarget.releasePointerCapture?.(e.pointerId);
    document.documentElement.classList.remove("e2-resizing", "e2-resizing-y");
    if (frame.current !== null) {
      cancelAnimationFrame(frame.current);
      frame.current = null;
    }
    if (pending.current !== null) applyHeight(pending.current, true);
    pending.current = null;
  };

  const onResizeKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    const step = e.shiftKey ? RESIZE_STEP_BIG : RESIZE_STEP;
    const max = maxHeight();
    const cur = currentHeight();
    let next: number | null | undefined;
    if (e.key === "ArrowUp") next = cur + step;
    else if (e.key === "ArrowDown") next = cur - step;
    else if (e.key === "Home") next = EQ_BAND_TABLE_H_MIN;
    else if (e.key === "End") next = max;
    else if (e.key === "Enter") next = null;
    if (next === undefined) return;
    e.preventDefault();
    applyHeight(next === null ? null : clampBandTableHeight(next, max), true);
  };

  const shownH = userH === null ? null : limit !== null ? Math.min(userH, limit) : userH;
  const resizeLabel = t("eq.tableResize");
  const resizeNow = shownH ?? EQ_BAND_TABLE_H_DEFAULT;

  const toggle = () => {
    const next = !open;
    setChoice(next);
    try {
      localStorage.setItem(EQ_BAND_TABLE_OPEN_KEY, next ? "1" : "0");
    } catch {
      /* a tároló nem elérhető: a választás csak erre a munkamenetre szól */
    }
  };

  /** A sor sávja legyen a kiválasztott a megfelelő oldalon (a store többi része ehhez igazodik). */
  const select = (ch: Ch, idx: number) => {
    const st = useDspStore.getState();
    const want: Ch = st.eqSplit ? ch : "L";
    if (st.eqActiveChannel !== want) st.setEqActiveChannel(want);
    if (useDspStore.getState().selectedBandIndex !== idx) st.setSelectedBandIndex(idx);
  };

  const patch = (ch: Ch, idx: number, p: { type?: number; freq?: number; gain?: number; q?: number }, immediate = false) => {
    select(ch, idx);
    useDspStore.getState().updateActiveBands((prev) => prev.map((b, i) => (i === idx ? { ...b, ...p } : b)), immediate);
  };

  /** Új sáv ezen az oldalon: az oldalsó panel "Új sáv" gombjával azonos művelet (a legnagyobb résbe kerül). */
  const add = (ch: Ch) => {
    const st = useDspStore.getState();
    const want: Ch = st.eqSplit ? ch : "L";
    if (st.eqActiveChannel !== want) st.setEqActiveChannel(want);
    st.addEqBand();
  };

  /** A sor sávjának törlése: kijelöli, majd a közös, visszavonható törlést hívja. */
  const remove = (ch: Ch, idx: number) => {
    select(ch, idx);
    deleteSelectedBandWithUndo();
  };

  /** Enter: ugyanaz az oszlop a következő sorban (az utolsó sorból az elsőre nem ugrik). */
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (e.key !== "Enter" || e.shiftKey || e.altKey || e.ctrlKey || e.metaKey) return;
    const el = e.target as HTMLElement;
    if (el.tagName !== "INPUT") return;
    const cell = el.closest<HTMLElement>("[data-col]");
    const row = el.closest<HTMLElement>("[data-band-row]");
    const next = row?.nextElementSibling as HTMLElement | null;
    const target = cell && next ? next.querySelector<HTMLInputElement>(`[data-col="${cell.dataset.col}"] input`) : null;
    if (!target || target.disabled) return;
    // a NumberField a saját Enter-kezelésével előbb elkötelezi az értéket, a fókusz utána lép
    setTimeout(() => {
      target.focus();
      target.select();
    }, 0);
  };

  const addLabel = t("eq.addBand").replace(/^\+\s*/, "");

  const side = (ch: Ch, list: typeof bands, title: string) => {
    const activeHere = eqSplit ? eqActiveChannel === ch : true;
    return (
      <div className="aq-eq-table-side" data-testid={`eq-band-table-${ch.toLowerCase()}`}>
        <div className="aq-eq-table-side-title">
          <span className={`aq-eq-table-dot ${ch === "R" ? "aq-eq-table-dot-r" : ""}`} aria-hidden="true" />
          {title}
          <span className="aq-eq-table-count">{t("eq.tableCount", { n: list.length })}</span>
          <button
            type="button"
            className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-table-add"
            title={t("eq.addBandTitle")}
            disabled={list.length >= 32}
            onClick={() => add(ch)}
            data-testid={`btn-tbl-${ch.toLowerCase()}-add`}
          >
            <Plus size={12} aria-hidden="true" />
            <span>{addLabel}</span>
          </button>
        </div>
        {list.length === 0 ? (
          <p className="aq-eq-table-empty">{t("eq.tableEmpty", { btn: addLabel })}</p>
        ) : (
          <div role="table" aria-label={`${t("eq.table")} – ${title}`} className="aq-eq-table-grid">
            <div role="row" className="aq-eq-table-head">
              <span role="columnheader">#</span>
              <span role="columnheader">{t("eq.tableType")}</span>
              <span role="columnheader">{t("eq.tableFreq")}</span>
              <span role="columnheader">{t("eq.tableGain")}</span>
              <span role="columnheader">Q</span>
              <span role="columnheader" aria-label={t("band.delete")} />
            </div>
            {list.map((b, i) => {
              const cur = activeHere && selectedBandIndex === i;
              const name = (field: string) => t("eq.tableCell", { side: title, n: i + 1, field });
              return (
                <div
                  role="row"
                  key={i}
                  data-band-row={i}
                  data-current={cur || undefined}
                  className="aq-eq-table-row"
                  onFocusCapture={() => select(ch, i)}
                >
                  <span role="cell" className="aq-eq-table-num">
                    <span
                      className="aq-eq-table-chip"
                      style={{ backgroundColor: EQ_BAND_PALETTE[i % EQ_BAND_PALETTE.length] }}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-num`}
                    >
                      {i + 1}
                    </span>
                  </span>
                  <span role="cell" data-col="type">
                    <select
                      className="aq-select aq-eq-table-ctl"
                      value={b.type}
                      aria-label={name(t("eq.tableType"))}
                      onChange={(e) => patch(ch, i, { type: Number(e.target.value) }, true)}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-type`}
                    >
                      {EQ_FILTER_TYPES.map((ft) => (
                        <option key={ft.value} value={ft.value}>
                          {ft.label}
                        </option>
                      ))}
                    </select>
                  </span>
                  <span role="cell" data-col="freq">
                    <NumberField
                      min={10}
                      max={24000}
                      step={1}
                      value={b.freq}
                      format={(v) => String(Math.round(v))}
                      onChange={(freq) => patch(ch, i, { freq })}
                      className="aq-num-input aq-eq-table-ctl"
                      aria-label={name(t("eq.tableFreq"))}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-freq`}
                    />
                  </span>
                  <span role="cell" data-col="gain">
                    <NumberField
                      min={-36}
                      max={36}
                      step={0.1}
                      value={b.gain}
                      format={(v) => v.toFixed(1)}
                      onChange={(gain) => patch(ch, i, { gain })}
                      className="aq-num-input aq-eq-table-ctl"
                      disabled={!bandHasGain(b.type)}
                      aria-label={name(t("eq.tableGain"))}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-gain`}
                    />
                  </span>
                  <span role="cell" data-col="q">
                    <NumberField
                      min={0.05}
                      max={100}
                      step={0.01}
                      value={b.q}
                      format={(v) => v.toFixed(2)}
                      onChange={(q) => patch(ch, i, { q })}
                      className="aq-num-input aq-eq-table-ctl"
                      aria-label={name("Q")}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-q`}
                    />
                  </span>
                  <span role="cell" data-col="del">
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-table-del"
                      title={t("eq.tableDel", { side: title, n: i + 1 })}
                      aria-label={t("eq.tableDel", { side: title, n: i + 1 })}
                      onClick={() => remove(ch, i)}
                      data-testid={`tbl-${ch.toLowerCase()}-${i}-del`}
                    >
                      <X size={12} aria-hidden="true" />
                    </button>
                  </span>
                </div>
              );
            })}
          </div>
        )}
      </div>
    );
  };

  return (
    <section className="aq-eq-table" data-testid="eq-band-table" data-open={open} ref={sectionRef}>
      {/* P2: vízszintes elválasztó a grafikon és a táblázat között, az oldalsó panel méretezőjének mintájára:
          húzás, ↑ / ↓ (Shift: nagyobb lépés), Home / End, Enter vagy dupla kattintás: alapméret */}
      {open && (
        <div
          role="separator"
          aria-orientation="horizontal"
          aria-label={resizeLabel}
          aria-controls="eq-band-table-body"
          aria-valuemin={EQ_BAND_TABLE_H_MIN}
          aria-valuemax={limit ?? EQ_BAND_TABLE_H_MAX_FALLBACK}
          aria-valuenow={resizeNow}
          aria-valuetext={shownH === null ? t("eq.tableResizeDefault") : `${shownH} px`}
          title={resizeLabel}
          tabIndex={0}
          className="aq-eq-table-resizer"
          data-active={resizing ? "true" : undefined}
          data-testid="eq-band-table-resizer"
          onPointerDown={onResizePointerDown}
          onPointerMove={onResizePointerMove}
          onPointerUp={endResize}
          onPointerCancel={endResize}
          onDoubleClick={() => applyHeight(null, true)}
          onKeyDown={onResizeKeyDown}
        />
      )}
      <div className="aq-eq-table-bar">
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
          aria-expanded={open}
          onClick={toggle}
          data-testid="btn-eq-band-table"
        >
          {/* A Sávtáblázat alulról nyílik felfelé (a sávja zárva a kártya alján ül): zárva felfelé, nyitva lefelé
              mutat a nyíl, ahogy a Most szól jelút-során (P4) */}
          {open ? (
            <ChevronDown size={14} strokeWidth={1.8} data-dir="down" aria-hidden="true" />
          ) : (
            <ChevronUp size={14} strokeWidth={1.8} data-dir="up" aria-hidden="true" />
          )}
          <span>{t("eq.table")}</span>
        </button>
        <span className="aq-eq-table-state" data-testid="eq-band-table-state">
          {empty && !open
            ? t(choice === null ? "eq.tableNoneAuto" : "eq.tableNone")
            : eqSplit
              ? t("eq.tableSplitState")
              : t("eq.tableLinkedState")}
        </span>
        {open && <span className="aq-eq-table-hint">{t("eq.tableHint")}</span>}
        {/* Üresen összecsukva az „Új Sáv” itt marad (külön szerkesztésnél a kijelölt oldalra kerül, mint az oldalsó panelen) */}
        {empty && !open && (
          <button
            type="button"
            className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-table-add"
            title={t("eq.addBandTitle")}
            disabled={offline || !hasEngineState}
            onClick={() => useDspStore.getState().addEqBand()}
            data-testid="btn-tbl-head-add"
          >
            <Plus size={12} aria-hidden="true" />
            <span>{addLabel}</span>
          </button>
        )}
      </div>
      {open && !eqOn && (
        <div className="aq-eq-table-off" role="status" data-testid="eq-band-table-off">
          <span>{t("eq.tableOff")}</span>
          <button
            type="button"
            className="aq-btn aq-eq-ctl-sm"
            disabled={offline}
            onClick={() => setModuleEnabled("eq", true)}
            data-testid="btn-eq-band-table-on"
          >
            {t("eq.tableOn")}
          </button>
        </div>
      )}
      {open && (
        <fieldset
          disabled={offline}
          aria-disabled={offline || undefined}
          id="eq-band-table-body"
          ref={bodyRef}
          className="aq-eq-table-body"
          data-sized={shownH !== null || undefined}
          style={shownH !== null ? { height: shownH } : undefined}
          data-dim={!eqOn || undefined}
          data-split={eqSplit || undefined}
        >
          <div className="aq-eq-table-sides" onKeyDown={onKeyDown}>
            {eqSplit ? (
              <>
                {side("L", bands, t("eq.tableLeft"))}
                {side("R", bandsR, t("eq.tableRight"))}
              </>
            ) : (
              side("L", bands, t("eq.tableBoth"))
            )}
          </div>
        </fieldset>
      )}
    </section>
  );
}
