import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

const GUI5_ROOT = path.resolve(__dirname, "..");
const SRC_DIR = path.join(GUI5_ROOT, "src");

const MODULE_NAMES = [
  "eq",
  "crossfeed",
  "convolver",
  "limiter",
  "bass",
  "harmonics",
  "compressor",
  "magic",
  "mono",
  "autogain",
  "outstage",
  "loudness",
  "stereo",
] as const;

/**
 * A `_eszkozok/ui5/ws-protokoll.md` 2. fejezetében (Kliens -> Motor) rögzített
 * üzenettípusok tükörlistája (CI-futáshoz, ahol a munkakönyvtár szülő mappája nincs jelen).
 * Ha a `ws-protokoll.md` elérhető a lemezen, a teszt közvetlenül abból olvas és szigorúan
 * összeveti a kettőt.
 */
const PROTOCOL_CLIENT_TYPES_MIRROR = new Set<string>([
  // 2.1 Kapcsolat, életjel, állapot, felderítés és relay
  "hello",
  "get_state",
  "ping",
  "subscribe",
  "get_bt_info",
  "engine_quit",
  "discover",
  "discover_streamers",
  "streamer_select",
  "video_host",
  "video_event",
  "video_set",
  "video_list",
  "targets",
  "target_pair",
  "target_forget",
  // 2.2 Távvezérlés, párosítás és headless claim
  "get_remote",
  "set_remote",
  "remote_new_code",
  "remote_set_admin",
  "remote_revoke",
  "pair_approve",
  "unpair_self",
  "claim_submit",
  // 2.3 DSP-lánc, EQ, profilok, IR és zónák
  "set_edit_zone",
  "set_preamp",
  ...MODULE_NAMES.map((m) => `set_module_${m}`),
  "set_eq",
  "get_eq_response",
  "set_eq_mode",
  "set_decramp",
  "set_max_quality", // KIVEZETVE (Hangminőség M1) — a motor és a gui5 már nem használja, de a ws-protokoll.md tartalmazza
  "set_quality_tier",
  "undo_quality_tier",
  "set_live_cap_mode",
  "set_live_cap_app",
  "set_eq_compare",
  "set_conv_compare",
  "set_bass_compare",
  "set_harmonics_compare",
  "set_harmonics",
  "get_harmonics_model",
  "set_compressor_compare",
  "set_compressor",
  "set_mono_compare",
  "set_loudness_compare",
  "set_stereo_compare",
  "set_crossfeed",
  "set_convolver",
  "clear_ir",
  "ir_select",
  "ir_delete",
  "set_limiter",
  "set_loudness",
  "set_bass",
  "set_stereo",
  "set_mono",
  "set_phase_smooth",
  "set_autogain",
  "set_outstage",
  "set_magic",
  "save_presets",
  // A9: láncos profil betöltése a motorban (caps "profile_chain"; jóváhagyva 2026-12-25, válasz: profile_loaded)
  "load_profile",
  "get_auto_profile_config",
  "set_auto_profile_config",
  // 2.4 Kimenetek, több kimenet, hangbeállítások, nyelv, visszaállítás, frissítés, hibajelentés
  "set_output_sink",
  "set_volume",
  "get_audio_opts",
  "set_audio_opts",
  "get_multiout",
  "set_multiout",
  "set_way_eq",
  "set_language",
  "restore_choice",
  "restore_mode",
  "update_install",
  "open_url",
  "error_log",
  "error_report_preview",
  "error_report_send",
  "error_report_save",
  "error_report_dismiss_previous",
  // Túlterhelés-javaslat 3b/4 (elfogadva 2026-12-13, terv 9.2 c)
  "load_advisor_apply",
  "load_advisor_undo",
  "load_advisor_snooze",
  "live_upsample_retry",
  // 2.5 Szobakorrekció / akusztikai mérés
  "list_audio_devices",
  "start_level_check",
  "stop_level_check",
  "start_measurement",
  "stop_measurement",
  "measurement_recompute",
  "measurement_delete_point",
  "measurement_clear_points",
  "measurement_archive_list",
  "measurement_archive_save",
  "measurement_archive_open",
  "measurement_archive_rename",
  "measurement_archive_delete",
  "measurement_archive_curve",
  // R3a: a measurement_ir_save / measurement_ir_get opcionális "variant": "min_phase" mezője (új típus nincs)
  "measurement_ir_save",
  "measurement_ir_get",
  // G4-1: a ténylegesen szóló szűrő görbéjének kérése (caps "ir_curve"; egyeztetve 2026-12-24, válasz: ir_curve)
  "ir_curve_get",
  "measurement_response_get",
  // R3a: új kind-ok (phase, group_delay, min_phase, excess, fdw) és mezők (window_ms, cycles); caps "room_phase"
  "analysis_request",
  "apply_measurement",
  // K2: telefonos mérőmikrofon (útvonal-próba) és a motoroldali kalibrációtár (caps "remote_mic", "mic_cal_store")
  "start_mic_path_test",
  "mic_cal_list",
  "mic_cal_put",
  "mic_cal_get",
  "mic_cal_bind",
  "mic_cal_rename",
  "mic_cal_delete",
  // 2.6 Lejátszó, Zenetár, Sor, Listák, Rádió és Telefonos átvitel
  "media",
  // Kis kijelző (Pi) bejelentkezése és gépváltása (caps "pi_display"; jóváhagyva 2026-12-25)
  "set_display",
  "get_media_art",
  // Dalszöveg: a status.media.lyrics azonosítójához (jóváhagyva 2026-12-26, válasz: media_lyrics)
  "get_media_lyrics",
  "player_open",
  "player_stop",
  "library",
  "library_info",
  "library_set_roots",
  "library_browse",
  "library_rescan",
  "library_albums",
  "library_album",
  "library_folder",
  "library_films",
  "library_films_watched",
  // Filmek a Zenetárban: a kis képhez az útvonal, csak a saját ablaknak (jóváhagyva 2026-12-28)
  "video_paths",
  "loop_set",
  "stop_after",
  "marks_get",
  "mark_add",
  "mark_rename",
  "mark_remove",
  "library_art",
  "library_play",
  "queue_get",
  "queue_play",
  "queue_load",
  "queue_set",
  "queue_jump",
  "queue_add",
  "queue_remove",
  "queue_move",
  "queue_clear",
  "queue_repeat",
  "queue_shuffle",
  "playlist_list",
  "playlist_get",
  "playlist_create",
  "playlist_update",
  "playlist_rename",
  "playlist_delete",
  "playlist_add",
  "playlist_remove",
  "playlist_move",
  "playlist_undo",
  "radio_list",
  "radio_play",
  "radio_stop",
  "radio_search",
  "radio_try",
  "radio_catalog",
  "radio_add",
  "radio_update",
  "radio_remove",
  "radio_move",
  "phone_track_offer",
  "phone_track_import",
]);

function findProtocolDoc(): string | null {
  const candidates = [
    path.resolve(GUI5_ROOT, "../_eszkozok/ui5/ws-protokoll.md"),
    path.resolve(GUI5_ROOT, "../../_eszkozok/ui5/ws-protokoll.md"),
  ];
  for (const p of candidates) {
    if (fs.existsSync(p)) return p;
  }
  return null;
}

/**
 * A ws-protokoll.md `## 2. Kliens → Motor üzenetek` szakaszának összes táblázatsorából
 * kinyeri az engedélyezett `type` értékeket.
 */
function parseAllowedClientTypesFromDoc(mdText: string): Set<string> {
  const start = mdText.indexOf("## 2. Kliens");
  const end = mdText.indexOf("## 3. Bináris");
  if (start < 0 || end < 0 || end <= start) {
    throw new Error("Nem található a 2. fejezet a ws-protokoll.md fájlban");
  }
  const sec = mdText.slice(start, end);
  const allowed = new Set<string>();

  for (const line of sec.split(/\r?\n/)) {
    if (!line.startsWith("|")) continue;
    const cols = line.split("|").map((c) => c.trim());
    const firstCol = cols[1] ?? "";
    if (!firstCol || firstCol === "`type`" || firstCol.startsWith("---")) continue;

    // Egy cellában több alias is lehet (pl. `queue_play` / `queue_load` / `queue_set`)
    const matches = firstCol.matchAll(/`([^`]+)`/g);
    for (const m of matches) {
      const token = m[1]!.trim();
      if (token === "set_module_<mod>") {
        for (const mod of MODULE_NAMES) allowed.add(`set_module_${mod}`);
      } else if (/^[a-z][a-z0-9_]*$/.test(token)) {
        allowed.add(token);
      }
    }
  }
  return allowed;
}

function collectSourceFiles(dir: string): string[] {
  const out: string[] = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      out.push(...collectSourceFiles(full));
    } else if (
      /\.(ts|tsx)$/.test(entry.name) &&
      !/\.test\.(ts|tsx)$/.test(entry.name)
    ) {
      out.push(full);
    }
  }
  return out;
}

interface FoundOutboundType {
  file: string;
  type: string;
}

/**
 * Kigyűjti a forrásfájlból az összes kimenő WS üzenettípust:
 * - `sendEngineMessage({ ... type: "..." ... })`
 * - `.send({ ... type: "..." ... })`
 * - `type: \`set_module_${...}\`` (ellenőrizve, hogy a modulhalmaz zárt)
 * - A `protocol.ts` `ClientMessage` típusunió összes `type: "..."` tagja
 */
function extractOutboundTypes(relFile: string, code: string): FoundOutboundType[] {
  const seen = new Set<string>();
  const found: FoundOutboundType[] = [];
  const add = (type: string) => {
    const key = `${relFile}::${type}`;
    if (!seen.has(key)) {
      seen.add(key);
      found.push({ file: relFile, type });
    }
  };

  // A protocol.ts-ben csak a kimenő ClientMessage uniót vizsgáljuk (a ServerMessage bejövő típusait nem)
  let scanCode = code;
  if (relFile === "src/ws/protocol.ts") {
    const idx = code.indexOf("export type ClientMessage");
    scanCode = idx >= 0 ? code.slice(idx) : "";
    for (const m of scanCode.matchAll(/\btype\s*:\s*["']([^"']+)["']/g)) {
      add(m[1]!);
    }
    return found;
  }

  // 1. sendEngineMessage({ ... }) és .send({ ... }) hívásokban szereplő type literálok
  const callRegex = /(?:sendEngineMessage|\.\s*send)\s*\(\s*\{([\s\S]*?)\}\s*(?:as\s+[^)]+)?\)/g;
  for (const m of scanCode.matchAll(callRegex)) {
    const body = m[1] ?? "";
    const strMatch = body.match(/\btype\s*:\s*["']([^"']+)["']/);
    if (strMatch) {
      add(strMatch[1]!);
      continue;
    }
    const tplMatch = body.match(/\btype\s*:\s*`set_module_\$\{[^}]+\}`/);
    if (tplMatch) {
      for (const mod of MODULE_NAMES) {
        add(`set_module_${mod}`);
      }
    }
  }

  // 2. Külön összerakott kimenő payload objektumok (pl. sendEqNow: type: "set_eq")
  const namedPayloadRegex =
    /\btype\s*:\s*["'](set_[a-z0-9_]+|get_[a-z0-9_]+|ir_(?:select|delete)|save_presets|clear_ir|media|hello|targets|player_[a-z0-9_]+)["']/g;
  for (const m of scanCode.matchAll(namedPayloadRegex)) {
    add(m[1]!);
  }

  // 3. A/B összehasonlító táblázat string értékei (pl. eq: "set_eq_compare")
  const compareMapRegex = /:\s*["'](set_[a-z0-9_]+_compare)["']/g;
  for (const m of scanCode.matchAll(compareMapRegex)) {
    add(m[1]!);
  }

  return found;
}

function validateAgainstAllowlist(
  found: readonly FoundOutboundType[],
  allowed: ReadonlySet<string>
): FoundOutboundType[] {
  return found.filter((item) => !allowed.has(item.type));
}

describe("WS-protokoll védőháló (gui5/src -> ws-protokoll.md)", () => {
  it("a gui5/src összes elküldött üzenettípusa szerepel a ws-protokoll.md listájában", () => {
    const docPath = findProtocolDoc();
    const allowed = docPath
      ? parseAllowedClientTypesFromDoc(fs.readFileSync(docPath, "utf8"))
      : PROTOCOL_CLIENT_TYPES_MIRROR;

    // Ha a ws-protokoll.md elérhető, a tükörlistának is pontosan egyeznie kell vele
    if (docPath) {
      expect([...allowed].sort()).toEqual([...PROTOCOL_CLIENT_TYPES_MIRROR].sort());
    }

    const files = collectSourceFiles(SRC_DIR);
    const allFound: FoundOutboundType[] = [];

    for (const f of files) {
      const rel = path.relative(GUI5_ROOT, f).replace(/\\/g, "/");
      const content = fs.readFileSync(f, "utf8");
      allFound.push(...extractOutboundTypes(rel, content));
    }

    // Legalább a fő üzenettípusok megtalálása (ne legyen üres/hamis zöld)
    const foundTypes = new Set(allFound.map((x) => x.type));
    expect(foundTypes.has("hello")).toBe(true);
    expect(foundTypes.has("set_eq")).toBe(true);
    expect(foundTypes.has("media")).toBe(true);
    expect(foundTypes.has("save_presets")).toBe(true);
    expect(foundTypes.has("set_way_eq")).toBe(true);

    // Egyetlen ismeretlen üzenettípus sem engedélyezett
    const unknown = validateAgainstAllowlist(allFound, allowed);
    expect(unknown, `Ismeretlen WS üzenettípusok a gui5/src-ben: ${JSON.stringify(unknown)}`).toEqual([]);
  });

  it("ismeretlen üzenettípus (pl. player_cmd) esetén a védőháló elbukik", () => {
    const bad = extractOutboundTypes(
      "fake.tsx",
      `sendEngineMessage({ type: "player_cmd", cmd: "play" });`
    );
    const unknown = validateAgainstAllowlist(bad, PROTOCOL_CLIENT_TYPES_MIRROR);
    expect(unknown).toEqual([{ file: "fake.tsx", type: "player_cmd" }]);
  });
});
