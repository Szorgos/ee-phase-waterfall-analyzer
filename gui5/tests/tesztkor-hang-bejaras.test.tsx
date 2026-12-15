import { act } from "react";
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { useDspStore } from "@/store/dspStore";
import {
  bejaroElokeszit,
  bejaroLezar,
  click,
  engineProblems,
  JAVASLAT,
  javaslatKiir,
  leltarBetolt,
  ownText,
  sent,
  tick,
  unmount,
  walk,
  type Eredmeny,
} from "./tesztkor/bejaro";
import { baseline, gen, MEGEROSITO, mount, multiout, TERULETEK } from "./tesztkor/hang-teruletek";

/**
 * Funkció-tesztkör, 1. lépés: a Hang nézet felület-bejárása motor nélkül (terv-teljes-tesztkor, 2.1 pont).
 *
 * A valódi nézet fut (eszköztár, színpad, DSP-lánc, modulpanelek, a belőlük nyíló menük és ablakok); a WebSocket
 * helyén rögzítő áll. A bejáró és a motor-ellenőrző közös (`tesztkor/bejaro.tsx`, az S3 is azt használja); ez a fájl
 * a Hang nézet területeit és kiinduló állapotát adja. Leltár: `tesztkor/hang-leltar.json`.
 *
 * Szándékosan nem csinál határérték-próbát és nem próbál végig minden opciót: csúszkánál egy érték, választónál egy váltás.
 * Az ismert hibák a leltárban `ismertHiba` jelölést kapnak, és külön `it.fails` esetben látszanak: ha a hibát kijavítják,
 * az az eset bukik meg, és a jelölést törölni kell.
 *
 * Új vezérlő felvétele: `AQ_TESZTKOR_LELTAR=javaslat npx vitest run tests/tesztkor-hang-bejaras.test.tsx` kiírja a
 * `tesztkor/hang-leltar.javaslat.json` fájlt. A javaslat a mostani viselkedésből következtet, ezért a `fajta` mezőt
 * kézzel kell átnézni (kapcsoló vagy választó), mielőtt a sor a leltárba kerül.
 */

const LELTAR = leltarBetolt("hang-leltar.json");

// ------------------------------------------------------------------ a tesztek

const eredmenyek = new Map<string, Eredmeny>();
let walkMs = 0;

beforeAll(() => {
  bejaroElokeszit();
  const t0 = performance.now();
  for (const t of TERULETEK) eredmenyek.set(t.nev, walk(gen(t), LELTAR));
  walkMs = performance.now() - t0;
}, 180_000);

afterAll(() => {
  bejaroLezar();
  if (JAVASLAT) javaslatKiir("hang-leltar.javaslat.json", TERULETEK.map(gen), LELTAR, eredmenyek);
});

describe.runIf(JAVASLAT)("Tesztkör 1: leltárjavaslat (csak kézi futtatásra)", () => {
  it("a javaslat minden területre elkészült", () => {
    expect(eredmenyek.size).toBe(TERULETEK.length);
  });
});

describe.skipIf(JAVASLAT)("Tesztkör 1: a Hang nézet felület-bejárása", () => {
  for (const t of TERULETEK) {
    it(`${t.nev}: minden vezérlő a leltár szerint működik`, () => {
      const r = eredmenyek.get(t.nev)!;
      expect(r.kulcsok.length, "a területen nincs egyetlen vezérlő sem").toBeGreaterThan(0);
      expect(r.hibak).toEqual([]);
    });
  }

  it("a bejárás nem üres: legalább 300 vezérlő, és a fő üzenettípusok kimentek", () => {
    const all = [...eredmenyek.values()];
    const kulcs = all.reduce((n, r) => n + r.kulcsok.length, 0);
    const nyomva = all.reduce((n, r) => n + r.megnyomva, 0);
    const tipusok = new Set(all.flatMap((r) => r.uzenetek.map((m) => m.type)));
    console.info(`[tesztkör] ${TERULETEK.length} terület, ${kulcs} vezérlő, ${nyomva} megnyomva, ${tipusok.size} üzenettípus, ${Math.round(walkMs)} ms\n[tesztkör] üzenettípusok: ${[...tipusok].sort().join(", ")}`);
    expect(kulcs).toBeGreaterThanOrEqual(300);
    for (const ty of ["set_eq", "set_module_eq", "set_limiter", "set_multiout", "set_way_eq", "set_quality_tier", "save_presets"]) {
      expect(tipusok.has(ty), ty).toBe(true);
    }
  });

  it("a motor-ellenőrző nem létező típust és mezőt elutasít (a védőháló maga működik)", () => {
    expect(engineProblems("set_crossfeed", ["fcut", "feed", "preset"])).toEqual([]);
    expect(engineProblems("set_crossfeed", ["nincs_ilyen_mezo"])).toHaveLength(1);
    expect(engineProblems("set_nincs_ilyen", [])).toHaveLength(1);
    expect(engineProblems("set_module_nincs", ["val"])).toHaveLength(1);
  });
});

/**
 * A tesztkör 1. lépésében megerősített hibák (F19, F4, F6), a J1 javítás után sima esetként. Az `ismertHiba`
 * jelölés a leltárban megmarad eszköznek: új ismert hibánál ott jelölendő, és külön `it.fails` esetben látszik.
 */
describe.skipIf(JAVASLAT)("Tesztkör 1: a javított hibák (F19, F4, F6) a Hang nézetben", () => {
  const ismert = (id: string) => [...eredmenyek.values()].flatMap((r) => r.ismert[id] ?? []);

  it("a leltárban nincs ismertHiba jelölés, és a bejárás sem gyűjtött ilyet", () => {
    const ids = new Set<string>();
    for (const sorok of Object.values(LELTAR)) {
      for (const s of Object.values(sorok)) if (s.ismertHiba) ids.add(s.ismertHiba.split(":")[0]!.trim());
    }
    expect([...ids]).toEqual([]);
    expect(ismert("F19")).toEqual([]);
  });

  it("F19: a 2. kimenet kapcsolójának felirata kikapcsolva „KI”, bekapcsolva „BE” (mint a többi modulkapcsoló)", () => {
    mount(TERULETEK.find((x) => x.nev === "Modul – outputs")!);
    try {
      const sw = () => document.querySelector<HTMLButtonElement>('[data-testid="mo-card-1"] [role="switch"]');
      expect(sw()).not.toBeNull();
      expect(sw()!.getAttribute("aria-checked")).toBe("true");
      expect(ownText(sw()!)).toBe("BE");
      click(sw()!);
      expect(sw()!.getAttribute("aria-checked")).toBe("false");
      expect(ownText(sw()!)).toBe("KI");
      const m = sent.filter((x) => x.type === "set_multiout").pop() as { outputs?: Array<{ enabled?: boolean }> } | undefined;
      expect(m?.outputs?.[1]?.enabled).toBe(false);
    } finally {
      unmount();
    }
  });

  it("F4: az IR törlése a megerősítő ablak ígérete szerint a Convolvert is kikapcsolja (set_module_convolver 0, majd clear_ir)", () => {
    mount(TERULETEK.find((x) => x.nev === "Konvolver – IR törlése")!);
    try {
      const popup = document.querySelector(MEGEROSITO);
      expect(popup).not.toBeNull();
      expect(ownText(popup!)).toContain("A Convolver kikapcsol");
      const torles = popup!.querySelector("button.aq-btn-danger-led");
      expect(torles).not.toBeNull();
      expect(useDspStore.getState().modules.convolver).toBe(true);
      sent.splice(0);
      click(torles!);
      const types = sent.map((m) => m.type);
      expect(types).toContain("clear_ir");
      const off = sent.find((m) => m.type === "set_module_convolver");
      expect(off?.val).toBe(0);
      // A kikapcsolás megelőzi a clear_ir-t: a motor clear_ir utáni állapotszórása már a kikapcsolt modult mutatja
      expect(types.indexOf("set_module_convolver")).toBeLessThan(types.indexOf("clear_ir"));
      expect(useDspStore.getState().modules.convolver).toBe(false);
      expect(useDspStore.getState().ir).toBeNull();
    } finally {
      unmount();
    }
  });

  it("F4: az IR törlése akkor is kikapcsolja a Convolvert a motorban, ha a felület kapcsolója „KI”-t mutat", () => {
    baseline();
    useDspStore.setState((s) => ({ modules: { ...s.modules, convolver: false } }));
    sent.splice(0);
    act(() => useDspStore.getState().clearIr());
    expect(sent.map((m) => m.type)).toEqual(["set_module_convolver", "clear_ir"]);
    expect(sent[0]?.val).toBe(0);
  });

  it("F6: a Kimenetek kapcsoló első megnyomása a több kimenet állapota nélkül sem vész el", () => {
    mount({ nev: "F6", mit: "inspektor", allapot: { moduleParamsOpen: false, multiout: null } });
    try {
      const sw = document.querySelector<HTMLButtonElement>('[data-dsp-switch="outputs"]');
      expect(sw).not.toBeNull();
      expect(sw!.disabled).toBe(false);
      sent.splice(0);
      click(sw!);
      // még nincs állapot: csak lekérdezés megy ki (meglévő üzenet), set_multiout nem
      expect(sent.map((m) => m.type)).toEqual(["get_multiout"]);
      sent.splice(0);
      // a motor válasza (kikapcsolt több kimenet): a kért bekapcsolás most megy ki
      act(() => useDspStore.getState().ingestServerMessage({ type: "multiout", status: { ...multiout("crossover"), enabled: false } } as never));
      tick();
      const m = sent.find((x) => x.type === "set_multiout");
      expect(m?.enabled).toBe(true);
      expect(useDspStore.getState().multiout?.enabled).toBe(true);
      // a következő (lekérdezésre jött) válasz már nem küld újra
      sent.splice(0);
      act(() => useDspStore.getState().ingestServerMessage({ type: "multiout", status: { ...multiout("crossover"), enabled: true } } as never));
      tick();
      expect(sent.filter((x) => x.type === "set_multiout")).toEqual([]);
    } finally {
      unmount();
    }
  });
});
