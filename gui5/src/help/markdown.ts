/**
 * A súgócikkek kis Markdown-olvasója. Csak azt ismeri, amit a cikkek használnak: `##` cím, bekezdés, `-` és `1.` lista
 * (egymásba ágyazva is), egyszerű `|` táblázat (az első sor a fejléc), `**félkövér**` és `[felirat](ui:kulcs)`. Minden más sima szöveg marad: nyers HTML és külső
 * hivatkozás nem keletkezhet belőle, mert a kimenet adatszerkezet, amelyet a React szövegként ír ki.
 */

export type Inline =
  | { t: "text"; v: string }
  | { t: "b"; c: Inline[] }
  /** Képernyőfelirat: a kulcs az i18n/gui/*.json kulcsa, a `v` a cikkben álló felirat */
  | { t: "ui"; key: string; v: string };

export type Block =
  | { t: "h"; c: Inline[] }
  | { t: "p"; c: Inline[] }
  | { t: "ul" | "ol"; items: Block[][] }
  | { t: "table"; head: Inline[][]; rows: Inline[][][] };

const INLINE = /\*\*(.+?)\*\*|\[([^\]]*)\]\(([^()\s]*)\)/g;
const UI_KEY = /^ui:([A-Za-z0-9_.-]+)$/;

export function parseInline(src: string): Inline[] {
  const out: Inline[] = [];
  const text = (v: string) => {
    const last = out[out.length - 1];
    if (!v) return;
    if (last?.t === "text") last.v += v;
    else out.push({ t: "text", v });
  };
  let at = 0;
  for (const m of src.matchAll(INLINE)) {
    text(src.slice(at, m.index));
    at = m.index + m[0].length;
    if (m[1] !== undefined) {
      out.push({ t: "b", c: parseInline(m[1]) });
      continue;
    }
    const key = UI_KEY.exec(m[3]!)?.[1];
    // Nem képernyőfelirat (például webcím): csak a szövege marad, hivatkozás nem lesz belőle
    if (key) out.push({ t: "ui", key, v: m[2]! });
    else text(m[2]!);
  }
  text(src.slice(at));
  return out;
}

const ITEM = /^(-|\d+\.)\s+(.*)$/;
const isItem = (line: string) => ITEM.test(line);
const isHeading = (line: string) => line.startsWith("## ");
const isRow = (line: string) => /^\|.*\|\s*$/.test(line);
const cells = (line: string) => line.trim().slice(1, -1).split("|").map((c) => parseInline(c.trim()));

export function parseBlocks(lines: readonly string[]): Block[] {
  const out: Block[] = [];
  let i = 0;
  while (i < lines.length) {
    const line = lines[i]!;
    if (!line.trim()) {
      i++;
      continue;
    }
    if (isHeading(line)) {
      out.push({ t: "h", c: parseInline(line.slice(3).trim()) });
      i++;
      continue;
    }
    if (isRow(line)) {
      const lineRows: string[] = [];
      while (i < lines.length && isRow(lines[i]!)) lineRows.push(lines[i++]!);
      const [head, ...rows] = lineRows.filter((r) => !/^[|\s:-]+$/.test(r)).map(cells);
      out.push({ t: "table", head: head ?? [], rows });
      continue;
    }
    const first = ITEM.exec(line);
    if (first) {
      const kind = first[1] === "-" ? "ul" : "ol";
      const items: Block[][] = [];
      while (i < lines.length) {
        const m = ITEM.exec(lines[i]!);
        if (!m || (m[1] === "-" ? "ul" : "ol") !== kind) break;
        const body = [m[2]!];
        i++;
        // A listaelemhez tartozik a behúzott folytatás; üres sor csak akkor, ha utána is behúzott sor jön
        while (i < lines.length && (/^\s{2,}\S/.test(lines[i]!) || (!lines[i]!.trim() && /^\s{2,}\S/.test(lines[i + 1] ?? "")))) {
          body.push(lines[i]!);
          i++;
        }
        const indent = Math.min(...body.slice(1).filter((l) => l.trim()).map((l) => l.length - l.trimStart().length), 99);
        items.push(parseBlocks([body[0]!, ...body.slice(1).map((l) => l.slice(indent))]));
        // Üres sorral elválasztott, azonos fajtájú elemek egy listában maradnak
        let next = i;
        while (next < lines.length && !lines[next]!.trim()) next++;
        if (next < lines.length && isItem(lines[next]!)) i = next;
      }
      out.push({ t: kind, items });
      continue;
    }
    const para = [line.trim()];
    i++;
    while (i < lines.length && lines[i]!.trim() && !isHeading(lines[i]!) && !isItem(lines[i]!) && !isRow(lines[i]!)) {
      para.push(lines[i]!.trim());
      i++;
    }
    out.push({ t: "p", c: parseInline(para.join(" ")) });
  }
  return out;
}

export const parseMarkdown = (src: string): Block[] => parseBlocks(src.replace(/\r\n?/g, "\n").split("\n"));

/** Kiírandó felirat egy `ui:` kulcshoz (a képernyőn látható szöveg). */
export type LabelOf = (key: string, written: string) => string;

export const inlineText = (c: readonly Inline[], labelOf: LabelOf): string =>
  c.map((x) => (x.t === "text" ? x.v : x.t === "b" ? inlineText(x.c, labelOf) : labelOf(x.key, x.v))).join("");

/** Sima szöveg (a kereséshez és a vágólapra). */
export function blocksText(blocks: readonly Block[], labelOf: LabelOf, indent = ""): string {
  const out: string[] = [];
  for (const b of blocks) {
    if (b.t === "h") out.push(`\n${indent}${inlineText(b.c, labelOf).replace(/([^?!.:])$/, "$1:")}`);
    else if (b.t === "p") out.push(indent + inlineText(b.c, labelOf));
    else if (b.t === "table")
      for (const row of b.rows)
        out.push(`${indent}- ${row.map((c, n) => (n === 0 ? "" : `${inlineText(b.head[n] ?? [], labelOf)} `) + inlineText(c, labelOf)).join("; ")}`);
    else
      b.items.forEach((item, n) => {
        const mark = b.t === "ol" ? `${n + 1}. ` : "- ";
        out.push(indent + mark + blocksText(item, labelOf, `${indent}   `).trimStart());
      });
  }
  return out.join("\n");
}
