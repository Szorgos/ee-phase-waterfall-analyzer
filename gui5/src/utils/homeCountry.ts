/**
 * A felhasználó országa a „hazai” rádiókhoz, a gép időzónájából, annak híján a rendszer nyelvéből. Csak a gépen dől el:
 * helymeghatározás és hálózati kérés nincs. Üres: nem tudjuk (ilyenkor nincs hazai csoport).
 */
const BY_ZONE: Record<string, string> = Object.fromEntries(
  (
    "HU:Europe/Budapest AT:Europe/Vienna DE:Europe/Berlin DE:Europe/Busingen CH:Europe/Zurich FR:Europe/Paris BE:Europe/Brussels NL:Europe/Amsterdam LU:Europe/Luxembourg " +
    "GB:Europe/London IE:Europe/Dublin ES:Europe/Madrid ES:Atlantic/Canary PT:Europe/Lisbon IT:Europe/Rome GR:Europe/Athens RO:Europe/Bucharest BG:Europe/Sofia " +
    "PL:Europe/Warsaw CZ:Europe/Prague SK:Europe/Bratislava SI:Europe/Ljubljana HR:Europe/Zagreb RS:Europe/Belgrade UA:Europe/Kiev UA:Europe/Kyiv TR:Europe/Istanbul " +
    "DK:Europe/Copenhagen SE:Europe/Stockholm NO:Europe/Oslo FI:Europe/Helsinki IS:Atlantic/Reykjavik EE:Europe/Tallinn LV:Europe/Riga LT:Europe/Vilnius " +
    "IL:Asia/Jerusalem IN:Asia/Kolkata IN:Asia/Calcutta JP:Asia/Tokyo KR:Asia/Seoul CN:Asia/Shanghai NZ:Pacific/Auckland ZA:Africa/Johannesburg " +
    "AU:Australia/Sydney AU:Australia/Melbourne AU:Australia/Brisbane AU:Australia/Perth AU:Australia/Adelaide AU:Australia/Hobart AU:Australia/Darwin " +
    "US:America/New_York US:America/Detroit US:America/Chicago US:America/Denver US:America/Phoenix US:America/Los_Angeles US:America/Anchorage US:Pacific/Honolulu " +
    "CA:America/Toronto CA:America/Vancouver CA:America/Edmonton CA:America/Winnipeg CA:America/Halifax CA:America/St_Johns " +
    "MX:America/Mexico_City MX:America/Monterrey BR:America/Sao_Paulo BR:America/Fortaleza BR:America/Manaus AR:America/Buenos_Aires AR:America/Argentina/Buenos_Aires " +
    "CL:America/Santiago CO:America/Bogota PE:America/Lima"
  )
    .split(" ")
    .map((x) => [x.slice(3), x.slice(0, 2)])
);

export function countryOf(zone: string | undefined, language: string | undefined): string {
  const byZone = zone ? BY_ZONE[zone] : undefined;
  if (byZone) return byZone;
  try {
    // A „hu” magában is Magyarországot jelent, de az „en” vagy az „es” országa így csak találgatás volna
    const loc = new Intl.Locale(language ?? "");
    if (loc.region) return /^[A-Z]{2}$/.test(loc.region) ? loc.region : "";
    if (["en", "es", "pt", "fr", "de", "ar", "zh"].includes(loc.language)) return "";
    return loc.maximize().region ?? "";
  } catch {
    return "";
  }
}

export function homeCountry(): string {
  let zone: string | undefined;
  try {
    zone = Intl.DateTimeFormat().resolvedOptions().timeZone;
  } catch {
    /* nincs időzóna-adat: a nyelv dönt */
  }
  return countryOf(zone, typeof navigator === "undefined" ? undefined : navigator.language);
}
