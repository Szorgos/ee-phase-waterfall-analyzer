import { useEffect, useMemo, useRef, useState } from "react";
import { Calculator, FileUp, Plus, Search, Sliders, X } from "lucide-react";
import { buildBrandIndex, filterBrandModels } from "@/dsp/brandIndex";
import { BUILTIN_HP_TARGETS } from "@/dsp/builtinTargets";
import type { FrCurve } from "@/dsp/headphoneTarget";
import { measurementCacheKey, readCachedCurve } from "@/dsp/hpCurveCache";
import { targetKindFromMeta } from "@/dsp/targetLibrary";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import {
  RESEARCH_HP_TARGETS,
  RESEARCH_IEM_TARGETS,
  useTargetOverlayStore,
} from "@/store/targetOverlayStore";
import { seriesToken } from "@/theme/chartSeries";
import {
  ensureLocalAutoEqIndexLoaded,
  type AutoEqIndexItem,
} from "@/utils/sharedScripts";
import { MAX_COMPARE_HEADPHONES, useCompareStore } from "./compareStore";

/** Apró SVG görbe-előnézet kizárólag a helyi gyorsítótárban már meg lévő mérésekhez (soha nem tölt le). */
function CachedSparkline({ curve }: { curve: FrCurve }) {
  const pathD = useMemo(() => {
    const n = curve.freq.length;
    if (n < 2) return "";
    const lMin = Math.log10(20);
    const lMax = Math.log10(20000);
    // 1 kHz körüli szinthez igazítás a kompakt 48×16-os dobozban
    let refSum = 0;
    let refN = 0;
    for (let i = 0; i < n; i++) {
      const f = curve.freq[i]!;
      if (f >= 400 && f <= 2000) {
        refSum += curve.db[i]!;
        refN++;
      }
    }
    const ref = refN > 0 ? refSum / refN : curve.db[Math.floor(n / 2)]!;
    const step = Math.max(1, Math.floor(n / 24));
    const parts: string[] = [];
    for (let i = 0; i < n; i += step) {
      const f = Math.min(20000, Math.max(20, curve.freq[i]!));
      const x = ((Math.log10(f) - lMin) / (lMax - lMin)) * 46 + 1;
      const d = Math.min(12, Math.max(-12, curve.db[i]! - ref));
      const y = 8 - (d / 12) * 6.5;
      parts.push(`${parts.length === 0 ? "M" : "L"}${x.toFixed(1)},${y.toFixed(1)}`);
    }
    return parts.join(" ");
  }, [curve]);

  if (!pathD) return null;
  return (
    <svg
      width="48"
      height="16"
      viewBox="0 0 48 16"
      className="shrink-0 text-ink-muted"
      aria-hidden="true"
      data-testid="hpc-cached-sparkline"
    >
      <path d={pathD} fill="none" stroke="currentColor" strokeWidth="1.2" />
    </svg>
  );
}

/**
 * J5 – Összevetés inspektor:
 * 1. Kiválasztott fejhallgatók (0–3): fejhallgatónként célválasztó (csak fejhallgató/IEM célok!),
 *    „Javítás számolása” (`getHpFitRunner`), saját fejhallgatónál „Aktív EQ” kapcsoló, eltávolítás.
 * 2. Saját mérésfájl betöltése (`parseFrequencyResponse`).
 * 3. Gyártó → modell kereshető lista (helyi `autoeq_index.js`, előnézet csak gyorsítótárból, letöltés csak kattintásra).
 */
export function CompareInspector() {
  const fileInputRef = useRef<HTMLInputElement | null>(null);

  const lang = useAppStore((s) => s.lang);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);
  const showToast = useSystemStore((s) => s.showToast);

  const libLoaded = useTargetLibrary((s) => s.loaded);
  const libItems = useTargetLibrary((s) => s.items);
  const ownHeadphone = useTargetOverlayStore((s) => s.ownHeadphone);

  const items = useCompareStore((s) => s.items);
  const addAutoEqHeadphone = useCompareStore((s) => s.addAutoEqHeadphone);
  const addOwnFileHeadphone = useCompareStore((s) => s.addOwnFileHeadphone);
  const removeHeadphone = useCompareStore((s) => s.removeHeadphone);
  const setHeadphoneTarget = useCompareStore((s) => s.setHeadphoneTarget);
  const setUseActiveEq = useCompareStore((s) => s.setUseActiveEq);
  const computeCorrectionFor = useCompareStore((s) => s.computeCorrectionFor);

  const [indexList, setIndexList] = useState<AutoEqIndexItem[]>(() =>
    typeof window !== "undefined" && Array.isArray(window.AUTOEQ_GLOBAL_INDEX)
      ? window.AUTOEQ_GLOBAL_INDEX
      : []
  );
  const [indexLoading, setIndexLoading] = useState(false);
  const [selectedBrand, setSelectedBrand] = useState("");
  const [query, setQuery] = useState("");

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  useEffect(() => {
    if (!libLoaded) useTargetLibrary.getState().reload();
  }, [libLoaded]);

  // Helyi, beépített autoeq_index.js betöltése (soha nem hív hálózatot)
  useEffect(() => {
    if (indexList.length > 0) return;
    let alive = true;
    setIndexLoading(true);
    void ensureLocalAutoEqIndexLoaded().then((arr) => {
      if (!alive) return;
      setIndexLoading(false);
      if (arr && arr.length > 0) setIndexList(arr);
    });
    return () => {
      alive = false;
    };
  }, [indexList.length]);

  const brandGroups = useMemo(() => buildBrandIndex(indexList, true), [indexList]);
  const filteredModels = useMemo(
    () => filterBrandModels(brandGroups, selectedBrand, query, 60),
    [brandGroups, selectedBrand, query]
  );

  // Kizárólag fejhallgató- és fülhallgató-célok (a szobacélok itt soha nem szerepelhetnek)
  const libHpItems = useMemo(
    () => libItems.filter((doc) => targetKindFromMeta(doc.meta) !== "room"),
    [libItems]
  );

  const atLimit = items.length >= MAX_COMPARE_HEADPHONES;
  const selectedIds = useMemo(() => new Set(items.map((x) => x.id)), [items]);

  const handleFileUpload = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    e.target.value = "";
    if (!file) return;
    try {
      const text = await file.text();
      const res = addOwnFileHeadphone(file.name, text);
      if (!res.ok) {
        showToast(
          res.error === "limit" ? t("hpc.maxReached") : t("hpc.fileParseError"),
          "warn"
        );
      }
    } catch {
      showToast(t("hpc.fileParseError"), "warn");
    }
  };

  return (
    <div className="flex flex-col gap-3 p-3 min-w-0" data-testid="hpc-inspector">
      {/* 1. Kiválasztott fejhallgatók (0–3) */}
      <section className="flex flex-col gap-2">
        <div className="flex items-center justify-between gap-2">
          <h2 className="m-0 text-[12px] font-semibold uppercase tracking-wide text-ink-muted">
            {t("hpc.selectedTitle", { n: items.length, max: MAX_COMPARE_HEADPHONES })}
          </h2>
          <div>
            <input
              ref={fileInputRef}
              type="file"
              accept=".csv,.txt"
              className="hidden"
              onChange={(e) => void handleFileUpload(e)}
              data-testid="input-hpc-upload-file"
            />
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm"
              disabled={atLimit}
              aria-disabled={atLimit || undefined}
              onClick={() => fileInputRef.current?.click()}
              title={atLimit ? t("hpc.maxReached") : t("hpc.uploadOwnTitle")}
              data-testid="btn-hpc-upload-file"
            >
              <FileUp size={12} aria-hidden="true" />
              <span>{t("hpc.uploadOwn")}</span>
            </button>
          </div>
        </div>

        {items.length === 0 ? (
          <p className="m-0 text-[11.5px] text-ink-subtle">{t("hpc.selectedEmpty")}</p>
        ) : (
          <div className="flex flex-col gap-2">
            {items.map((item, idx) => {
              const isOwn = Boolean(
                ownHeadphone && item.indexItem && ownHeadphone.path === item.indexItem.path
              );
              const tok = seriesToken(item.colorIndex);
              const canFit = Boolean(item.rawCurve && item.targetId && !item.fitting);
              return (
                <div
                  key={item.id}
                  className="flex flex-col gap-1.5 rounded-[var(--r-ctl)] border border-border bg-surface-2 p-2"
                  data-testid={`hpc-selected-card-${idx}`}
                >
                  <div className="flex items-center justify-between gap-1.5">
                    <div className="flex items-center gap-1.5 min-w-0">
                      <span
                        className="w-2.5 h-2.5 rounded-full shrink-0"
                        style={{ backgroundColor: `var(${tok})` }}
                        aria-hidden="true"
                      />
                      <span className="text-[12px] font-semibold text-ink truncate" title={item.name}>
                        {item.name}
                      </span>
                    </div>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-icon-btn h-[20px] min-h-[20px]"
                      onClick={() => removeHeadphone(item.id)}
                      aria-label={t("hpc.removeItem", { name: item.name })}
                      data-testid={`btn-hpc-remove-${idx}`}
                    >
                      <X size={12} aria-hidden="true" />
                    </button>
                  </div>

                  {/* Fejhallgatóhoz választott célgörbe (kizárólag fejhallgató/fülhallgató célok) */}
                  <label className="flex flex-col gap-0.5 text-[11px] text-ink-muted">
                    <span>{t("hpc.itemTarget")}</span>
                    <select
                      className="aq-select aq-eq-ctl-sm w-full"
                      value={item.targetId ?? ""}
                      onChange={(e) => setHeadphoneTarget(item.id, e.target.value || null)}
                      data-testid={`select-hpc-item-target-${idx}`}
                    >
                      <option value="">{t("eqTarget.none")}</option>
                      <optgroup label={t("eqTarget.grpHpBuiltin")}>
                        {BUILTIN_HP_TARGETS.filter((d) => d.kind === "headphone").map((d) => (
                          <option key={d.id} value={`builtin:${d.id}`}>
                            {t(d.labelKey)}
                          </option>
                        ))}
                      </optgroup>
                      <optgroup label={t("eqTarget.grpHpResearch")}>
                        {RESEARCH_HP_TARGETS.map((name) => (
                          <option key={name} value={`autoeq:${name}`}>
                            {name} ({t("eqTarget.sourceAutoEq")})
                          </option>
                        ))}
                      </optgroup>
                      <optgroup label={t("eqTarget.grpIemBuiltin")}>
                        {BUILTIN_HP_TARGETS.filter((d) => d.kind === "iem").map((d) => (
                          <option key={d.id} value={`builtin:${d.id}`}>
                            {t(d.labelKey)}
                          </option>
                        ))}
                      </optgroup>
                      <optgroup label={t("eqTarget.grpIemResearch")}>
                        {RESEARCH_IEM_TARGETS.map((name) => (
                          <option key={name} value={`autoeq:${name}`}>
                            {name} ({t("eqTarget.sourceAutoEq")})
                          </option>
                        ))}
                      </optgroup>
                      {libHpItems.length > 0 && (
                        <optgroup label={t("eqTarget.grpLibrary")}>
                          {libHpItems.map((doc) => (
                            <option key={doc.id} value={`lib:${doc.id}`}>
                              {doc.meta.name}
                            </option>
                          ))}
                        </optgroup>
                      )}
                    </select>
                  </label>

                  {/* Javítás számolása (getHpFitRunner) + saját fejhallgatónál aktív EQ kapcsoló */}
                  <div className="flex items-center gap-1.5 flex-wrap pt-0.5">
                    <button
                      type="button"
                      className="aq-btn aq-eq-ctl-sm flex-1 justify-center"
                      disabled={!canFit}
                      aria-disabled={!canFit || undefined}
                      onClick={() => void computeCorrectionFor(item.id, sampleRate, libItems)}
                      data-testid={`btn-hpc-fit-${idx}`}
                    >
                      <Calculator size={12} aria-hidden="true" />
                      <span>{item.fitting ? t("hpc.fitting") : t("hpc.computeFit")}</span>
                    </button>

                    {isOwn && (
                      <button
                        type="button"
                        className={`aq-btn aq-eq-ctl-sm ${item.useActiveEq ? "aq-btn-primary" : ""}`}
                        aria-pressed={item.useActiveEq}
                        onClick={() => setUseActiveEq(item.id, !item.useActiveEq)}
                        title={t("hpc.activeEqTitle")}
                        data-testid={`btn-hpc-active-eq-${idx}`}
                      >
                        <Sliders size={12} aria-hidden="true" />
                        <span>{t("hpc.activeEqBtn")}</span>
                      </button>
                    )}
                  </div>

                  {item.fitError && (
                    <p className="m-0 text-[10.5px] text-warn" role="status">
                      {t("hpc.fitError")}
                    </p>
                  )}
                </div>
              );
            })}
          </div>
        )}
      </section>

      {/* 2. Gyártó → modell kereshető lista */}
      <section className="flex flex-col gap-2 pt-2 border-t border-border min-h-0">
        <div className="flex items-center justify-between gap-2">
          <h2 className="m-0 text-[12px] font-semibold uppercase tracking-wide text-ink-muted">
            {t("hpc.catalogTitle")}
          </h2>
          {atLimit && (
            <span className="text-[10.5px] text-ink-subtle">{t("hpc.maxShort")}</span>
          )}
        </div>

        <label className="flex flex-col gap-1 text-[11px] text-ink-muted">
          <span>{t("hpc.brandLabel")}</span>
          <select
            className="aq-select aq-eq-ctl-sm w-full"
            value={selectedBrand}
            onChange={(e) => setSelectedBrand(e.target.value)}
            data-testid="select-hpc-brand"
          >
            <option value="">{t("hpc.allBrands", { n: brandGroups.length })}</option>
            {brandGroups.map((g) => (
              <option key={g.key} value={g.key}>
                {g.brand} ({g.items.length})
              </option>
            ))}
          </select>
        </label>

        <div className="relative">
          <Search
            size={13}
            className="pointer-events-none absolute start-2.5 top-1/2 -translate-y-1/2 text-ink-subtle"
            aria-hidden="true"
          />
          <input
            type="search"
            className="aq-input aq-eq-ctl-sm aq-hpc-search-input w-full"
            value={query}
            onChange={(e) => setQuery(e.target.value)}
            placeholder={t("hpc.searchPlaceholder")}
            aria-label={t("hpc.searchPlaceholder")}
            data-testid="input-hpc-search"
          />
        </div>

        <div className="aq-hpc-model-list" role="list" data-testid="hpc-model-list">
          {indexLoading ? (
            <div className="p-2 text-[11.5px] text-ink-subtle">{t("eqTarget.loading")}</div>
          ) : filteredModels.length === 0 ? (
            <div className="p-2 text-[11.5px] text-ink-subtle">{t("hpc.noResults")}</div>
          ) : (
            filteredModels.map((item) => {
              const id = `autoeq:${item.path}`;
              const already = selectedIds.has(id);
              const disabled = already || atLimit;
              // Előnézet KIZÁRÓLAG helyi gyorsítótárban lévő méréshez (soha nem indít letöltést)
              const cached = readCachedCurve(measurementCacheKey(item));
              const isOwn = Boolean(ownHeadphone && ownHeadphone.path === item.path);

              return (
                <button
                  key={item.path}
                  type="button"
                  role="listitem"
                  disabled={disabled}
                  aria-disabled={disabled || undefined}
                  className="aq-hpc-model-row"
                  onClick={() => void addAutoEqHeadphone(item, isOwn)}
                  title={`${item.name} · ${t("hpc.sourceAutoEqMeasured", { source: item.source })}`}
                  data-testid={`btn-hpc-add-model`}
                  data-model-path={item.path}
                >
                  <div className="flex flex-col items-start min-w-0 flex-1">
                    <span className="text-[12px] font-medium text-ink truncate w-full text-start">
                      {item.name}
                    </span>
                    <span className="text-[10px] text-ink-subtle truncate w-full text-start">
                      {item.source}
                      {already ? ` · ${t("hpc.addedTag")}` : ""}
                    </span>
                  </div>
                  {cached && <CachedSparkline curve={cached.curve} />}
                  <Plus size={13} className="shrink-0 text-ink-muted" aria-hidden="true" />
                </button>
              );
            })
          )}
        </div>
      </section>
    </div>
  );
}
