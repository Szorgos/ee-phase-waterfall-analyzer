// „Másolás az AI-mnak”: a vágólapra kerülő szövegben nem lehet fájlnév, mappa, rádiócím, gépnév, hálózati cím vagy
// sorozatszám. A próbaállapot minden szöveges mezője „mérgezett”: ha bármelyik kikerül, a teszt bukik.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { beforeAll, beforeEach, describe, expect, it } from "vitest";
import {
  AI_MAX_ARTICLES,
  buildAiText,
  currentHelpState,
  currentPrivateNames,
  scrubPrivate,
  stateSummary,
  type HelpState,
} from "@/help/aiCopy";
import { helpArticle, helpArticles } from "@/help/articles";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_CONVOLVER, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

/** Minden szövegből egyedi, személyesnek látszó érték: útvonal, webcím, hálózati cím, gépnév, sorozatszám. */
let seq = 0;
const poison = () => {
  seq++;
  return `MEREG${seq} C:\\Users\\Kovacs\\Zene\\titok${seq}.flac http://radio${seq}.pelda.hu:8000/adas 192.168.1.${seq % 250} kovacs-pc-${seq} SN${700000 + seq}`;
};
const BAD = /MEREG|kovacs|titok|radio\d|pelda|192\.168|C:\\|flac|SN\d/i;

function poisonStrings<V>(v: V): V {
  if (typeof v === "string") return poison() as V;
  if (Array.isArray(v)) return v.map(poisonStrings) as V;
  if (v && typeof v === "object") return Object.fromEntries(Object.entries(v).map(([k, x]) => [k, poisonStrings(x)])) as V;
  return v;
}

const good = (): HelpState => ({
  phase: "connected",
  remoteTarget: true,
  version: "5.3.0",
  status: {
    type: "status",
    platform: "windows",
    problem: "device",
    dspActive: true,
    dspState: "active",
    device: "Hangszóró (USB DAC)",
    exe: "C:\\Program Files\\Aqulify\\engine.exe",
    source: "Rendszerhang",
    install: "deb",
    sr: 96000,
    gr: -2.34,
    volume: { level: 0.42, muted: true },
    media: { playing: true, title: "Dal", artist: "Előadó", album: "Album", art: "/tmp/borito.jpg", app: "böngésző" },
    radio: { state: "playing", station: "Kossuth", codec: "aac", error: "" },
    path: { loadPct: 37.4, label: "x", asio: { active: true, driver: "Gyártó ASIO" } },
    upsample: { active: true, srcRate: 44100, targetRate: 176400, reason: "" },
    loadAdvisor: { underruns: 3, step: "x" },
    dualInstall: { running: "/opt/a", other: "/usr/b" },
  },
  modules: { eq: true, convolver: true, limiter: false, outstage: true },
  masterBypass: true,
  eqMode: 1,
  eqBands: [{ gain: 5.5 }, { gain: -3 }],
  preamp: -5.5,
  quality: { tier: "best", live: { ms: 120.44 } },
  irLoaded: true,
  multiout: { enabled: true, mode: "crossover", outputs: [{ sink: "alsa_output.usb-Gyarto_DAC_7001234" }, {}] },
  audio: { exclusive: true, asio: true, asioDriver: "Gyártó ASIO", dsdDop: true, buffer: 512, netRecvName: "Nappali", upnpAllow: "192.168.1.5" },
  currentSink: "alsa_output.usb-Gyarto_DAC_7001234",
  sinks: [{ name: "alsa_output.usb-Gyarto_DAC_7001234", desc: "Gyártó DAC", kind: "usb" }],
  roomPoints: 4,
});

describe("állapot-összefoglaló", () => {
  it("magyarul, rövid sorokban leírja a lényeget", () => {
    expect(stateSummary(good(), "hu")).toEqual([
      "Aqulify-verzió: 5.3.0",
      "Rendszer: Windows",
      "Motor: fut, kapcsolódva",
      "A felület másik gépet vezérel: igen",
      "A motor hibát jelez: a hangeszköz nem használható",
      "Hangfeldolgozás ezen az eszközön: igen",
      "Kimenet fajtája: USB",
      "Mintavétel: 96 kHz",
      "Hangerő: 42%",
      "Némítva: igen",
      "Szól zene: igen",
      "Az eredeti hang szól (feldolgozás nélkül): igen",
      "Bekapcsolt modulok: Equalizer, Convolver, Csatornák",
      "EQ: 2 sáv, legnagyobb kiemelés 5.5 dB, Preamp -5.5 dB, mód: FIR",
      "Convolver-fájl betöltve: igen",
      "A Limiter most csökkent: 2.3 dB",
      "Hangminőség-fokozat: Legjobb",
      "Késés az élő hangnál: 120.4 ms",
      "Lejátszó: kizárólagos mód, ASIO, DSD átalakítás nélkül",
      "Felmintavételezés: 44.1 → 176.4 kHz",
      "Puffer: 512 minta",
      "Terhelés: 37%",
      "Akadások a motor számlálója szerint: 3",
      "Több kimenet: keresztváltó, 2 kimenet",
      "Szobamérés pontjai: 4",
    ]);
  });

  it("kapcsolat nélkül nem ír ki régi értéket mostaniként", () => {
    expect(stateSummary({ ...good(), phase: "disconnected", remoteTarget: false }, "en")).toEqual([
      "Aqulify version: 5.3.0",
      "System: Windows",
      "Engine: not reachable",
    ]);
  });

  it.each(["hu", "en", "de"] as const)("%s: a motortól jövő egyetlen szabad szöveg sem jut ki", (lang) => {
    // Előbb minden szöveg mérgezett, a kapcsolódás viszont él; utána mezőnként is, hogy egy-egy ág se maradjon ki
    const all = { ...poisonStrings(good()), phase: "connected" };
    expect(stateSummary(all, lang).join("\n")).not.toMatch(BAD);
    const g = good();
    for (const key of Object.keys(g) as Array<keyof HelpState>) {
      if (key === "phase") continue;
      expect(stateSummary({ ...good(), [key]: poisonStrings(g[key]) }, lang).join("\n"), key).not.toMatch(BAD);
    }
    for (const key of Object.keys(g.status!)) {
      const status = { ...g.status!, [key]: poisonStrings(g.status![key]) };
      expect(stateSummary({ ...good(), status }, lang).join("\n"), `status.${key}`).not.toMatch(BAD);
    }
  });

  it("szám helyén érkező szöveg sem jut ki", () => {
    const g = good();
    const status = { ...g.status!, sr: poison(), gr: poison(), volume: { level: poison() }, path: { loadPct: poison() } };
    const bad = { ...g, status, preamp: poison(), eqMode: poison(), eqBands: [{ gain: poison() }], roomPoints: poison() };
    expect(stateSummary(bad as unknown as HelpState, "hu").join("\n")).not.toMatch(BAD);
  });
});

describe("a kérdés szűrése", () => {
  const S = (q: string, names: string[] = []) => scrubPrivate(q, names, "hu");

  it.each([
    ["windowsos útvonal", "Nem indul: C:\\Users\\Kiss Pista\\Zene\\Album 1\\dal.flac", /Kiss|Pista|Zene|Album|dal/],
    ["linuxos útvonal", "itt van: /home/pista/Zene/uj album/01.flac", /home|pista|album|01/],
    ["hálózati mappa", "\\\\NAS-OTTHON\\zene nem látszik", /NAS|OTTHON/],
    ["idézőjeles fájlnév", "a „Nagy Duett 1987.flac” recseg", /Nagy|Duett|1987|flac/],
    ["fájlnév", "a dal_titok.dsf nem szól", /titok|dsf/],
    ["rádiócím", "a http://stream.pelda.hu:8000/adas.mp3 nem szól", /stream|pelda|8000|adas/],
    ["rádiócím protokoll nélkül", "a stream.pelda.hu/adas nem szól", /stream|pelda|adas/],
    ["IPv4-cím", "a gépem címe 192.168.1.23:47820", /192|168|47820/],
    ["IPv6-cím", "cím: fe80::1a2b:3c4d:5e6f:7a8b", /fe80|1a2b|7a8b/],
    ["MAC-cím", "AA:BB:CC:11:22:33 az eszköz", /AA:BB|22:33/],
    ["helyi gépnév", "a pista-laptop.local nem látszik", /pista|laptop/],
    ["e-mail", "írj ide: pista@pelda.hu", /pista|pelda/],
    ["sorozatszám", "sorozatszám: 7001234", /7001234/],
    ["sorozatszám kötőjellel", "a mikrofon 700-1234", /700|1234/],
    ["gyári azonosító", "ABC1234567XYZ a doboz alján", /ABC1234/],
  ])("%s kikerül", (_name, q, secret) => {
    expect(S(q)).toMatch(/\[kihagyva\]/);
    expect(S(q)).not.toMatch(secret);
  });

  it("a program által ismert gépnév ragozás nélkül kikerül, az Aqulify neve marad", () => {
    expect(S("A Nappali gép nem látszik az Aqulify-ban", ["Nappali", "Aqulify"])).toBe("A [kihagyva] gép nem látszik az Aqulify-ban");
  });

  it("a hétköznapi kérdés és a típusnév érintetlen marad", () => {
    for (const q of [
      "Miért halk a zene, ha bekapcsolom az EQ-t?",
      "WH-1000XM4 fejhallgatóhoz melyik profil jó?",
      "96 kHz / 24 bit helyett 44,1 kHz látszik",
      "Az 5.3.0 óta recseg. Mit tegyek?",
      "bal/jobb oldal és be/ki kapcsoló",
      "1000 Hz fölött éles, 20000 Hz-ig",
    ])
      expect(S(q)).toBe(q);
  });
});

describe("a teljes szöveg a tárakból", () => {
  beforeEach(() => {
    const g = good();
    useAppStore.setState({
      connectionPhase: "connected",
      engineVersion: "5.3.0",
      activeTargetId: "t1",
      targets: [{ id: "t1", name: "Kovács nappali", host: "kovacs-pc" }],
      lang: "hu",
    });
    useSystemStore.setState({
      lastStatus: poisonStrings(g.status),
      audioOpts: { ...poisonStrings(g.audio), exclusive: true },
      discoveredEngines: [{ name: "Halo-Szoba", host: "10.0.0.7" }],
    });
    useDspStore.setState({
      ir: { name: "titok_szoba.wav", sr: 48000, channels: 2, frames: 1 },
      convolver: DEFAULT_CONVOLVER,
      currentSink: "x",
      outputSinks: poisonStrings(g.sinks as never[]),
      presetsDoc: { ...useDspStore.getState().presetsDoc, active: "MEREG profil" },
    });
  });

  const text = (question: string) =>
    buildAiText({
      question,
      articles: helpArticles("hu").slice(0, 5),
      state: currentHelpState(),
      privateNames: currentPrivateNames(),
      uiLang: "hu",
    });

  it("a tárak személyes adata nem kerül bele, akkor sem, ha a kérdésben szerepel", () => {
    const out = text("A Kovács nappali vagy a Halo-Szoba nem látszik, a titok_szoba.wav sem");
    expect(out).not.toMatch(/MEREG|Kov[aá]cs|Halo-Szoba|10\.0\.0\.7|titok/i);
    expect(out).toContain("[kihagyva]");
    expect(out).toContain("Motor: fut, kapcsolódva");
  });

  it("benne van a kérdés, az állapot és legfeljebb három cikk, a képernyő felirataival", () => {
    const out = text("Miért halk a zene?");
    expect(out).toContain("A KÉRDÉSEM:\nMiért halk a zene?");
    expect(out.match(/^## /gm)).toHaveLength(AI_MAX_ARTICLES);
    expect(out).toContain("„Beállítások”");
    expect(out).not.toMatch(/ui:|\*\*|[?!.:]:$/m);
  });

  it("kérdés és találat nélkül is érthető; más nyelven is a saját nyelvén szól, a válasz nyelvének megnevezésével", () => {
    const base = { state: currentHelpState(), privateNames: [], question: "  " };
    expect(buildAiText({ ...base, articles: [], uiLang: "hu" })).toContain("(Ide írd a kérdésedet.)");
    const de = buildAiText({ ...base, articles: [helpArticle("en", "limiter")!], uiLang: "de" });
    expect(de).toContain("Deutsch");
    expect(de).toContain("AKTUELLER ZUSTAND DES PROGRAMMS");
    expect(de).not.toContain("CURRENT STATE OF THE PROGRAM");
    const el = buildAiText({ ...base, articles: [], uiLang: "el" });
    expect(el).toContain("ΤΡΕΧΟΥΣΑ ΚΑΤΑΣΤΑΣΗ ΤΟΥ ΠΡΟΓΡΑΜΜΑΤΟΣ");
  });
});
