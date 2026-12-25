/**
 * Jobbról balra írt nyelv (héber): a számok, előjelek és mértékegységek balról jobbra maradnak („−3 dB”, nem „dB 3−”).
 * A nyers számokról és a rajzokról a `styles/rtl.css` gondoskodik; itt a lefordított mondatokba ágyazott értékek kapnak
 * láthatatlan irányjelet (LRI…PDI). A latin betűvel kezdődő héber szöveg elejére RLM kerül, hogy a mondat iránya héber
 * maradjon.
 */
const LRI = "\u2066";
const PDI = "\u2069";
const RLM = "\u200f";

const UNIT = "(?:dB(?:FS|/okt|/oct)?|LUFS|LU|[kM]?Hz|ms|cm/s|cm|mm|m|s|bit|[kMG]B|ppm|%|°|×)";
const NUM = "\\d+(?:[.,:]\\d+)*";
/**
 * Előjeles szám vagy szám mértékegységgel. A már körülzárt rész változatlan. Az előjel csak a szöveg elején, szóköz
 * vagy nyitójel után számít annak: a héber előtag kötőjele („מעל כ-3”) nem mínuszjel.
 */
const VALUE = new RegExp(
  `${LRI}[^${PDI}]*${PDI}|(^|[\\s([:=/→,])([-+−±~≈<>]\\s?${NUM}(?:\\s?${UNIT}(?![A-Za-z]))?)|(${NUM}\\s?${UNIT}(?![A-Za-z]))`,
  "g"
);

export function isolateNumbers(text: string): string {
  const out = text.replace(VALUE, (all: string, before?: string, signed?: string, withUnit?: string) =>
    signed ? `${before ?? ""}${LRI}${signed}${PDI}` : withUnit ? `${LRI}${withUnit}${PDI}` : all
  );
  // Az első betű dönti el az irányt; a körülzárt érték (benne a mértékegység) nem számít
  const first = /[A-Za-z\u00c0-\u024f\u0590-\u05ff\u200f]/.exec(out.replace(/\u2066[^\u2069]*\u2069/g, ""))?.[0];
  return first && /[A-Za-z\u00c0-\u024f]/.test(first) && /[\u0590-\u05ff]/.test(out) ? RLM + out : out;
}

/** Tárolt névbe vagy fájlba kerülő szöveg: a láthatatlan irányjelek nélkül. */
export function withoutBidiMarks(text: string): string {
  return text.replace(/[\u200f\u2066\u2069]/g, "");
}
