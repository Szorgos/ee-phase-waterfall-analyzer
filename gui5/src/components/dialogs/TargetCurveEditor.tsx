import { useEffect, useLayoutEffect, useMemo, useRef, useState, type KeyboardEvent, type MouseEvent as ReactMouseEvent, type PointerEvent } from "react";
import { ReasonButton } from "@/components/ReasonButton";
import {
  AlertTriangle,
  ArrowLeft,
  CheckCircle2,
  ChevronLeft,
  ChevronRight,
  Copy,
  Download,
  FilePlus2,
  Flame,
  Pencil,
  Plus,
  Redo2,
  Save,
  Trash2,
  Undo2,
  Upload,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { ParamGroup, ParamSlider } from "@/components/ParamControls";
import { PromptDialog } from "@/components/PromptDialog";
import { FORM_KEY, RIG_LABEL } from "@/components/dialogs/hpLabels";
import { chartRange, chartScales, HpFitChart, type ChartRange, type HpChartSeries } from "@/components/dialogs/HpFitChart";
import {
  historyCommitFrom,
  historyInit,
  historyPush,
  historyRedo,
  historyReplace,
  historyUndo,
  type History,
} from "@/dsp/editHistory";
import { interpolateLogF, type FrCurve, type ShelfSpec } from "@/dsp/headphoneTarget";
import { triggerTextDownload } from "@/dsp/presets";
import type { FormFactor, MeasurementRig } from "@/dsp/rigMap";
import {
  NEUTRAL_COMPONENTS,
  NEW_PEAK,
  addPoint,
  bakeTarget,
  basePoints,
  componentsAreNeutral,
  createTargetDoc,
  evaluateTarget,
  exportTarget,
  HEADPHONE_TARGET_KINDS,
  headphoneKindFromMeta,
  loadTargetLibrary,
  movePoint,
  nameTaken,
  readTargetFile,
  removePoint,
  resampleCurve,
  smoothCurve,
  TARGET_FORMS,
  TARGET_LIBRARY_MAX_CHARS,
  TARGET_RIGS,
  targetGrid,
  targetKindFromMeta,
  targetToCurve,
  uniqueTargetName,
  type ImportAlign,
  type LibrarySaveResult,
  type TargetComponents,
  type TargetCurveDoc,
  type TargetExportKind,
  type TargetFileError,
  type TargetKind,
  type TargetMeta,
} from "@/dsp/targetLibrary";
import { translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";

/** Ennél több pont fölött a fogópontok nem jelennek meg (ritkítás után igen). */
export const TARGET_MAX_HANDLES = 64;
const ARROW_DB = 0.5;
const ARROW_DB_FINE = 0.1;
const ARROW_OCT = 1 / 24;
const THIN_PPO = 3;
const SMOOTH_WIDTHS = [1 / 12, 1 / 6, 1 / 3, 1] as const;
const SMOOTH_LABELS = ["1/12", "1/6", "1/3", "1"] as const;
const OVERLAY_DASH = ["4 3", "2 3", "7 3 2 3", "1 2"] as const;

/** Honnan nyílik a szerkesztő: a tárból (egy meglévő elemmel), vagy egy kiinduló görbével (pl. az igazításból). */
export type TargetEditorStart =
  | { kind: "library"; id?: string | null }
  | { kind: "seed"; name: string; base: FrCurve | null; source: string; rig: MeasurementRig; form: FormFactor };

/** A célgörbe-fájl hibájának igaz szövege (a meglévő `hpc.fe.*` szövegekkel, az új kódokra `tgt.fe.*`). */
export function targetFileErrorText(lang: LangCode, e: TargetFileError): string {
  const own = ["bad_json", "wrong_format", "newer_version", "bad_data", "too_many_points"].includes(e.code);
  const body = translate(lang, own ? `tgt.fe.${e.code}` : `hpc.fe.${e.code}`);
  const line = e.line !== undefined ? ` ${translate(lang, "hpc.fe.line", { line: e.line })}` : "";
  return `${e.fileName}: ${body}${line}`;
}

const kb = (chars: number) => Math.ceil(chars / 1024);

/** A mentés hibájának igaz szövege. */
export function saveErrorText(lang: LangCode, r: Extract<LibrarySaveResult, { ok: false }>): string {
  return translate(lang, `tgt.err.${r.error}`, { used: kb(r.chars), max: kb(TARGET_LIBRARY_MAX_CHARS) });
}

const sameDoc = (a: TargetCurveDoc | null | undefined, b: TargetCurveDoc | null | undefined) =>
  Boolean(a && b && JSON.stringify(a) === JSON.stringify(b));

type Confirm = { kind: "discard"; then: () => void } | { kind: "delete" } | null;

/**
 * Célgörbe-szerkesztő és helyi célgörbe-tár: lista, import, alapgörbe + paraméteres összetevők, pontszerkesztés,
 * egymásra rajzolt görbék és különbség, visszavonás, sütés, export és mentés.
 */
export function TargetCurveEditor({
  start,
  onBack,
}: {
  start: TargetEditorStart;
  /** Vissza; ha a szerkesztőben mentés történt, a legutóbb mentett görbe azonosítójával. */
  onBack: (savedId: string | null) => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const items = useTargetLibrary((s) => s.items);
  const chars = useTargetLibrary((s) => s.chars);
  const readOnly = useTargetLibrary((s) => s.readOnly);
  const problem = useTargetLibrary((s) => s.problem);
  const unreadableCount = useTargetLibrary((s) => s.unreadable.length);

  // Kezdőállapot: a tár beolvasása (szinkron, a közös állapot érintése nélkül), majd a megnyitandó görbe. A közös
  // állapotot a rajzolás előtti effektus frissíti, mert renderelés közben más komponens állapota nem változhat.
  const [init] = useState(() => {
    const lib = loadTargetLibrary().items;
    if (start.kind === "seed") {
      const doc = createTargetDoc(
        {
          name: uniqueTargetName(start.name, lib),
          source: start.source,
          rig: start.rig,
          form: start.form,
          kind: headphoneKindFromMeta({ form: start.form }),
        },
        start.base
      );
      return { doc, savedId: null as string | null, mustSave: true };
    }
    const found = lib.find((d) => d.id === start.id) ?? lib[0];
    if (found) return { doc: found, savedId: found.id as string | null, mustSave: false };
    return { doc: createTargetDoc({ name: uniqueTargetName(translate(lang, "tgt.newName"), lib) }), savedId: null, mustSave: false };
  });

  useLayoutEffect(() => {
    useTargetLibrary.getState().reload();
  }, []);

  const [hist, setHist] = useState<History<TargetCurveDoc>>(() => historyInit(init.doc));
  const [savedId, setSavedId] = useState<string | null>(init.savedId);
  const baselineRef = useRef<{ doc: TargetCurveDoc; mustSave: boolean }>({ doc: init.doc, mustSave: init.mustSave });
  const savedInSessionRef = useRef<string | null>(null);
  const draft = hist.present;

  const [sel, setSel] = useState<number | null>(null);
  const [view, setView] = useState<"curves" | "delta">("curves");
  const [compareId, setCompareId] = useState("");
  const [overlays, setOverlays] = useState<string[]>([]);
  const [align, setAlign] = useState<ImportAlign>("1k");
  const [smoothIdx, setSmoothIdx] = useState(1);
  const [feedback, setFeedback] = useState<{ ok: boolean; text: string } | null>(null);
  const [confirm, setConfirm] = useState<Confirm>(null);
  const [renameOpen, setRenameOpen] = useState(false);
  const [frozen, setFrozen] = useState<ChartRange | null>(null);

  const importRef = useRef<HTMLInputElement | null>(null);
  const baseFileRef = useRef<HTMLInputElement | null>(null);
  const svgRef = useRef<SVGSVGElement | null>(null);
  const dragRef = useRef<{ index: number; before: TargetCurveDoc; range: ChartRange } | null>(null);

  const savedDoc = savedId ? items.find((d) => d.id === savedId) : undefined;
  const dirty = useMemo(() => {
    if (baselineRef.current.mustSave) return true;
    return !sameDoc(draft, savedId ? savedDoc : baselineRef.current.doc);
  }, [draft, savedId, savedDoc]);

  // ------------------------------------------------------------ módosítás és előzmény

  const push = (next: TargetCurveDoc, key: string | null = null) => {
    setFeedback(null);
    setHist((h) => historyPush(h, next, key));
  };
  const setComponents = (c: Partial<TargetComponents>, key: string | null) => push({ ...draft, components: { ...draft.components, ...c } }, key);
  const setShelf = (which: "bassShelf" | "trebleShelf", s: Partial<ShelfSpec>, key: string) =>
    setComponents({ [which]: { ...draft.components[which], ...s } }, key);
  const setPeak = (i: number, s: Partial<ShelfSpec>, key: string) =>
    setComponents({ peaks: draft.components.peaks.map((p, k) => (k === i ? { ...p, ...s } : p)) }, key);
  const setMeta = (m: Partial<TargetMeta>, key: string) => push({ ...draft, meta: { ...draft.meta, ...m } }, key);
  const setBase = (base: FrCurve | null) => push({ ...draft, base });

  const pts = basePoints(draft);
  const selIdx = sel !== null && sel < pts.freq.length ? sel : null;
  const handlesShown = pts.freq.length <= TARGET_MAX_HANDLES;

  const loadDoc = (doc: TargetCurveDoc, saved: string | null, mustSave: boolean) => {
    baselineRef.current = { doc, mustSave };
    setHist(historyInit(doc));
    setSavedId(saved);
    setSel(null);
    setFrozen(null);
  };

  const guardDirty = (action: () => void) => {
    if (dirty) setConfirm({ kind: "discard", then: action });
    else action();
  };

  // ------------------------------------------------------------ tárműveletek

  const commitFeedback = (res: LibrarySaveResult, okText: string): boolean => {
    if (res.ok) {
      setFeedback({ ok: true, text: okText });
      return true;
    }
    setFeedback({ ok: false, text: saveErrorText(lang, res) });
    return false;
  };

  const isRoomTarget = targetKindFromMeta(draft.meta) === "room";

  const handleSave = () => {
    const name = draft.meta.name.trim();
    if (!name) {
      setFeedback({ ok: false, text: t("tgt.needName") });
      return;
    }
    if (nameTaken(name, items, draft.id)) {
      setFeedback({ ok: false, text: t("tgt.nameTaken", { name }) });
      return;
    }
    // A már szobagörbeként importált dokumentum fajtája megmarad (`room`); nem írjuk át fejhallgatóra.
    const kind: TargetKind = isRoomTarget ? "room" : headphoneKindFromMeta(draft.meta);
    const doc: TargetCurveDoc = { ...draft, meta: { ...draft.meta, name, kind, modifiedAt: new Date().toISOString() } };
    const res = useTargetLibrary.getState().upsert(doc);
    if (!commitFeedback(res, t("tgt.saved", { name }))) return;
    baselineRef.current = { doc, mustSave: false };
    setHist((h) => historyReplace(h, doc));
    setSavedId(doc.id);
    savedInSessionRef.current = doc.id;
  };

  const handleNew = () =>
    guardDirty(() => {
      setFeedback(null);
      loadDoc(createTargetDoc({ name: uniqueTargetName(t("tgt.newName"), items) }), null, false);
    });

  const handleImportFile = async (file: File) => {
    const res = await readTargetFile(file, align);
    if (!res.ok) {
      setFeedback({ ok: false, text: targetFileErrorText(lang, res.error) });
      return;
    }
    const doc = { ...res.doc, meta: { ...res.doc.meta, name: uniqueTargetName(res.doc.meta.name, items) } };
    loadDoc(doc, null, true);
    setFeedback({ ok: true, text: t("tgt.imported", { name: doc.meta.name, n: basePoints(doc).freq.length }) });
  };

  const handleBaseFile = async (file: File) => {
    const res = await readTargetFile(file, align);
    if (!res.ok) {
      setFeedback({ ok: false, text: targetFileErrorText(lang, res.error) });
      return;
    }
    const d = res.doc;
    setBase(d.base && componentsAreNeutral(d.components) ? d.base : targetToCurve(d));
    setSel(null);
  };

  const handleCopy = () =>
    guardDirty(() => {
      if (!savedDoc) return;
      const now = new Date().toISOString();
      const copy = createTargetDoc(
        { ...savedDoc.meta, name: uniqueTargetName(`${savedDoc.meta.name} (${t("tgt.copySuffix")})`, items), createdAt: now, modifiedAt: now },
        savedDoc.base,
        JSON.parse(JSON.stringify(savedDoc.components)) as TargetComponents,
        now
      );
      const res = useTargetLibrary.getState().upsert(copy);
      if (commitFeedback(res, t("tgt.copied", { name: copy.meta.name }))) {
        loadDoc(copy, copy.id, false);
        savedInSessionRef.current = copy.id;
      }
    });

  const handleRename = (name: string) => {
    if (!savedDoc) return;
    if (nameTaken(name, items, savedDoc.id)) {
      setFeedback({ ok: false, text: t("tgt.nameTaken", { name }) });
      return;
    }
    const doc = { ...savedDoc, meta: { ...savedDoc.meta, name, modifiedAt: new Date().toISOString() } };
    const res = useTargetLibrary.getState().upsert(doc);
    if (!commitFeedback(res, t("tgt.renamed", { name }))) return;
    // A szerkesztett változat neve is követi; a többi mentetlen módosítás megmarad.
    setHist((h) => historyReplace(h, { ...h.present, meta: { ...h.present.meta, name, modifiedAt: doc.meta.modifiedAt } }));
    savedInSessionRef.current = doc.id;
  };

  const handleDelete = () => {
    if (!savedDoc) return;
    const name = savedDoc.meta.name;
    const res = useTargetLibrary.getState().remove(savedDoc.id);
    if (!commitFeedback(res, t("tgt.deleted", { name }))) return;
    if (savedInSessionRef.current === savedDoc.id) savedInSessionRef.current = null;
    const rest = useTargetLibrary.getState().items;
    if (rest[0]) loadDoc(rest[0], rest[0].id, false);
    else loadDoc(createTargetDoc({ name: uniqueTargetName(t("tgt.newName"), rest) }), null, false);
    setOverlays((o) => o.filter((id) => id !== savedDoc.id));
    if (compareId === savedDoc.id) setCompareId("");
  };

  const handleExport = (kind: TargetExportKind) => {
    const { fileName, text } = exportTarget(draft, kind);
    triggerTextDownload(fileName, text);
    setFeedback({ ok: true, text: t("tgt.exported", { file: fileName }) });
  };

  // ------------------------------------------------------------ pontszerkesztés

  const updatePoint = (index: number, f: number, db: number, key: string | null) =>
    push({ ...draft, base: movePoint(pts, index, f, db) }, key);

  const insertPoint = (f: number) => {
    const r = addPoint(pts, f);
    if (r.index < 0) return;
    push({ ...draft, base: r.curve });
    setSel(r.index);
  };

  const addPointNearSelection = () => {
    const n = pts.freq.length;
    if (selIdx === null) return insertPoint(1000);
    const a = selIdx < n - 1 ? selIdx : selIdx - 1;
    insertPoint(Math.sqrt(pts.freq[a]! * pts.freq[a + 1]!));
  };

  const deletePoint = (index: number) => {
    const next = removePoint(pts, index);
    if (next === pts) return;
    push({ ...draft, base: next });
    setSel(next.freq.length > 0 ? Math.min(index, next.freq.length - 1) : null);
  };

  const onHandleKey = (e: KeyboardEvent<SVGCircleElement>, i: number) => {
    const f = pts.freq[i]!;
    const db = pts.db[i]!;
    const step = e.shiftKey ? ARROW_DB_FINE : ARROW_DB;
    let handled = true;
    if (e.key === "ArrowUp") updatePoint(i, f, db + step, `kb-${i}`);
    else if (e.key === "ArrowDown") updatePoint(i, f, db - step, `kb-${i}`);
    else if (e.key === "ArrowRight") updatePoint(i, f * Math.pow(2, ARROW_OCT), db, `kb-${i}`);
    else if (e.key === "ArrowLeft") updatePoint(i, f / Math.pow(2, ARROW_OCT), db, `kb-${i}`);
    else if (e.key === "Delete" || e.key === "Backspace") deletePoint(i);
    else handled = false;
    if (handled) e.preventDefault();
  };

  // ------------------------------------------------------------ grafikon

  const grid = useMemo(() => targetGrid(), []);
  const curveDb = useMemo(() => evaluateTarget(draft, grid), [draft, grid]);
  const neutral = componentsAreNeutral(draft.components);
  const baseDb = useMemo(() => (neutral ? null : interpolateLogF(basePoints(draft), grid)), [draft, grid, neutral]);
  const others = items.filter((d) => d.id !== savedId);
  const compareDoc = compareId ? items.find((d) => d.id === compareId) : undefined;
  const compareDb = useMemo(() => (compareDoc ? evaluateTarget(compareDoc, grid) : null), [compareDoc, grid]);
  const overlayDocs = others.filter((d) => overlays.includes(d.id) && d.id !== compareId);
  const overlayDb = useMemo(() => overlayDocs.map((d) => evaluateTarget(d, grid)), [overlayDocs, grid]);
  const delta = view === "delta" && compareDb !== null;

  const series: HpChartSeries[] = [];
  if (delta) {
    series.push({
      key: "delta",
      label: t("tgt.legDelta", { name: compareDoc!.meta.name }),
      values: curveDb.map((v, i) => v - compareDb[i]!),
      color: "var(--accent-text)",
      width: 2,
    });
  } else {
    overlayDocs.forEach((d, i) => {
      series.push({ key: `ov-${d.id}`, label: d.meta.name, values: overlayDb[i]!, color: "var(--ink-subtle)", dash: OVERLAY_DASH[i % 4], width: 1.25 });
    });
    if (compareDoc && compareDb) {
      series.push({ key: "compare", label: compareDoc.meta.name, values: compareDb, color: "var(--ink)", dash: "5 4", width: 1.25 });
    }
    if (baseDb) series.push({ key: "base", label: t("tgt.legBase"), values: baseDb, color: "var(--ink-muted)", dash: "3 3", width: 1.25 });
    series.push({ key: "curve", label: draft.meta.name || t("tgt.newName"), values: curveDb, color: "var(--accent-text)", width: 2 });
  }
  const autoRange = chartRange(series, delta);
  const range = frozen ?? autoRange;

  const toSvg = (clientX: number, clientY: number): { x: number; y: number } | null => {
    const svg = svgRef.current;
    const m = svg?.getScreenCTM?.();
    if (!svg || !m) return null;
    const p = new DOMPoint(clientX, clientY).matrixTransform(m.inverse());
    return { x: p.x, y: p.y };
  };

  const onHandleDown = (e: PointerEvent<SVGCircleElement>, i: number) => {
    e.stopPropagation();
    e.preventDefault();
    setSel(i);
    setFeedback(null);
    dragRef.current = { index: i, before: draft, range };
    setFrozen(range);
    try {
      svgRef.current?.setPointerCapture(e.pointerId);
    } catch {
      // A rögzítés nélkül is működik, csak a grafikonon kívül megszakad a húzás.
    }
  };

  const onSvgMove = (e: PointerEvent<SVGSVGElement>) => {
    const d = dragRef.current;
    if (!d) return;
    const p = toSvg(e.clientX, e.clientY);
    if (!p) return;
    const sc = chartScales(d.range);
    setHist((h) => {
      const cur = basePoints(h.present);
      return historyReplace(h, { ...h.present, base: movePoint(cur, d.index, sc.freqOf(p.x), sc.dbOf(p.y)) });
    });
  };

  const endDrag = () => {
    const d = dragRef.current;
    if (!d) return;
    dragRef.current = null;
    setFrozen(null);
    setHist((h) => historyCommitFrom(h, d.before));
  };

  const onSvgDoubleClick = (e: ReactMouseEvent<SVGSVGElement>) => {
    if (delta) return;
    const p = toSvg(e.clientX, e.clientY);
    if (!p) return;
    const sc = chartScales(range);
    if (p.x < sc.plot.left || p.x > sc.plot.right || p.y < sc.plot.top || p.y > sc.plot.bottom) return;
    insertPoint(sc.freqOf(p.x));
  };

  useEffect(() => () => {
    dragRef.current = null;
  }, []);

  const overlayHandles = (sc: ReturnType<typeof chartScales>) =>
    delta || !handlesShown
      ? null
      : pts.freq.map((f, i) => {
          if (f < 20 || f > 20000) return null;
          const on = i === selIdx;
          return (
            <circle
              key={`h${i}`}
              cx={sc.xOf(f)}
              cy={sc.yOf(pts.db[i]!)}
              r={on ? 5.5 : 4}
              fill={on ? "var(--accent)" : "var(--surface-0)"}
              stroke="var(--accent-text)"
              strokeWidth={1.5}
              tabIndex={on || (selIdx === null && i === 0) ? 0 : -1}
              role="button"
              aria-label={t("tgt.pointAria", { n: i + 1, hz: Math.round(f), db: pts.db[i]!.toFixed(1) })}
              style={{ cursor: "grab", touchAction: "none" }}
              onPointerDown={(e) => onHandleDown(e, i)}
              onFocus={() => setSel(i)}
              onKeyDown={(e) => onHandleKey(e, i)}
              data-testid="tgt-handle"
              data-index={i}
            />
          );
        });

  // ------------------------------------------------------------ felület

  const libValue = savedId ?? "";
  const canUndo = hist.past.length > 0;
  const canRedo = hist.future.length > 0;
  const status = savedId === null ? t("tgt.stNew") : dirty ? t("tgt.stDirty") : t("tgt.stSaved");
  const baseValue = draft.base ? "points" : "flat";
  const fmtDate = (iso: string) => {
    try {
      return iso ? new Date(iso).toLocaleString(lang) : "";
    } catch {
      return iso;
    }
  };

  return (
    <div className="flex flex-col gap-3 min-w-0" data-testid="tgt-editor">
      {/* Fejléc */}
      <div className="flex flex-wrap items-center gap-x-2 gap-y-1 min-w-0">
        <button
          type="button"
          className="aq-btn h-[28px] text-[12px] shrink-0"
          onClick={() => guardDirty(() => onBack(savedInSessionRef.current))}
          data-testid="tgt-back"
        >
          <ArrowLeft size={13} aria-hidden="true" />
          <span>{t("hpc.back")}</span>
        </button>
        <div className="min-w-[8rem] flex-1 text-[13px] font-semibold text-ink truncate">{t("tgt.title")}</div>
        <span className="text-[11px] text-ink-subtle font-mono tabular-nums shrink-0" data-testid="tgt-usage">
          {t("tgt.usage", { n: items.length, used: kb(chars), max: kb(TARGET_LIBRARY_MAX_CHARS) })}
        </span>
      </div>

      {problem && (
        <div role="alert" className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink" data-testid="tgt-lib-problem">
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span>{t(problem === "newer_version" ? "tgt.libNewer" : problem === "corrupt" ? "tgt.libCorrupt" : "tgt.libUnavailable")}</span>
        </div>
      )}
      {unreadableCount > 0 && (
        <div className="px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted" data-testid="tgt-lib-skipped">
          {t("tgt.libSkipped", { n: unreadableCount })}
        </div>
      )}

      {/* Tár: lista és műveletek */}
      <div className="flex flex-col gap-2">
        <div className="flex flex-wrap items-end gap-2">
          <label className="flex-1 min-w-[220px] flex flex-col gap-1 text-[12px]">
            <span className="text-ink-muted">{t("tgt.libSelect")}</span>
            <select
              className="aq-select w-full"
              value={libValue}
              onChange={(e) => {
                const id = e.target.value;
                const doc = items.find((d) => d.id === id);
                if (doc) guardDirty(() => {
                  setFeedback(null);
                  loadDoc(doc, doc.id, false);
                });
              }}
              data-testid="tgt-lib-select"
            >
              {savedId === null && <option value="">{t("tgt.unsavedItem", { name: draft.meta.name })}</option>}
              {items.map((d) => (
                <option key={d.id} value={d.id}>
                  {d.meta.name}
                </option>
              ))}
            </select>
          </label>
          <span className="text-[11px] text-ink-subtle pb-1.5" data-testid="tgt-status">
            {status}
          </span>
        </div>
        <div className="grid grid-cols-2 min-[420px]:grid-cols-3 sm:grid-cols-5 gap-1.5">
          <button type="button" className="aq-btn h-[28px] text-[12px] justify-center" onClick={handleNew} data-testid="tgt-new">
            <FilePlus2 size={12} aria-hidden="true" />
            <span className="truncate">{t("tgt.new")}</span>
          </button>
          <button type="button" className="aq-btn h-[28px] text-[12px] justify-center" onClick={() => guardDirty(() => importRef.current?.click())} data-testid="tgt-import">
            <Upload size={12} aria-hidden="true" />
            <span className="truncate">{t("tgt.import")}</span>
          </button>
          <ReasonButton className="aq-btn h-[28px] text-[12px] justify-center" reason={readOnly ? t("why.readOnly") : !savedDoc ? t("why.saveFirst") : null} onClick={handleCopy} data-testid="tgt-copy">
            <Copy size={12} aria-hidden="true" />
            <span className="truncate">{t("tgt.copy")}</span>
          </ReasonButton>
          <ReasonButton className="aq-btn h-[28px] text-[12px] justify-center" reason={readOnly ? t("why.readOnly") : !savedDoc ? t("why.saveFirst") : null} onClick={() => setRenameOpen(true)} data-testid="tgt-rename">
            <Pencil size={12} aria-hidden="true" />
            <span className="truncate">{t("tgt.rename")}</span>
          </ReasonButton>
          <ReasonButton className="aq-btn aq-btn-danger-led h-[28px] text-[12px] justify-center" reason={readOnly ? t("why.readOnly") : !savedDoc ? t("why.saveFirst") : null} onClick={() => setConfirm({ kind: "delete" })} data-testid="tgt-delete">
            <Trash2 size={12} aria-hidden="true" />
            <span className="truncate">{t("tgt.delete")}</span>
          </ReasonButton>
        </div>
        <input
          ref={importRef}
          type="file"
          accept=".csv,.txt,.json,.xlsx"
          className="hidden"
          data-testid="tgt-import-input"
          onChange={(e) => {
            const f = e.target.files?.[0];
            e.target.value = "";
            if (f) void handleImportFile(f);
          }}
        />
        <div className="flex flex-wrap items-center gap-2 text-[11px] text-ink-subtle">
          <label className="flex items-center gap-1.5">
            <span className="text-ink-muted">{t("tgt.alignLabel")}</span>
            <select className="aq-select h-[26px] text-[11px]" value={align} onChange={(e) => setAlign(e.target.value as ImportAlign)} data-testid="tgt-align">
              <option value="1k">{t("tgt.align1k")}</option>
              <option value="band">{t("tgt.alignBand")}</option>
            </select>
          </label>
          <span>{t("tgt.importFormats")}</span>
        </div>
      </div>

      <div className="flex flex-wrap gap-3 items-start">
        {/* Grafikon és pontszerkesztés */}
        <div className="flex-1 min-w-[300px] flex flex-col gap-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="aq-seg" role="group" aria-label={t("hpc.chartAria")}>
              <button type="button" aria-pressed={!delta} data-active={!delta ? "true" : "false"} onClick={() => setView("curves")} data-testid="tgt-view-curves">
                {t("hpc.viewCurves")}
              </button>
              <button
                type="button"
                aria-pressed={delta}
                data-active={delta ? "true" : "false"}
                disabled={!compareDoc}
                title={compareDoc ? undefined : t("tgt.deltaNeedsCompare")}
                onClick={() => setView("delta")}
                data-testid="tgt-view-delta"
              >
                {t("tgt.viewDelta")}
              </button>
            </div>
            <label className="flex items-center gap-1.5 text-[11px]">
              <span className="text-ink-muted">{t("tgt.compareWith")}</span>
              <select
                className="aq-select h-[26px] text-[11px] max-w-[200px]"
                value={compareId}
                onChange={(e) => {
                  setCompareId(e.target.value);
                  if (!e.target.value) setView("curves");
                }}
                data-testid="tgt-compare"
              >
                <option value="">{t("tgt.none")}</option>
                {others.map((d) => (
                  <option key={d.id} value={d.id}>
                    {d.meta.name}
                  </option>
                ))}
              </select>
            </label>
          </div>

          <HpFitChart
            grid={grid}
            series={series}
            symmetric={delta}
            range={range}
            ariaLabel={t("tgt.chartAria")}
            testId="tgt-chart"
            svgRef={svgRef}
            overlay={overlayHandles}
            svgProps={{
              role: "group",
              onPointerMove: onSvgMove,
              onPointerUp: endDrag,
              onPointerCancel: endDrag,
              onDoubleClick: onSvgDoubleClick,
              style: { touchAction: "none" },
            }}
          />

          {/* Pontok */}
          <div className="flex flex-wrap items-center gap-1.5 text-[12px]" data-testid="tgt-points">
            <span className="text-ink-muted">{t("tgt.points", { n: pts.freq.length })}</span>
            <button type="button" className="aq-btn aq-btn-ghost h-[26px] w-[26px] p-0 justify-center" aria-label={t("tgt.prevPoint")} disabled={selIdx === 0} onClick={() => setSel(selIdx === null ? 0 : Math.max(0, selIdx - 1))} data-testid="tgt-prev">
              <ChevronLeft size={13} aria-hidden="true" />
            </button>
            <button type="button" className="aq-btn aq-btn-ghost h-[26px] w-[26px] p-0 justify-center" aria-label={t("tgt.nextPoint")} disabled={selIdx === pts.freq.length - 1} onClick={() => setSel(selIdx === null ? 0 : Math.min(pts.freq.length - 1, selIdx + 1))} data-testid="tgt-next">
              <ChevronRight size={13} aria-hidden="true" />
            </button>
            {selIdx !== null && (
              <>
                <input
                  type="number"
                  className="aq-num-input w-[92px]"
                  step={1}
                  min={1}
                  value={Number(pts.freq[selIdx]!.toFixed(1))}
                  aria-label={t("tgt.pointHz")}
                  onChange={(e) => {
                    const v = parseFloat(e.target.value);
                    if (Number.isFinite(v) && v > 0) updatePoint(selIdx, v, pts.db[selIdx]!, `pf-${selIdx}`);
                  }}
                  data-testid="tgt-point-hz"
                />
                <span className="text-ink-subtle">Hz</span>
                <input
                  type="number"
                  className="aq-num-input w-[84px]"
                  step={0.1}
                  value={Number(pts.db[selIdx]!.toFixed(2))}
                  aria-label={t("tgt.pointDb")}
                  onChange={(e) => {
                    const v = parseFloat(e.target.value);
                    if (Number.isFinite(v)) updatePoint(selIdx, pts.freq[selIdx]!, v, `pd-${selIdx}`);
                  }}
                  data-testid="tgt-point-db"
                />
                <span className="text-ink-subtle">dB</span>
              </>
            )}
            <button type="button" className="aq-btn h-[26px] text-[11px]" onClick={addPointNearSelection} data-testid="tgt-add-point">
              <Plus size={11} aria-hidden="true" />
              <span>{t("tgt.addPoint")}</span>
            </button>
            <button type="button" className="aq-btn h-[26px] text-[11px]" disabled={selIdx === null || pts.freq.length <= 2} onClick={() => selIdx !== null && deletePoint(selIdx)} data-testid="tgt-del-point">
              <X size={11} aria-hidden="true" />
              <span>{t("tgt.delPoint")}</span>
            </button>
          </div>
          <div className="flex flex-wrap items-center gap-1.5 text-[12px]">
            <select className="aq-select h-[26px] text-[11px]" value={smoothIdx} onChange={(e) => setSmoothIdx(Number(e.target.value))} aria-label={t("tgt.smoothWidth")} data-testid="tgt-smooth-width">
              {SMOOTH_LABELS.map((l, i) => (
                <option key={l} value={i}>
                  {t("tgt.octFrac", { w: l })}
                </option>
              ))}
            </select>
            <button type="button" className="aq-btn h-[26px] text-[11px]" onClick={() => { setBase(smoothCurve(pts, SMOOTH_WIDTHS[smoothIdx]!)); setSel(null); }} data-testid="tgt-smooth">
              {t("tgt.smooth")}
            </button>
            <button type="button" className="aq-btn h-[26px] text-[11px]" onClick={() => { setBase(resampleCurve(pts, THIN_PPO)); setSel(null); }} data-testid="tgt-thin">
              {t("tgt.thin")}
            </button>
            <span className="flex-1" />
            <ReasonButton className="aq-btn h-[26px] text-[11px]" reason={!canUndo ? t("why.nothingToUndo") : null} onClick={() => { setFeedback(null); setHist(historyUndo); }} data-testid="tgt-undo">
              <Undo2 size={11} aria-hidden="true" />
              <span>{t("tgt.undo")}</span>
            </ReasonButton>
            <ReasonButton className="aq-btn h-[26px] text-[11px]" reason={!canRedo ? t("why.nothingToRedo") : null} onClick={() => { setFeedback(null); setHist(historyRedo); }} data-testid="tgt-redo">
              <Redo2 size={11} aria-hidden="true" />
              <span>{t("tgt.redo")}</span>
            </ReasonButton>
          </div>
          <p className="m-0 text-[11px] leading-snug text-ink-subtle" data-testid="tgt-point-hint">
            {handlesShown ? t("tgt.pointHint") : t("tgt.tooManyPoints", { n: pts.freq.length })}
          </p>

          {others.length > 0 && (
            <fieldset className="m-0 p-0 border-0 flex flex-col gap-1 text-[11px]" data-testid="tgt-overlays">
              <legend className="text-ink-muted mb-1">{t("tgt.overlays")}</legend>
              <div className="flex flex-wrap gap-x-3 gap-y-1 max-h-[72px] overflow-y-auto">
                {others.map((d) => (
                  <label key={d.id} className="inline-flex items-center gap-1.5 text-ink min-w-0">
                    <input
                      type="checkbox"
                      checked={overlays.includes(d.id)}
                      onChange={(e) => setOverlays((o) => (e.target.checked ? [...o, d.id] : o.filter((x) => x !== d.id)))}
                      data-testid={`tgt-overlay-${d.id}`}
                    />
                    <span className="truncate max-w-[160px]" title={d.meta.name}>
                      {d.meta.name}
                    </span>
                  </label>
                ))}
              </div>
            </fieldset>
          )}
        </div>

        {/* Összetevők */}
        <div className="w-[260px] max-w-full shrink-0 flex flex-col gap-2.5" data-testid="tgt-components">
          <label className="flex flex-col gap-1 text-[12px]">
            <span className="text-ink-muted">{t("tgt.base")}</span>
            <select
              className="aq-select w-full"
              value={baseValue}
              onChange={(e) => {
                const v = e.target.value;
                if (v === "flat") setBase(null);
                else if (v === "file") baseFileRef.current?.click();
                else if (v.startsWith("lib:")) {
                  const d = items.find((x) => `lib:${x.id}` === v);
                  if (d) setBase(targetToCurve(d));
                }
                setSel(null);
              }}
              data-testid="tgt-base"
            >
              <option value="flat">{t("tgt.baseFlat")}</option>
              {draft.base && <option value="points">{t("tgt.basePoints", { n: draft.base.freq.length })}</option>}
              {others.map((d) => (
                <option key={d.id} value={`lib:${d.id}`}>
                  {t("tgt.baseFrom", { name: d.meta.name })}
                </option>
              ))}
              <option value="file">{t("tgt.baseFile")}</option>
            </select>
          </label>
          <input
            ref={baseFileRef}
            type="file"
            accept=".csv,.txt,.json,.xlsx"
            className="hidden"
            data-testid="tgt-base-input"
            onChange={(e) => {
              const f = e.target.files?.[0];
              e.target.value = "";
              if (f) void handleBaseFile(f);
            }}
          />

          <ParamGroup title={t("tgt.tiltGroup")}>
            <ParamSlider label={t("hpc.tilt")} value={draft.components.tiltDbPerOct} def={NEUTRAL_COMPONENTS.tiltDbPerOct} min={-3} max={3} step={0.1} unit="dB/oct" sign onChange={(v) => setComponents({ tiltDbPerOct: v }, "tilt")} testId="tgt-tilt" />
            <ParamSlider label={t("tgt.tiltRef")} value={draft.components.tiltRefHz} def={NEUTRAL_COMPONENTS.tiltRefHz} min={100} max={10000} step={10} unit="Hz" onChange={(v) => setComponents({ tiltRefHz: v }, "tiltRef")} testId="tgt-tilt-ref" />
          </ParamGroup>

          {(["bassShelf", "trebleShelf"] as const).map((which) => {
            const s = draft.components[which];
            const bass = which === "bassShelf";
            return (
              <ParamGroup key={which} title={t(bass ? "tgt.bassShelf" : "tgt.trebleShelf")}>
                <ParamSlider label={t("tgt.gain")} value={s.gainDb} def={NEUTRAL_COMPONENTS[which].gainDb} min={-12} max={12} step={0.1} unit="dB" sign onChange={(v) => setShelf(which, { gainDb: v }, `${which}-g`)} testId={`tgt-${bass ? "bass" : "treble"}-gain`} />
                <ParamSlider label={t("tgt.freq")} value={s.freqHz} def={NEUTRAL_COMPONENTS[which].freqHz} min={bass ? 20 : 1000} max={bass ? 1000 : 20000} step={bass ? 1 : 10} unit="Hz" onChange={(v) => setShelf(which, { freqHz: v }, `${which}-f`)} testId={`tgt-${bass ? "bass" : "treble"}-freq`} />
                <ParamSlider label="Q" value={s.q} def={NEUTRAL_COMPONENTS[which].q} min={0.1} max={4} step={0.01} onChange={(v) => setShelf(which, { q: v }, `${which}-q`)} testId={`tgt-${bass ? "bass" : "treble"}-q`} />
              </ParamGroup>
            );
          })}

          <ParamGroup title={t("tgt.peaks", { n: draft.components.peaks.length })}>
            {draft.components.peaks.map((p, i) => (
              <div key={i} className="flex flex-col gap-2 pb-2 border-b border-border last:border-b-0" data-testid="tgt-peak">
                <div className="flex items-center justify-between text-[11px] text-ink-muted">
                  <span>{t("tgt.peakN", { n: i + 1 })}</span>
                  <button
                    type="button"
                    className="aq-btn aq-btn-ghost h-[22px] w-[22px] p-0 justify-center"
                    aria-label={`${t("tgt.removePeak")}: ${t("tgt.peakN", { n: i + 1 })}`}
                    onClick={() => setComponents({ peaks: draft.components.peaks.filter((_, k) => k !== i) }, null)}
                    data-testid={`tgt-peak-remove-${i}`}
                  >
                    <X size={11} aria-hidden="true" />
                  </button>
                </div>
                <ParamSlider label={t("tgt.freq")} value={p.freqHz} def={NEW_PEAK.freqHz} min={20} max={20000} step={1} unit="Hz" onChange={(v) => setPeak(i, { freqHz: v }, `pk${i}-f`)} testId={`tgt-peak-freq-${i}`} />
                <ParamSlider label={t("tgt.gain")} value={p.gainDb} def={NEW_PEAK.gainDb} min={-12} max={12} step={0.1} unit="dB" sign onChange={(v) => setPeak(i, { gainDb: v }, `pk${i}-g`)} testId={`tgt-peak-gain-${i}`} />
                <ParamSlider label="Q" value={p.q} def={NEW_PEAK.q} min={0.1} max={10} step={0.01} onChange={(v) => setPeak(i, { q: v }, `pk${i}-q`)} testId={`tgt-peak-q-${i}`} />
              </div>
            ))}
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px] w-full justify-center"
              disabled={draft.components.peaks.length >= 32}
              onClick={() => setComponents({ peaks: [...draft.components.peaks, { ...NEW_PEAK }] }, null)}
              data-testid="tgt-add-peak"
            >
              <Plus size={12} aria-hidden="true" />
              <span>{t("tgt.addPeak")}</span>
            </button>
          </ParamGroup>

          <ReasonButton className="aq-btn h-[28px] text-[12px] w-full justify-center" reason={neutral ? t("why.defaultSettings") : null} onClick={() => { push(bakeTarget(draft)); setSel(null); }} data-testid="tgt-bake">
            <Flame size={12} aria-hidden="true" />
            <span>{t("tgt.bake")}</span>
          </ReasonButton>
          <p className="m-0 text-[11px] leading-snug text-ink-subtle">{t("tgt.bakeHint")}</p>
        </div>
      </div>

      {/* Fajta: fejhallgatós úton csak headphone vagy iem választható (room soha nem ajánlható fel).
          Meglévő/importált szobacélnál írásvédett felirat jelenik meg, és a fajta room marad. */}
      <div className="flex flex-wrap items-center gap-2 text-[12px]">
        {isRoomTarget ? (
          <div className="flex flex-wrap items-center gap-2" data-testid="tgt-room-readonly">
            <span className="text-ink-muted">{t("tgt.kindLabel")}:</span>
            <span className="text-[11px] text-ink" data-testid="tgt-room-warning">
              {t("tgt.roomWarning")}
            </span>
          </div>
        ) : (
          <label className="flex items-center gap-2">
            <span className="text-ink-muted">{t("tgt.kindLabel")}</span>
            <select
              className="aq-select"
              value={headphoneKindFromMeta(draft.meta)}
              onChange={(e) => {
                const v = e.target.value as TargetKind;
                if (HEADPHONE_TARGET_KINDS.includes(v as Exclude<TargetKind, "room">)) {
                  setMeta({ kind: v }, "m-kind");
                }
              }}
              data-testid="tgt-kind"
            >
              {HEADPHONE_TARGET_KINDS.map((k) => (
                <option key={k} value={k}>
                  {t(k === "iem" ? "tgt.kindIem" : "tgt.kindHeadphone")}
                </option>
              ))}
            </select>
          </label>
        )}
      </div>

      {/* Adatlap */}
      <ParamGroup title={t("tgt.meta")} defaultOpen={false}>
        <div className="grid grid-cols-2 gap-2 text-[12px]" data-testid="tgt-meta">
          <label className="flex flex-col gap-1 col-span-2">
            <span className="text-ink-muted">{t("tgt.name")}</span>
            <input type="text" className="aq-text-input w-full" maxLength={110} value={draft.meta.name} onChange={(e) => setMeta({ name: e.target.value }, "m-name")} data-testid="tgt-name" />
          </label>
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("tgt.author")}</span>
            <input type="text" className="aq-text-input w-full" maxLength={120} value={draft.meta.author} onChange={(e) => setMeta({ author: e.target.value }, "m-author")} data-testid="tgt-author" />
          </label>
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("tgt.source")}</span>
            <input type="text" className="aq-text-input w-full" maxLength={400} value={draft.meta.source} onChange={(e) => setMeta({ source: e.target.value }, "m-source")} data-testid="tgt-source" />
          </label>
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("hpc.rigLabel")}</span>
            <select className="aq-select w-full" value={draft.meta.rig} onChange={(e) => setMeta({ rig: e.target.value as MeasurementRig }, "m-rig")} data-testid="tgt-rig">
              {TARGET_RIGS.map((r) => (
                <option key={r} value={r}>
                  {r === "unknown" ? t("hpc.rigOther") : RIG_LABEL[r]}
                </option>
              ))}
            </select>
          </label>
          <label className="flex flex-col gap-1">
            <span className="text-ink-muted">{t("hpc.formLabel")}</span>
            <select className="aq-select w-full" value={draft.meta.form} onChange={(e) => setMeta({ form: e.target.value as FormFactor }, "m-form")} data-testid="tgt-form">
              {TARGET_FORMS.map((f) => (
                <option key={f} value={f}>
                  {t(FORM_KEY[f])}
                </option>
              ))}
            </select>
          </label>
          <label className="flex flex-col gap-1 col-span-2">
            <span className="text-ink-muted">{t("tgt.description")}</span>
            <textarea className="aq-text-input w-full h-16 py-1.5 resize-y" maxLength={4000} value={draft.meta.description} onChange={(e) => setMeta({ description: e.target.value }, "m-desc")} data-testid="tgt-description" />
          </label>
          <label className="flex flex-col gap-1 col-span-2">
            <span className="text-ink-muted">{t("tgt.license")}</span>
            <input type="text" className="aq-text-input w-full" maxLength={400} value={draft.meta.license} onChange={(e) => setMeta({ license: e.target.value }, "m-license")} data-testid="tgt-license" />
            <span className="text-[11px] text-ink-subtle">{t("tgt.licenseHint")}</span>
          </label>
          <span className="text-[11px] text-ink-subtle col-span-2 font-mono tabular-nums" data-testid="tgt-dates">
            {t("tgt.dates", { created: fmtDate(draft.meta.createdAt), modified: fmtDate(draft.meta.modifiedAt) })}
          </span>
        </div>
      </ParamGroup>

      {/* Export és mentés */}
      <div className="flex flex-col gap-2">
        <span className="text-[12px] text-ink-muted">{t("tgt.export")}</span>
        <div className="grid grid-cols-1 sm:grid-cols-3 gap-1.5">
          {(["json", "csv", "txt"] as const).map((k) => (
            <button key={k} type="button" className="aq-btn h-[28px] text-[12px] justify-center" onClick={() => handleExport(k)} title={exportTarget(draft, k).fileName} data-testid={`tgt-export-${k}`}>
              <Download size={12} aria-hidden="true" />
              <span className="truncate">{t(`tgt.exp.${k}`)}</span>
            </button>
          ))}
        </div>
        <ReasonButton
          className="aq-btn aq-btn-primary h-[30px] text-[12px] w-full justify-center"
          reason={readOnly ? t("why.readOnly") : !dirty && savedId !== null ? t("why.noChanges") : null}
          onClick={handleSave}
          data-testid="tgt-save"
        >
          <Save size={13} aria-hidden="true" />
          <span>{t("tgt.save")}</span>
        </ReasonButton>
      </div>

      {feedback && (
        <div
          role={feedback.ok ? "status" : "alert"}
          className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
            feedback.ok ? "border-ok/60 bg-ok/15 text-ink" : "border-danger/60 bg-danger/15 text-ink"
          }`}
          data-testid="tgt-feedback"
        >
          {feedback.ok ? <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" /> : <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />}
          <span className="min-w-0 break-words">{feedback.text}</span>
        </div>
      )}

      <ConfirmDialog
        open={confirm !== null}
        onOpenChange={(o) => !o && setConfirm(null)}
        title={confirm?.kind === "delete" ? t("tgt.deleteTitle") : t("tgt.discardTitle")}
        description={confirm?.kind === "delete" ? t("tgt.deleteText", { name: savedDoc?.meta.name ?? "" }) : t("tgt.discardText")}
        confirmLabel={confirm?.kind === "delete" ? t("tgt.delete") : t("tgt.discard")}
        onConfirm={() => {
          const c = confirm;
          setConfirm(null);
          if (c?.kind === "delete") handleDelete();
          else if (c?.kind === "discard") c.then();
        }}
      />
      <PromptDialog
        open={renameOpen}
        onOpenChange={setRenameOpen}
        title={t("tgt.renameTitle")}
        initialValue={savedDoc?.meta.name ?? ""}
        confirmLabel={t("tgt.rename")}
        onSubmit={handleRename}
      />
    </div>
  );
}
