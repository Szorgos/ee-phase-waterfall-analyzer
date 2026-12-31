import { useEffect, useMemo, useRef, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { ReasonButton } from "@/components/ReasonButton";
import {
  AlertTriangle,
  CheckCircle2,
  Database,
  Download,
  FileText,
  FolderOpen,
  Headphones,
  LibraryBig,
  Search,
  ShieldCheck,
  SlidersHorizontal,
  Upload,
  X,
} from "lucide-react";
import { ExternalMeasurementLinks } from "@/components/dialogs/ExternalMeasurementLinks";
import { HeadphoneFitPanel } from "@/components/dialogs/HeadphoneFitPanel";
import { FORM_KEY, RIG_LABEL } from "@/components/dialogs/hpLabels";
import { OpraBrowser } from "@/components/dialogs/OpraBrowser";
import { TargetCurveEditor, type TargetEditorStart } from "@/components/dialogs/TargetCurveEditor";
import {
  classifyIndexItem,
  ownerFromIndexItem,
  rawMeasurementAvailable,
  RIG_FILTER_KEYS,
  type RigFilterKey,
} from "@/dsp/rigMap";
import {
  applyImportedConfig,
  collectAutoEqOwners,
  downloadAutoEqIndexFallback,
  downloadAutoEqProfileText,
  filterAutoEqItems,
  IMPORT_EQ_RE,
  IMPORT_IR_RE,
  importBaseName,
  importSingleIrPreset,
  parseImportText,
  skippedReasonText,
  skippedSummaryNote,
  type ImportSkippedLine,
  type ApplyImportOutcome,
  type NormalizedImportResult,
} from "@/dsp/importApply";
import { translate } from "@/i18n";
import { loadAutoEqCurveSet, type AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { useAppStore } from "@/store/appStore";
import { attachAutoEqCurves } from "@/store/autoEqCurves";
import { useDspStore } from "@/store/dspStore";
import { useEqFitRequest, type FitSeed } from "@/store/eqFitRequest";
import { useSystemStore } from "@/store/systemStore";
import { folderInputAccept } from "@/ws/nativeBridge";
import {
  ensureImportParserLoaded,
  ensureLocalAutoEqIndexLoaded,
  type AqulifyImportApi,
  type AutoEqIndexItem,
} from "@/utils/sharedScripts";

interface BatchCandidate {
  key: string;
  file: File;
  kind: "eq" | "ir";
  name: string;
  bandsCount?: number;
  /** A fájl kihagyott sorai (EQ-fájlnál), hogy a lista és az összesítő jelezze őket. */
  skipped?: ImportSkippedLine[];
  selected: boolean;
}

/**
 * AutoEq Fejhallgató Kereső & Kézi Profil Importáló dialógus (F-061, F-062).
 * - Közös `../autoeq_index.js` (8 850+ modell) és `../import_parser.js` betöltése másolás nélkül
 * - Online letöltés KIZÁRÓLAG felhasználói kattintásra
 * - Zéró Dupla-Preamp és automatikus Limiter-védelem
 * - Base UI Dialog (R11), nulla window.alert (R12/R16)
 */
export function ImportAutoEqDialog() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const showToast = useSystemStore((s) => s.showToast);

  const open = activeModal === "importAutoEq";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  // Kihagyott sorok rövid jelzése (a régi felület fmt.skipped szövege): darabszám + az első ok
  const skippedNote = (p: NormalizedImportResult): string =>
    p.skipped.length > 0
      ? t("fmt.skipped", { n: p.skipped.length, reason: skippedReasonText(p.skipped[0]!, t) })
      : "";
  // Ha a túlvezérlés elleni védelem a fájl preampja alá állította az értéket, ezt és az eredetit is megnevezzük
  const guardNote = (res: Pick<ApplyImportOutcome, "guardedFilePreamp">): string =>
    res.guardedFilePreamp !== null
      ? ` – ${t("imp.noteGuardFile", { file: res.guardedFilePreamp.toFixed(1) })}`
      : "";

  const [tab, setTab] = useState<"online" | "opra" | "manual">("online");
  const [parserApi, setParserApi] = useState<AqulifyImportApi | null>(null);
  const [parserState, setParserState] = useState<"loading" | "ready" | "missing">("loading");

  // Online fül állapot
  const [indexItems, setIndexItems] = useState<AutoEqIndexItem[]>([]);
  const [indexLoading, setIndexLoading] = useState(false);
  const [indexError, setIndexError] = useState<string | null>(null);
  const [query, setQuery] = useState("");
  const [ownerFilter, setOwnerFilter] = useState("all");
  const [rigFilter, setRigFilter] = useState<RigFilterKey>("all");
  const [downloadingPath, setDownloadingPath] = useState<string | null>(null);
  const [onlineFeedback, setOnlineFeedback] = useState<{ ok: boolean; text: string } | null>(null);
  /** A mért és a célgörbe letöltésének állása a legutóbb betöltött EQ-hoz (az EQ-tól függetlenül). */
  const [curveState, setCurveState] = useState<"loading" | AutoEqCurveSet | null>(null);
  const curveReqRef = useRef(0);
  // A „saját célhoz igazítás” nézet modellje (null: találatlista)
  const [fitItem, setFitItem] = useState<AutoEqIndexItem | null>(null);
  const [fitSeed, setFitSeed] = useState<FitSeed | null>(null);
  // Ugyanaz a nézet a felhasználó saját mérésfájljaival (AutoEq-modell nélkül)
  const [ownFit, setOwnFit] = useState(false);
  // A célgörbe-szerkesztő (a tárból vagy az igazításból nyitva); az igazító panel közben rejtve, de csatolva marad.
  const [editor, setEditor] = useState<{ start: TargetEditorStart; onSaved?: (id: string) => void } | null>(null);

  // Kézi fül állapot
  const [manualText, setManualText] = useState("");
  const [manualFileName, setManualFileName] = useState("");
  const [detected, setDetected] = useState<NormalizedImportResult | null>(null);
  const [manualFeedback, setManualFeedback] = useState<{ ok: boolean; text: string } | null>(null);
  const [batchItems, setBatchItems] = useState<BatchCandidate[]>([]);
  const [batchBusy, setBatchBusy] = useState(false);
  const fileCacheRef = useRef<Map<string, File>>(new Map());
  const fileInputRef = useRef<HTMLInputElement | null>(null);
  const folderInputRef = useRef<HTMLInputElement | null>(null);

  // Megnyitáskor tiszta nézet; a grafikon alatti gombbal nyitva rögtön az igazító, a mérés és a cél kiválasztva
  useEffect(() => {
    if (!open) return;
    setOnlineFeedback(null);
    setCurveState(null);
    setManualFeedback(null);
    setFitItem(null);
    setFitSeed(null);
    setOwnFit(false);
    setEditor(null);
  }, [open]);
  const fitRequest = useEqFitRequest((s) => s.request);
  useEffect(() => {
    if (!open || !fitRequest) return;
    setTab("online");
    setFitItem(fitRequest.item);
    setFitSeed(fitRequest.seed);
    useEqFitRequest.getState().clear();
  }, [open, fitRequest]);

  // Közös scriptek betöltése megnyitáskor (kizárólag lokális fájlokból, nulla háttér-hálózati kérés!)
  useEffect(() => {
    if (!open) return;
    let alive = true;
    setParserState("loading");
    void ensureImportParserLoaded().then((api) => {
      if (!alive) return;
      setParserApi(api);
      setParserState(api ? "ready" : "missing");
    });

    if (indexItems.length === 0) {
      setIndexLoading(true);
      void ensureLocalAutoEqIndexLoaded().then((items) => {
        if (!alive) return;
        setIndexLoading(false);
        if (items && items.length > 0) {
          setIndexItems(items);
          setIndexError(null);
        } else {
          setIndexError("local_missing");
        }
      });
    }
    return () => {
      alive = false;
    };
  }, [open, indexItems.length]);

  // Élő formátumfelismerés a kézi szövegmezőnél
  useEffect(() => {
    if (!parserApi || !manualText.trim()) {
      setDetected(null);
      return;
    }
    try {
      setDetected(parseImportText(manualText, parserApi));
    } catch {
      setDetected(null);
    }
  }, [manualText, parserApi]);

  const owners = useMemo(() => collectAutoEqOwners(indexItems), [indexItems]);
  const filtered = useMemo(
    () => filterAutoEqItems(indexItems, query, ownerFilter, rigFilter),
    [indexItems, query, ownerFilter, rigFilter]
  );
  const shown = useMemo(() => filtered.slice(0, 60), [filtered]);

  const handleLoadOnlineIndexManually = async () => {
    setIndexLoading(true);
    setIndexError(null);
    try {
      const items = await downloadAutoEqIndexFallback();
      setIndexItems(items);
    } catch (e) {
      setIndexError(e instanceof Error ? e.message : "network");
    } finally {
      setIndexLoading(false);
    }
  };

  const handleDownloadAutoEq = async (hp: AutoEqIndexItem) => {
    const api = parserApi ?? (await ensureImportParserLoaded());
    if (!api) return;
    setDownloadingPath(hp.path);
    setOnlineFeedback(null);
    setCurveState(null);
    // Ugyanarra a kattintásra a mért és a célgörbe is; az EQ nem vár rájuk, és a hibájuk nem buktatja el
    const req = ++curveReqRef.current;
    const curves = loadAutoEqCurveSet(hp);
    try {
      const text = await downloadAutoEqProfileText(hp);
      const parsed = parseImportText(text, api);
      if (parsed.bandsL.length === 0 && parsed.bandsR.length === 0) {
        setOnlineFeedback({ ok: false, text: t("imp.noBandsDownloaded") });
        return;
      }
      const presetName = hp.source ? `${hp.name} (${hp.source})` : hp.name;
      const res = await applyImportedConfig(parsed, {
        resetOtherModules: false,
        kind: "autoeq",
        presetName,
        measurement: { name: hp.name, path: hp.path, source: hp.source },
        eqFor: { claim: "exact" },
      });
      if (res.ok) {
        const note = skippedNote(parsed);
        const msg = `${presetName} · Preamp ${res.finalPreamp.toFixed(1)} dB${guardNote(res)}${note}`;
        setOnlineFeedback({ ok: true, text: msg });
        showToast(msg, note ? "warn" : "ok");
        setCurveState("loading");
        void attachAutoEqCurves(res.savedPresetName ?? presetName, hp, curves).then((set) => {
          if (curveReqRef.current === req) setCurveState(set);
        });
      }
    } catch (e) {
      const err = e instanceof Error ? e.message : "?";
      setOnlineFeedback({ ok: false, text: t("imp.dlFail", { name: hp.name, err }) });
    } finally {
      setDownloadingPath(null);
    }
  };

  const curveText = (c: "loading" | AutoEqCurveSet): string => {
    if (c === "loading") return t("imp.curvesLoading");
    const view = t("view.sound");
    const noRaw = c.measurementError?.kind === "no_raw";
    if (!c.targetName && (noRaw || c.measurement)) {
      return `${noRaw ? t("hpc.noRaw") : t("imp.curvesMeasOnly", { view })} ${t("hpc.targetUnknownRig")}`;
    }
    if (!c.targetCurve || (!c.measurement && !noRaw)) return t("imp.curvesFail", { view });
    return noRaw ? t("imp.curvesNoRaw") : t("imp.curvesOk", { view });
  };

  const ingestFileList = async (files: FileList | null) => {
    if (!files || files.length === 0) return;
    const api = parserApi ?? (await ensureImportParserLoaded());
    setManualFeedback(null);

    const eqFiles: File[] = [];
    const irFiles: File[] = [];
    for (const f of Array.from(files)) {
      const rel = (f as File & { webkitRelativePath?: string }).webkitRelativePath || f.name;
      fileCacheRef.current.set(rel.replace(/\\/g, "/").toLowerCase(), f);
      fileCacheRef.current.set(f.name.toLowerCase(), f);
      if (IMPORT_EQ_RE.test(f.name)) eqFiles.push(f);
      else if (IMPORT_IR_RE.test(f.name)) irFiles.push(f);
    }

    // 1 darab EQ fájl (+ opcionális kísérő WAV): közvetlenül a szövegdobozba kerül
    if (eqFiles.length === 1 && irFiles.length === 0) {
      const f = eqFiles[0]!;
      const txt = await f.text();
      setBatchItems([]);
      setManualFileName(importBaseName(f.name));
      setManualText(txt);
      return;
    }

    // Kötegelt / mappás import lista összeállítása
    const candidates: BatchCandidate[] = [];
    // A semmit nem adó (ezért listába sem kerülő) fájlok kihagyott sorai: ezeket is jelezzük
    const droppedSkipped: ImportSkippedLine[][] = [];
    for (const f of eqFiles) {
      const txt = await f.text();
      if (!api) continue;
      const p = parseImportText(txt, api);
      if (p.bandsL.length > 0 || p.bandsR.length > 0 || p.delayLMs > 0 || p.delayRMs > 0) {
        candidates.push({
          key: `eq:${f.name}:${f.size}`,
          file: f,
          kind: "eq",
          name: importBaseName(f.name) || f.name,
          bandsCount: p.bandsL.length + p.bandsR.length,
          skipped: p.skipped,
          selected: true,
        });
      } else if (p.skipped.length > 0) {
        droppedSkipped.push(p.skipped);
      }
    }
    for (const f of irFiles) {
      candidates.push({
        key: `ir:${f.name}:${f.size}`,
        file: f,
        kind: "ir",
        name: importBaseName(f.name) || f.name,
        selected: true,
      });
    }

    if (candidates.length === 0) {
      setManualFeedback({ ok: false, text: t("imp.folderEmpty") + skippedSummaryNote(droppedSkipped, t) });
    }
    setBatchItems(candidates);
  };

  const handleApplyManualText = async () => {
    const api = parserApi ?? (await ensureImportParserLoaded());
    if (!api || !manualText.trim()) return;
    const parsed = parseImportText(manualText, api);
    const res = await applyImportedConfig(parsed, {
      resetOtherModules: true,
      kind: "import",
      presetName: manualFileName || t("imp.defaultName"),
      fileCache: fileCacheRef.current,
    });
    if (!res.ok) {
      setManualFeedback({ ok: false, text: t("imp.noParam") + skippedNote(parsed) });
      return;
    }
    if (res.missingConvFiles.length > 0) {
      setManualFeedback({
        ok: false,
        text: `${t("cv.missingFiles")} ${res.missingConvFiles.join(", ")}`,
      });
      return;
    }
    const note = skippedNote(parsed);
    const msg = `${res.savedPresetName} · Preamp ${res.finalPreamp.toFixed(1)} dB${guardNote(res)}${note}`;
    setManualFeedback({ ok: true, text: msg });
    showToast(msg, note ? "warn" : "ok");
  };

  const handleApplyBatch = async () => {
    const api = parserApi ?? (await ensureImportParserLoaded());
    if (!api) return;
    const chosen = batchItems.filter((b) => b.selected);
    if (chosen.length === 0) return;

    setBatchBusy(true);
    let eqCount = 0;
    let irCount = 0;
    let irDup = 0;
    const irFailed: string[] = [];
    const skippedLists: ImportSkippedLine[][] = [];

    for (const item of chosen) {
      if (item.kind === "eq") {
        const txt = await item.file.text();
        const parsed = parseImportText(txt, api);
        const res = await applyImportedConfig(parsed, {
          resetOtherModules: false,
          kind: "import",
          presetName: item.name,
          fileCache: fileCacheRef.current,
        });
        if (res.ok) {
          eqCount++;
          skippedLists.push(parsed.skipped);
        }
      } else {
        if (!connected) {
          irFailed.push(item.name);
          continue;
        }
        const res = await importSingleIrPreset(item.file);
        if (res.duplicate) irDup++;
        else if (res.ok) irCount++;
        else irFailed.push(item.name);
      }
    }

    // Ha pontosan 1 IR lett importálva és 0 EQ, azonnal betöltjük (L16065)
    if (irCount === 1 && eqCount === 0) {
      const firstIr = chosen.find((c) => c.kind === "ir");
      if (firstIr) useDspStore.getState().selectPreset(firstIr.name);
    }

    const parts: string[] = [];
    // A kihagyott sorok jelzése ugyanaz, mint az egyfájlos importnál: darabszám + az első ok
    const note = skippedSummaryNote(skippedLists, t);
    if (eqCount > 0) parts.push(t("imp.folderDone", { count: eqCount }) + note);
    if (irCount > 0) parts.push(t("imp.folderDoneIrN", { n: irCount }));
    if (irDup > 0) parts.push(t("imp.irSame", { n: irDup }));
    if (irFailed.length > 0) {
      parts.push(
        connected
          ? t("imp.irFailed", { names: irFailed.join(", ") })
          : t("imp.irNeedsEngine")
      );
    }
    const text = parts.join(" ");
    setManualFeedback({ ok: irFailed.length === 0, text });
    if (eqCount > 0) showToast(text, note || irFailed.length > 0 ? "warn" : "ok");
    setBatchBusy(false);
  };

  const selectedBatchCount = batchItems.filter((b) => b.selected).length;
  const parserReason = !parserApi
    ? parserState === "missing"
      ? t("why.importParserMissing")
      : t("np.loading")
    : null;

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeModal()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide flex flex-col max-h-[86vh]"
          data-testid="dialog-import-autoeq"
        >
          {/* Fejléc */}
          <div className="flex items-center justify-between gap-2 pb-3 border-b border-border shrink-0">
            <div className="flex items-center gap-2 min-w-0">
              <Headphones size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink truncate">
                {t("imp.title")}
              </Dialog.Title>
            </div>
            <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("common.close")}>
              <X size={14} aria-hidden="true" />
            </Dialog.Close>
          </div>

          {/* 2 fül: Online | Kézi */}
          <div className="flex items-center justify-between gap-2 py-2.5 shrink-0">
            {/* Keskeny képernyőn (telefon) a három hosszú fülfelirat nem fér el egy sorban: ott egymás alá kerülnek */}
            <div className="aq-seg max-sm:grid-flow-row! max-sm:w-full" role="tablist">
              <button
                type="button"
                role="tab"
                aria-selected={tab === "online"}
                data-active={tab === "online" ? "true" : "false"}
                onClick={() => setTab("online")}
                data-testid="import-tab-online"
              >
                <Search size={12} aria-hidden="true" />
                <span>{t("imp.tabOnline")}</span>
              </button>
              <button
                type="button"
                role="tab"
                aria-selected={tab === "opra"}
                data-active={tab === "opra" ? "true" : "false"}
                onClick={() => setTab("opra")}
                data-testid="import-tab-opra"
              >
                <Database size={12} aria-hidden="true" />
                <span>{t("imp.tabOpra")}</span>
              </button>
              <button
                type="button"
                role="tab"
                aria-selected={tab === "manual"}
                data-active={tab === "manual" ? "true" : "false"}
                onClick={() => setTab("manual")}
                data-testid="import-tab-manual"
              >
                <FileText size={12} aria-hidden="true" />
                <span>{t("imp.tabManual")}</span>
              </button>
            </div>
          </div>

          {/* Tartalom (saját görgethető sáv) */}
          <div className="flex-1 min-h-0 overflow-y-auto pe-1 flex flex-col gap-3">
            {tab === "opra" && <OpraBrowser t={t} lang={lang} />}
            {tab === "online" && editor && (
              <TargetCurveEditor
                start={editor.start}
                onBack={(savedId) => {
                  const cb = editor.onSaved;
                  setEditor(null);
                  if (savedId && cb) cb(savedId);
                }}
              />
            )}
            {tab === "online" && (fitItem || ownFit) ? (
              <div className={editor ? "hidden" : "contents"}>
                <HeadphoneFitPanel
                  item={fitItem}
                  seed={fitSeed}
                  onBack={() => {
                    setFitItem(null);
                    setFitSeed(null);
                    setOwnFit(false);
                  }}
                  onOpenEditor={(start, onSaved) => setEditor({ start, onSaved })}
                />
              </div>
            ) : tab === "opra" || (tab === "online" && editor) ? null : tab === "online" ? (
              <>
                <div className="flex flex-wrap items-center gap-2">
                  <input
                    type="text"
                    className="aq-text-input basis-full sm:basis-[220px] sm:flex-1"
                    value={query}
                    onChange={(e) => setQuery(e.target.value)}
                    placeholder={t("imp.searchPh")}
                    aria-label={t("imp.tabOnline")}
                    data-testid="autoeq-search-input"
                  />
                  {/* Minden találat az AutoEq-adatbázisból való: mérő (útvonal első tagja) és mérőfej szerint válogat. */}
                  <div className="flex items-center gap-2 basis-full sm:basis-auto min-w-0">
                    <select
                      className="aq-select flex-1 min-w-0 sm:flex-initial sm:max-w-[200px]"
                      value={ownerFilter}
                      onChange={(e) => setOwnerFilter(e.target.value)}
                      aria-label={t("hpc.srcFilterLabel")}
                      title={t("hpc.srcFilterLabel")}
                      data-testid="autoeq-source-filter"
                    >
                      <option value="all">{t("hpc.srcAllOwners")}</option>
                      {owners.map(({ owner, count }) => (
                        <option key={owner} value={owner}>
                          {owner} ({count})
                        </option>
                      ))}
                    </select>
                    <select
                      className="aq-select flex-1 min-w-0 sm:flex-initial sm:max-w-[180px]"
                      value={rigFilter}
                      onChange={(e) => setRigFilter(e.target.value as RigFilterKey)}
                      aria-label={t("hpc.rigFilterLabel")}
                      title={t("hpc.rigFilterLabel")}
                      data-testid="autoeq-rig-filter"
                    >
                      {RIG_FILTER_KEYS.map((key) => {
                        const label =
                          key === "all"
                            ? t("hpc.rigAll")
                            : key === "other"
                              ? t("hpc.rigOther")
                              : RIG_LABEL[key];
                        return (
                          <option key={key} value={key}>
                            {label}
                          </option>
                        );
                      })}
                    </select>
                  </div>
                  <button
                    type="button"
                    className="aq-btn h-[30px] text-[12px]"
                    onClick={() => {
                      setOnlineFeedback(null);
                      setOwnFit(true);
                    }}
                    title={t("hpc.ownBtnHint")}
                    data-testid="btn-own-measurement"
                  >
                    <Upload size={13} aria-hidden="true" />
                    <span>{t("hpc.ownBtn")}</span>
                  </button>
                  <button
                    type="button"
                    className="aq-btn h-[30px] text-[12px]"
                    onClick={() => {
                      setOnlineFeedback(null);
                      setEditor({ start: { kind: "library" } });
                    }}
                    title={t("tgt.libBtnHint")}
                    data-testid="btn-target-library"
                  >
                    <LibraryBig size={13} aria-hidden="true" />
                    <span>{t("tgt.title")}</span>
                  </button>
                </div>

                {/* Dupla-preamp védelem infó */}
                <div className="flex items-start gap-2 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted">
                  <ShieldCheck size={14} className="text-ok shrink-0 mt-0.5" aria-hidden="true" />
                  <span>
                    <strong className="text-ink">{t("imp.zeroDouble")}</strong>{" "}
                    {t("imp.zeroDoubleText")}
                  </span>
                </div>

                {/* Találatszám */}
                <div className="flex items-center justify-between text-[11px] text-ink-subtle font-mono">
                  <span>
                    {indexLoading
                      ? t("lib.loading")
                      : t("imp.resultCount", {
                          n: filtered.length,
                          total: indexItems.length,
                        })}
                  </span>
                  {indexError === "local_missing" && (
                    <button
                      type="button"
                      className="aq-btn h-[24px] text-[11px]"
                      onClick={handleLoadOnlineIndexManually}
                    >
                      <Download size={11} aria-hidden="true" />
                      <span>{t("imp.load")} (GitHub)</span>
                    </button>
                  )}
                </div>

                {onlineFeedback && (
                  <div
                    role={onlineFeedback.ok ? "status" : "alert"}
                    className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
                      onlineFeedback.ok
                        ? "border-ok/60 bg-ok/15 text-ink"
                        : "border-danger/60 bg-danger/15 text-ink"
                    }`}
                  >
                    {onlineFeedback.ok ? (
                      <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" />
                    ) : (
                      <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    )}
                    <span>{onlineFeedback.text}</span>
                  </div>
                )}

                {curveState && (
                  <p className="m-0 px-3 text-[12px] text-ink-muted" role="status" data-testid="autoeq-curves-status">
                    {curveText(curveState)}
                  </p>
                )}

                {/* Találatlista (első 60 elem, mint 4.0 L12855) */}
                <div
                  className="rounded-md border border-border bg-surface-0 overflow-hidden max-h-[320px] overflow-y-auto"
                  data-testid="autoeq-results"
                >
                  {shown.length === 0 ? (
                    <div className="p-6 text-center text-[12px] text-ink-muted">
                      {indexLoading ? t("lib.loading") : t("imp.noResult", { n: indexItems.length }).replace(/<[^>]+>/g, " ")}
                    </div>
                  ) : (
                    shown.map((hp, rowIdx) => {
                      const busy = downloadingPath === hp.path;
                      const canFit = rawMeasurementAvailable(hp);
                      const owner = ownerFromIndexItem(hp);
                      const { rig, form } = classifyIndexItem(hp);
                      const rigLabel = rig === "unknown" ? t("hpc.unknown") : RIG_LABEL[rig];
                      const formLabel = t(FORM_KEY[form]);
                      const noRawId = !canFit ? `autoeq-noraw-${rowIdx}` : undefined;
                      return (
                        <div
                          key={`${hp.path}-${hp.source}`}
                          className="flex flex-col sm:flex-row sm:items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]"
                          data-testid="autoeq-row"
                        >
                          <div className="min-w-0 flex-1">
                            <div className="flex items-center gap-1.5 min-w-0">
                              <span className="font-medium text-ink truncate" title={hp.name}>
                                {hp.name}
                              </span>
                              {!canFit && (
                                <span
                                  className="shrink-0 px-1.5 py-0.5 rounded-sm border border-warn/50 bg-warn/15 text-[10px] font-medium text-ink leading-none"
                                  data-testid="autoeq-eqonly-badge"
                                >
                                  {t("hpc.eqOnlyBadge")}
                                </span>
                              )}
                            </div>
                            <div
                              className="font-mono text-[10px] text-ink-subtle truncate"
                              title={`${hp.source} · ${hp.path}`}
                              data-testid="autoeq-row-meta"
                            >
                              {owner} · {rigLabel} · {formLabel}
                            </div>
                            {!canFit && (
                              <div
                                id={noRawId}
                                className="text-[10px] text-ink-subtle truncate"
                                title={t("hpc.noRaw")}
                                data-testid="autoeq-noraw-note"
                              >
                                {t("hpc.noRaw")}
                              </div>
                            )}
                          </div>
                          <div className="flex items-center gap-1.5 shrink-0">
                            <button
                              type="button"
                              className="aq-btn h-[26px] text-[11px] flex-1 sm:flex-initial sm:w-[185px] justify-center"
                              disabled={!canFit || downloadingPath !== null}
                              onClick={() => {
                                setOnlineFeedback(null);
                                setFitSeed(null);
                                setFitItem(hp);
                              }}
                              title={canFit ? t("hpc.fitBtnHint") : t("hpc.noRaw")}
                              aria-describedby={noRawId}
                              data-testid="btn-autoeq-fit"
                            >
                              <SlidersHorizontal size={11} aria-hidden="true" />
                              <span className="truncate">{t("hpc.fitBtn")}</span>
                            </button>
                            <button
                              type="button"
                              className="aq-btn h-[26px] text-[11px] flex-1 sm:flex-initial sm:w-[185px] justify-center"
                              disabled={downloadingPath !== null}
                              onClick={() => handleDownloadAutoEq(hp)}
                              data-testid={`btn-autoeq-load`}
                            >
                              <Download size={11} aria-hidden="true" />
                              <span className="truncate">{busy ? t("imp.downloading") : t("imp.load")}</span>
                            </button>
                          </div>
                        </div>
                      );
                    })
                  )}
                </div>

                {/* További mérések a forrás oldalán (C lépés): csak külső hivatkozások */}
                <ExternalMeasurementLinks t={t} />
              </>
            ) : (
              <>
                {/* Kézi fül: Fájl / Mappa tallózás */}
                <div className="flex flex-wrap items-center gap-2">
                  <input
                    ref={fileInputRef}
                    type="file"
                    accept=".txt,.csv,.yml,.yaml,.wav,.irs"
                    multiple
                    className="hidden"
                    onChange={(e) => void ingestFileList(e.target.files)}
                  />
                  <input
                    ref={folderInputRef}
                    type="file"
                    multiple
                    accept={folderInputAccept()}
                    {...({ webkitdirectory: "" } as Record<string, string>)}
                    className="hidden"
                    onChange={(e) => void ingestFileList(e.target.files)}
                    data-testid="manual-folder-input"
                  />

                  <button
                    type="button"
                    className="aq-btn h-[30px] text-[12px]"
                    onClick={() => fileInputRef.current?.click()}
                    data-testid="btn-manual-browse-files"
                  >
                    <Upload size={13} aria-hidden="true" />
                    <span>{t("imp.browse")}</span>
                  </button>
                  <button
                    type="button"
                    className="aq-btn h-[30px] text-[12px]"
                    onClick={() => folderInputRef.current?.click()}
                    data-testid="btn-manual-browse-folder"
                  >
                    <FolderOpen size={13} aria-hidden="true" />
                    <span>{t("imp.addFolder")}</span>
                  </button>
                  {manualFileName && (
                    <span className="font-mono text-[11px] text-ink-muted truncate">
                      {manualFileName}
                    </span>
                  )}
                </div>

                {/* Kötegelt import doboz */}
                {batchItems.length > 0 && (
                  <div className="rounded-md border border-border bg-surface-0 p-3 flex flex-col gap-2">
                    <div className="flex items-center justify-between gap-2 text-[12px]">
                      <span className="font-medium text-ink">{t("imp.folderTitle")}</span>
                      <button
                        type="button"
                        className="aq-btn h-[24px] text-[11px]"
                        onClick={() =>
                          setBatchItems((prev) => {
                            const allOn = prev.every((x) => x.selected);
                            return prev.map((x) => ({ ...x, selected: !allOn }));
                          })
                        }
                      >
                        {t("imp.selectAll", { n: batchItems.length })}
                      </button>
                    </div>
                    <div className="max-h-[160px] overflow-y-auto flex flex-col gap-1">
                      {batchItems.map((b, i) => (
                        <label
                          key={b.key}
                          className="flex items-center justify-between gap-2 px-2 py-1 rounded-sm hover:bg-surface-2 text-[12px] cursor-pointer"
                        >
                          <div className="flex items-center gap-2 min-w-0">
                            <input
                              type="checkbox"
                              checked={b.selected}
                              onChange={(e) =>
                                setBatchItems((prev) =>
                                  prev.map((x, idx) =>
                                    idx === i ? { ...x, selected: e.target.checked } : x
                                  )
                                )
                              }
                            />
                            <span className="truncate text-ink">{b.name}</span>
                          </div>
                          <span className="font-mono text-[10px] text-ink-subtle shrink-0">
                            {b.kind === "ir"
                              ? t("imp.kindIr")
                              : `${t("imp.kindEq")} · ${t("imp.bands", { n: b.bandsCount ?? 0 })}`}
                            {b.skipped && b.skipped.length > 0 && (
                              <span
                                className="text-warn"
                                title={skippedReasonText(b.skipped[0]!, t)}
                                data-testid="batch-item-skipped"
                              >
                                {` · ${t("imp.skippedN", { n: b.skipped.length })}`}
                              </span>
                            )}
                          </span>
                        </label>
                      ))}
                    </div>
                    <div className="flex justify-end">
                      <ReasonButton
                        className="aq-btn aq-btn-primary h-[28px] text-[12px]"
                        reason={parserReason ?? (batchBusy ? t("why.busy") : selectedBatchCount === 0 ? t("why.selectOne") : null)}
                        onClick={() => void handleApplyBatch()}
                        data-testid="btn-batch-import"
                      >
                        {t("imp.folderImportN", { n: selectedBatchCount })}
                      </ReasonButton>
                    </div>
                  </div>
                )}

                {/* Szövegbeillesztés */}
                <label className="flex flex-col gap-1 text-[12px]">
                  <div className="flex items-center justify-between gap-2">
                    <span className="text-ink-muted">{t("imp.detected")}</span>
                    {detected && (
                      <span
                        className="font-mono text-[11px] text-accent"
                        data-testid="manual-detected-format"
                      >
                        {detected.format} ·{" "}
                        {t("imp.bands", {
                          n: detected.eqSplit
                            ? detected.bandsL.length + detected.bandsR.length
                            : detected.bandsL.length,
                        })}
                        {detected.eqSplit ? " (L/R)" : ""}
                        {detected.delayLMs > 0 || detected.delayRMs > 0
                          ? ` · Delay ${detected.delayLMs}/${detected.delayRMs} ms`
                          : ""}
                        {skippedNote(detected)}
                      </span>
                    )}
                  </div>
                  <textarea
                    className="aq-text-input h-40 py-2 font-mono text-[11px] resize-y w-full"
                    value={manualText}
                    onChange={(e) => setManualText(e.target.value)}
                    placeholder={t("imp.textPh")}
                    data-testid="manual-eq-textarea"
                  />
                </label>

                {manualFeedback && (
                  <div
                    role={manualFeedback.ok ? "status" : "alert"}
                    data-testid="manual-feedback"
                    className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
                      manualFeedback.ok
                        ? "border-ok/60 bg-ok/15 text-ink"
                        : "border-danger/60 bg-danger/15 text-ink"
                    }`}
                  >
                    {manualFeedback.ok ? (
                      <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" />
                    ) : (
                      <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    )}
                    <span>{manualFeedback.text}</span>
                  </div>
                )}

                <div className="flex justify-end gap-2 aq-actions">
                  <ReasonButton
                    className="aq-btn aq-btn-primary h-[30px] text-[12px]"
                    reason={parserReason ?? (!manualText.trim() ? t("why.valueEmpty") : null)}
                    onClick={() => void handleApplyManualText()}
                    data-testid="btn-manual-apply"
                  >
                    <Download size={13} aria-hidden="true" />
                    <span>{t("imp.create")}</span>
                  </ReasonButton>
                </div>
              </>
            )}
          </div>

          <div className="flex justify-end pt-3 mt-2 border-t border-border shrink-0">
            <Dialog.Close className="aq-btn">{t("common.close")}</Dialog.Close>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}
