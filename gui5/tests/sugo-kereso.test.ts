// A súgó keresője: hétköznapi kérdés → várt cikk, két nyelven. A várt cikknek az első három találat között kell lennie,
// és a kérdések legalább négyötödénél az első helyen. A szándékosan ékezet nélküli és elírt kérdések külön jelölve.
import { describe, expect, it } from "vitest";
import { helpArticles, ownHelpArticles, type HelpLang } from "@/help/articles";
import { normalize, searchHelp, typoDistance } from "@/help/search";

type Case = [question: string, expected: string, alsoGood?: string];

const HU: Case[] = [
  ["mit jelent az átlagos eltérés", "eredmeny-oldal"],
  ["mi az a számított görbe", "eredmeny-oldal", "varhato-gorbe"],
  ["hova tegyem a hangfalakat", "szobarajz"],
  ["sarokba tett hangfal", "szobarajz"],
  ["miért más a számított görbe, mint a mért", "szobarajz", "eredmeny-oldal"],
  ["nyitott átjáró van a falon", "szobarajz"],
  ["gyorsan váltanék hangfal és fejhallgató között", "celgorbe-profil"],
  ["ennek a profilnak nincs célja", "celgorbe-profil"],
  ["mit jelent a várható felirat a grafikonon", "varhato-gorbe"],
  ["mi az a hosszú csík a spektrogramon", "zaj-zenges"],
  ["zaj vagy a szoba zengése", "zaj-zenges"],
  ["mire jó a vízesés a mérésnél", "meres-vizeses"],
  ["visszhangzik a szoba", "lecsenges-ajanlas"],
  ["mennyi utózengés a jó", "lecsenges-ajanlas"],
  ["csak a mélyet mutassa a grafikon", "grafikon-tartomany"],
  ["halk a zene", "preamp-tulvezerles"],
  ["nem szól a füles", "nem-szol-semmi"],
  ["búg a mikrofon", "brumm-zaj"],
  ["recseg a hang", "torz-vagy-recseg"],
  ["akadozik a lejátszás", "torz-vagy-recseg"],
  ["nincs szinkronban a film a hanggal", "video-kesik"],
  ["késik a hang a böngészőben", "video-kesik"],
  ["hogyan állítsam be a fejhallgatómat", "kesz-profil-fejhallgatohoz"],
  ["több basszust szeretnék", "bass-enhancer"],
  ["dübörög a szobám", "elso-szobameres"],
  ["nem látja a telefonom a gépet", "vezerles-telefonrol"],
  ["telefonról irányítanám", "vezerles-telefonrol"],
  ["hol adom hozzá a zenéimet", "zenelejatszas"],
  ["nem látszik az új album", "zenetar", "zenelejatszas"],
  ["rádiót szeretnék hallgatni", "internetradio"],
  ["elmentem a beállítást", "profil-mentese"],
  ["magától váltson fülhallgatóra", "auto-profil"],
  ["hibát találtam, hogy jelentsem", "frissites-hibabejelentes"],
  ["sötét téma", "megjelenes-nyelv"],
  ["két felirat egyszerre", "film-nezese"],
  ["másik billentyűt szeretnék", "billentyuk"],
  ["angolra váltanám a programot", "megjelenes-nyelv"],
  ["reklám közben túl hangos", "autogain"],
  ["fáradt a fülem a fejhallgatótól", "crossfeed"],
  ["az egyik oldal hangosabb", "csatornak-dither"],
  ["melyik fejhallgatót vegyem", "fejhallgatok-osszevetese"],
  ["mi az a bitpontos", "szojegyzek", "most-szol-jelut"],
  ["ekvalizer", "parametrikus-eq"],
  ["konvolver wav betöltése", "convolver"],
  ["éjszaka halkan hallgatok zenét", "loudness"],
  ["nem megy a dsd fájl", "dsd"],
  ["leterhelt a processzor", "terhelesjelzo"],
  ["mélynyomó külön hangkártyára", "tobb-kimenet-keresztvalto"],
  ["bakelit lemez dübörög", "melyvagas"],
  ["közös basszus a két hangfalon", "mono-melyvagas"],
  ["elnémult a böngésző", "kizarolagos-mod-asio"],
  ["a laptopon másképp szól", "mashogy-szol"],
  ["mikrofonhoz kapott fájl hova kell", "mikrofon-kalibracio"],
  ["zene küldése az erősítőre", "halozati-lejatszok"],
  ["véletlenszerű lejátszás", "sor-es-lejatszo", "listak-okos-listak"],
  ["fel van cserélve a kábel", "bal-jobb-bekotes"],
  ["nem középről szól az énekes", "bal-jobb-igazitas"],
  ["milyen mikrofont vegyek", "melyik-mikrofon"],
  ["UMIK", "melyik-mikrofon"],
  ["iMM-6", "melyik-mikrofon"],
  ["mérőmikrofon ajánlás", "melyik-mikrofon"],
  // ékezet nélkül
  ["nem szol semmi", "nem-szol-semmi"],
  ["torzit a hang", "torz-vagy-recseg", "preamp-tulvezerles"],
  ["szobameres mikrofonnal", "elso-szobameres"],
  ["vizeses", "vizeses"],
  // elírva
  ["frisítés", "frissites-hibabejelentes"],
  ["fejhalgató profil", "kesz-profil-fejhallgatohoz"],
  ["reccseg", "torz-vagy-recseg"],
  ["kalibrálció", "mikrofon-kalibracio"],
  ["felmintavetelezés", "felmintavetelezes"],
];

const EN: Case[] = [
  ["what does average deviation mean", "eredmeny-oldal"],
  ["where should I put my speakers", "szobarajz"],
  ["speaker in the corner", "szobarajz"],
  ["why is the calculated bass different from the measured", "szobarajz", "eredmeny-oldal"],
  ["switch between speakers and headphones", "celgorbe-profil"],
  ["what does expected mean on the graph", "varhato-gorbe"],
  ["long stripe on the spectrogram", "zaj-zenges"],
  ["what is the measurement waterfall good for", "meres-vizeses"],
  ["echo in my room", "lecsenges-ajanlas"],
  ["how much reverberation is good", "lecsenges-ajanlas"],
  ["set the graph range", "grafikon-tartomany"],
  ["the music is too quiet", "preamp-tulvezerles"],
  ["my headphones have no sound", "nem-szol-semmi"],
  ["microphone hum", "brumm-zaj"],
  ["crackling noise", "torz-vagy-recseg"],
  ["playback stutters", "torz-vagy-recseg"],
  ["film is out of sync with the audio", "video-kesik"],
  ["audio lag in browser", "video-kesik"],
  ["how do I set up my headphones", "kesz-profil-fejhallgatohoz"],
  ["I want more bass", "bass-enhancer"],
  ["boomy room", "elso-szobameres"],
  ["phone can't find my computer", "vezerles-telefonrol"],
  ["control it from my phone", "vezerles-telefonrol"],
  ["where do I add my music folder", "zenelejatszas"],
  ["new album is not showing", "zenetar", "zenelejatszas"],
  ["listen to radio", "internetradio"],
  ["save my settings", "profil-mentese"],
  ["switch automatically to headphones", "auto-profil"],
  ["report a bug", "frissites-hibabejelentes"],
  ["how to update", "frissites-hibabejelentes"],
  ["dark theme", "megjelenes-nyelv"],
  ["two subtitles", "film-nezese"],
  ["change a keyboard shortcut", "billentyuk"],
  ["change the language", "megjelenes-nyelv"],
  ["ads are too loud", "autogain"],
  ["headphones tire me out", "crossfeed"],
  ["one side is louder", "csatornak-dither"],
  ["which headphones to buy", "fejhallgatok-osszevetese"],
  ["what is bit-perfect", "szojegyzek", "most-szol-jelut"],
  ["equaliser", "parametrikus-eq"],
  ["load impulse response wav", "convolver"],
  ["listening quietly at night", "loudness"],
  ["dsd files will not play", "dsd"],
  ["cpu overload", "terhelesjelzo"],
  ["subwoofer on second sound card", "tobb-kimenet-keresztvalto"],
  ["turntable rumble", "melyvagas"],
  ["browser is silent", "kizarolagos-mod-asio"],
  ["where does my microphone file go", "mikrofon-kalibracio"],
  ["send music to my amplifier", "halozati-lejatszok"],
  ["speaker wires swapped", "bal-jobb-bekotes"],
  ["one speaker is louder", "bal-jobb-igazitas"],
  ["read the measurement curve", "gorbek-olvasasa"],
  ["what microphone should I buy", "melyik-mikrofon"],
  ["UMIK", "melyik-mikrofon"],
  ["iMM-6", "melyik-mikrofon"],
  // elírva
  ["measurment with phone", "telefon-mikrofon"],
  ["hedphone profile", "kesz-profil-fejhallgatohoz"],
  ["calibraton file", "mikrofon-kalibracio"],
  ["upsampilng", "felmintavetelezes"],
];

const DE: Case[] = [
  ["was bedeutet mittlere Abweichung", "eredmeny-oldal"],
  ["wo soll ich meine Lautsprecher hinstellen", "szobarajz"],
  ["Lautsprecher in der Ecke", "szobarajz"],
  ["zwischen Lautsprechern und Kopfhörern wechseln", "celgorbe-profil"],
  ["was bedeutet erwartet in der Grafik", "varhato-gorbe"],
  ["langer Streifen im Spektrogramm", "zaj-zenges"],
  ["wofür ist der Messungs Wasserfall gut", "meres-vizeses"],
  ["mein Raum hallt", "lecsenges-ajanlas"],
  ["wie viel Nachhall ist gut", "lecsenges-ajanlas"],
  ["Bereich der Messgrafik einstellen", "grafikon-tartomany"],
  ["Musik ist zu leise", "preamp-tulvezerles"],
  ["kein Ton auf Kopfhörern", "nem-szol-semmi"],
  ["Mikrofon brummt", "brumm-zaj"],
  ["Ton knistert", "torz-vagy-recseg"],
  ["Wiedergabe stockt", "torz-vagy-recseg"],
  ["Film nicht synchron mit dem Ton", "video-kesik"],
  ["Ton hinkt im Browser nach", "video-kesik"],
  ["Kopfhörer einrichten", "kesz-profil-fejhallgatohoz"],
  ["mehr Bass aus kleinen Lautsprechern", "bass-enhancer"],
  ["mein Raum dröhnt", "elso-szobameres"],
  ["Handy findet den Computer nicht", "vezerles-telefonrol"],
  ["wo füge ich meinen Musikordner hinzu", "zenelejatszas"],
  ["neues Album erscheint nicht", "zenetar", "zenelejatszas"],
  ["Radio hören", "internetradio"],
  ["Einstellungen speichern", "profil-mentese"],
  ["automatisch auf Kopfhörer umschalten", "auto-profil"],
  ["Fehler melden", "frissites-hibabejelentes"],
  ["dunkles Design", "megjelenes-nyelv"],
  ["Werbung ist zu laut", "autogain"],
  ["Kopfhörer ermüden meine Ohren", "crossfeed"],
  ["eine Seite ist lauter", "csatornak-dither"],
  ["welchen Kopfhörer kaufen", "fejhallgatok-osszevetese"],
  ["was ist bitgenau", "szojegyzek", "most-szol-jelut"],
  ["Equalizer", "parametrikus-eq"],
  ["Impulsantwort wav laden", "convolver"],
  ["abends leise hören", "loudness"],
  ["DSD Datei abspielen", "dsd"],
  ["Prozessor überlastet", "terhelesjelzo"],
  ["Subwoofer an zweiter Soundkarte", "tobb-kimenet-keresztvalto"],
  ["Plattenspieler rumpelt", "melyvagas"],
  ["Browser ist stumm", "kizarolagos-mod-asio"],
  ["wohin kommt die Mikrofondatei", "mikrofon-kalibracio"],
  ["welches Messmikrofon kaufen", "melyik-mikrofon"],
  // ékezet nélkül és elírva
  ["mein raum drohnt", "elso-szobameres"],
  ["kopfhorer profil", "kesz-profil-fejhallgatohoz"],
  ["kalibrirung datei", "mikrofon-kalibracio"],
  ["grosse puffer", "hangeszkoz-puffer"],
];

const ES: Case[] = [
  ["qué significa desviación media", "eredmeny-oldal"],
  ["dónde poner mis altavoces", "szobarajz"],
  ["altavoz en una esquina", "szobarajz"],
  ["cambiar entre altavoces y auriculares", "celgorbe-profil"],
  ["qué significa esperado en el gráfico", "varhato-gorbe"],
  ["franja larga en el espectrograma", "zaj-zenges"],
  ["para qué sirve la cascada de medición", "meres-vizeses"],
  ["mi sala tiene eco", "lecsenges-ajanlas"],
  ["cuánta caída es buena", "lecsenges-ajanlas"],
  ["ajustar rango del gráfico", "grafikon-tartomany"],
  ["la música está demasiado baja", "preamp-tulvezerles"],
  ["no hay sonido en los auriculares", "nem-szol-semmi"],
  ["el micrófono zumba", "brumm-zaj"],
  ["sonido con chasquidos", "torz-vagy-recseg"],
  ["la música se entrecorta", "torz-vagy-recseg"],
  ["vídeo desincronizado con el sonido", "video-kesik"],
  ["retardo de audio en el navegador", "video-kesik"],
  ["configurar mis auriculares", "kesz-profil-fejhallgatohoz"],
  ["más graves en altavoces pequeños", "bass-enhancer"],
  ["mi sala retumba", "elso-szobameres"],
  ["el móvil no encuentra el ordenador", "vezerles-telefonrol"],
  ["dónde añado mi carpeta de música", "zenelejatszas"],
  ["no aparece el álbum nuevo", "zenetar", "zenelejatszas"],
  ["escuchar la radio", "internetradio"],
  ["guardar mis ajustes", "profil-mentese"],
  ["cambiar automáticamente a auriculares", "auto-profil"],
  ["informar de un fallo", "frissites-hibabejelentes"],
  ["modo oscuro", "megjelenes-nyelv"],
  ["anuncios demasiado fuertes", "autogain"],
  ["los auriculares me cansan", "crossfeed"],
  ["un lado suena más fuerte", "csatornak-dither"],
  ["qué auriculares comprar", "fejhallgatok-osszevetese"],
  ["qué es bit-perfecto", "szojegyzek", "most-szol-jelut"],
  ["ecualizador", "parametrikus-eq"],
  ["cargar respuesta al impulso wav", "convolver"],
  ["escuchar bajito por la noche", "loudness"],
  ["reproducir archivo dsd", "dsd"],
  ["procesador sobrecargado", "terhelesjelzo"],
  ["subwoofer en otra tarjeta de sonido", "tobb-kimenet-keresztvalto"],
  ["ruido grave del tocadiscos", "melyvagas"],
  ["el navegador se quedó mudo", "kizarolagos-mod-asio"],
  ["dónde cargar el archivo del micrófono", "mikrofon-kalibracio"],
  ["qué micrófono de medición comprar", "melyik-mikrofon"],
  // ékezet nélkül és elírva
  ["mi sala tiene eco sin tilde", "lecsenges-ajanlas"],
  ["calibracion microfono", "mikrofon-kalibracio"],
  ["auriculares perfil", "kesz-profil-fejhallgatohoz"],
  ["ecualisador", "parametrikus-eq"],
];

function check(cases: Case[], lang: HelpLang) {
  const bad: string[] = [];
  const notFirst: string[] = [];
  for (const [q, want, also] of cases) {
    const ids = searchHelp(q, lang).map((h) => h.article.id);
    const ok = (id: string | undefined) => id !== undefined && (id === want || id === also);
    if (!ids.slice(0, 3).some(ok)) bad.push(`${q} → ${ids.slice(0, 4).join(", ") || "(nincs találat)"} (várt: ${want})`);
    if (!ok(ids[0])) notFirst.push(`${q} → ${ids[0]} (várt: ${want})`);
  }
  return { bad, notFirst };
}

describe("súgó: kérdés → cikk", () => {
  it.each([
    ["hu", HU],
    ["en", EN],
    ["de", DE],
    ["es", ES],
  ] as const)("%s: a várt cikk az első három között van, és legalább 80%-ban az első", (lang, cases) => {
    expect(cases.length).toBeGreaterThanOrEqual(30);
    const { bad, notFirst } = check(cases as Case[], lang);
    expect(bad).toEqual([]);
    expect(notFirst.length, notFirst.join("\n")).toBeLessThanOrEqual(Math.floor(cases.length * 0.2));
  });

  it("a kérdések többsége nem szó szerint a cikkek kifejezéslistájából való", () => {
    for (const [lang, cases] of [["hu", HU], ["en", EN]] as const) {
      const known = new Set(helpArticles(lang).flatMap((a) => [...a.phrases, ...a.keywords, a.title].map(normalize)));
      const same = cases.filter(([q]) => known.has(normalize(q)));
      expect(same.length, lang).toBeLessThan(cases.length / 2);
    }
  });

  it("a tulajdonos három példája az első helyen talál", () => {
    expect(searchHelp("halk a zene", "hu")[0]?.article.id).toBe("preamp-tulvezerles");
    expect(searchHelp("nem szól a füles", "hu")[0]?.article.id).toBe("nem-szol-semmi");
    expect(searchHelp("búg a mikrofon", "hu")[0]?.article.id).toBe("brumm-zaj");
  });

  it("értelmetlen vagy üres kérdésre nincs találat", () => {
    for (const q of ["", "   ", "?!", "xqzw", "zzzzzz qqqq"]) {
      expect(searchHelp(q, "hu"), q).toEqual([]);
      expect(searchHelp(q, "en"), q).toEqual([]);
    }
  });

  it("minden cikket az első helyen talál meg a saját címe, ékezet nélkül is", () => {
    for (const lang of ["hu", "en"] as const) {
      for (const a of helpArticles(lang)) {
        expect(searchHelp(normalize(a.title), lang)[0]?.article.id, a.title).toBe(a.id);
      }
    }
  });

  it("az elírás-távolság a felcserélt szomszédos betűt egy hibának veszi", () => {
    expect(typoDistance("puffer", "pufefr", 2)).toBe(1);
    expect(typoDistance("puffer", "puffer", 1)).toBe(0);
    expect(typoDistance("puffer", "limiter", 1)).toBe(2);
  });

  it("a normalizálás a német ß-t és a spanyol ékezeteket is kezeli", () => {
    expect(normalize("Größe schließen")).toBe("grosse schliessen");
    expect(normalize("Señal básica y música")).toBe("senal basica y musica");
  });

  it("minden lefordított (de/es) cikket az első helyen talál meg a saját címe, ékezet nélkül is", () => {
    for (const lang of ["de", "es"] as const) {
      for (const a of ownHelpArticles(lang)) {
        expect(searchHelp(normalize(a.title), lang)[0]?.article.id, `${lang}: ${a.title}`).toBe(a.id);
      }
    }
  });
});
