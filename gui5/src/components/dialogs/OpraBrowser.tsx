import { useEffect, useMemo, useRef, useState, type ReactNode } from "react";
import { AlertTriangle, CheckCircle2, ChevronRight, Download, ExternalLink, RefreshCw } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { opraDetailsLabel, parseOpraDetails } from "@/dsp/eqFor";
import { applyImportedConfig, skippedReasonText } from "@/dsp/importApply";
import {
  buildOpraIndex,
  downloadOpraDb,
  downloadOpraLogo,
  opraLogoMemory,
  readOpraLogoCache,
  setOpraLogoMemory,
  writeOpraLogoCache,
  filterOpraVendors,
  opraEqToImport,
  opraMemory,
  opraPresetName,
  OpraLoadError,
  OPRA_LICENSE_URL,
  OPRA_REPO_URL,
  readOpraCache,
  searchOpraProducts,
  setOpraMemory,
  writeOpraCache,
  type OpraEq,
  type OpraIndex,
  type OpraProduct,
} from "@/dsp/opraDb";
import { attachPairedMeasurement, type PairResult } from "@/store/autoEqCurves";
import { useSystemStore } from "@/store/systemStore";
import { openExternalUrl } from "@/ws/nativeBridge";

type TFn = (key: string, vars?: Record<string, string | number>) => string;

/** Ennyi sor jelenik meg egy listában; a többit a keresés szűkíti. */
const LIST_LIMIT = 150;

/** Csak http(s) hivatkozást nyitunk meg (az adat külső forrásból jön). */
function safeHttpUrl(url: string): string | null {
  return /^https?:\/\//i.test(url) ? url : null;
}

function errorText(e: OpraLoadError, t: TFn): string {
  if (e.kind === "http") return t("opra.errHttp", { status: e.status ?? 0 });
  if (e.kind === "parse") return t("opra.errParse");
  if (e.kind === "too_big") return t("opra.errTooBig");
  return t("opra.errNetwork");
}

/** A logó képcíme (Blob URL), vagy null, ha nincs logó, vagy a környezet nem tud Blob URL-t. */
function useLogoUrl(png: ArrayBuffer | null): string | null {
  const [url, setUrl] = useState<string | null>(null);
  useEffect(() => {
    if (!png || typeof URL === "undefined" || typeof URL.createObjectURL !== "function") {
      setUrl(null);
      return;
    }
    const u = URL.createObjectURL(new Blob([png], { type: "image/png" }));
    setUrl(u);
    return () => URL.revokeObjectURL(u);
  }, [png]);
  return url;
}

function LinkButton({ url, children, testId }: { url: string; children: ReactNode; testId?: string }) {
  return (
    <button
      type="button"
      className="inline-flex items-center gap-0.5 text-accent hover:underline"
      onClick={() => openExternalUrl(url)}
      title={url}
      data-testid={testId}
    >
      {children}
      <ExternalLink size={10} aria-hidden="true" />
    </button>
  );
}

/**
 * Az „OPRA” forrás az EQ-import ablakban: gyártó → termék → beállítás, kereséssel. Az adatbázist csak kattintásra
 * tölti le; a helyi másolatot (IndexedDB) megnyitáskor hálózat nélkül olvassa be.
 */
export function OpraBrowser({ t, lang }: { t: TFn; lang: string }) {
  const showToast = useSystemStore((s) => s.showToast);

  const [index, setIndex] = useState<OpraIndex | null>(() => {
    const m = opraMemory();
    return m ? buildOpraIndex(m.db) : null;
  });
  const [savedAt, setSavedAt] = useState<string>(() => opraMemory()?.savedAt ?? "");
  const [saved, setSaved] = useState<boolean>(() => opraMemory()?.saved ?? false);
  const [cacheChecked, setCacheChecked] = useState<boolean>(() => opraMemory() !== null);
  const [downloading, setDownloading] = useState(false);
  const [progress, setProgress] = useState(0);
  const [error, setError] = useState<OpraLoadError | null>(null);
  const [logo, setLogo] = useState<ArrayBuffer | null>(() => opraLogoMemory());
  // Ha a kép mégsem jeleníthető meg (sérült adat), a szöveges hivatkozás marad, üres kép nem
  const [logoBroken, setLogoBroken] = useState(false);
  const logoUrl = useLogoUrl(logo);

  const [query, setQuery] = useState("");
  const [vendorId, setVendorId] = useState<string | null>(null);
  const [productId, setProductId] = useState<string | null>(null);
  const [applyingId, setApplyingId] = useState<string | null>(null);
  const [feedback, setFeedback] = useState<{ ok: boolean; text: string } | null>(null);

  /** A legutóbb betöltött beállításhoz tartozó mérés keresésének állása (az EQ-tól függetlenül). */
  const [pairing, setPairing] = useState<PairResult | "loading" | null>(null);
  const pairReqRef = useRef(0);

  // Helyi másolat beolvasása (hálózat nélkül)
  useEffect(() => {
    if (cacheChecked) return;
    let alive = true;
    void readOpraCache().then((c) => {
      if (!alive) return;
      if (c) {
        setOpraMemory(c.db, c.savedAt, true);
        setIndex(buildOpraIndex(c.db));
        setSavedAt(c.savedAt);
        setSaved(true);
      }
      setCacheChecked(true);
    });
    return () => {
      alive = false;
    };
  }, [cacheChecked]);

  // A logó helyi másolata (hálózat nélkül)
  useEffect(() => {
    if (opraLogoMemory()) return;
    let alive = true;
    void readOpraLogoCache().then((png) => {
      if (!alive || !png) return;
      setOpraLogoMemory(png);
      setLogoBroken(false);
      setLogo(png);
    });
    return () => {
      alive = false;
    };
  }, []);

  const nf = useMemo(() => new Intl.NumberFormat(lang), [lang]);

  const handleDownload = async () => {
    setDownloading(true);
    setProgress(0);
    setError(null);
    setFeedback(null);
    // A logó az adatbázissal együtt, ugyanarra a kattintásra jön; a hibája az adatbázist nem érinti
    const logoJob = downloadOpraLogo().then(async (png) => {
      if (!png) return;
      await writeOpraLogoCache(png);
      setOpraLogoMemory(png);
      setLogoBroken(false);
      setLogo(png);
    });
    try {
      const db = await downloadOpraDb((b) => setProgress(b));
      const at = new Date().toISOString();
      const ok = await writeOpraCache(db, at);
      setOpraMemory(db, at, ok);
      setIndex(buildOpraIndex(db));
      setSavedAt(at);
      setSaved(ok);
      setVendorId(null);
      setProductId(null);
    } catch (e) {
      setError(e instanceof OpraLoadError ? e : new OpraLoadError("network"));
    } finally {
      await logoJob;
      setDownloading(false);
    }
  };

  const handleApply = async (eq: OpraEq, product: OpraProduct) => {
    if (!index) return;
    setApplyingId(eq.id);
    setFeedback(null);
    setPairing(null);
    const req = ++pairReqRef.current;
    try {
      const parsed = opraEqToImport(eq);
      const note =
        parsed.skipped.length > 0
          ? t("fmt.skipped", { n: parsed.skipped.length, reason: skippedReasonText(parsed.skipped[0]!, t) })
          : "";
      if (parsed.bandsL.length === 0) {
        setFeedback({ ok: false, text: t("opra.noBands") + note });
        return;
      }
      const presetName = opraPresetName(index.vendorById.get(product.vendorId), product, eq);
      // A kind „autoeq”: letöltött kész fejhallgató-EQ (szerkesztéskor ugyanúgy „– egyedi” másolat lesz belőle).
      const made = parseOpraDetails(eq.author, eq.details);
      const res = await applyImportedConfig(parsed, {
        resetOtherModules: false,
        kind: "autoeq",
        presetName,
        eqFor: {
          claim: made.claim,
          ...(made.name ? { name: made.name } : {}),
          ...(made.variant.length > 0 ? { variant: made.variant.join(", ") } : {}),
        },
      });
      if (!res.ok) {
        setFeedback({ ok: false, text: t("opra.noBands") + note });
        return;
      }
      const msg = `${res.savedPresetName ?? presetName} · Preamp ${res.finalPreamp.toFixed(1)} dB${note}`;
      setFeedback({ ok: true, text: msg });
      showToast(msg, note ? "warn" : "ok");
      setPairing("loading");
      const vendorName = index.vendorById.get(product.vendorId)?.name ?? "";
      void attachPairedMeasurement(res.savedPresetName ?? presetName, vendorName, product.name, eq.details, eq.author).then((r) => {
        if (pairReqRef.current === req) setPairing(r);
      });
    } finally {
      setApplyingId(null);
    }
  };

  const vendor = index && vendorId ? index.vendorById.get(vendorId) : undefined;
  const product = index && productId ? index.productById.get(productId) : undefined;

  const vendorMatches = useMemo(
    () => (index && !vendorId ? filterOpraVendors(index, query) : []),
    [index, vendorId, query]
  );
  const productMatches = useMemo(() => {
    if (!index || productId) return [];
    if (vendorId) return searchOpraProducts(index, query, vendorId);
    return query.trim() ? searchOpraProducts(index, query) : [];
  }, [index, vendorId, productId, query]);
  const eqs = index && productId ? (index.eqsByProduct.get(productId) ?? []) : [];

  const subtypeLabel = (p: OpraProduct) => (p.subtype ? t(`opra.sub.${p.subtype}`) : "");
  const eqCount = (p: OpraProduct) => index?.eqsByProduct.get(p.id)?.length ?? 0;

  const openProduct = (p: OpraProduct) => {
    setVendorId(p.vendorId);
    setProductId(p.id);
    setQuery("");
    setFeedback(null);
    setPairing(null);
  };

  const PAIR_KEY = {
    loading: "imp.curvesLoading",
    paired: "eqTarget.srcByName",
    none: "eqTarget.noMeasSetting",
    failed: "opra.measFailed",
  } as const;

  const rowCls =
    "w-full text-start flex items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 hover:bg-surface-2 text-[12px]";

  const productRow = (p: OpraProduct, withVendor: boolean) => (
    <button key={p.id} type="button" className={rowCls} onClick={() => openProduct(p)} data-testid="opra-product-row">
      <div className="min-w-0 flex-1">
        <div className="font-medium text-ink truncate">
          {withVendor ? `${index?.vendorById.get(p.vendorId)?.name ?? ""} ${p.name}` : p.name}
        </div>
        <div className="text-[10px] text-ink-subtle truncate">
          {[subtypeLabel(p), t("opra.eqCount", { n: eqCount(p) })].filter(Boolean).join(" · ")}
        </div>
      </div>
      <ChevronRight size={13} className="text-ink-subtle shrink-0" aria-hidden="true" />
    </button>
  );

  const limited = <T,>(arr: T[]) => arr.slice(0, LIST_LIMIT);
  const moreNote = (n: number) =>
    n > LIST_LIMIT ? (
      <div className="px-3 py-2 text-[11px] text-ink-subtle">{t("opra.more", { shown: LIST_LIMIT, n })}</div>
    ) : null;

  return (
    <div className="flex flex-col gap-3" data-testid="opra-browser">
      {/* Forrásmegjelölés (CC BY-SA 4.0) */}
      <div
        className="flex flex-wrap items-center gap-x-2 gap-y-1 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted"
        data-testid="opra-attribution"
      >
        {logoUrl && !logoBroken && (
          <button
            type="button"
            className="inline-flex items-center rounded-sm bg-white px-1.5 py-1"
            onClick={() => openExternalUrl(OPRA_REPO_URL)}
            title={OPRA_REPO_URL}
            data-testid="opra-logo-link"
          >
            {/* Fehér alapon, hogy minden témában látsszon (a logó átlátszó hátterű, fekete rajzolatú) */}
            <img
              src={logoUrl}
              alt="OPRA"
              className="block h-[14px] w-auto"
              onError={() => setLogoBroken(true)}
              data-testid="opra-logo"
            />
          </button>
        )}
        <span>{t("opra.about")}</span>
        <LinkButton url={OPRA_REPO_URL} testId="opra-link-repo">
          OPRA
        </LinkButton>
        <span aria-hidden="true">·</span>
        <LinkButton url={OPRA_LICENSE_URL} testId="opra-link-license">
          CC BY-SA 4.0
        </LinkButton>
      </div>

      {error && (
        <div
          role="alert"
          className="flex items-center gap-2 px-3 py-2 rounded-sm border border-danger/60 bg-danger/15 text-ink text-[12px]"
          data-testid="opra-error"
        >
          <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
          <span>{errorText(error, t)}</span>
        </div>
      )}

      {!index ? (
        <div className="flex flex-col items-start gap-2 text-[12px] text-ink-muted">
          <p className="m-0">{t("opra.intro")}</p>
          <ReasonButton
            className="aq-btn aq-btn-primary h-[30px] text-[12px]"
            reason={downloading || !cacheChecked ? t("why.busy") : null}
            onClick={() => void handleDownload()}
            data-testid="btn-opra-download"
          >
            <Download size={13} aria-hidden="true" />
            <span>
              {!cacheChecked
                ? t("lib.loading")
                : downloading
                  ? t("opra.downloading", { mb: (progress / 1048576).toFixed(1) })
                  : t("opra.download")}
            </span>
          </ReasonButton>
        </div>
      ) : (
        <>
          {/* Állapot: méret, mentés ideje, frissítés */}
          <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] text-ink-subtle">
            <span className="font-mono" data-testid="opra-stats">
              {t("opra.stats", {
                eqs: nf.format(index.db.eqs.length),
                products: nf.format(index.db.products.length),
                vendors: nf.format(index.db.vendors.length),
              })}
              {savedAt && saved ? ` · ${t("opra.savedAt", { date: new Date(savedAt).toLocaleDateString(lang) })}` : ""}
            </span>
            <button
              type="button"
              className="aq-btn h-[24px] text-[11px]"
              disabled={downloading}
              onClick={() => void handleDownload()}
              title={t("opra.refreshHint")}
              data-testid="btn-opra-refresh"
            >
              <RefreshCw size={11} aria-hidden="true" />
              <span>
                {downloading
                  ? t("opra.downloading", { mb: (progress / 1048576).toFixed(1) })
                  : t("opra.refresh")}
              </span>
            </button>
          </div>
          {!saved && (
            <div className="text-[11px] text-warn" data-testid="opra-not-saved">
              {t("opra.notSaved")}
            </div>
          )}
          {index.db.badLines > 0 && (
            <div className="text-[11px] text-warn" data-testid="opra-bad-lines">
              {t("opra.badLines", { n: index.db.badLines })}
            </div>
          )}

          {/* Kereső és útvonal */}
          {!productId && (
            <input
              type="text"
              className="aq-text-input w-full"
              value={query}
              onChange={(e) => setQuery(e.target.value)}
              placeholder={vendorId ? t("opra.searchProductPh") : t("opra.searchPh")}
              aria-label={vendorId ? t("opra.searchProductPh") : t("opra.searchPh")}
              data-testid="opra-search-input"
            />
          )}
          <nav className="flex flex-wrap items-center gap-1 text-[12px]" aria-label={t("opra.path")} data-testid="opra-path">
            <button
              type="button"
              className={vendorId ? "text-accent hover:underline" : "text-ink font-medium"}
              onClick={() => {
                setVendorId(null);
                setProductId(null);
                setQuery("");
              }}
            >
              {t("opra.vendors")}
            </button>
            {vendor && (
              <>
                <ChevronRight size={12} className="text-ink-subtle" aria-hidden="true" />
                <button
                  type="button"
                  className={productId ? "text-accent hover:underline" : "text-ink font-medium"}
                  onClick={() => {
                    setProductId(null);
                    setQuery("");
                  }}
                >
                  {vendor.name}
                </button>
              </>
            )}
            {product && (
              <>
                <ChevronRight size={12} className="text-ink-subtle" aria-hidden="true" />
                <span className="text-ink font-medium">{product.name}</span>
              </>
            )}
          </nav>

          {feedback && (
            <div
              role={feedback.ok ? "status" : "alert"}
              className={`flex items-center gap-2 px-3 py-2 rounded-sm border text-[12px] ${
                feedback.ok ? "border-ok/60 bg-ok/15 text-ink" : "border-danger/60 bg-danger/15 text-ink"
              }`}
              data-testid="opra-feedback"
            >
              {feedback.ok ? (
                <CheckCircle2 size={14} className="text-ok shrink-0" aria-hidden="true" />
              ) : (
                <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
              )}
              <span>{feedback.text}</span>
            </div>
          )}

          {pairing && (
            <p className="m-0 px-3 text-[12px] text-ink-muted" role="status" data-testid="opra-measurement">
              {pairing === "loading"
                ? t(PAIR_KEY.loading)
                : t(PAIR_KEY[pairing.kind], pairing.kind === "paired" ? { owner: pairing.owner } : undefined)}
            </p>
          )}

          <div
            className="rounded-md border border-border bg-surface-0 overflow-hidden max-h-[340px] overflow-y-auto"
            data-testid="opra-list"
          >
            {product ? (
              eqs.map((eq) => {
                const conv = opraEqToImport(eq);
                const link = safeHttpUrl(eq.link);
                return (
                  <div
                    key={eq.id}
                    className="flex items-center justify-between gap-2 px-3 py-2 border-b border-border last:border-b-0 text-[12px]"
                    data-testid="opra-eq-row"
                  >
                    <div className="min-w-0 flex-1">
                      {/* A szerző hangsúlyosabb, mint az OPRA (CC BY-SA 4.0 feltüntetés) */}
                      <div className="text-[13px] font-semibold text-ink truncate" data-testid="opra-eq-author">
                        {eq.author}
                      </div>
                      {eq.details && (
                        <div className="text-ink-muted truncate" title={eq.details} data-testid="opra-eq-details">
                          {opraDetailsLabel(t, eq.author, eq.details)}
                        </div>
                      )}
                      <div className="flex flex-wrap items-center gap-x-1.5 text-[10px] text-ink-subtle">
                        <span className="font-mono">
                          {t("imp.bands", { n: conv.bandsL.length })} · Preamp {eq.gainDb.toFixed(1)} dB
                        </span>
                        {conv.skipped.length > 0 && (
                          <span className="text-warn" title={skippedReasonText(conv.skipped[0]!, t)}>
                            · {t("imp.skippedN", { n: conv.skipped.length })}
                          </span>
                        )}
                        {link && (
                          <>
                            <span aria-hidden="true">·</span>
                            <LinkButton url={link}>{t("opra.authorSource")}</LinkButton>
                          </>
                        )}
                        <span aria-hidden="true">·</span>
                        <span>{t("opra.viaOpra")}</span>
                      </div>
                    </div>
                    <ReasonButton
                      className="aq-btn h-[26px] text-[11px] shrink-0"
                      reason={applyingId !== null ? t("why.busy") : conv.bandsL.length === 0 ? t("why.noBands") : null}
                      onClick={() => void handleApply(eq, product)}
                      data-testid="btn-opra-load"
                    >
                      <Download size={11} aria-hidden="true" />
                      <span>{applyingId === eq.id ? t("imp.downloading") : t("imp.load")}</span>
                    </ReasonButton>
                  </div>
                );
              })
            ) : vendorId ? (
              productMatches.length === 0 ? (
                <div className="p-6 text-center text-[12px] text-ink-muted">{t("opra.noResult")}</div>
              ) : (
                <>
                  {limited(productMatches).map((p) => productRow(p, false))}
                  {moreNote(productMatches.length)}
                </>
              )
            ) : vendorMatches.length === 0 && productMatches.length === 0 ? (
              <div className="p-6 text-center text-[12px] text-ink-muted">{t("opra.noResult")}</div>
            ) : (
              <>
                {query.trim() && productMatches.length > 0 && (
                  <>
                    <div className="px-3 py-1.5 text-[10px] uppercase tracking-wide text-ink-subtle bg-surface-1">
                      {t("opra.products")}
                    </div>
                    {limited(productMatches).map((p) => productRow(p, true))}
                    {moreNote(productMatches.length)}
                  </>
                )}
                {vendorMatches.length > 0 && query.trim() && (
                  <div className="px-3 py-1.5 text-[10px] uppercase tracking-wide text-ink-subtle bg-surface-1">
                    {t("opra.vendors")}
                  </div>
                )}
                {(query.trim() ? limited(vendorMatches) : vendorMatches).map((v) => (
                  <button
                    key={v.id}
                    type="button"
                    className={rowCls}
                    onClick={() => {
                      setVendorId(v.id);
                      setQuery("");
                      setFeedback(null);
                    }}
                    data-testid="opra-vendor-row"
                  >
                    <span className="font-medium text-ink truncate">{v.name}</span>
                    <span className="flex items-center gap-1 text-[10px] text-ink-subtle shrink-0">
                      {t("opra.productCount", { n: index.productsByVendor.get(v.id)?.length ?? 0 })}
                      <ChevronRight size={13} aria-hidden="true" />
                    </span>
                  </button>
                ))}
                {query.trim() ? moreNote(vendorMatches.length) : null}
              </>
            )}
          </div>
        </>
      )}
    </div>
  );
}
