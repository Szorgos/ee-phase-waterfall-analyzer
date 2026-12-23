/**
 * N8: a megőrzött szobamérés adatainak kiértékelése (mikor és mivel készült, mi változott azóta).
 *
 * Csak a motor mezőiből dolgozik. Ami hiányzik (régebbi motor, ismeretlen idő vagy eszköz), arra `null` a válasz: a
 * felület ilyenkor nem állít semmit.
 */
import type { AudioInputDeviceInfo, MeasurementPointSummary, MeasurementResultMessage, SinkInfo } from "@/ws/protocol";

const DAY_MS = 86_400_000;
/** Ennyi nap után figyelmeztet a felület a mérés korára. */
export const OLD_MEASUREMENT_DAYS = 30;

type Timed = { measured_at?: number };

/** A pontok legrégebbi és legújabb mérési ideje (ms); `null`, ha akár egy pont ideje is ismeretlen. */
export function measuredSpan(points: readonly Timed[]): { first: number; last: number } | null {
  if (points.length === 0) return null;
  let first = Infinity;
  let last = 0;
  for (const p of points) {
    if (typeof p.measured_at !== "number" || !(p.measured_at > 0)) return null;
    first = Math.min(first, p.measured_at * 1000);
    last = Math.max(last, p.measured_at * 1000);
  }
  return { first, last };
}

/** Az eredmény legutóbbi (nyers vagy ellenőrző) mérésének ideje (ms), ha minden pontjáé ismert. */
export function resultMeasuredAt(r: Pick<MeasurementResultMessage, "points" | "verify_points">): number | null {
  const all: Timed[] = [...(r.points ?? []), ...(r.verify_points ?? [])];
  return measuredSpan(all)?.last ?? null;
}

/** Hány teljes napja készült (jövőbeli időnél, azaz eltérő óránál 0). */
export function ageDays(at: number, now: number): number {
  return Math.max(0, Math.floor((now - at) / DAY_MS));
}

function sameDay(a: number, b: number): boolean {
  return new Date(a).toDateString() === new Date(b).toDateString();
}

const two = (n: number) => String(n).padStart(2, "0");

/** Dátum és óra:perc a felület nyelvén. */
export function dateTimeText(at: number, lang: string): string {
  const d = new Date(at);
  const date = d.toLocaleDateString(lang, { year: "numeric", month: "2-digit", day: "2-digit" });
  return `${date} ${two(d.getHours())}:${two(d.getMinutes())}`;
}

/** A „Frissítve” felirat ideje: mai mérésnél óra:perc, réginél dátummal. */
export function updatedText(at: number | null, now: number, lang: string): string | null {
  if (!at) return null;
  const d = new Date(at);
  return sameDay(at, now) ? `${two(d.getHours())}:${two(d.getMinutes())}` : dateTimeText(at, lang);
}

/** A pontok mérési ideje: egy nap méréseinél a legutóbbi, különben az első és az utolsó. */
export function spanText(span: { first: number; last: number }, lang: string): string {
  return sameDay(span.first, span.last)
    ? dateTimeText(span.last, lang)
    : `${dateTimeText(span.first, lang)} – ${dateTimeText(span.last, lang)}`;
}

/** Napokkal korábbi vagy régebbi számítású pontokhoz új sorozat javasolt (a legutóbbi pont kora számít). */
export function newSeriesAdvised(points: readonly Timed[], algoOld: boolean | undefined, now: number): boolean {
  const span = measuredSpan(points);
  return algoOld === true || (span !== null && ageDays(span.last, now) >= 1);
}

/** Korábbi mérés-e: a motor lemezről töltötte vissza, vagy nem ma készült. */
export function isEarlierMeasurement(r: MeasurementResultMessage, now: number): boolean {
  if (r.restored === true) return true;
  const span = measuredSpan(r.points ?? []);
  return span !== null && !sameDay(span.first, now);
}

/** A pontok mikrofonjainak neve (ismétlés nélkül); üres, ha akár egy ponté is ismeretlen. */
export function micNamesOf(points: readonly MeasurementPointSummary[]): string[] {
  if (points.some((p) => !p.mic_name)) return [];
  return [...new Set(points.map((p) => p.mic_name!))];
}

/** A most használt kimenet leírása (a motor a mérésnél is ezt jegyzi meg); `null`: nem ismert. */
export function currentOutputName(currentSink: string, sinks: readonly SinkInfo[]): string | null {
  return sinks.find((s) => s.name === currentSink)?.desc || null;
}

/** Más kimeneten készült-e: a régi kimenet neve, vagy `null` (ugyanaz, vagy nem tudható). */
export function otherOutput(measured: string | undefined, current: string | null): string | null {
  return measured && current && measured !== current ? measured : null;
}

/** A választott mikrofon valódi azonosítója; az „alapértelmezett” a motor listájából oldódik fel. */
export function resolvedMicId(selected: string, inputs: readonly AudioInputDeviceInfo[]): string | null {
  if (selected && selected !== "default") return selected;
  return inputs.find((i) => i.default === true && i.remote !== true)?.id ?? null;
}

/** Más mikrofonnal készült-e valamelyik pont; `null`: nem tudható. */
export function micDiffers(points: readonly MeasurementPointSummary[], micId: string | null): boolean | null {
  if (!micId || points.length === 0) return null;
  const known = points.filter((p) => p.mic_id && p.mic_id !== "default");
  if (known.some((p) => p.mic_id !== micId)) return true;
  return known.length === points.length ? false : null;
}

/** A telefonos mikrofon azonosítója a pontban: `remote:<mic_key>` (a motor `pointMeta`-ja). */
const PHONE_MIC_PREFIX = "remote:";

/**
 * Van-e a nyers sorozatban (ebből készül a javaslat) telefonos mikrofonnal mért pont.
 * A pontok `mic_id`-ja a mérvadó, mert visszatöltött és vegyes sorozatnál is megmarad. A `remote_mic` csak a legutóbbi
 * mérés beállításáról szól (nem mentődik, és a telefonos pont törlése utáni újraszámoláskor is megmaradhat), ezért csak
 * akkor számít, ha valamelyik pont mikrofonja ismeretlen (pl. fájlból betöltött mérés).
 */
export function seriesUsesPhoneMic(r: Pick<MeasurementResultMessage, "points" | "remote_mic">): boolean {
  const points = r.points ?? [];
  if (points.some((p) => p.mic_id?.startsWith(PHONE_MIC_PREFIX))) return true;
  if (points.length > 0 && points.every((p) => p.mic_id)) return false;
  return r.remote_mic === true;
}

/**
 * Telefonnal készült-e az ellenőrző mérés. A pontjai nem viszik a mikrofon azonosítóját, ezért két jel van rá: a friss
 * ellenőrző eredmény `remote_mic`-je, és (újraszámolás vagy visszatöltés után is) hogy a motor a telefonos körhöz nem
 * számol eltérést a céltól (`verify_residual_rms_db` nélkül küldi).
 */
export function verifyUsesPhoneMic(
  r: Pick<MeasurementResultMessage, "remote_mic" | "verify" | "verify_point_count" | "verify_residual_rms_db">
): boolean {
  if ((r.verify_point_count ?? 0) === 0) return false;
  return (r.remote_mic === true && r.verify === true) || typeof r.verify_residual_rms_db !== "number";
}

/**
 * K30: a telefonos mérés csak nézhető. A felirat kulcsa, vagy `null`, ha nincs telefonos mérés az eredményben:
 * csak telefonos nyers sorozat, vegyes sorozat (a telefonos pont törlése után újra van korrekció), illetve csak az
 * ellenőrző mérés telefonos (a nyers mérés korrekciója marad, finomítás nincs).
 */
export function phoneNoticeKey(
  r: MeasurementResultMessage
): "meas.phoneLowNotice" | "meas.phoneMixedNotice" | "meas.phoneVerifyNotice" | null {
  if (seriesUsesPhoneMic(r)) {
    const local = (r.points ?? []).some((p) => p.mic_id && !p.mic_id.startsWith(PHONE_MIC_PREFIX));
    return local ? "meas.phoneMixedNotice" : "meas.phoneLowNotice";
  }
  return verifyUsesPhoneMic(r) ? "meas.phoneVerifyNotice" : null;
}

/**
 * K30: telefonos sorozatból nincs korrekció. A mostani motor eleve üres javaslatot küld; a régebbi motor eredményéből
 * és a korábban mentett fájlból itt marad ki a javaslat (a szöveges összefoglaló javaslatsoraival együtt).
 */
export function withoutPhoneCorrection(r: MeasurementResultMessage): MeasurementResultMessage {
  if (!seriesUsesPhoneMic(r)) return r;
  const had = [r.bands, r.bands_left, r.bands_right].some((b) => Array.isArray(b) && b.length > 0);
  if (!had) return r;
  const firstLine = (s?: string) => s?.split("\n")[0];
  return {
    ...r,
    bands: [],
    ...(Array.isArray(r.bands_left) ? { bands_left: [] } : {}),
    ...(Array.isArray(r.bands_right) ? { bands_right: [] } : {}),
    recommended_preamp_db: 0,
    human_summary_hu: firstLine(r.human_summary_hu),
    human_summary_en: firstLine(r.human_summary_en),
  };
}

/** A mostani mérés kalibrációja, ahogy a `start_measurement`-be kerül. */
export interface CalFields {
  cal_id?: string;
  cal_points?: unknown;
}

/**
 * Más kalibrációval készült-e valamelyik pont, és ha ismert, melyik volt az (`calId`); `null`: nem tudható. A kézzel
 * küldött kalibráció (`cal_points`) a pontban nem látszik, ezért két azonosító nélküli oldalt nem hasonlítunk össze.
 */
export function calDiffers(
  points: readonly MeasurementPointSummary[],
  cur: CalFields
): { differs: boolean; calId: string | null } | null {
  // Régebbi motor: a pontokon semmilyen megőrzési adat nincs, a hiányzó cal_id nem jelent semmit
  if (points.length === 0 || points.some((p) => p.measured_at === undefined)) return null;
  const other = points.find((p) => (p.cal_id ?? null) !== (cur.cal_id ?? null));
  if (other) return { differs: true, calId: other.cal_id ?? null };
  return cur.cal_id ? { differs: false, calId: null } : null;
}
