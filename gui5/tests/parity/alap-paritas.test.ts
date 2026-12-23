import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { currentSnapshot } from "../../scripts/testid-snapshot.mjs";
import { azonossag, jelen, uzenetekOsszevet, vezerlokOlvas, vezerlokOsszevet } from "../../scripts/paritas/osszevet.mjs";
import { clientMessageTagok, uzenetLista } from "../../scripts/paritas/uzenetek.mjs";

/**
 * Összehasonlító ellenőrzés az asztali újradizájnhoz (paritas-szabaly.md 3. pont): az új alaphoz (`tests/parity/alap/`)
 * képest semmi nem maradhat el. Az 5.1.2-es alapot a `parity.test.ts` őrzi; a kettő együtt érvényes.
 *
 * Itt fut: a testid-ek, az i18n-kulcsok és a felület által küldhető motorüzenetek összevetése a mostani forrással,
 * az összevető saját próbái, és az alapban tárolt, futó felületről kigyűjtött vezérlőlista épsége. A futó felület
 * újbóli kigyűjtése és összevetése Chrome-ot és elszigetelt motort igényel: `scripts/paritas/elo.sh`, majd
 * `node scripts/paritas/osszevet.mjs vezerlok tests/parity/alap/vezerlok.txt <új>/vezerlok.txt --athelyezesek …`.
 */

interface Athelyezes {
  regi: string;
  uj: string | null;
  nezet?: string;
  ujNezet?: string;
  ok: string;
  dontes: string;
}
interface Sor {
  nezet: string;
  hely: string;
  szerep: string;
  azon: string;
  nev: string;
  allapot: string;
  muvelet: string;
  db: number;
  ut: string;
}
type Kimenet = { hianyzik: string[]; atkerult: string[]; uj: string[] };

const dir = path.resolve(process.cwd(), "tests/parity/alap");
const read = (name: string) => fs.readFileSync(path.join(dir, name), "utf8");
const readJson = <T>(name: string): T => JSON.parse(read(name)) as T;

const forras = readJson<{ forras: string }>("forras.json").forras;
const base = readJson<{ forras: string; testids: string[] }>("testids.json");
const baseI18n = readJson<{ forras: string; kulcsok: string[] }>("i18n.json");
const moves = readJson<{ vezerlok: Athelyezes[]; testids: Athelyezes[]; i18n: Athelyezes[]; uzenetek: Athelyezes[] }>("athelyezesek.json");
const now = currentSnapshot() as { testids: string[]; i18nKeys: string[] };
const olvas = vezerlokOlvas as (s: string) => { fej: string[]; sorok: Sor[] };
const osszevet = vezerlokOsszevet as (a: Sor[], u: Sor[], m?: Athelyezes[], o?: { csak?: string[] | null }) => Kimenet;
const uzOsszevet = uzenetekOsszevet as (a: string, u: string, m?: Athelyezes[]) => Kimenet;
const van = jelen as (id: string, ids: readonly string[]) => boolean;

describe("Új alap: a mostani forrásból semmi nem maradt el", () => {
  it("az alap minden fájlja ugyanarról a forrásról készült, és nem üres", () => {
    expect(forras.length).toBeGreaterThan(6);
    expect(base.forras).toBe(forras);
    expect(baseI18n.forras).toBe(forras);
    expect(read("uzenetek.txt")).toContain(`# forrás: ${forras}`);
    expect(base.testids.length).toBeGreaterThan(900);
    expect(baseI18n.kulcsok.length).toBeGreaterThan(1500);
  });

  it("az alap minden testid-je megvan, vagy szándékos áthelyezés", () => {
    const moved = new Set(moves.testids.map((m) => m.regi));
    expect(base.testids.filter((id) => !van(id, now.testids) && !moved.has(id))).toEqual([]);
  });

  it("az alap minden i18n-kulcsa használatban van, vagy szándékos áthelyezés", () => {
    const moved = new Set(moves.i18n.map((m) => m.regi));
    expect(baseI18n.kulcsok.filter((k) => !now.i18nKeys.includes(k) && !moved.has(k))).toEqual([]);
  });

  it("a felület ugyanazokat a motorüzeneteket tudja küldeni: típus, mezők és hívóhely", () => {
    const most = (uzenetLista as () => string[])().join("\n");
    expect(uzOsszevet(read("uzenetek.txt"), most, moves.uzenetek).hianyzik).toEqual([]);
  });

  it("az áthelyezési lista minden bejegyzése indokolt és keltezett, és a régi eleme szerepel az alapban", () => {
    const vez = olvas(read("vezerlok.txt")).sorok.map((s) => (azonossag as (s: Sor) => string)(s));
    const uz = read("uzenetek.txt");
    const ellenoriz = (lista: Athelyezes[], megvan: (regi: string) => boolean) => {
      for (const m of lista) {
        expect(m.ok.length, m.regi).toBeGreaterThan(10);
        expect(m.dontes, m.regi).toMatch(/\d{4}-\d{2}-\d{2}/);
        expect(megvan(m.regi), `${m.regi}: nincs az alapban`).toBe(true);
      }
    };
    ellenoriz(moves.vezerlok, (r) => vez.includes(r));
    ellenoriz(moves.testids, (r) => van(r, base.testids));
    ellenoriz(moves.i18n, (r) => baseI18n.kulcsok.includes(r));
    ellenoriz(moves.uzenetek, (r) => uz.includes(`\n${r}\t`));
  });
});

describe("A futó felületről kigyűjtött vezérlőlista az alapban", () => {
  const { fej, sorok } = olvas(read("vezerlok.txt"));
  const egysegek = new Map<string, Sor[]>();
  for (const s of sorok) egysegek.set(`${s.nezet}/${s.hely}`, [...(egysegek.get(`${s.nezet}/${s.hely}`) ?? []), s]);

  it("ugyanarról a forrásról készült, mint az alap többi része", () => {
    expect(fej.join("\n")).toContain(`# forrás: ${forras}`);
  });

  it("minden nézet megvan; a panelt tartalmazó nézetek mindhárom panelhellyel", () => {
    const paneles = [...new Set([...egysegek.keys()].filter((k) => !k.endsWith("/-")).map((k) => k.split("/")[0]!))];
    expect(paneles.sort()).toEqual(["cover", "sound"]);
    for (const nezet of paneles) {
      for (const hely of ["end", "start", "bottom"]) {
        const e = egysegek.get(`${nezet}/${hely}`) ?? [];
        expect(e.length, `${nezet}/${hely}`).toBeGreaterThan(40);
        // a kért panelhely ténylegesen érvényre jutott (nem esett vissza az alapértelmezettre)
        expect(e.some((s) => s.szerep === "panelhely" && s.azon === `data-dock=${hely}`), `${nezet}/${hely}: panelhely`).toBe(true);
        // a panel áthelyező menüje és méretező fogantyúja ott van
        expect(e.some((s) => s.azon === "btn-inspector-dock"), `${nezet}/${hely}: áthelyező menü`).toBe(true);
        expect(e.some((s) => s.azon === "inspector-resizer" && s.allapot === "eng"), `${nezet}/${hely}: méretező`).toBe(true);
        for (const p of ["inspector-dock-right", "inspector-dock-left", "inspector-dock-bottom", "inspector-dock-reset"]) {
          expect(e.some((s) => s.azon === p), `${nezet}/${hely}: ${p}`).toBe(true);
        }
      }
    }
    for (const nezet of ["library", "tools", "settings"]) {
      expect((egysegek.get(`${nezet}/-`) ?? []).length, nezet).toBeGreaterThan(40);
    }
  });

  it("önmagával összevetve nincs eltérés", () => {
    expect(osszevet(sorok, sorok)).toEqual({ hianyzik: [], atkerult: [], uj: [] });
  });

  it("nincs benne gépfüggő vagy magánadat: a mappatallózó elemei csak „MAPPA” néven szerepelnek", () => {
    const TALLOZO = "btn-library-server-browse";
    // a tallózó fix vezérlői (a magyar alapban); minden más, név szerint azonosított gomb a tallózó alatt mappanév volna
    const fix = new Set(["Feljebb", "Kiválasztás", "Mégse", "MAPPA"]);
    const rossz: string[] = [];
    for (const s of sorok) {
      const hol = `${s.nezet}/${s.hely}\t${s.szerep}\t${s.azon}\t${s.nev}\t${s.ut}`;
      const i = s.ut.indexOf(TALLOZO);
      if (i >= 0) {
        // a tallózó alatti úton mappába lépni csak „MAPPA” néven lehet
        const utana = s.ut.slice(i + TALLOZO.length);
        for (const m of utana.matchAll(/button „([^”]*)”/g)) if (!fix.has(m[1]!)) rossz.push(`mappanév az útban: ${hol}`);
        if (s.szerep === "button" && s.azon === "-" && !fix.has(s.nev)) rossz.push(`mappanév: ${hol}`);
      }
      // a „két telepítés” sáv csak azon a gépen jelenik meg, ahol a rendszerben is van telepítés
      if (/^(banner-dual-install|btn-dual-)/.test(s.azon)) rossz.push(`gépfüggő sáv: ${hol}`);
      // útvonal, hálózati cím és ideiglenes mappa nem kerülhet a listába (a beviteli mező példaszövege kivétel)
      const szoveg = `${s.azon}\t${s.nev}\t${s.ut}`.replace("/home/felhasznalo/Music", "");
      if (/\/(home|mnt|media|run|tmp|usr|var)\/|\b\d{1,3}(\.\d{1,3}){3}\b|aqpar-/.test(szoveg)) rossz.push(`útvonal vagy cím: ${hol}`);
    }
    expect(rossz).toEqual([]);
    // a tallózó listája megvan, egyetlen általános sorral
    for (const nezet of ["library", "settings"]) {
      const mappak = (egysegek.get(`${nezet}/-`) ?? []).filter((s) => s.nev === "MAPPA");
      expect(mappak.map((s) => `${s.szerep} ${s.db}`), nezet).toEqual(["button 1"]);
    }
  });
});

describe("Az összevető: hiányzik / átkerült / új", () => {
  const sor = (nezet: string, hely: string, szerep: string, azon: string, nev: string, extra: Partial<Sor> = {}): Sor => ({
    nezet,
    hely,
    szerep,
    azon,
    nev,
    allapot: "eng",
    muvelet: "katt",
    db: 1,
    ut: "alap",
    ...extra,
  });
  const alap: Sor[] = [
    sor("sound", "end", "button", "btn-a", "A gomb"),
    sor("sound", "end", "button", "-", "Felirat nélküli azonosítójú", { db: 2 }),
    sor("sound", "end", "kattinthato", "sor-1", "Sor", { muvelet: "katt,jobbkatt" }),
    sor("sound", "bottom", "button", "btn-a", "A gomb"),
    sor("sound", "bottom", "panelhely", "data-dock=bottom", "a kért hely: bottom", { muvelet: "-" }),
    sor("settings", "-", "switch", "sw-b", "B kapcsoló"),
    // második vezérlő, hogy az egység megmaradjon, ha a kapcsoló elkerül innen
    sor("settings", "-", "button", "btn-c", "C gomb"),
  ];
  const masol = (): Sor[] => alap.map((s) => ({ ...s }));

  it("elrejtett (eltűnt) vezérlő: hiányzik", () => {
    const uj = masol().filter((s) => !(s.azon === "btn-a" && s.hely === "end"));
    const ki = osszevet(alap, uj);
    expect(ki.hianyzik).toHaveLength(1);
    expect(ki.hianyzik[0]).toContain("button #btn-a");
    expect(ki.hianyzik[0]).toContain("sound/end");
  });

  it("letiltott, megritkult vagy műveletét vesztett vezérlő: hiányzik", () => {
    const uj = masol();
    uj[0]!.allapot = "tiltva";
    uj[1]!.db = 1;
    uj[2]!.muvelet = "katt";
    const ki = osszevet(alap, uj);
    expect(ki.hianyzik.join("\n")).toContain("le van tiltva");
    expect(ki.hianyzik.join("\n")).toContain("kevesebb van: 2 → 1");
    expect(ki.hianyzik.join("\n")).toContain("hiányzó művelet: jobbkatt");
    expect(ki.hianyzik).toHaveLength(3);
  });

  it("elvett panelhely: az egység és a panelhely-sor is hiányzik", () => {
    const egysegNelkul = osszevet(alap, masol().filter((s) => s.hely !== "bottom"));
    expect(egysegNelkul.hianyzik.join("\n")).toContain("sound/bottom");
    // ha a felület a kért hely helyett az alapértelmezettre esik vissza, a panelhely-sor árulja el
    const visszaeso = masol().map((s) => (s.szerep === "panelhely" ? { ...s, azon: "data-dock=end" } : s));
    const ki = osszevet(alap, visszaeso);
    expect(ki.hianyzik).toHaveLength(1);
    expect(ki.hianyzik[0]).toContain("panelhely #data-dock=bottom");
  });

  it("nézeten belül más úton elérve: átkerült, nem hiba", () => {
    const uj = masol();
    uj[0]!.ut = "nyit: btn-tovabbi";
    const ki = osszevet(alap, uj);
    expect(ki.hianyzik).toEqual([]);
    expect(ki.atkerult).toEqual(["sound/end\tbutton #btn-a\talap → nyit: btn-tovabbi"]);
  });

  it("másik nézetbe került: csak az áthelyezési listával fogadható el", () => {
    const uj = masol().map((s) => (s.azon === "sw-b" ? { ...s, nezet: "sound", hely: "end" } : s));
    expect(osszevet(alap, uj).hianyzik.join("\n")).toContain("az áthelyezési listán nem szerepel");
    const lista: Athelyezes[] = [{ regi: "switch #sw-b", uj: "switch #sw-b", nezet: "settings", ujNezet: "sound", ok: "A kapcsoló a Hangzás nézetbe kerül.", dontes: "2026-12-23, próba" }];
    const ki = osszevet(alap, uj, lista);
    expect(ki.hianyzik).toEqual([]);
    expect(ki.atkerult.join("\n")).toContain("szándékos");
    // ha a megnevezett cél nincs meg, az is hiány
    expect(osszevet(alap, masol().filter((s) => s.azon !== "sw-b"), lista).hianyzik.join("\n")).toContain("az áthelyezés célja nincs meg");
  });

  it("megszüntetés csak döntéssel; az új vezérlő külön listán", () => {
    const uj = [...masol().filter((s) => s.azon !== "sw-b"), sor("sound", "end", "button", "btn-uj", "Új gomb")];
    const lista: Athelyezes[] = [{ regi: "switch #sw-b", uj: null, ok: "A tulajdonos döntése szerint megszűnik.", dontes: "2026-12-23, próba" }];
    const ki = osszevet(alap, uj, lista);
    expect(ki.hianyzik).toEqual([]);
    expect(ki.atkerult.join("\n")).toContain("megszüntetve");
    expect(ki.uj).toEqual(["sound/end\tbutton #btn-uj\talap"]);
  });

  it("részleges futás: a `csak` szűkíti az összevetést", () => {
    const uj = masol().filter((s) => s.nezet === "sound");
    expect(osszevet(alap, uj, [], { csak: ["sound"] }).hianyzik).toEqual([]);
    expect(osszevet(alap, uj).hianyzik.length).toBeGreaterThan(0);
  });

  it("motorüzenetek: kivett típus, kivett mező és megszűnt hívóhely is hiány", () => {
    const a = "# fej\nqueue_shuffle\ton\tvan\nset_eq\tbands,preamp,seq?\tvan\nmedia\taction,position?\tvan\n";
    expect(uzOsszevet(a, a)).toEqual({ hianyzik: [], atkerult: [], uj: [] });
    const ki = uzOsszevet(a, "set_eq\tbands,seq?\tvan\nmedia\taction,position?\tnincs\nuj_tipus\t\tvan\n");
    expect(ki.hianyzik).toHaveLength(3);
    expect(ki.hianyzik.join("\n")).toContain("queue_shuffle");
    expect(ki.hianyzik.join("\n")).toContain("hiányzó mező: preamp");
    expect(ki.hianyzik.join("\n")).toContain("media\tnincs hívóhelye");
    expect(ki.uj).toEqual(["uj_tipus\túj üzenettípus"]);
  });

  it("az üzenetkigyűjtő a ClientMessage uniót olvassa: típus, mezők, sablon-előtag", () => {
    const tagok = (clientMessageTagok as (s: string) => Array<{ tipusok: string[]; mezok: string[] }>)(
      'export type ClientMessage =\n  | { type: "a" }\n  // megjegyzés: "nem típus"\n  | { type: "b" | "c"; x: number; y?: { z: string; w: number }[] }\n  | { type: `set_module_${Id}`; val: 0 | 1 };\nexport type Mas = { type: "d" };',
    );
    expect(tagok).toEqual([
      { tipusok: ["a"], mezok: [] },
      { tipusok: ["b", "c"], mezok: ["x", "y?"] },
      { tipusok: ["set_module_*"], mezok: ["val"] },
    ]);
    const lista = (uzenetLista as () => string[])();
    expect(lista.length).toBeGreaterThan(100);
    expect(lista).toContain("set_module_*\tval\tvan");
    expect(lista.some((l) => l.startsWith("set_eq\t") && l.endsWith("\tvan"))).toBe(true);
  });
});
