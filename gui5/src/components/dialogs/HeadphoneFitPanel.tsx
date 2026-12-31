import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { AlertTriangle, ArrowLeft, CheckCircle2, HelpCircle, Info, Loader2, PenLine, RotateCcw, Save } from "lucide-react";
import { ParamSlider } from "@/components/ParamControls";
import { ReasonButton } from "@/components/ReasonButton";
import { HpFitChart, type HpChartSeries } from "@/components/dialogs/HpFitChart";
import { FORM_KEY, RIG_LABEL } from "@/components/dialogs/hpLabels";
import type { TargetEditorStart } from "@/components/dialogs/TargetCurveEditor";
import { targetKindFromMeta, targetToCurve, type TargetCurveDoc } from "@/dsp/targetLibrary";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import {
  CurveFileSlot,
  FileErrorBox,
  fileDropProps,
  ownFileErrorText,
  OwnMeasurementGuide,
  type OwnFiles,
} from "@/components/dialogs/OwnCurveInputs";
import { interpolateLogF, levelAlignOffset, makeLogGrid, type FrCurve } from "@/dsp/headphoneTarget";
import type { PresetsDoc } from "@/dsp/presets";
import {
  classifyLoadError,
  loadAutoEqMeasurement,
  loadAutoEqTarget,
  type CurveOrigin,
  type HpLoadErrorInfo,
} from "@/dsp/hpCurveCache";
import { getHpFitRunner, type HpFitVia } from "@/dsp/hpFitRunner";
import { applyImportedConfig, type NormalizedImportResult } from "@/dsp/importApply";
import { targetKindOfId } from "@/dsp/profileTarget";
import type { FitSeed } from "@/store/eqFitRequest";
import {
  assignChannelFiles,
  readCurveFile,
  readMeasurementFile,
  splitChannelSuffix,
  type OwnChannel,
  type OwnCurveFile,
  type OwnFileError,
} from "@/dsp/ownMeasurement";
import type {
  ChannelMode,
  HeadphoneCorrectionInput,
  HeadphoneCorrectionResult,
  HpFitWarning,
} from "@/dsp/peqFit";
import {
  autoEqTargetKind,
  classifyIndexItem,
  FLAT_TARGET_ID,
  targetsForRig,
  type AutoEqTargetName,
  type FormFactor,
  type MeasurementRig,
  type TargetChoice,
} from "@/dsp/rigMap";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import type { AutoEqIndexItem } from "@/utils/sharedScripts";

/** A csúszkák utáni várakozás a számítás előtt (ms). */
export const HP_FIT_DEBOUNCE_MS = 250;
/** Ha a motor mintavétele nem ismert, erre számolunk (és ezt ki is írjuk). */
export const HP_FIT_DEFAULT_RATE = 48000;

const TILT_DEFAULT = 0;
const BASS_DEFAULT = 0;
const TREBLE_DEFAULT = 0;
const BASS_SHELF_HZ = 105;
const TREBLE_SHELF_HZ = 10000;
const SHELF_Q = 0.7;

/** A saját célgörbe-fájl azonosítója a célgörbe-választóban. */
export const OWN_TARGET_ID = "own-file";
/** A saját célgörbe-tár elemeinek előtagja a célgörbe-választóban (`lib:<id>`). */
export const LIB_TARGET_PREFIX = "lib:";
/** A grafikonról hozott cél, amely a mérőfej saját listájában nincs benne. */
export const GIVEN_TARGET_ID = "given";
type PanelTarget = TargetChoice | typeof OWN_TARGET_ID | typeof GIVEN_TARGET_ID | "" | `lib:${string}`;

/** A panel kezdő célja a „Cél” menü azonosítójából. */
function seedTarget(seed: FitSeed, targets: readonly TargetChoice[]): PanelTarget | null {
  if (seed.id.startsWith(LIB_TARGET_PREFIX)) return seed.id as PanelTarget;
  const own = targets.find((c) => seed.id === `autoeq:${c}`);
  if (own) return own;
  return seed.curve ? GIVEN_TARGET_ID : null;
}

/**
 * A saját tár görbéi a választóban: kizárólag fejhallgató- és fülhallgató-célok (a szobagörbék soha nem kerülnek ide),
 * a mérés mérőfejével egyezők és a mérőfejhez nem kötöttek („ismeretlen”); ha a mérőfej nem ismert, vagy a felhasználó
 * kéri, az összes fejhallgató/IEM cél.
 */
export function libraryTargetsForRig(
  items: readonly TargetCurveDoc[],
  rig: MeasurementRig,
  showAll: boolean
): TargetCurveDoc[] {
  const hpOnly = items.filter((d) => targetKindFromMeta(d.meta) !== "room");
  if (showAll || rig === "unknown") return hpOnly;
  return hpOnly.filter((d) => d.meta.rig === rig || d.meta.rig === "unknown");
}

const OWN_RIGS: readonly MeasurementRig[] = ["5128", "gras", "711", "hms", "unknown"];
const OWN_FORMS: readonly FormFactor[] = ["over-ear", "in-ear", "earbud"];

type LoadState =
  | { status: "idle" }
  | { status: "loading" }
  | { status: "ready"; curve: FrCurve | null; origin: CurveOrigin | "builtin" | "file" | "library" | "graph"; savedAt: string }
  | { status: "error"; err: HpLoadErrorInfo };

interface FitState {
  result: HeadphoneCorrectionResult | null;
  error: string | null;
  busy: boolean;
  count: number;
  /** Hol futott az utolsó számítás (Worker vagy fő szál). */
  via: HpFitVia | null;
}

/**
 * Késleltetett (debounce) számítás a közös futtatóval (Worker vagy fő szál). Egyszerre egy számítás fut; ha közben
 * új bemenet jön, csak a legutolsó fut le utána, a régi eredményeket eldobja.
 */
function useHeadphoneFit(input: HeadphoneCorrectionInput | null): FitState {
  const [state, setState] = useState<FitState>({ result: null, error: null, busy: false, count: 0, via: null });
  const latestRef = useRef(0);
  const runningRef = useRef(false);
  const queuedRef = useRef<{ id: number; input: HeadphoneCorrectionInput } | null>(null);
  const aliveRef = useRef(true);

  useEffect(() => {
    aliveRef.current = true;
    return () => {
      aliveRef.current = false;
    };
  }, []);

  const start = useCallback((id: number, inp: HeadphoneCorrectionInput) => {
    runningRef.current = true;
    void getHpFitRunner()
      .run(inp)
      .then((o) => {
        runningRef.current = false;
        if (!aliveRef.current) return;
        if (id === latestRef.current) {
          setState((s) => ({
            result: o.ok ? o.result : null,
            error: o.ok ? null : o.error,
            busy: false,
            count: s.count + 1,
            via: o.via,
          }));
        }
        const q = queuedRef.current;
        if (q) {
          queuedRef.current = null;
          start(q.id, q.input);
        }
      });
  }, []);

  useEffect(() => {
    const id = ++latestRef.current;
    if (!input) {
      queuedRef.current = null;
      setState((s) => ({ ...s, result: null, error: null, busy: false }));
      return;
    }
    setState((s) => ({ ...s, busy: true }));
    const timer = setTimeout(() => {
      if (runningRef.current) queuedRef.current = { id, input };
      else start(id, input);
    }, HP_FIT_DEBOUNCE_MS);
    return () => clearTimeout(timer);
  }, [input, start]);

  return state;
}

/**
 * Profilnév, amely nem ír felül egy eltérő tartalmú, azonos nevű profilt: ilyenkor sorszámot kap. Ha a meglévő
 * profil sávjai azonosak (ugyanazt alkalmazzák újra), a név marad.
 */
export function freePresetName(base: string, doc: PresetsDoc, result: HeadphoneCorrectionResult): string {
  const sig = (l: unknown, r: unknown) => JSON.stringify([l, r]);
  const wanted = sig(result.bands, result.eqSplit ? result.bandsR : []);
  for (let n = 1; ; n++) {
    const suffix = n === 1 ? "" : ` (${n})`;
    const name = `${base.slice(0, 120 - suffix.length).trim()}${suffix}`;
    const old = doc.presets[name];
    if (!old || sig(old.bands, old.bandsR ?? []) === wanted) return name;
  }
}

function fmtDb(v: number, dec = 1): string {
  return `${v > 0 ? "+" : ""}${v.toFixed(dec)}`;
}

/**
 * Fejhallgató-korrekció saját célhoz: célgörbe-választó, dőlés és polcok, grafikon, figyelmeztetések, és alkalmazás a
 * meglévő import úton (`applyImportedConfig`). A mérés az AutoEq nyers mérése (`item`), vagy ha `item` null, a
 * felhasználó saját L / R fájlja.
 */
export function HeadphoneFitPanel({
  item,
  onBack,
  onOpenEditor,
  seed = null,
}: {
  item: AutoEqIndexItem | null;
  /** Előre kiválasztott cél (a grafikon alatti „EQ készítése ehhez a célhoz” gombbal nyitva). */
  seed?: FitSeed | null;
  onBack: () => void;
  /** A célgörbe-szerkesztő megnyitása; visszatéréskor a mentett görbe azonosítójával hívja az `onSaved`-et. */
  onOpenEditor?: (start: TargetEditorStart, onSaved: (id: string) => void) => void;
}) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const appSampleRate = useAppStore((s) => s.sampleRate);
  const outputRate = useAppStore((s) => s.outputRate);
  const statusRate = useSystemStore((s) => s.lastStatus?.sr);
  const showToast = useSystemStore((s) => s.showToast);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const own = item === null;
  const [ownRig, setOwnRig] = useState<MeasurementRig>("unknown");
  const [ownForm, setOwnForm] = useState<FormFactor>("over-ear");
  const [modelName, setModelName] = useState("");
  const [files, setFiles] = useState<OwnFiles>({ L: null, R: null });
  const [fileErrors, setFileErrors] = useState<Partial<Record<OwnChannel, OwnFileError>>>({});
  const [pairError, setPairError] = useState<"too_many" | "no_pair" | null>(null);
  const [ownTarget, setOwnTarget] = useState<OwnCurveFile | null>(null);
  const [ownTargetError, setOwnTargetError] = useState<OwnFileError | null>(null);
  const [loadedLrSingle, setLoadedLrSingle] = useState(false);

  const rigInfo = useMemo(
    () => (item ? classifyIndexItem(item) : { rig: ownRig, form: ownForm }),
    [item, ownRig, ownForm]
  );
  const targets = useMemo(() => targetsForRig(rigInfo.rig, rigInfo.form), [rigInfo]);
  const rigKnown = rigInfo.rig !== "unknown";

  const [target, setTarget] = useState<PanelTarget>(
    () => (seed && seedTarget(seed, targets)) || (rigKnown ? targets[0]! : "")
  );
  const [tilt, setTilt] = useState(TILT_DEFAULT);
  const [bass, setBass] = useState(BASS_DEFAULT);
  const [treble, setTreble] = useState(TREBLE_DEFAULT);
  const [channelMode, setChannelMode] = useState<ChannelMode>("average");
  const [modeHelpOpen, setModeHelpOpen] = useState(false);
  const [view, setView] = useState<"curves" | "deviation">("curves");
  const [meas, setMeas] = useState<LoadState>({ status: "idle" });
  const [tgt, setTgt] = useState<LoadState>({ status: "idle" });
  const [measReq, setMeasReq] = useState(0);
  const [tgtReq, setTgtReq] = useState(0);
  const [applying, setApplying] = useState(false);
  const [feedback, setFeedback] = useState<{ ok: boolean; text: string } | null>(null);
  const [showAllRigs, setShowAllRigs] = useState(false);
  const libItems = useTargetLibrary((s) => s.items);
  useEffect(() => {
    useTargetLibrary.getState().reload();
  }, []);
  const libDoc = target.startsWith(LIB_TARGET_PREFIX)
    ? libItems.find((d) => d.id === target.slice(LIB_TARGET_PREFIX.length))
    : undefined;
  // A saját görbe kiszámolt pontsora: csak akkor új objektum, ha maga a görbe változott (így nincs fölös számítás).
  const libCurve = useMemo(() => (libDoc ? targetToCurve(libDoc) : null), [libDoc]);
  const libVisible = useMemo(() => {
    const list = libraryTargetsForRig(libItems, rigInfo.rig, showAllRigs);
    if (libDoc && !list.includes(libDoc)) list.push(libDoc);
    return list;
  }, [libItems, rigInfo.rig, showAllRigs, libDoc]);

  // A kiválasztott saját görbét közben törölték: nincs kiválasztott cél (nem számolunk egy már nem létező céllal).
  useEffect(() => {
    if (target.startsWith(LIB_TARGET_PREFIX) && !libDoc) setTarget("");
  }, [target, libDoc]);

  const rawRate = statusRate ?? outputRate ?? appSampleRate ?? null;
  const rateKnown = typeof rawRate === "number" && rawRate >= 8000;
  const sampleRate = rateKnown ? rawRate : HP_FIT_DEFAULT_RATE;

  // A mérés betöltése: a panel a „saját célhoz igazítás” kattintására nyílik meg (vagy az Újrapróbálásra).
  useEffect(() => {
    if (!item) return;
    let alive = true;
    setMeas({ status: "loading" });
    loadAutoEqMeasurement(item).then(
      (r) => {
        if (!alive) return;
        setMeas({ status: "ready", curve: r.curve, origin: r.origin, savedAt: r.savedAt });
        // J4 / 7. elem: a legutóbb betöltött fejhallgató megjegyzése az EQ-vászon célsávjához
        const ref = { name: item.name, path: item.path, source: item.source };
        const overlay = useTargetOverlayStore.getState();
        if (useDspStore.getState().presetsDoc.active) overlay.rememberHeadphone(ref);
        else overlay.setOwnHeadphone(ref, r.curve);
      },
      (e: unknown) => alive && setMeas({ status: "error", err: classifyLoadError(e) })
    );
    return () => {
      alive = false;
    };
  }, [item, measReq]);

  // A célgörbe betöltése a felhasználó választására (a lapos cél beépített).
  useEffect(() => {
    let alive = true;
    if (target === OWN_TARGET_ID) {
      setTgt(
        ownTarget ? { status: "ready", curve: ownTarget.curve, origin: "file", savedAt: "" } : { status: "idle" }
      );
    } else if (target === "") {
      setTgt({ status: "idle" });
    } else if (target.startsWith(LIB_TARGET_PREFIX)) {
      setTgt(libCurve ? { status: "ready", curve: libCurve, origin: "library", savedAt: "" } : { status: "idle" });
    } else if (target === FLAT_TARGET_ID) {
      setTgt({ status: "ready", curve: null, origin: "builtin", savedAt: "" });
    } else if (target === GIVEN_TARGET_ID) {
      setTgt({ status: "ready", curve: seed?.curve ?? null, origin: "graph", savedAt: "" });
    } else {
      setTgt({ status: "loading" });
      loadAutoEqTarget(target as AutoEqTargetName).then(
        (r) => alive && setTgt({ status: "ready", curve: r.curve, origin: r.origin, savedAt: r.savedAt }),
        (e: unknown) => alive && setTgt({ status: "error", err: classifyLoadError(e) })
      );
    }
    return () => {
      alive = false;
    };
  }, [target, tgtReq, ownTarget, libCurve, seed]);

  const measCurve = meas.status === "ready" ? meas.curve : null;
  // Az AutoEq nyers mérése egycsatornás (átlag); saját fájlnál lehet jobb csatorna is.
  const measurement = useMemo<{ L: FrCurve; R?: FrCurve } | null>(() => {
    if (own) return files.L ? { L: files.L.curve, ...(files.R ? { R: files.R.curve } : {}) } : null;
    return measCurve ? { L: measCurve } : null;
  }, [own, files, measCurve]);
  const hasR = Boolean(measurement?.R);
  // A jobb és a bal mérés szintkülönbsége (dB, pozitív: a jobb hangosabb), a szobakorrekció kijelzésének mintájára.
  const lrLevelDiffDb = useMemo(() => {
    if (!measurement?.R) return 0;
    const grid = makeLogGrid();
    return levelAlignOffset(grid, interpolateLogF(measurement.L, grid), interpolateLogF(measurement.R, grid));
  }, [measurement]);

  const fitInput = useMemo<HeadphoneCorrectionInput | null>(() => {
    if (!measurement || tgt.status !== "ready") return null;
    return {
      measurement,
      baseTarget: tgt.curve,
      composite: {
        tiltDbPerOct: tilt,
        bassShelf: { gainDb: bass, freqHz: BASS_SHELF_HZ, q: SHELF_Q },
        trebleShelf: { gainDb: treble, freqHz: TREBLE_SHELF_HZ, q: SHELF_Q },
      },
      sampleRate,
      form: rigInfo.form === "unknown" ? "over-ear" : rigInfo.form,
      channelMode: hasR ? channelMode : "average",
    };
  }, [measurement, tgt, tilt, bass, treble, sampleRate, rigInfo.form, channelMode, hasR]);

  const fit = useHeadphoneFit(fitInput);
  const result = fit.result;

  const targetLabel = (c: PanelTarget): string => {
    if (c === "") return "";
    if (c === FLAT_TARGET_ID) return t("hpc.targetFlat");
    if (c === GIVEN_TARGET_ID) return seed?.label ?? "";
    if (c.startsWith(LIB_TARGET_PREFIX)) {
      const id = c.slice(LIB_TARGET_PREFIX.length);
      return libItems.find((d) => d.id === id)?.meta.name ?? "";
    }
    if (c !== OWN_TARGET_ID) return c;
    return ownTarget ? t("hpc.targetOwnName", { name: ownTarget.fileName.replace(/\.[^.]*$/, "") }) : t("hpc.targetOwn");
  };

  /** Mérőfej- vagy formaváltás: az új lista ajánlott célja lesz a választott (a saját célgörbe megmarad). */
  const changeRig = (rig: MeasurementRig, form: FormFactor) => {
    setFeedback(null);
    setOwnRig(rig);
    setOwnForm(form);
    if (target !== OWN_TARGET_ID && target !== GIVEN_TARGET_ID) setTarget(rig === "unknown" ? "" : targetsForRig(rig, form)[0]!);
  };

  const loadMeasurementFiles = async (list: File[], slot?: OwnChannel) => {
    setFeedback(null);
    setLoadedLrSingle(false);
    // Egyetlen fájlnál ellenőrizzük, tartalmaz-e mindkét csatornát (L és R oszlop) a fejléc alapján.
    if (list.length === 1) {
      setPairError(null);
      const f = list[0]!;
      const res = await readMeasurementFile(f);
      if (!res.ok) {
        const ch = slot ?? splitChannelSuffix(f.name).channel ?? "L";
        setFiles((prev) => ({ ...prev, [ch]: null }));
        setFileErrors((prev) => ({ ...prev, [ch]: res.error }));
        return;
      }
      if (res.right) {
        setFiles({ L: res.file, R: res.right });
        setFileErrors({});
        setLoadedLrSingle(true);
        setModelName((prev) => prev || splitChannelSuffix(f.name).stem);
        return;
      }
      const ch = slot ?? splitChannelSuffix(f.name).channel ?? "L";
      setFiles((prev) => ({ ...prev, [ch]: res.file }));
      setFileErrors((prev) => ({ ...prev, [ch]: undefined }));
      setModelName((prev) => prev || splitChannelSuffix(f.name).stem);
      return;
    }

    const assigned = assignChannelFiles(list, slot);
    if (!assigned.ok) {
      setPairError(assigned.reason);
      return;
    }
    setPairError(null);
    for (const ch of ["L", "R"] as const) {
      const f = assigned.files[ch];
      if (!f) continue;
      const res = await readMeasurementFile(f);
      // Hibás fájlnál a mező kiürül: a korábbi görbével nem számolunk tovább észrevétlenül.
      setFiles((prev) => ({ ...prev, [ch]: res.ok ? res.file : null }));
      setFileErrors((prev) => ({ ...prev, [ch]: res.ok ? undefined : res.error }));
      if (res.ok) setModelName((prev) => prev || splitChannelSuffix(f.name).stem);
    }
  };

  const clearMeasurement = (ch: OwnChannel) => {
    setFeedback(null);
    setLoadedLrSingle(false);
    setFiles((prev) => ({ ...prev, [ch]: null }));
    setFileErrors((prev) => ({ ...prev, [ch]: undefined }));
  };

  const detectedFormat = files.L?.format ?? files.R?.format ?? null;

  const loadTargetFile = async (list: File[]) => {
    setFeedback(null);
    const res = await readCurveFile(list[0]!);
    setOwnTarget(res.ok ? res.file : null);
    setOwnTargetError(res.ok ? null : res.error);
  };

  const originText = (s: LoadState): string => {
    if (s.status !== "ready") return "";
    if (s.origin === "builtin") return t("hpc.originBuiltin");
    if (s.origin === "file") return t("hpc.originFile");
    if (s.origin === "library") return t("tgt.originLib");
    if (s.origin === "graph") return "";
    if (s.origin === "download") return t("hpc.originDownload");
    let date = s.savedAt;
    try {
      if (s.savedAt) date = new Date(s.savedAt).toLocaleDateString(lang);
    } catch {
      // marad az ISO dátum
    }
    return t("hpc.originCache", { date });
  };

  const errorText = (err: HpLoadErrorInfo, what: string): string => {
    if (err.kind === "no_raw") return t("hpc.errNoRaw");
    if (err.kind === "http") return t("hpc.errHttp", { what, status: err.status ?? 0 });
    if (err.kind === "parse") return t("hpc.errParse", { what });
    return t("hpc.errNetwork", { what });
  };

  const warningText = (w: HpFitWarning): string => {
    const body = t(`hpc.w.${w.code}`, {
      hz: w.hz !== undefined ? Math.round(w.hz) : "",
      db: w.db !== undefined ? w.db.toFixed(1) : "",
    });
    // Egycsatornás (átlagolt) mérésnél a csatornajelölés félrevezető lenne.
    if (!w.channel || (result?.channels.length ?? 0) < 2) return body;
    return `${w.channel === "R" ? t("hpc.chR") : t("hpc.chL")}: ${body}`;
  };

  const tuned = tilt !== TILT_DEFAULT || bass !== BASS_DEFAULT || treble !== TREBLE_DEFAULT;
  const resetTuning = () => {
    setTilt(TILT_DEFAULT);
    setBass(BASS_DEFAULT);
    setTreble(TREBLE_DEFAULT);
  };

  const bandCount = result ? result.bands.length + (result.eqSplit ? result.bandsR.length : 0) : 0;
  const preampDb = result ? (result.preamp.peakDb > 0.05 ? result.preamp.recommendedPreamp : 0) : 0;

  const subject = item ? `${item.name} (${item.source})` : `${modelName.trim()} · ${t("hpc.presetOwn")}`;
  const baseName = `${subject} · ${targetLabel(target)}${tuned ? ` · ${t("hpc.presetTuned")}` : ""}`;
  const nameMissing = own && modelName.trim() === "";

  const handleApply = async () => {
    if (!result || fit.busy || nameMissing) return;
    setFeedback(null);
    if (useAppStore.getState().connectionPhase !== "connected") {
      setFeedback({ ok: false, text: t("hpc.needEngine") });
      return;
    }
    setApplying(true);
    try {
      const parsed: NormalizedImportResult = {
        preamp: preampDb,
        bandsL: result.bands,
        bandsR: result.eqSplit ? result.bandsR : [],
        eqSplit: result.eqSplit,
        delayLMs: 0,
        delayRMs: 0,
        convL: null,
        convR: null,
        skipped: [],
        format: own ? "Hz dB" : "AutoEq",
      };
      const presetName = freePresetName(baseName, useDspStore.getState().presetsDoc, result);
      // A megnevezhető, hangolás nélküli cél a profillal együtt mentődik; hangolt vagy fájlból való célnál a cél üres marad
      const givenKind = target === GIVEN_TARGET_ID && seed ? targetKindOfId(seed.id, libItems) : null;
      const savedTarget =
        tuned || target === "" || target === OWN_TARGET_ID || target === FLAT_TARGET_ID
          ? null
          : target === GIVEN_TARGET_ID
          ? givenKind && { id: seed!.id, kind: givenKind }
          : target.startsWith(LIB_TARGET_PREFIX)
            ? libDoc
              ? { id: `lib:${libDoc.id}`, kind: targetKindFromMeta(libDoc.meta) }
              : null
            : { id: `autoeq:${target}`, kind: autoEqTargetKind(target) };
      const res = await applyImportedConfig(parsed, {
        resetOtherModules: false,
        kind: own ? "import" : "autoeq",
        presetName,
        ...(item ? { measurement: { name: item.name, path: item.path, source: item.source } } : {}),
        // Az itt számolt EQ célja ismert: a grafikon ezt jelöli meg
        ...(savedTarget
          ? { target: savedTarget, ...(item ? { eqFor: { claim: "exact" as const, state: "ok" as const, id: savedTarget.id } } : {}) }
          : {}),
      });
      if (!res.ok) {
        setFeedback({ ok: false, text: t("hpc.applyFail", { err: res.error ?? "?" }) });
        return;
      }
      const saved = res.savedPresetName ?? presetName;
      // A profil csak akkor számít mentettnek, ha tényleg ez a tartalom került a profiltárba (12 MB-os korlát).
      const stored = useDspStore.getState().presetsDoc.presets[saved]?.bands === parsed.bandsL;
      const text = stored
        ? t("hpc.applied", { name: saved, n: bandCount, pre: res.finalPreamp.toFixed(1) })
        : t("hpc.appliedNotSaved", { name: saved });
      setFeedback({ ok: stored, text });
      if (stored) showToast(text, "ok");
    } catch (e) {
      setFeedback({ ok: false, text: t("hpc.applyFail", { err: e instanceof Error ? e.message : "?" }) });
    } finally {
      setApplying(false);
    }
  };

  // Grafikon-sorozatok
  const series: HpChartSeries[] = [];
  if (result) {
    const tgtDb = result.targetDb;
    const dev = view === "deviation";
    const sub = (a: readonly number[]) => (dev ? a.map((v, i) => v - tgtDb[i]!) : a);
    const many = result.channels.length > 1;
    result.channels.forEach((ch, ci) => {
      const suffix = many ? ` (${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")})` : "";
      series.push({
        key: `meas-${ci}`,
        label: t("hpc.legMeas") + suffix,
        values: sub(ch.measurementDb),
        color: "var(--ink-subtle)",
        dash: ci > 0 ? "2 3" : undefined,
        width: 1.25,
      });
    });
    if (!dev) {
      series.push({ key: "target", label: t("hpc.legTarget"), values: tgtDb, color: "var(--ink)", dash: "5 4", width: 1.25 });
    }
    result.channels.forEach((ch, ci) => {
      const suffix = many ? ` (${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")})` : "";
      series.push({
        key: `corr-${ci}`,
        label: t("hpc.legCorr") + suffix,
        values: sub(ch.correctedDb),
        color: "var(--accent-text)",
        dash: ci > 0 ? "6 3" : undefined,
        width: 2,
      });
    });
  }

  const loadingAny = meas.status === "loading" || tgt.status === "loading";
  const loadFailed = meas.status === "error" || tgt.status === "error";

  return (
    <div
      className="flex flex-col gap-3 min-w-0"
      data-testid="hpc-panel"
      {...fileDropProps((list) => {
        // A mezőkön kívülre ejtett fájl: saját mérésnél a név dönti el a csatornát.
        if (own) void loadMeasurementFiles(list);
      })}
    >
      {/* Fejléc: vissza + modell */}
      <div className="flex items-center gap-2 min-w-0">
        <button type="button" className="aq-btn h-[28px] text-[12px] shrink-0" onClick={onBack} data-testid="hpc-back">
          <ArrowLeft size={13} aria-hidden="true" />
          <span>{t("hpc.back")}</span>
        </button>
        <div className="min-w-0 flex-1">
          <div className="text-[13px] font-semibold text-ink truncate" title={item?.name}>
            {item ? item.name : t("hpc.ownTitle")}
          </div>
          {item && (
            <div className="text-[11px] text-ink-subtle truncate" data-testid="hpc-rig">
              {t("hpc.rig", {
                rig: rigKnown ? RIG_LABEL[rigInfo.rig as Exclude<MeasurementRig, "unknown">] : t("hpc.unknown"),
                form: t(FORM_KEY[rigInfo.form]),
              })}
            </div>
          )}
        </div>
      </div>

      {/* Saját mérés: modellnév, mérőfej, forma, fájlok */}
      {own && (
        <div className="flex flex-col gap-2" data-testid="hpc-own">
          <div className="flex flex-wrap gap-2">
            <label className="flex-1 min-w-[220px] flex flex-col gap-1 text-[12px]">
              <span className="text-ink-muted">{t("hpc.modelName")}</span>
              <input
                type="text"
                className="aq-text-input w-full"
                value={modelName}
                maxLength={60}
                onChange={(e) => {
                  setFeedback(null);
                  setModelName(e.target.value);
                }}
                data-testid="hpc-model-name"
              />
            </label>
            <label className="flex flex-col gap-1 text-[12px]">
              <span className="text-ink-muted">{t("hpc.rigLabel")}</span>
              <select
                className="aq-select"
                value={ownRig}
                onChange={(e) => changeRig(e.target.value as MeasurementRig, ownForm)}
                data-testid="hpc-rig-select"
              >
                {OWN_RIGS.map((r) => (
                  <option key={r} value={r}>
                    {r === "unknown" ? t("hpc.rigOther") : RIG_LABEL[r]}
                  </option>
                ))}
              </select>
            </label>
            <label className="flex flex-col gap-1 text-[12px]">
              <span className="text-ink-muted">{t("hpc.formLabel")}</span>
              <select
                className="aq-select"
                value={ownForm}
                onChange={(e) => changeRig(ownRig, e.target.value as FormFactor)}
                data-testid="hpc-form-select"
              >
                {OWN_FORMS.map((f) => (
                  <option key={f} value={f}>
                    {t(FORM_KEY[f])}
                  </option>
                ))}
              </select>
            </label>
          </div>
          <div className="flex flex-wrap gap-2">
            {(["L", "R"] as const).map((ch) => (
              <CurveFileSlot
                key={ch}
                label={t(ch === "L" ? "hpc.fileL" : "hpc.fileR")}
                file={files[ch]}
                emptyText={t("hpc.dropHint")}
                onFiles={(list) => void loadMeasurementFiles(list, ch)}
                onClear={() => clearMeasurement(ch)}
                testId={`hpc-file-${ch}`}
              />
            ))}
          </div>
          <span className="text-[11px] text-ink-subtle">{t("hpc.fileFormat")}</span>
          {loadedLrSingle && (
            <span className="text-[11px] text-ok" data-testid="hpc-loaded-lr-single">
              {t("hpc.loadedLrSingle")}
            </span>
          )}
          {detectedFormat && (
            <span className="text-[11px] text-ink-muted" data-testid="hpc-detected-format">
              {t("hpc.formatDetected", { format: t(`hpc.fmt.${detectedFormat}`) })}
            </span>
          )}
          {pairError && <FileErrorBox testId="hpc-error-pair" text={t(pairError === "no_pair" ? "hpc.errPair" : "hpc.errTooMany")} />}
          {(["L", "R"] as const).map((ch) => {
            const e = fileErrors[ch];
            return e ? <FileErrorBox key={ch} testId={`hpc-error-file-${ch}`} text={ownFileErrorText(lang, e)} /> : null;
          })}
          <OwnMeasurementGuide />
        </div>
      )}

      {/* Adatforrás és állapot */}
      <div
        className="flex flex-col gap-0.5 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted"
        data-testid="hpc-sources"
      >
        <span data-testid="hpc-src-meas">
          {t("hpc.srcMeas", { source: item ? item.source : t("hpc.srcOwn") })}
          {meas.status === "ready" && <> · {originText(meas)}</>}
          {meas.status === "loading" && <> · {t("hpc.loading")}</>}
        </span>
        {target !== "" && (
          <span data-testid="hpc-src-target">
            {t("hpc.srcTarget", { name: targetLabel(target) })}
            {tgt.status === "ready" && originText(tgt) && <> · {originText(tgt)}</>}
            {tgt.status === "loading" && <> · {t("hpc.loading")}</>}
          </span>
        )}
        <span className="text-ink-subtle">{t(own ? "hpc.attributionOwn" : "hpc.attribution")}</span>
      </div>

      {/* Letöltési hibák (igaz szöveggel, újrapróbálással) */}
      {meas.status === "error" && (
        <div role="alert" className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink" data-testid="hpc-error-meas">
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span className="flex-1">{errorText(meas.err, item?.name ?? "")}</span>
          {meas.err.kind !== "no_raw" && (
            <button type="button" className="aq-btn h-[24px] text-[11px] shrink-0" onClick={() => setMeasReq((n) => n + 1)}>
              <RotateCcw size={11} aria-hidden="true" />
              <span>{t("hpc.retry")}</span>
            </button>
          )}
        </div>
      )}
      {tgt.status === "error" && (
        <div role="alert" className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-[12px] text-ink" data-testid="hpc-error-target">
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span className="flex-1">{errorText(tgt.err, targetLabel(target))}</span>
          <button type="button" className="aq-btn h-[24px] text-[11px] shrink-0" onClick={() => setTgtReq((n) => n + 1)}>
            <RotateCcw size={11} aria-hidden="true" />
            <span>{t("hpc.retry")}</span>
          </button>
        </div>
      )}

      <div className="flex flex-wrap gap-3 items-start">
        {/* Grafikon és eredmény */}
        <div className="flex-1 min-w-[300px] flex flex-col gap-2">
          <div className="flex items-center justify-between gap-2">
            <div className="aq-seg" role="group" aria-label={t("hpc.chartAria")}>
              <button
                type="button"
                aria-pressed={view === "curves"}
                data-active={view === "curves" ? "true" : "false"}
                onClick={() => setView("curves")}
                data-testid="hpc-view-curves"
              >
                {t("hpc.viewCurves")}
              </button>
              <button
                type="button"
                aria-pressed={view === "deviation"}
                data-active={view === "deviation" ? "true" : "false"}
                onClick={() => setView("deviation")}
                data-testid="hpc-view-deviation"
              >
                {t("hpc.viewDeviation")}
              </button>
            </div>
            {(fit.busy || loadingAny) && (
              <span className="inline-flex items-center gap-1 text-[11px] text-ink-muted" role="status" data-testid="hpc-busy">
                <Loader2 size={12} className="animate-spin" aria-hidden="true" />
                {loadingAny ? t("hpc.loading") : t("hpc.computing")}
              </span>
            )}
          </div>

          {/* Csatornamód és L/R szintkülönbség: ugyanaz a minta, mint a szobakorrekciónál */}
          {hasR && (
            <div className="flex flex-wrap items-center gap-1.5 text-[12px]">
              <span className="text-ink-muted">{t("rw.modeLabel")}</span>
              <div className="aq-seg" role="group" aria-label={t("rw.modeLabel")}>
                <button type="button" aria-pressed={channelMode === "separate"} onClick={() => setChannelMode("separate")} data-testid="hpc-mode-split">
                  {t("hpc.modeSplit")}
                </button>
                <button type="button" aria-pressed={channelMode === "average"} onClick={() => setChannelMode("average")} data-testid="hpc-mode-common">
                  {t("rw.modeCommon")}
                </button>
              </div>
              <button
                type="button"
                className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                onClick={() => setModeHelpOpen((v) => !v)}
                aria-expanded={modeHelpOpen}
                aria-label={t("rw.modeHelpBtn")}
                title={t("rw.modeHelpBtn")}
              >
                <HelpCircle size={13} aria-hidden="true" />
              </button>
            </div>
          )}
          {hasR && modeHelpOpen && (
            <div className="p-2.5 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted">{t("hpc.modeHelpText")}</div>
          )}
          {Math.abs(lrLevelDiffDb) > 1.0 && (
            <div className="px-2.5 py-1.5 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted" data-testid="hpc-lr-diff">
              {t(lrLevelDiffDb > 0 ? "hpc.lrDiffRight" : "hpc.lrDiffLeft", { db: Math.abs(lrLevelDiffDb).toFixed(1) })}
            </div>
          )}

          {result ? (
            <HpFitChart
              grid={result.grid}
              series={series}
              symmetric={view === "deviation"}
              ariaLabel={view === "deviation" ? t("hpc.chartAriaDev") : t("hpc.chartAria")}
            />
          ) : loadFailed ? null : ( // letöltési hibánál a fenti hibaüzenet mondja az állapotot
            <div className="h-[180px] rounded-sm border border-border bg-surface-0 flex items-center justify-center px-4 text-center text-[12px] text-ink-muted">
              {own && !measurement
                ? t("hpc.needLeft")
                : target === OWN_TARGET_ID && !ownTarget
                  ? t("hpc.needTargetFile")
                  : target === ""
                ? t("hpc.targetPick")
                : fit.error
                  ? t("hpc.computeFail", { err: fit.error })
                  : loadingAny
                    ? t("hpc.loading")
                    : t("hpc.computing")}
            </div>
          )}

          {result && (
            <div
              className="flex flex-col gap-0.5 text-[11px] text-ink-muted font-mono tabular-nums"
              data-testid="hpc-result"
              data-compute-count={fit.count}
              data-via={fit.via ?? undefined}
              data-bands={bandCount}
            >
              {result.channels.map((ch, i) => (
                <span key={i}>
                  {result.channels.length > 1 ? `${ch.channel === "R" ? t("hpc.chR") : t("hpc.chL")}: ` : ""}
                  {t("hpc.stats", { rms: ch.residualRmsDb.toFixed(2), peak: ch.residualPeakDb.toFixed(2) })}
                </span>
              ))}
              <span data-testid="hpc-bands">{t("hpc.bandsPre", { n: bandCount, pre: fmtDb(preampDb) })}</span>
            </div>
          )}

          {result && result.warnings.length > 0 && (
            <ul className="m-0 p-0 list-none flex flex-col gap-1" data-testid="hpc-warnings">
              {result.warnings.map((w, i) => (
                <li key={`${w.code}-${w.channel ?? ""}-${i}`} className="flex items-start gap-1.5 text-[11px] text-ink-muted" data-code={w.code}>
                  <Info size={12} className="text-warn-text shrink-0 mt-0.5" aria-hidden="true" />
                  <span>{warningText(w)}</span>
                </li>
              ))}
            </ul>
          )}
        </div>

        {/* Vezérlők */}
        <div className="w-[260px] max-w-full shrink-0 flex flex-col gap-2.5 rounded-sm border border-border bg-surface-2 px-2.5 py-2">
          <label className="flex flex-col gap-1 text-[12px]">
            <span className="text-ink-muted">{t("hpc.target")}</span>
            <select
              className="aq-select w-full"
              value={target}
              onChange={(e) => {
                setFeedback(null);
                setTarget(e.target.value as PanelTarget);
              }}
              data-testid="hpc-target-select"
            >
              {!rigKnown && <option value="">{t("hpc.targetPick")}</option>}
              {target === GIVEN_TARGET_ID && <option value={GIVEN_TARGET_ID}>{targetLabel(GIVEN_TARGET_ID)}</option>}
              {targets.map((c, i) => (
                <option key={c} value={c}>
                  {i === 0 && rigKnown ? t("hpc.targetRecommended", { name: targetLabel(c) }) : targetLabel(c)}
                </option>
              ))}
              <option value={OWN_TARGET_ID}>{t("hpc.targetOwn")}</option>
              {libVisible.length > 0 && (
                <optgroup label={t("tgt.groupOwn")} data-testid="hpc-target-lib-group">
                  {libVisible.map((d) => (
                    <option key={d.id} value={`${LIB_TARGET_PREFIX}${d.id}`}>
                      {d.meta.name}
                    </option>
                  ))}
                </optgroup>
              )}
            </select>
            {!rigKnown && <span className="text-[11px] text-ink-subtle">{t("hpc.targetUnknownRig")}</span>}
          </label>
          {rigKnown && libItems.length > 0 && (
            <label className="flex items-center gap-1.5 text-[11px] text-ink-muted">
              <input type="checkbox" checked={showAllRigs} onChange={(e) => setShowAllRigs(e.target.checked)} data-testid="hpc-lib-all" />
              <span>{t("tgt.allRigs")}</span>
            </label>
          )}
          {onOpenEditor && (
            <button
              type="button"
              className="aq-btn h-[28px] text-[12px] w-full justify-center"
              onClick={() => {
                setFeedback(null);
                const onSaved = (id: string) => setTarget(`${LIB_TARGET_PREFIX}${id}`);
                if (libDoc) {
                  onOpenEditor({ kind: "library", id: libDoc.id }, onSaved);
                } else if (tgt.status === "ready" && target !== "") {
                  // Kiindulás a kiválasztott célgörbéből (a lapos cél üres alap).
                  const name = targetLabel(target);
                  onOpenEditor(
                    {
                      kind: "seed",
                      name,
                      base: tgt.curve,
                      source:
                        target === OWN_TARGET_ID
                          ? ownTarget?.fileName ?? ""
                          : target === FLAT_TARGET_ID || target === GIVEN_TARGET_ID
                            ? ""
                            : `AutoEq: ${target}`,
                      rig: rigInfo.rig,
                      form: rigInfo.form,
                    },
                    onSaved
                  );
                } else {
                  onOpenEditor({ kind: "library" }, onSaved);
                }
              }}
              title={t("tgt.openEditorHint")}
              data-testid="hpc-open-editor"
            >
              <PenLine size={12} aria-hidden="true" />
              <span className="truncate">{t("tgt.openEditor")}</span>
            </button>
          )}

          {target === OWN_TARGET_ID && (
            <>
              <CurveFileSlot
                label={t("hpc.targetFile")}
                file={ownTarget}
                emptyText={t("hpc.dropHint")}
                onFiles={(list) => void loadTargetFile(list)}
                onClear={() => {
                  setOwnTarget(null);
                  setOwnTargetError(null);
                }}
                testId="hpc-file-target"
              />
              {ownTargetError && <FileErrorBox testId="hpc-error-file-target" text={ownFileErrorText(lang, ownTargetError)} />}
            </>
          )}

          <ParamSlider label={t("hpc.tilt")} value={tilt} def={TILT_DEFAULT} min={-1.5} max={1.5} step={0.1} unit="dB/oct" sign onChange={setTilt} testId="hpc-tilt" />
          <ParamSlider label={t("hpc.bass", { hz: BASS_SHELF_HZ })} value={bass} def={BASS_DEFAULT} min={-6} max={12} step={0.5} unit="dB" sign onChange={setBass} testId="hpc-bass" />
          <ParamSlider label={t("hpc.treble", { khz: TREBLE_SHELF_HZ / 1000 })} value={treble} def={TREBLE_DEFAULT} min={-6} max={6} step={0.5} unit="dB" sign onChange={setTreble} testId="hpc-treble" />
          <ReasonButton className="aq-btn h-[28px] text-[12px] w-full" onClick={resetTuning} reason={!tuned ? t("why.defaultSettings") : null} data-testid="hpc-reset">
            <RotateCcw size={12} aria-hidden="true" />
            <span>{t("hpc.reset")}</span>
          </ReasonButton>

          <p className="m-0 text-[11px] leading-snug text-ink-subtle" data-testid="hpc-rate">
            {rateKnown ? t("hpc.rateKnown", { rate: (sampleRate / 1000).toFixed(sampleRate % 1000 === 0 ? 0 : 1) }) : t("hpc.rateDefault")}
          </p>

          {nameMissing && <p className="m-0 text-[11px] leading-snug text-warn-text">{t("hpc.needName")}</p>}
          {!connected && <p className="m-0 text-[11px] leading-snug text-warn-text">{t("hpc.needEngine")}</p>}
          <button
            type="button"
            className="aq-btn aq-btn-primary h-[30px] text-[12px] w-full"
            disabled={!result || fit.busy || applying || !connected || nameMissing}
            onClick={() => void handleApply()}
            data-testid="hpc-apply"
          >
            <Save size={13} aria-hidden="true" />
            <span className="truncate">{t("hpc.apply")}</span>
          </button>
        </div>
      </div>

      {feedback && (
        <div
          role={feedback.ok ? "status" : "alert"}
          className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
            feedback.ok ? "border-ok/60 bg-ok/15 text-ink" : "border-danger/60 bg-danger/15 text-ink"
          }`}
          data-testid="hpc-feedback"
        >
          {feedback.ok ? (
            <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" />
          ) : (
            <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          )}
          <span>{feedback.text}</span>
        </div>
      )}
    </div>
  );
}
