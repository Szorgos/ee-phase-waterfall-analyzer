import { Fragment, useDeferredValue, useEffect, useMemo, useRef, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import { ArrowLeft, ArrowRight, Check, Copy, Search, X } from "lucide-react";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { isStreaming, useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { AI_MAX_ARTICLES, buildAiText, currentHelpState, currentPrivateNames } from "./aiCopy";
import { articleVisible, HELP_GROUPS, helpArticle, helpArticles, helpLangOf, makeLabelOf, type HelpArticle, type HelpGroup } from "./articles";
import { closeHelp, useHelpStore } from "./helpStore";
import { liveHelpLines } from "./liveStatus";
import type { Block, Inline, LabelOf } from "./markdown";
import { goToPlace, helpPlace, placeLabel } from "./places";
import { QuietResults } from "./quietResults";
import { searchHelp } from "./search";
import "./help.css";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** Látszik-e a cikk ezzel a motorral (articleVisible). */
function useArticleVisible(): (id: string) => boolean {
  const quietPlayback = useSystemStore((s) => s.audioCaps?.quietPlayback === true);
  return useMemo(() => (id: string) => articleVisible(id, { quietPlayback }), [quietPlayback]);
}

const groupLabel = (group: HelpGroup, t: T): string => {
  switch (group) {
    case "kezdo":
      return t("help.groupStart");
    case "hangzas":
      return t("view.sound");
    case "meres":
      return t("meas.title");
    case "zene":
      return t("help.groupMusic");
    case "eszkozok":
      return t("nav.tools");
    case "beallitasok":
      return t("nav.settings");
    case "szojegyzek":
      return t("help.groupGlossary");
  }
};

const PLATFORM_NAMES: Record<string, string> = { linux: "Linux", pi: "Raspberry Pi", windows: "Windows", macos: "macOS" };

function Inlines({ c, labelOf }: { c: readonly Inline[]; labelOf: LabelOf }) {
  return c.map((x, i) =>
    x.t === "text" ? (
      <Fragment key={i}>{x.v}</Fragment>
    ) : x.t === "b" ? (
      <strong key={i}>
        <Inlines c={x.c} labelOf={labelOf} />
      </strong>
    ) : (
      <span key={i} className="aq-help-ui">
        {labelOf(x.key, x.v)}
      </span>
    )
  );
}

function Blocks({ blocks, labelOf }: { blocks: readonly Block[]; labelOf: LabelOf }) {
  return blocks.map((b, i) => {
    if (b.t === "h")
      return (
        <h3 key={i}>
          <Inlines c={b.c} labelOf={labelOf} />
        </h3>
      );
    if (b.t === "p")
      return (
        <p key={i}>
          <Inlines c={b.c} labelOf={labelOf} />
        </p>
      );
    if (b.t === "table")
      return (
        <table key={i}>
          <thead>
            <tr>
              {b.head.map((c, n) => (
                <th key={n} scope="col">
                  <Inlines c={c} labelOf={labelOf} />
                </th>
              ))}
            </tr>
          </thead>
          <tbody>
            {b.rows.map((row, r) => (
              <tr key={r}>
                {row.map((c, n) => (
                  <td key={n}>
                    <Inlines c={c} labelOf={labelOf} />
                  </td>
                ))}
              </tr>
            ))}
          </tbody>
        </table>
      );
    const List = b.t;
    return (
      <List key={i}>
        {b.items.map((item, n) => (
          <li key={n}>
            <Blocks blocks={item} labelOf={labelOf} />
          </li>
        ))}
      </List>
    );
  });
}

/** Élő sorok a hibakereső cikk tetején; ha nincs biztosan tudható mondanivaló, semmi. */
function LiveStatus({ articleId, t }: { articleId: string; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const phase = useAppStore((s) => s.connectionPhase);
  const remoteTarget = useAppStore((s) => s.activeTargetId !== "local");
  const bypass = useAppStore((s) => s.masterBypass === true);
  const status = useSystemStore((s) => s.lastStatus);
  const streaming = useStreamerStore((s) => isStreaming(s.target));
  const currentSink = useDspStore((s) => s.currentSink);
  const sinks = useDspStore((s) => s.outputSinks);
  const liveMs = useDspStore((s) => s.quality?.live.ms);
  const lines = liveHelpLines(articleId, {
    phase,
    remoteTarget,
    status,
    streaming,
    bypass,
    currentSink,
    sinks,
    // Windowson, a rendszer keverőjén át a késés nem ismert
    liveMs: status?.path?.mixer === true ? null : liveMs,
  });
  if (lines.length === 0) return null;
  return (
    <section className="aq-help-now" lang={lang} dir="auto" aria-label={t("help.now.title")} data-testid="help-now">
      <h3>{t("help.now.title")}</h3>
      <ul>
        {lines.map((l) => (
          <li key={l.key}>{t(l.key, l.vars)}</li>
        ))}
      </ul>
    </section>
  );
}

/** „Megnyitás: Hangzás › Crossfeed”: a cikkből a helyre visz; csak ott látszik, ahol a hely egyértelmű és most elérhető. */
function PlaceButton({ articleId, t }: { articleId: string; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const caps = useDspStore((s) => s.caps);
  const hasMultiout = useDspStore((s) => s.caps.includes("multiout") || Boolean(s.multiout));
  const hasQuality = useDspStore((s) => s.quality !== null);
  const place = helpPlace(articleId, { connected, caps, hasMultiout, hasQuality });
  if (!place) return null;
  return (
    <button type="button" className="aq-btn aq-help-open" lang={lang} dir="auto" onClick={() => goToPlace(place)} data-testid="help-open-place">
      <ArrowRight size={13} className="rtl:rotate-180" aria-hidden="true" />
      <span>{t("help.open", { place: placeLabel(place, lang) })}</span>
    </button>
  );
}

function ArticleView({ article, t, onOpen }: { article: HelpArticle; t: T; onOpen: (id: string) => void }) {
  const lang = useAppStore((s) => s.lang);
  const labelOf = useMemo(() => makeLabelOf((k) => translate(lang, k)), [lang]);
  const contentLang = helpLangOf(lang);
  const visible = useArticleVisible();
  const related = article.related.filter(visible).map((id) => helpArticle(contentLang, id)).filter((a) => a !== undefined);
  return (
    <article className="aq-help-article" lang={article.lang} dir="ltr" data-testid="help-article" data-article={article.id}>
      <h2>{article.title}</h2>
      <PlaceButton articleId={article.id} t={t} />
      <LiveStatus articleId={article.id} t={t} />
      {article.platforms.length < Object.keys(PLATFORM_NAMES).length && (
        <p className="aq-help-note" lang={lang}>
          {t("help.platforms", { list: article.platforms.map((p) => PLATFORM_NAMES[p] ?? p).join(", ") })}
        </p>
      )}
      <Blocks blocks={article.blocks} labelOf={labelOf} />
      {article.id === "audiofil-huncutsag" && <QuietResults />}
      {related.length > 0 && (
        <nav className="aq-help-related" aria-label={t("help.related")}>
          <h3 lang={lang}>{t("help.related")}</h3>
          {related.map((a) => (
            <button key={a.id} type="button" className="aq-help-item" onClick={() => onOpen(a.id)} data-testid={`help-related-${a.id}`}>
              {a.title}
            </button>
          ))}
        </nav>
      )}
    </article>
  );
}

/** Vágólap; ahol a böngésző felülete nem engedi, ott a kijelölt mezőből másolunk. */
async function copyFrom(field: HTMLTextAreaElement): Promise<boolean> {
  try {
    await navigator.clipboard.writeText(field.value);
    return true;
  } catch {
    field.focus();
    field.select();
    try {
      return document.execCommand("copy");
    } catch {
      return false;
    }
  }
}

function AiCopyView({ initialQuestion, article, t }: { initialQuestion: string; article: HelpArticle | null; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const visible = useArticleVisible();
  const [question, setQuestion] = useState(initialQuestion);
  const [result, setResult] = useState<"copied" | "failed" | null>(null);
  const field = useRef<HTMLTextAreaElement | null>(null);
  // Az állapot a megnyitás pillanatáé: ami az előnézetben látszik, pontosan az kerül a vágólapra
  const [snapshot] = useState(() => ({ state: currentHelpState(), privateNames: currentPrivateNames() }));
  const asked = useDeferredValue(question);
  const text = useMemo(() => {
    const hits = searchHelp(asked, helpLangOf(lang), AI_MAX_ARTICLES, visible).map((h) => h.article);
    const articles = article ? [article, ...hits.filter((a) => a.id !== article.id)] : hits;
    return buildAiText({ question: asked, articles, ...snapshot, uiLang: lang });
  }, [asked, article, snapshot, lang, visible]);

  useEffect(() => setResult(null), [text]);

  return (
    <div className="aq-help-ai" data-testid="help-ai">
      <h2>{t("help.aiTitle")}</h2>
      <p>{t("help.aiIntro")}</p>
      <label htmlFor="aq-help-ai-question">{t("help.aiQuestion")}</label>
      <textarea
        id="aq-help-ai-question"
        className="aq-text-input aq-help-ai-question"
        rows={2}
        maxLength={1000}
        value={question}
        onChange={(e) => setQuestion(e.target.value)}
        data-testid="help-ai-question"
      />
      <label htmlFor="aq-help-ai-preview">{t("help.aiPreview")}</label>
      <textarea
        id="aq-help-ai-preview"
        ref={field}
        className="aq-text-input aq-help-ai-preview"
        readOnly
        value={text}
        data-testid="help-ai-preview"
      />
      <p className="aq-help-note">{t("help.aiPrivacy")}</p>
      <div className="aq-help-ai-actions">
        <button
          type="button"
          className="aq-btn aq-btn-primary"
          onClick={async () => {
            if (field.current) setResult((await copyFrom(field.current)) ? "copied" : "failed");
          }}
          data-testid="help-ai-copy"
        >
          {result === "copied" ? <Check size={13} aria-hidden="true" /> : <Copy size={13} aria-hidden="true" />}
          <span>{t("help.aiCopy")}</span>
        </button>
        <span role="status" data-testid="help-ai-status">
          {result === "copied" ? t("help.aiCopied") : result === "failed" ? t("help.aiFailed") : ""}
        </span>
      </div>
    </div>
  );
}

/** A Súgó ablaka: kereső és tartalomjegyzék balra, a cikk (vagy az AI-nak szánt szöveg előnézete) jobbra. */
export function HelpDialog() {
  const open = useSystemStore((s) => s.activeModal === "help");
  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && closeHelp()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup className="aq-dialog-popup aq-help-popup" data-testid="dialog-help">
          <HelpContent />
        </Dialog.Popup>
      </Dialog.Portal>
    </Dialog.Root>
  );
}

function HelpContent() {
  const lang = useAppStore((s) => s.lang);
  const { articleId, query, mode, setQuery, showArticle, setMode } = useHelpStore();
  const t: T = (key, vars) => translate(lang, key, vars);
  const contentLang = helpLangOf(lang);
  const visible = useArticleVisible();
  const articles = helpArticles(contentLang).filter((a) => visible(a.id));
  const article = (articleId && visible(articleId) && helpArticle(contentLang, articleId)) || null;
  const asked = useDeferredValue(query);
  const hits = useMemo(() => searchHelp(asked, contentLang, undefined, visible), [asked, contentLang, visible]);
  const searching = asked.trim() !== "";
  const pane = useRef<HTMLDivElement | null>(null);

  useEffect(() => {
    if (pane.current) pane.current.scrollTop = 0;
  }, [articleId, mode]);

  const item = (a: HelpArticle) => (
    <li key={a.id}>
      <button
        type="button"
        className="aq-help-item"
        lang={a.lang !== contentLang ? a.lang : undefined}
        aria-current={a.id === articleId && mode === "read" ? "page" : undefined}
        onClick={() => showArticle(a.id)}
        data-testid={`help-item-${a.id}`}
      >
        {a.title}
      </button>
    </li>
  );

  return (
    <>
      <div className="aq-help-head">
        <Dialog.Title className="m-0 text-[15px] font-semibold text-ink">{t("help.title")}</Dialog.Title>
        <button
          type="button"
          className="aq-btn ms-auto"
          aria-pressed={mode === "ai"}
          onClick={() => setMode(mode === "ai" ? "read" : "ai")}
          data-testid="help-ai-open"
        >
          {mode === "ai" ? <ArrowLeft size={13} className="rtl:rotate-180" aria-hidden="true" /> : <Copy size={13} aria-hidden="true" />}
          <span>{mode === "ai" ? t("help.aiBack") : t("help.aiOpen")}</span>
        </button>
        <Dialog.Close className="aq-btn aq-btn-ghost" aria-label={t("np.close")}>
          <X size={14} aria-hidden="true" />
        </Dialog.Close>
      </div>

      <div className="aq-help-body">
        <div className="aq-help-side">
          <label className="aq-help-search-label" htmlFor="aq-help-search">
            <Search size={13} aria-hidden="true" />
            <span>{t("help.searchLabel")}</span>
          </label>
          <input
            id="aq-help-search"
            type="search"
            className="aq-text-input"
            placeholder={t("help.searchHint")}
            value={query}
            maxLength={300}
            autoComplete="off"
            onChange={(e) => setQuery(e.target.value)}
            onKeyDown={(e) => {
              // Enter: az első találat; a lista közben a leírt szöveghez igazodik
              const first = e.key === "Enter" ? searchHelp(query, contentLang, 1, visible)[0] : undefined;
              if (first) showArticle(first.article.id);
            }}
            data-testid="help-search"
          />
          <p className="sr-only" role="status">
            {searching ? t("help.found", { n: hits.length }) : ""}
          </p>
          <nav className="aq-help-list" aria-label={t("help.contents")} lang={contentLang} dir="ltr">
            {searching ? (
              hits.length > 0 ? (
                <ul data-testid="help-results">{hits.map((h) => item(h.article))}</ul>
              ) : (
                <p className="aq-help-note" lang={lang} data-testid="help-no-results">
                  {t("help.noResults")}
                </p>
              )
            ) : (
              HELP_GROUPS.map((g) => (
                <section key={g}>
                  <h3 lang={lang}>{groupLabel(g, t)}</h3>
                  <ul>{articles.filter((a) => a.group === g).map(item)}</ul>
                </section>
              ))
            )}
          </nav>
        </div>

        <div className="aq-help-pane" ref={pane} tabIndex={-1}>
          {(mode === "read" && article ? article.lang !== lang : lang !== contentLang) && (
            <p className="aq-help-note" dir="auto">{t("help.englishOnly")}</p>
          )}
          {mode === "ai" ? (
            <AiCopyView initialQuestion={query} article={article} t={t} />
          ) : article ? (
            <ArticleView article={article} t={t} onOpen={showArticle} />
          ) : (
            <div className="aq-help-article" data-testid="help-welcome">
              <h2>{t("help.welcomeTitle")}</h2>
              <p>{t("help.welcomeText")}</p>
              <p>{t("help.welcomeAi")}</p>
            </div>
          )}
        </div>
      </div>
    </>
  );
}
