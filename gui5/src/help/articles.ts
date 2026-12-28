/**
 * A súgócikkek a csomag részei: a `gui5/help/<nyelv>/<azonosító>.md` fájlok fordításkor a felületbe kerülnek, így
 * internet nélkül is olvashatók. Magyar és angol változat van; a többi nyelv az angolt kapja.
 */
import type { LangCode } from "@/i18n";
import { parseMarkdown, type Block, type LabelOf } from "./markdown";

export type HelpLang = "hu" | "en";

export const HELP_GROUPS = ["kezdo", "hangzas", "meres", "zene", "eszkozok", "beallitasok", "szojegyzek"] as const;
export type HelpGroup = (typeof HELP_GROUPS)[number];

export interface HelpArticle {
  id: string;
  title: string;
  group: HelpGroup;
  order: number;
  platforms: string[];
  keywords: string[];
  /** Hétköznapi kifejezések, ahogy a felhasználó kérdezné (csak a kereső használja) */
  phrases: string[];
  related: string[];
  blocks: Block[];
}

const RAW = import.meta.glob<string>("../../help/*/*.md", { query: "?raw", import: "default", eager: true });

const list = (v: string | undefined): string[] =>
  (v ?? "")
    .replace(/^\[|\]$/g, "")
    .split(",")
    .map((s) => s.trim())
    .filter(Boolean);

export function parseArticle(raw: string): HelpArticle {
  const m = /^---\n([\s\S]*?)\n---\n([\s\S]*)$/.exec(raw.replace(/\r\n?/g, "\n"));
  if (!m) throw new Error("súgócikk fejléc nélkül");
  const head: Record<string, string> = {};
  for (const line of m[1]!.split("\n")) {
    const at = line.indexOf(":");
    if (at > 0) head[line.slice(0, at)] = line.slice(at + 1).trim();
  }
  return {
    id: head.id ?? "",
    title: (head.title ?? "").replace(/^"|"$/g, ""),
    group: head.group as HelpGroup,
    order: Number(head.order),
    platforms: list(head.platforms),
    keywords: list(head.keywords),
    phrases: list(head.phrases),
    related: list(head.related),
    blocks: parseMarkdown(m[2]!),
  };
}

export const helpLangOf = (lang: LangCode): HelpLang => (lang === "hu" ? "hu" : "en");

const cache = new Map<HelpLang, HelpArticle[]>();

/** Egy nyelv összes cikke, a tartalomjegyzék sorrendjében. Az első kéréskor olvassa be (induláskor nem fut). */
export function helpArticles(lang: HelpLang): HelpArticle[] {
  let out = cache.get(lang);
  if (!out) {
    out = Object.entries(RAW)
      .filter(([path]) => path.includes(`/help/${lang}/`))
      .map(([, raw]) => parseArticle(raw))
      .sort((a, b) => HELP_GROUPS.indexOf(a.group) - HELP_GROUPS.indexOf(b.group) || a.order - b.order);
    cache.set(lang, out);
  }
  return out;
}

export const helpArticle = (lang: HelpLang, id: string): HelpArticle | undefined =>
  helpArticles(lang).find((a) => a.id === id);

/** Olyan funkciók cikkei, amelyeket nem minden motor tud: a cikk csak ott látszik, ahol a kapcsolója is. */
const NEEDS_QUIET: ReadonlySet<string> = new Set(["audiofil-huncutsag"]);
export const articleVisible = (id: string, caps: { quietPlayback?: boolean }): boolean =>
  !NEEDS_QUIET.has(id) || caps.quietPlayback === true;

/**
 * A képernyőn látható felirat a kulcsból, a felület nyelvén. A cikkben álló szöveg marad, ha a kulcs nem a felületé
 * (a telefonos alkalmazás `ph.` feliratai), vagy ha a feliratban változó érték van.
 */
export function makeLabelOf(translateKey: (key: string) => string): LabelOf {
  return (key, written) => {
    const label = translateKey(key);
    return label === key || /\{\w+\}/.test(label) ? written : label;
  };
}
