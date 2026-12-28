/**
 * Fordítatlanul maradt szövegek őre az i18n/gui és az i18n/native szótárban:
 * - egy legalább 5 szavas szöveg egyik nyelven sem lehet szó szerint az angol (indokolt kivétel: KIVETELEK);
 * - a {helyőrzők} minden nyelven ugyanazok és ugyanannyiszor szerepelnek, mint a magyar forrásban.
 * A rövidebb szövegeket (terméknév, mértékegység, szakszó) nem nézi, mert azok jogosan egyezhetnek.
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { LANG_CODES } from "../src/i18n/index";

type Dict = Record<string, string>;
const MIN_SZO = 5;

/** Kulcs vagy „nyelv:kulcs” → miért maradhat szó szerint angolul. Indok nélkül, vagy ha már nem kell, a teszt elbukik. */
const KIVETELEK: Record<"gui" | "native", Record<string, string>> = { gui: {}, native: {} };

const read = (domain: string, lang: string): Dict =>
  JSON.parse(fs.readFileSync(path.resolve(__dirname, `../../i18n/${domain}/${lang}.json`), "utf8")) as Dict;

/** Szó: szóközök közti rész, amiben van betű; a {helyőrző} nem számít. */
const szavak = (s: string) =>
  s
    .replace(/\{\w+\}/g, " ")
    .split(/\s+/)
    .filter((w) => /\p{L}/u.test(w)).length;

const helyorzok = (s: string) => (s.match(/\{\w+\}/g) ?? []).sort().join(" ");

const forditatlan = (dict: Dict, en: Dict) =>
  Object.keys(en).filter((k) => dict[k] === en[k] && szavak(en[k]!) >= MIN_SZO);

const elteroHelyorzo = (dict: Dict, hu: Dict) =>
  Object.keys(hu).filter((k) => helyorzok(dict[k] ?? "") !== helyorzok(hu[k]!));

describe.each(["gui", "native"] as const)("i18n/%s: nincs fordítatlan szöveg", (domain) => {
  const en = read(domain, "en");
  const hu = read(domain, "hu");
  const kivetelek = KIVETELEK[domain];

  it("legalább 5 szavas szöveg egyik nyelven sem szó szerint az angol", () => {
    const hasznalt = new Set<string>();
    const hibak: string[] = [];
    for (const lang of LANG_CODES) {
      if (lang === "en") continue;
      for (const k of forditatlan(read(domain, lang), en)) {
        const kivetel = [k, `${lang}:${k}`].find((x) => x in kivetelek);
        if (kivetel) hasznalt.add(kivetel);
        else hibak.push(`${lang}: ${k}: ${en[k]}`);
      }
    }
    expect(hibak).toEqual([]);
    // Elavult vagy indoklás nélküli kivétel ne maradjon a listában
    expect(Object.keys(kivetelek).filter((k) => !hasznalt.has(k) || !kivetelek[k]!.trim())).toEqual([]);
  });

  it("a {helyőrzők} minden nyelven egyeznek a magyar forrással", () => {
    const hibak = LANG_CODES.flatMap((lang) =>
      elteroHelyorzo(read(domain, lang), hu).map((k) => `${lang}: ${k}`)
    );
    expect(hibak).toEqual([]);
  });

  it("az őr észreveszi az angolul hagyott szöveget és az elveszett helyőrzőt", () => {
    const k = Object.keys(en).find((x) => szavak(en[x]!) >= MIN_SZO && helyorzok(en[x]!) !== "")!;
    expect(forditatlan({ ...hu, [k]: en[k]! }, en)).toEqual([k]);
    expect(elteroHelyorzo({ ...hu, [k]: hu[k]!.replace(/\{\w+\}/, "") }, hu)).toEqual([k]);
  });
});

describe("Natív CLI / headless visszaállítás: nincs beégetett magyar üzenet", () => {
  const stripComments = (src: string) =>
    src.replace(/\/\*[\s\S]*?\*\//g, "").replace(/\/\/[^\n]*/g, "");

  it.each(["include/pair_cli.hpp", "include/headless_reset.hpp"])(
    "%s nem tartalmaz beégetett magyar szövegliterált (minden felhasználói szöveg aq_i18n-ből jön)",
    (relPath) => {
      const full = path.resolve(__dirname, "../..", relPath);
      const code = stripComments(fs.readFileSync(full, "utf8"));
      const literals = code.match(/"(?:[^"\\]|\\.)*"/g) ?? [];
      const bad = literals.filter((lit) => /[áéíóöőúüűÁÉÍÓÖŐÚÜŰ]/.test(lit));
      expect(bad).toEqual([]);
      expect(code).toContain("aq_i18n::");
    }
  );
});

describe("Lokalizált szövegek őre: ne kerüljön vissza beégetett szöveg", () => {
  const readRepo = (relPath: string) => fs.readFileSync(path.resolve(__dirname, "../..", relPath), "utf8");
  const stripComments = (src: string) =>
    src.replace(/\/\*[\s\S]*?\*\//g, "").replace(/\/\/[^\n]*/g, "");

  it("ws_bridge.hpp, remote_relay.hpp, wasapi_loopback.hpp, music_library.cpp, smart_lists.cpp nem tartalmaz beégetett UI-szöveget", () => {
    const ws = stripComments(readRepo("include/ws_bridge.hpp"));
    expect(ws).not.toContain('name = "Távoli eszköz"');
    expect(ws).toContain("aq_i18n::Msg::ws_remoteDevice");

    const rr = stripComments(readRepo("include/remote_relay.hpp"));
    expect(rr).not.toContain('"Távoli gép"');
    expect(rr).toContain("aq_i18n::Msg::remote_computer");

    const wl = stripComments(readRepo("windows/engine/wasapi_loopback.hpp"));
    expect(wl).not.toContain('"Ismeretlen eszköz"');
    expect(wl).toContain("aq_i18n::Msg::device_unknown");

    const ml = stripComments(readRepo("src/music_library.cpp"));
    expect(ml).not.toContain('"Ismeretlen előadó"');
    expect(ml).not.toContain('"Ismeretlen album"');
    expect(ml).toContain("aq_i18n::Msg::library_unknownArtist");
    expect(ml).toContain("aq_i18n::Msg::library_unknownAlbum");

    const sl = stripComments(readRepo("src/smart_lists.cpp"));
    expect(sl).not.toContain('"Legutóbb hozzáadott"');
    expect(sl).not.toContain('"Recently added"');
    expect(sl).toContain("aq_i18n::Msg::smart_recentlyAdded");
  });

  it("aiCopy.ts a szótárból (help.ai.*) olvassa a sablonszövegeket", () => {
    const ai = stripComments(readRepo("gui5/src/help/aiCopy.ts"));
    expect(ai).not.toContain("CURRENT STATE OF THE PROGRAM");
    expect(ai).not.toContain("A KÉRDÉSEM");
    expect(ai).not.toContain("Aqulify-verzió");
    expect(ai).toContain("help.ai.");
  });
});

describe("macOS InfoPlist.strings: mind a 23 nyelv érvényes formátumú és lefordított", () => {
  const REQUIRED_KEYS = [
    "NSAudioCaptureUsageDescription",
    "NSMicrophoneUsageDescription",
    "NSDocumentsFolderUsageDescription",
    "NSDesktopFolderUsageDescription",
    "NSDownloadsFolderUsageDescription",
    "NSRemovableVolumesUsageDescription",
    "NSNetworkVolumesUsageDescription",
  ];

  const parseStrings = (content: string): Record<string, string> => {
    const stripped = content.replace(/\/\*[\s\S]*?\*\//g, "");
    const out: Record<string, string> = {};
    for (const rawLine of stripped.split(/\r?\n/)) {
      const line = rawLine.trim();
      if (!line) continue;
      const m = line.match(/^"([A-Za-z0-9_]+)"\s*=\s*"((?:[^"\\]|\\.)*)";$/);
      if (!m) throw new Error(`Érvénytelen .strings sor: ${line}`);
      out[m[1]!] = m[2]!;
    }
    return out;
  };

  it("mind a 23 nyelvhez létezik érvényes InfoPlist.strings mind a 7 kulccsal, angolul hagyott szöveg nélkül", () => {
    const enPath = path.resolve(__dirname, "../../macos/resources/en.lproj/InfoPlist.strings");
    const enMap = parseStrings(fs.readFileSync(enPath, "utf8"));
    for (const k of REQUIRED_KEYS) expect(enMap[k]).toBeTruthy();

    for (const lang of LANG_CODES) {
      const p = path.resolve(__dirname, `../../macos/resources/${lang}.lproj/InfoPlist.strings`);
      expect(fs.existsSync(p), `hiányzik: ${lang}.lproj/InfoPlist.strings`).toBe(true);
      const map = parseStrings(fs.readFileSync(p, "utf8"));
      for (const k of REQUIRED_KEYS) {
        expect(map[k], `${lang}: hiányzó kulcs ${k}`).toBeTruthy();
        if (lang !== "en") {
          expect(map[k], `${lang}: angolul maradt ${k}`).not.toBe(enMap[k]);
        }
      }
    }
  });

  it("a CMakeLists.txt mind a 23 nyelvet csomagolja", () => {
    const cmake = fs.readFileSync(path.resolve(__dirname, "../../CMakeLists.txt"), "utf8");
    const m = cmake.match(/set\(AQ_MAC_LPROJ_LANGS\s+([^)]+)\)/);
    expect(m).not.toBeNull();
    const langs = m![1]!.trim().split(/\s+/).sort();
    expect(langs).toEqual([...LANG_CODES].sort());
  });
});
