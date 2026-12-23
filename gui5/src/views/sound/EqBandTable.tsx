import { useState, type KeyboardEvent } from "react";
import { ChevronDown, ChevronUp, Plus, X } from "lucide-react";
import { NumberField } from "@/components/NumberField";
import { EQ_FILTER_TYPES, bandHasGain } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { EQ_BAND_PALETTE, useDspStore } from "@/store/dspStore";
import { deleteSelectedBandWithUndo } from "./deleteBandWithUndo";

type Ch = "L" | "R";

/** A táblázat nyitva / zárva állása (csak megjelenítés; a motorhoz nem megy). */
export const EQ_BAND_TABLE_OPEN_KEY = "aqulify_eq_band_table_open";

function readOpen(): boolean {
  try {
    return localStorage.getItem(EQ_BAND_TABLE_OPEN_KEY) !== "0";
  } catch {
    return true;
  }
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
  const [open, setOpen] = useState(readOpen);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const toggle = () => {
    const next = !open;
    setOpen(next);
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
            <span>{t("eq.addBand").replace(/^\+\s*/, "")}</span>
          </button>
        </div>
        {list.length === 0 ? (
          <p className="aq-eq-table-empty">{t("eq.tableEmpty")}</p>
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
    <section className="aq-eq-table" data-testid="eq-band-table" data-open={open}>
      <div className="aq-eq-table-bar">
        <button
          type="button"
          className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
          aria-expanded={open}
          onClick={toggle}
          data-testid="btn-eq-band-table"
        >
          {open ? <ChevronUp size={14} strokeWidth={1.8} aria-hidden="true" /> : <ChevronDown size={14} strokeWidth={1.8} aria-hidden="true" />}
          <span>{t("eq.table")}</span>
        </button>
        <span className="aq-eq-table-state" data-testid="eq-band-table-state">
          {eqSplit ? t("eq.tableSplitState") : t("eq.tableLinkedState")}
        </span>
        {open && <span className="aq-eq-table-hint">{t("eq.tableHint")}</span>}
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
          className="aq-eq-table-body"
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
