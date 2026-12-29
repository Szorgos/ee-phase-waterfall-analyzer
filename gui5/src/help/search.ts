/**
 * A súgó keresője: ékezet nélkül, elírással, ragozva és hétköznapi szavakkal is talál. Helyben fut, semmit nem küld.
 *
 * Pontozás: minden kérdésszóhoz a cikk legjobban illő szava számít (cím > kulcsszó, hétköznapi kifejezés > alcím >
 * szöveg), a ritka szó többet ér. Külön pontot kap az a hétköznapi kifejezés, amelynek a szavai együtt szerepelnek.
 */
import { helpArticles, type HelpArticle, type HelpLang } from "./articles";
import { blocksText, inlineText, type Block } from "./markdown";

const STOP: Record<HelpLang, Set<string>> = {
  hu: new Set(
    ("a az egy es de hogy is meg mar ha mi mit miert mert hogyan hogy hol hova van vannak ez ezt azt ezek nekem en " +
      "kell lehet csak vagy mint the szeretnem szeretnek akarom tudom tudok legyen ami amit aki rajta benne olyan ilyen " +
      "aqulify program programban nagyon mindig kozben").split(" ")
  ),
  en: new Set(
    ("a an the is are am be i my me it its this that these to of in on at for with and or do does did how why what " +
      "where when can could should would want there have has get from so very always aqulify program app please").split(" ")
  ),
  de: new Set(
    ("der die das den dem des ein eine einen einem einer eines und oder aber denn wenn weil als wie ist sind war bin " +
      "ich du sie wir ihr mein dein mich dich sich es in im an am auf aus bei mit nach von vom zu zum zur fur uber unter " +
      "vor hinter neben zwischen durch um ohne gegen bis seit nicht kein keine so sehr immer auch noch nur schon bitte " +
      "kann kann ich mochte will aqulify programm app").split(" ")
  ),
  es: new Set(
    ("el la los las un una unos unas y o e u pero porque aunque si como donde cuando cual cuales quien quienes que de del " +
      "al a en con por para sin sobre entre hasta desde es son esta estan ser estar hay mi mis tu tus su sus me te se lo " +
      "le les nos no mas muy tambien solo ya siempre quiero puedo necesito favor aqulify programa aplicacion app").split(" ")
  ),
};

export const normalize = (s: string): string =>
  s
    .toLowerCase()
    .normalize("NFD")
    .replace(/[\u0300-\u036f]/g, "")
    .replace(/ß/g, "ss")
    .replace(/[^\p{L}\p{N}]+/gu, " ")
    .trim();

export function tokens(s: string, lang: HelpLang): string[] {
  const all = normalize(s).split(" ").filter(Boolean);
  const useful = all.filter((w) => !STOP[lang].has(w));
  return useful.length > 0 ? useful : all;
}

/** Elírások száma (beszúrás, törlés, csere, két szomszédos betű felcserélése); `max` fölött nem számol tovább. */
export function typoDistance(a: string, b: string, max: number): number {
  if (Math.abs(a.length - b.length) > max) return max + 1;
  let prev2: number[] = [];
  let prev = Array.from({ length: b.length + 1 }, (_, j) => j);
  for (let i = 1; i <= a.length; i++) {
    const cur = [i];
    let best = i;
    for (let j = 1; j <= b.length; j++) {
      let v = Math.min(prev[j]! + 1, cur[j - 1]! + 1, prev[j - 1]! + (a[i - 1] === b[j - 1] ? 0 : 1));
      if (i > 1 && j > 1 && a[i - 1] === b[j - 2] && a[i - 2] === b[j - 1]) v = Math.min(v, prev2[j - 2]! + 1);
      cur.push(v);
      best = Math.min(best, v);
    }
    if (best > max) return max + 1;
    prev2 = prev;
    prev = cur;
  }
  return prev[b.length]!;
}

/** Mennyire felel meg a kérdés szava a cikk szavának: 1 = ugyanaz, 0 = nem illik. */
export function wordMatch(q: string, w: string): number {
  if (q === w) return 1;
  const short = Math.min(q.length, w.length);
  if (short < 3) return 0;
  let common = 0;
  while (common < short && q[common] === w[common]) common++;
  // Rag vagy képző a végén („fülesem” – „füles”), illetve félbehagyott gépelés
  if (common === short) return short >= 4 || Math.abs(q.length - w.length) <= 2 ? 0.88 : 0;
  // Közös szótő, eltérő végződés („recseg” – „recsegés”, „késik” – „késés”)
  if (common >= 4 && common >= 0.6 * Math.max(q.length, w.length)) return 0.72;
  if (short < 4) return 0;
  // Gyors kizárás: elírásnál is egyezik az első két betű valamelyike (esetleg eggyel elcsúszva)
  if (q[0] !== w[0] && q[1] !== w[1] && q[0] !== w[1] && q[1] !== w[0]) return 0;
  const max = short >= 8 ? 2 : 1;
  if (typoDistance(q, w, max) <= max) return 0.6;
  // Elírás és rag együtt: a hosszabb szónak csak az elejét nézzük
  if (short >= 5 && q.length !== w.length) {
    const [s, l] = q.length < w.length ? [q, w] : [w, q];
    if (l.length - s.length <= 4 && typoDistance(s, l.slice(0, s.length), 1) <= 1) return 0.5;
  }
  return 0;
}

interface Doc {
  article: HelpArticle;
  /** szó → a legerősebb mező súlya */
  words: Map<string, number>;
  phrases: string[][];
}

interface Index {
  docs: Doc[];
  /** szó → a szót tartalmazó cikkek aránya szerinti súly */
  idf: Map<string, number>;
}

const WEIGHT = { title: 6, keyword: 5, phrase: 4, heading: 2.2, body: 1 } as const;

function buildIndex(articles: readonly HelpArticle[], _lang: HelpLang): Index {
  const written = (_key: string, v: string) => v;
  const docs = articles.map((article): Doc => {
    const aLang = article.lang;
    const words = new Map<string, number>();
    const add = (text: string, weight: number) => {
      for (const w of tokens(text, aLang)) if ((words.get(w) ?? 0) < weight) words.set(w, weight);
    };
    const walk = (blocks: readonly Block[]) => {
      for (const b of blocks) {
        if (b.t === "h") add(inlineText(b.c, written), WEIGHT.heading);
        else if (b.t === "p") {
          for (const x of b.c) if (x.t === "b") add(inlineText(x.c, written), WEIGHT.heading);
        } else if (b.t !== "table") b.items.forEach(walk);
      }
    };
    add(article.title, WEIGHT.title);
    for (const k of article.keywords) add(k, WEIGHT.keyword);
    for (const p of article.phrases) add(p, WEIGHT.phrase);
    walk(article.blocks);
    add(blocksText(article.blocks, written), WEIGHT.body);
    const phrases = [...article.phrases, ...article.keywords, article.title].map((p) => [...new Set(tokens(p, aLang))]);
    return { article, words, phrases };
  });
  const df = new Map<string, number>();
  for (const d of docs) for (const w of d.words.keys()) df.set(w, (df.get(w) ?? 0) + 1);
  const idf = new Map([...df].map(([w, n]) => [w, Math.log(1 + docs.length / n)]));
  return { docs, idf };
}

const indexes = new Map<HelpLang, Index>();
const indexOf = (lang: HelpLang): Index => {
  let ix = indexes.get(lang);
  if (!ix) {
    ix = buildIndex(helpArticles(lang), lang);
    indexes.set(lang, ix);
  }
  return ix;
};

export interface HelpHit {
  article: HelpArticle;
  score: number;
}

export function searchHelp(query: string, lang: HelpLang, limit = 8, visible: (id: string) => boolean = () => true): HelpHit[] {
  const q = [...new Set(tokens(query.slice(0, 300), lang))];
  if (q.length === 0) return [];
  const { docs, idf } = indexOf(lang);

  // A szótár egyszer fut végig: minden kérdésszóhoz a hasonló szavak
  const similar = q.map((qw) => {
    const m = new Map<string, number>();
    for (const w of idf.keys()) {
      const s = wordMatch(qw, w);
      if (s > 0) m.set(w, s);
    }
    return m;
  });

  const hits: HelpHit[] = [];
  for (const d of docs) {
    if (!visible(d.article.id)) continue;
    let sum = 0;
    let matched = 0;
    for (const m of similar) {
      let best = 0;
      for (const [w, s] of m) {
        const weight = d.words.get(w);
        if (weight) best = Math.max(best, weight * s * idf.get(w)!);
      }
      sum += best;
      if (best > 0) matched++;
    }
    if (matched === 0) continue;
    let phrase = 0;
    for (const p of d.phrases) {
      // Egyszavas kulcsszó a szavaknál már számított; külön pontot csak egyszavas kérdésnél kap
      if (p.length < 2 && q.length > 1) continue;
      let value = 0;
      let full = 0;
      let used = 0;
      for (const w of p) {
        const rare = idf.get(w) ?? 1;
        full += rare;
        const s = Math.max(...similar.map((m) => m.get(w) ?? 0));
        value += rare * s;
        if (s > 0) used++;
      }
      // A kifejezés mekkora része szerepel a kérdésben, és a kérdés mekkora részét fedi le
      const share = full > 0 ? value / full : 0;
      const cover = Math.min(1, used / q.length);
      // Gyakori szavakból álló kifejezés kevesebbet ér, kivéve ha a kérdés pontosan ez („halk a zene”)
      const weight = share > 0.85 && used === q.length ? 1 : Math.min(1, full / 3);
      phrase = Math.max(phrase, 24 * share * share * (0.35 + 0.65 * cover) * weight);
    }
    hits.push({ article: d.article, score: sum * (0.4 + 0.6 * (matched / q.length)) + phrase });
  }
  hits.sort((a, b) => b.score - a.score || a.article.title.localeCompare(b.article.title));
  const top = hits[0]?.score ?? 0;
  // Csak véletlen, gyenge egyezés: inkább mondjuk ki, hogy nincs találat
  if (top < 3) return [];
  return hits.filter((h) => h.score >= Math.max(3, top * 0.25)).slice(0, limit);
}
