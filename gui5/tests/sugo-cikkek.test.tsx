// Őrteszt a súgócikkekre: a bennük idézett feliratok egyeznek a felület szövegeivel, a két nyelv ugyanazt tartalmazza, a
// nézetek hivatkozásai létező cikkre mutatnak, és a megjelenítő nyers HTML-t nem enged a lapra.
// Ha itt egy átnevezett felirat miatt bukik a teszt: a cikket kell igazítani (gui5/help/hu és en), nem a tesztet.
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { renderToStaticMarkup } from "react-dom/server";
import { describe, expect, it } from "vitest";
import { HELP_GROUPS, HELP_LANGS, helpArticles, makeLabelOf, ownHelpArticles, parseArticle, type HelpLang } from "@/help/articles";
import { blocksText, parseMarkdown, type Block, type Inline } from "@/help/markdown";
import { HELP_TOPICS } from "@/help/topics";
// @ts-expect-error – ugyanaz a kigyűjtő, mint a paritástesztben
import { currentSnapshot } from "../scripts/testid-snapshot.mjs";

const LANGS: HelpLang[] = ["hu", "en"];
const EXTRA_LANGS: HelpLang[] = HELP_LANGS.filter((l) => l !== "hu" && l !== "en");
const root = path.resolve(process.cwd(), "..");
const dict = (l: HelpLang): Record<string, string> =>
  JSON.parse(fs.readFileSync(path.join(root, `i18n/gui/${l}.json`), "utf8"));
const rawOf = (l: HelpLang, id: string) => fs.readFileSync(path.resolve(process.cwd(), `help/${l}/${id}.md`), "utf8");
const sourceHash = (raw: string) =>
  crypto.createHash("sha256").update(raw.replace(/\r\n?/g, "\n"), "utf8").digest("hex").slice(0, 12);

/**
 * A telefonos alkalmazás feliratai: nincsenek a felület szövegei között, ezért itt nem ellenőrizhetők. A cikkben álló
 * szöveg jelenik meg; átnevezéskor a telefonos kiadás feladata igazítani.
 */
const PHONE_LABELS = ["ph.mic.open", "ph.mic.chooseCal", "ph.mic.arm", "ph.mic.measureStart"];

function labels(blocks: readonly Block[]): Array<{ key: string; v: string }> {
  const ofInline = (c: readonly Inline[]): Array<{ key: string; v: string }> =>
    c.flatMap((x) => (x.t === "ui" ? [{ key: x.key, v: x.v }] : x.t === "b" ? ofInline(x.c) : []));
  return blocks.flatMap((b) =>
    b.t === "h" || b.t === "p" ? ofInline(b.c) : b.t === "table" ? [...b.head, ...b.rows.flat()].flatMap(ofInline) : b.items.flatMap(labels)
  );
}

/** Megfelel-e a cikkben álló szöveg a felület feliratának (változós feliratnál a változó előtti rész elég). */
function labelOk(written: string, label: string | undefined): boolean {
  if (label === undefined) return false;
  if (written === label) return true;
  return /\{\w+\}/.test(label) && written.length >= 4 && label.startsWith(written);
}

describe("súgócikkek", () => {
  it("mindkét nyelven ugyanaz a 80 cikk van, azonos csoporttal, sorrenddel, kapcsolódó cikkekkel és fejezetszámmal", () => {
    const [hu, en] = LANGS.map(helpArticles) as [ReturnType<typeof helpArticles>, ReturnType<typeof helpArticles>];
    expect(hu.length).toBe(80);
    const shape = (list: typeof hu) =>
      list.map((a) => ({
        id: a.id,
        group: a.group,
        order: a.order,
        platforms: a.platforms,
        related: a.related,
        headings: a.blocks.filter((b) => b.t === "h").length,
      }));
    expect(shape(en)).toEqual(shape(hu));
    for (const a of [...hu, ...en]) {
      expect(HELP_GROUPS, a.id).toContain(a.group);
      expect(a.title.length, a.id).toBeGreaterThan(2);
      expect(a.keywords.length, a.id).toBeGreaterThan(0);
      expect(a.phrases.length, a.id).toBeGreaterThan(0);
      expect(a.order, a.id).toBeGreaterThan(0);
    }
  });

  it("a fájlnév a cikk azonosítója, és minden kapcsolódó cikk létezik", () => {
    for (const l of LANGS) {
      const files = fs.readdirSync(path.resolve(process.cwd(), `help/${l}`)).map((f) => f.replace(/\.md$/, "")).sort();
      const ids = helpArticles(l).map((a) => a.id);
      expect([...ids].sort()).toEqual(files);
      for (const a of helpArticles(l)) for (const r of a.related) expect(ids, `${a.id} → ${r}`).toContain(r);
    }
  });

  it.each(LANGS)("%s: minden idézett felirat betűre egyezik az i18n/gui szövegével", (l) => {
    const d = dict(l);
    const bad: string[] = [];
    let n = 0;
    for (const a of helpArticles(l)) {
      for (const { key, v } of labels(a.blocks)) {
        n++;
        if (PHONE_LABELS.includes(key)) continue;
        if (!labelOk(v, d[key])) bad.push(`${l}/${a.id}: [${v}](ui:${key}) – a felületen: ${d[key] ?? "(nincs ilyen kulcs)"}`);
      }
    }
    expect(bad).toEqual([]);
    expect(n).toBeGreaterThan(300);
  });

  it("az idézett kulcsokat a felület ma is használja", () => {
    const used = (currentSnapshot() as { i18nKeys: string[] }).i18nKeys;
    const exact = new Set(used);
    const prefixes = used.filter((k) => k.endsWith("*")).map((k) => k.slice(0, -1));
    const src = fs
      .readdirSync(path.resolve(process.cwd(), "src"), { recursive: true, encoding: "utf8" })
      .filter((f) => /\.tsx?$/.test(f) && !f.startsWith("help"))
      .map((f) => fs.readFileSync(path.resolve(process.cwd(), "src", f), "utf8"))
      .join("\n");
    const templates = [...src.matchAll(/`([a-zA-Z0-9_]+\.[a-zA-Z0-9_.]*)\$\{/g)].map((m) => m[1]!);
    const gone = [...new Set(helpArticles("hu").flatMap((a) => labels(a.blocks).map((x) => x.key)))].filter(
      (k) =>
        !PHONE_LABELS.includes(k) &&
        !exact.has(k) &&
        !src.includes(`"${k}"`) &&
        ![...prefixes, ...templates].some((p) => k.startsWith(p))
    );
    expect(gone).toEqual([]);
  });

  it("a felirat-ellenőrzés észreveszi az átnevezést", () => {
    expect(labelOk("Súgó", "Súgó")).toBe(true);
    expect(labelOk("Súgó", "Segítség")).toBe(false);
    expect(labelOk("Súgó", undefined)).toBe(false);
    expect(labelOk("Új mérési sorozat", "Új mérési sorozat (a mostani {n} pont törlődik)")).toBe(true);
    expect(labelOk("Régi sorozat", "Új mérési sorozat (a mostani {n} pont törlődik)")).toBe(false);
  });

  it("nincs a cikkekben belső megjegyzés, nyers HTML, értelmezetlen jelölés vagy más termék neve", () => {
    const brands = /spotify|youtube|tidal|netflix|deezer|qobuz|apple music|chatgpt|openai|claude|gemini|copilot|varázsló/i;
    for (const l of LANGS) {
      for (const a of helpArticles(l)) {
        const raw = rawOf(l, a.id);
        expect(raw, a.id).not.toMatch(/<!--|-->|ELLENŐRIZNI|\r|<\/?[a-z]+[^>]*>/);
        expect(raw, a.id).not.toMatch(brands);
        const text = blocksText(a.blocks, (_k, v) => v);
        expect(text, a.id).not.toMatch(/\*\*|\]\(|^#|\bui:/m);
      }
    }
  });

  it("ideiglenes [gombnév] csak a fejlécben „pending” jelölésű cikkben áll, a két nyelven ugyanannyi", () => {
    // A jelölés értéke a készülő nézet neve. Véglegesítéskor a név helyére [felirat](ui:kulcs) kerül, és a sor törlődik.
    const pendingOf = (l: HelpLang, id: string) => /^pending: (.+)$/m.exec(rawOf(l, id).split("\n---\n")[0]!)?.[1] ?? null;
    const names = (l: HelpLang, id: string) => rawOf(l, id).split("\n---\n")[1]!.match(/\[[^\]]+\](?!\()/g) ?? [];
    for (const { id } of helpArticles("hu")) {
      expect(pendingOf("en", id), id).toBe(pendingOf("hu", id));
      expect(names("en", id).length, id).toBe(names("hu", id).length);
      for (const l of LANGS) expect(names(l, id).length > 0, `${l}/${id}`).toBe(pendingOf(l, id) !== null);
    }
  });

  it("a mérőmikrofonok gyártói neve csak a mikrofonválasztó cikkben szerepel (a tulajdonos kivétele, 2026-12-23)", () => {
    const mics = /umik|minidsp|dayton|imm-6|umm-6/i;
    for (const l of LANGS) {
      const named = helpArticles(l).filter((a) => mics.test(rawOf(l, a.id))).map((a) => a.id);
      expect(named).toEqual(["melyik-mikrofon"]);
      // Példák, nem rangsor: se ár, se hivatkozás, se „a legjobb”
      expect(rawOf(l, "melyik-mikrofon")).not.toMatch(/https?:|www\.|[€$]|\b(ft|huf|eur|usd)\b|legjobb|\bbest\b/i);
    }
  });

  it("minden modul, nézet és eszközkártya hivatkozása létező cikkre mutat", () => {
    const ids = helpArticles("hu").map((a) => a.id);
    for (const [topic, id] of Object.entries(HELP_TOPICS)) expect(ids, topic).toContain(id);
  });

  it.each(EXTRA_LANGS)("%s: cikkenkénti angol tartalék, szerkezet, feliratok és tisztaság", (l) => {
    const en = helpArticles("en");
    const enById = new Map(en.map((a) => [a.id, a]));
    const own = ownHelpArticles(l);
    const ownIds = new Set(own.map((a) => a.id));
    const merged = helpArticles(l);

    // Mindig megvan mind a 80 cikk, a hiányzók angol tartalékkal
    expect(merged.map((a) => a.id)).toEqual(en.map((a) => a.id));
    for (const a of merged) {
      expect(a.lang, `${l}/${a.id}`).toBe(ownIds.has(a.id) ? l : "en");
    }

    const d = dict(l);
    const badLabels: string[] = [];
    const brands = /spotify|youtube|tidal|netflix|deezer|qobuz|apple music|chatgpt|openai|claude|gemini|copilot|varázsló/i;
    const mics = /umik|minidsp|dayton|imm-6|umm-6/i;
    const pendingOf = (lang: HelpLang, id: string) => /^pending: (.+)$/m.exec(rawOf(lang, id).split("\n---\n")[0]!)?.[1] ?? null;
    const pendingNames = (lang: HelpLang, id: string) => rawOf(lang, id).split("\n---\n")[1]!.match(/\[[^\]]+\](?!\()/g) ?? [];

    for (const a of own) {
      const orig = enById.get(a.id);
      expect(orig, `${l}/${a.id} nincs en-ben`).toBeDefined();
      expect(a.lang, `${l}/${a.id}`).toBe(l);
      expect(a.group, `${l}/${a.id}`).toBe(orig!.group);
      expect(a.order, `${l}/${a.id}`).toBe(orig!.order);
      expect(a.platforms, `${l}/${a.id}`).toEqual(orig!.platforms);
      expect(a.related, `${l}/${a.id}`).toEqual(orig!.related);
      expect(a.blocks.filter((b) => b.t === "h").length, `${l}/${a.id} alcímek`).toBe(
        orig!.blocks.filter((b) => b.t === "h").length
      );
      expect(a.title.length, `${l}/${a.id}`).toBeGreaterThan(2);
      expect(a.keywords.length, `${l}/${a.id}`).toBeGreaterThan(0);
      expect(a.phrases.length, `${l}/${a.id}`).toBeGreaterThan(0);

      for (const { key, v } of labels(a.blocks)) {
        if (PHONE_LABELS.includes(key)) continue;
        if (!labelOk(v, d[key])) {
          badLabels.push(`${l}/${a.id}: [${v}](ui:${key}) – a felületen: ${d[key] ?? "(nincs ilyen kulcs)"}`);
        }
      }

      const raw = rawOf(l, a.id);
      expect(raw, `${l}/${a.id}`).not.toMatch(/<!--|-->|ELLENŐRIZNI|\r|<\/?[a-z]+[^>]*>/);
      expect(raw, `${l}/${a.id}`).not.toMatch(brands);
      const text = blocksText(a.blocks, (_k, v) => v);
      expect(text, `${l}/${a.id}`).not.toMatch(/\*\*|\]\(|^#|\bui:/m);

      expect(pendingOf(l, a.id), `${l}/${a.id} pending`).toBe(pendingOf("en", a.id));
      expect(pendingNames(l, a.id).length, `${l}/${a.id} pending nevek`).toBe(pendingNames("en", a.id).length);

      if (a.id === "melyik-mikrofon") {
        expect(raw, `${l}/${a.id}`).not.toMatch(/https?:|www\.|[€$]|\b(ft|huf|eur|usd)\b|legjobb|\bbest\b|\bbeste[rn]?\b|\bmejor\b/i);
      } else {
        expect(raw, `${l}/${a.id}`).not.toMatch(mics);
      }
    }
    expect(badLabels).toEqual([]);
  });

  it.each(EXTRA_LANGS)("%s: elavulás-őr – jelzi, ha az angol eredeti változott (figyelmeztetés, nem bukás)", (l) => {
    const stale: string[] = [];
    for (const a of ownHelpArticles(l)) {
      expect(a.source, `${l}/${a.id}: hiányzó vagy hibás source mező`).toMatch(/^[0-9a-f]{12}$/);
      const current = sourceHash(rawOf("en", a.id));
      if (a.source !== current) {
        stale.push(`${l}/${a.id} (source=${a.source}, angol=${current})`);
      }
    }
    if (stale.length > 0) {
      console.warn(`[súgó-elavulás] ${stale.length} fordítás angol eredetije változott:\n  - ${stale.join("\n  - ")}`);
    }
  });
});

describe("a megjelenítő", () => {
  it("nyers HTML-ből és idegen hivatkozásból csak szöveg lesz", () => {
    const src =
      'Szöveg <img src=x onerror="alert(1)"> és [katt](javascript:alert(1)) meg [oldal](https://pelda.hu/a).\n\n- <script>alert(2)</script>';
    const blocks = parseMarkdown(src);
    expect(JSON.stringify(blocks)).not.toMatch(/"t":"(?!text|p|ul)/);
    const html = renderToStaticMarkup(<p>{blocksText(blocks, (_k, v) => v)}</p>);
    expect(html).not.toMatch(/<(img|script|a)\b/);
    expect(html).toContain("&lt;script&gt;");
    // A súgó egyetlen fájlja sem írhat nyers HTML-t a lapra
    for (const f of fs.readdirSync(path.resolve(process.cwd(), "src/help"))) {
      const code = fs.readFileSync(path.resolve(process.cwd(), "src/help", f), "utf8");
      expect(code, f).not.toMatch(/dangerouslySetInnerHTML|innerHTML|insertAdjacentHTML|document\.write/);
    }
  });

  it("az egyszerű táblázatot fejlécre és sorokra bontja, sima szövegben soronként írja ki", () => {
    const t = parseMarkdown("| A | B |\n| --- | --- |\n| **x** | <b>y</b> |\n\nvége");
    expect(t.map((b) => b.t)).toEqual(["table", "p"]);
    expect(blocksText(t, (_k, v) => v)).toBe("- x; B <b>y</b>\nvége");
  });

  it("a beágyazott listát, a folytatósort és a félkövérben álló feliratot is érti", () => {
    const blocks = parseMarkdown("1. Első\n   sor vége\n   - **a [Mentés](ui:lib.save) gomb** kell\n   - másik\n2. Második\n\nBekezdés\nfolytatva");
    expect(blocks).toEqual([
      {
        t: "ol",
        items: [
          [
            { t: "p", c: [{ t: "text", v: "Első sor vége" }] },
            {
              t: "ul",
              items: [
                [
                  {
                    t: "p",
                    c: [
                      { t: "b", c: [{ t: "text", v: "a " }, { t: "ui", key: "lib.save", v: "Mentés" }, { t: "text", v: " gomb" }] },
                      { t: "text", v: " kell" },
                    ],
                  },
                ],
                [{ t: "p", c: [{ t: "text", v: "másik" }] }],
              ],
            },
          ],
          [{ t: "p", c: [{ t: "text", v: "Második" }] }],
        ],
      },
      { t: "p", c: [{ t: "text", v: "Bekezdés folytatva" }] },
    ]);
  });

  it("a felirat a felület nyelvén jelenik meg; változós vagy ismeretlen kulcsnál a cikk szövege marad", () => {
    const labelOf = makeLabelOf((k) => ({ a: "Speichern", b: "Neu ({n})" })[k] ?? k);
    expect(labelOf("a", "Save")).toBe("Speichern");
    expect(labelOf("b", "New")).toBe("New");
    expect(labelOf("ph.mic.arm", "Arm")).toBe("Arm");
  });

  it("CRLF sorvéggel is ugyanazt olvassa", () => {
    const raw = rawOf("hu", "nem-szol-semmi");
    expect(parseArticle(raw.replace(/\n/g, "\r\n"))).toEqual(parseArticle(raw));
  });
});
