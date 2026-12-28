/**
 * „Másolás az AI-mnak”: a kérdés, a megtalált cikkek és a program állapotának rövid összefoglalója egy szövegben.
 * A program semmit nem küld el: a szöveg a vágólapra kerül, a felhasználó illeszti be oda, ahová akarja.
 *
 * Adatvédelem, két réteg:
 *  1. Az összefoglaló csak ismert mezőkből épül: számból, igen/nemből és rögzített értéklistából (`num`, `pick`). A
 *     motortól jövő szabad szöveg (eszköznév, számcím, fájlnév, profilnév, rádiónév, cím, gépnév…) soha nem kerül bele.
 *  2. A kérdésből – azt a felhasználó írja – `scrubPrivate` kiveszi az útvonalat, fájlnevet, webcímet, hálózati címet,
 *     sorozatszámot és a program által ismert gépneveket. A kész szöveg másolás előtt látszik.
 */
import { isPhaseSmoothOn } from "@/dsp/phaseSmooth";
import { isSubsonicOn } from "@/dsp/subsonic";
import { LANG_LIST, translate, type LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import type { EngineStatusMessage, SinkInfo } from "@/ws/protocol";
import { helpLangOf, makeLabelOf, type HelpArticle, type HelpLang } from "./articles";
import { blocksText } from "./markdown";

/** Ennyi cikk kerül legfeljebb a szövegbe. */
export const AI_MAX_ARTICLES = 3;

export interface HelpState {
  phase: string;
  remoteTarget: boolean;
  version: unknown;
  status: EngineStatusMessage | null;
  modules: Partial<Record<string, unknown>>;
  masterBypass: unknown;
  eqMode: unknown;
  eqBands: ReadonlyArray<{ gain?: unknown }>;
  preamp: unknown;
  quality: { tier?: unknown; live?: { ms?: unknown } } | null;
  irLoaded: boolean;
  multiout: { enabled?: unknown; mode?: unknown; outputs?: readonly unknown[] } | null;
  audio: Record<string, unknown>;
  currentSink: string;
  sinks: readonly SinkInfo[];
  roomPoints: unknown;
}

const T = {
  hu: {
    yes: "igen",
    no: "nem",
    on: "be",
    off: "ki",
    version: "Aqulify-verzió",
    platform: "Rendszer",
    engine: "Motor",
    connected: "fut, kapcsolódva",
    connecting: "kapcsolódás folyamatban",
    disconnected: "nem érhető el",
    remote: "A felület másik gépet vezérel",
    problem: "A motor hibát jelez",
    permission: "hiányzik a rendszer engedélye a hang felvételéhez",
    nosource: "nincs hangforrás",
    device: "a hangeszköz nem használható",
    processing: "Hangfeldolgozás ezen az eszközön",
    idle: "készenlétben, nincs lejátszás",
    output: "Kimenet fajtája",
    rate: "Mintavétel",
    volume: "Hangerő",
    muted: "Némítva",
    playing: "Szól zene",
    bypass: "Az eredeti hang szól (feldolgozás nélkül)",
    modules: "Bekapcsolt modulok",
    none: "egyik sem",
    eq: "EQ",
    bands: "{n} sáv, legnagyobb kiemelés {g} dB, Preamp {p} dB, mód: {m}",
    ir: "Convolver-fájl betöltve",
    limiter: "A Limiter most csökkent",
    quality: "Hangminőség-fokozat",
    latency: "Késés az élő hangnál",
    player: "Lejátszó",
    exclusive: "kizárólagos mód",
    asio: "ASIO",
    dop: "DSD átalakítás nélkül",
    upsample: "Felmintavételezés",
    buffer: "Puffer",
    frames: "minta",
    auto: "automatikus",
    load: "Terhelés",
    underruns: "Akadások a motor számlálója szerint",
    multi: "Több kimenet",
    zones: "zónák",
    crossover: "keresztváltó",
    outputs: "{n} kimenet",
    points: "Szobamérés pontjai",
    removed: "[kihagyva]",
    head: "Segíts az Aqulify nevű program használatában. Az Aqulify hangjavító és zenelejátszó program.",
    rules:
      "A válaszodhoz az alábbi súgórészt és állapotot használd. Ha a válasz nincs benne, mondd meg, és ne találj ki gombot vagy beállítást. Rövid lépésekben, magyarul válaszolj.",
    question: "A KÉRDÉSEM",
    noQuestion: "(Ide írd a kérdésedet.)",
    state: "A PROGRAM MOSTANI ÁLLAPOTA",
    help: "A PROGRAM SÚGÓJÁBÓL",
    noHelp: "(A súgóban nem volt illő cikk.)",
  },
  en: {
    yes: "yes",
    no: "no",
    on: "on",
    off: "off",
    version: "Aqulify version",
    platform: "System",
    engine: "Engine",
    connected: "running, connected",
    connecting: "connecting",
    disconnected: "not reachable",
    remote: "The window controls another computer",
    problem: "The engine reports a problem",
    permission: "the system permission for capturing sound is missing",
    nosource: "no sound source",
    device: "the audio device cannot be used",
    processing: "Sound processing on this device",
    idle: "on standby, nothing is playing",
    output: "Type of output",
    rate: "Sample rate",
    volume: "Volume",
    muted: "Muted",
    playing: "Music is playing",
    bypass: "The original sound is playing (no processing)",
    modules: "Modules switched on",
    none: "none",
    eq: "EQ",
    bands: "{n} bands, largest boost {g} dB, Preamp {p} dB, mode: {m}",
    ir: "Convolver file loaded",
    limiter: "The Limiter is reducing by",
    quality: "Sound quality level",
    latency: "Delay of live sound",
    player: "Player",
    exclusive: "exclusive mode",
    asio: "ASIO",
    dop: "DSD without conversion",
    upsample: "Upsampling",
    buffer: "Buffer",
    frames: "samples",
    auto: "automatic",
    load: "Load",
    underruns: "Dropouts counted by the engine",
    multi: "Multiple outputs",
    zones: "zones",
    crossover: "crossover",
    outputs: "{n} outputs",
    points: "Room measurement points",
    removed: "[removed]",
    head: "Please help me use a program called Aqulify. Aqulify is a sound improvement and music player program.",
    rules:
      "Base your answer on the help text and the state below. If the answer is not there, say so, and do not invent buttons or settings. Answer in short steps, in {language}.",
    question: "MY QUESTION",
    noQuestion: "(Write your question here.)",
    state: "CURRENT STATE OF THE PROGRAM",
    help: "FROM THE PROGRAM'S HELP",
    noHelp: "(No matching help article was found.)",
  },
} as const;

const PLATFORMS: Record<string, string> = { windows: "Windows", macos: "macOS", linux: "Linux" };
const SINK_KINDS: Record<string, string> = { usb: "USB", bluetooth: "Bluetooth", hdmi: "HDMI" };
const EQ_MODES: Record<string, string> = { 0: "IIR", 1: "FIR", 2: "FFT", 3: "SPM" };

/** A modulok sorrendje és felirat-kulcsa (a felület nevei). */
const MODULE_KEYS: ReadonlyArray<[id: string, key: string]> = [
  ["phaseSmooth", "phase.smooth.enable"],
  ["eq", "mod.eq"],
  ["convolver", "mod.convolver"],
  ["loudness", "mod.loudness"],
  ["magic", "mod.magic"],
  ["crossfeed", "mod.crossfeed"],
  ["stereo", "mod.stereo"],
  ["bass", "mod.bass"],
  ["harmonics", "mod.harmonics"],
  ["compressor", "mod.compressor"],
  ["mono", "mod.mono"],
  ["subsonic", "ctl.monoSubsonic"],
  ["autogain", "mod.autogain"],
  ["limiter", "mod.limiter"],
  ["outstage", "os.tab"],
];

/** Csak valódi szám mehet tovább; szöveg (még számnak látszó is) nem. */
const num = (v: unknown): number | null => (typeof v === "number" && Number.isFinite(v) ? v : null);
const fmt = (v: number, digits = 1): string => String(Number(v.toFixed(digits)));

/** Csak a felsorolt értékek valamelyike; ismeretlen érték helyett semmi. */
function pick<V>(map: Record<string, V>, v: unknown): V | null {
  const key = typeof v === "string" || typeof v === "number" ? String(v) : "";
  return Object.hasOwn(map, key) ? map[key]! : null;
}

/** Változó nélküli, csak ismert mezőkből álló sorok a program állapotáról. */
export function stateSummary(s: HelpState, uiLang: LangCode): string[] {
  const lang = helpLangOf(uiLang);
  const t = T[lang];
  const label = (key: string) => translate(uiLang, key);
  const out: string[] = [];
  const line = (name: string, value: string | null) => {
    if (value !== null) out.push(`${name}: ${value}`);
  };
  const yesNo = (v: unknown) => (typeof v === "boolean" ? (v ? t.yes : t.no) : null);
  const st = s.status;

  line(t.version, typeof s.version === "string" && /^\d{1,3}(\.\d{1,3}){1,2}$/.test(s.version) ? s.version : null);
  line(t.platform, pick(PLATFORMS, st?.platform));
  line(t.engine, pick({ connected: t.connected, connecting: t.connecting, disconnected: t.disconnected }, s.phase));
  if (s.remoteTarget) out.push(`${t.remote}: ${t.yes}`);
  // Kapcsolat nélkül a többi érték régi lenne: nem írjuk ki mostani állapotként
  if (s.phase !== "connected") return out;

  line(t.problem, pick({ permission: t.permission, nosource: t.nosource, device: t.device }, st?.problem));
  line(t.processing, st?.dspState === "idle" ? t.idle : yesNo(st?.dspActive));
  const sink = s.sinks.find((x) => x.name === s.currentSink);
  line(t.output, pick(SINK_KINDS, sink?.name === "default" ? sink.devKind : sink?.kind));
  const rate = num(st?.sr);
  line(t.rate, rate ? `${fmt(rate / 1000)} kHz` : null);
  const vol = num(st?.volume?.level);
  line(t.volume, vol === null ? null : `${Math.round(vol * 100)}%`);
  if (st?.volume?.muted === true) out.push(`${t.muted}: ${t.yes}`);
  line(t.playing, yesNo(st?.media?.playing));
  if (s.masterBypass === true) out.push(`${t.bypass}: ${t.yes}`);

  const on = MODULE_KEYS.filter(([id]) => s.modules[id] === true).map(([, key]) => label(key));
  out.push(`${t.modules}: ${on.length > 0 ? on.join(", ") : t.none}`);
  const preamp = num(s.preamp);
  if (s.modules.eq === true && preamp !== null) {
    const boost = Math.max(0, ...s.eqBands.map((b) => num(b.gain) ?? 0));
    out.push(
      `${t.eq}: ${t.bands
        .replace("{n}", String(s.eqBands.length))
        .replace("{g}", fmt(boost))
        .replace("{p}", fmt(preamp))
        .replace("{m}", pick(EQ_MODES, s.eqMode) ?? "?")}`
    );
  }
  if (s.modules.convolver === true) out.push(`${t.ir}: ${s.irLoaded ? t.yes : t.no}`);
  const gr = num(st?.gr);
  if (gr !== null && gr < -0.05) out.push(`${t.limiter}: ${fmt(-gr)} dB`);
  line(
    t.quality,
    pick(
      { low: label("sq.tierLow"), balanced: label("sq.tierBalanced"), best: label("sq.tierBest"), custom: label("sq.badgeCustom") },
      s.quality?.tier
    )
  );
  const live = num(s.quality?.live?.ms);
  line(t.latency, live === null ? null : `${fmt(live)} ms`);

  const player = [
    s.audio.exclusive === true && t.exclusive,
    s.audio.asio === true && t.asio,
    s.audio.dsdDop === true && t.dop,
  ].filter(Boolean);
  if (player.length > 0) out.push(`${t.player}: ${player.join(", ")}`);
  const src = num(st?.upsample?.srcRate);
  const dst = num(st?.upsample?.targetRate);
  if (st?.upsample?.active === true && src && dst) out.push(`${t.upsample}: ${fmt(src / 1000)} → ${fmt(dst / 1000)} kHz`);
  const buffer = num(s.audio.buffer);
  line(t.buffer, buffer === null ? null : buffer > 0 ? `${buffer} ${t.frames}` : t.auto);
  const load = num(st?.path?.loadPct);
  line(t.load, load === null ? null : `${fmt(load, 0)}%`);
  const under = num(st?.loadAdvisor?.underruns);
  line(t.underruns, under ? String(under) : null);
  if (s.multiout?.enabled === true) {
    const mode = pick({ zones: t.zones, crossover: t.crossover }, s.multiout.mode);
    const n = t.outputs.replace("{n}", String(s.multiout.outputs?.length ?? 0));
    out.push(`${t.multi}: ${mode ? `${mode}, ` : ""}${n}`);
  }
  const points = num(s.roomPoints);
  line(t.points, points ? String(points) : null);
  return out;
}

const EXT =
  "flac|mp3|wav|wave|aiff?|m4a|aac|ogg|opus|wma|ape|wv|dsf|dff|iso|cue|m3u8?|pls|irs|txt|csv|cal|frd|json|xml|zip|log|exe|dmg|deb|rpm|apk|sh|jpe?g|png|webp|pdf|docx?";

/** Az útvonalnak nincs biztos vége (a mappanévben szóköz is lehet), ezért a sor vagy az idézőjel végéig tart. */
const PATTERNS: readonly RegExp[] = [
  /(?:[A-Za-z]:[\\/]|\\\\|~\/|file:\/\/)[^\n"'”’»<>|]*/gi,
  /\b[a-z][a-z0-9+.-]*:\/\/[^\s"'”’»<>]+/gi,
  /(?<![\p{L}\p{N}.])\/(?:home|mnt|media|run|users|volumes|srv|opt|var|tmp|root|etc|usr|data|storage)\b[^\n"'”’»<>|]*/giu,
  /[^\s@]+@[^\s@]+\.[^\s@]+/g,
  new RegExp(`["'„“«][^"'”’»\\n]*\\.(?:${EXT})["'”’»]`, "gi"),
  new RegExp(`[^\\s"'„“«]+\\.(?:${EXT})(?![\\p{L}\\p{N}])`, "giu"),
  /\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b/gi,
  /(?<![\w:])(?:[0-9a-f]{0,4}:){2,7}[0-9a-f]{1,4}(?:%\w+)?(?![\w:])/gi,
  /\b\d{1,3}(?:\.\d{1,3}){3}(?::\d{1,5})?\b/g,
  /(?<![\p{L}\p{N}])(?:www\.)?[\p{L}\p{N}-]+(?:\.[\p{L}\p{N}-]+)*\.(?:local|lan|home|internal|localdomain|com|net|org|hu|eu|de|uk|fm|io|tv|info|dev|app)(?::\d{1,5})?(?:\/[^\s"'”’»<>]*)?(?![\p{L}\p{N}])/giu,
  /(?:s\/n|sn|serial(?:\s*(?:number|no\.?))?|sorozatszám\p{L}*|gyári szám\p{L}*)\s*[:#=]?\s*[\p{L}\p{N}-]*\d[\p{L}\p{N}-]*/giu,
  /(?<![\p{L}\p{N}])(?=[A-Z0-9]*\d{3})(?=[A-Z0-9]*[A-Z])[A-Z0-9]{10,}(?![\p{L}\p{N}])/gu,
  /(?<![\p{L}\p{N}.,])\d{3}-?\d{4,}(?![\p{L}\p{N}])/gu,
];

/** Személyes adat eltávolítása szabad szövegből. `names`: a program által ismert gép- és fájlnevek. */
export function scrubPrivate(text: string, names: readonly string[], lang: HelpLang): string {
  const mark = T[lang].removed;
  let out = text;
  for (const p of PATTERNS) out = out.replace(p, mark);
  for (const name of [...names].sort((a, b) => b.length - a.length)) {
    const n = name.trim();
    if (n.length < 3 || /^aqulify$/i.test(n)) continue;
    const esc = n.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
    out = out.replace(new RegExp(`(?<![\\p{L}\\p{N}])${esc}(?![\\p{L}\\p{N}])`, "giu"), mark);
  }
  return out;
}

/** A cikk szövege az AI-nak: a képernyőn látható feliratokkal, formázás nélkül. */
export function articleText(a: HelpArticle, uiLang: LangCode): string {
  const labelOf = makeLabelOf((k) => translate(uiLang, k));
  return `## ${a.title}\n${blocksText(a.blocks, (k, v) => `„${labelOf(k, v)}”`)}`.replace(/\n{3,}/g, "\n\n");
}

export function buildAiText(input: {
  question: string;
  articles: readonly HelpArticle[];
  state: HelpState;
  privateNames: readonly string[];
  uiLang: LangCode;
}): string {
  const lang = helpLangOf(input.uiLang);
  const t = T[lang];
  const language = LANG_LIST.find((l) => l.code === input.uiLang)?.nativeName ?? "English";
  const question = scrubPrivate(input.question.trim(), input.privateNames, lang);
  const articles = input.articles.slice(0, AI_MAX_ARTICLES).map((a) => articleText(a, input.uiLang));
  return [
    `${t.head}\n${t.rules.replace("{language}", language)}`,
    `${t.question}:\n${question || t.noQuestion}`,
    `${t.state}:\n${stateSummary(input.state, input.uiLang).map((l) => `- ${l}`).join("\n")}`,
    `${t.help}:\n${articles.length > 0 ? articles.join("\n\n") : t.noHelp}`,
  ].join("\n\n");
}

/** Pillanatkép a tárakból (csak a másolás ablaka kéri le). */
export function currentHelpState(): HelpState {
  const app = useAppStore.getState();
  const sys = useSystemStore.getState();
  const dsp = useDspStore.getState();
  return {
    phase: app.connectionPhase,
    remoteTarget: app.activeTargetId !== "local",
    version: app.engineVersion ?? __AQULIFY_APP_VERSION__,
    status: sys.lastStatus,
    modules: { ...dsp.modules, subsonic: isSubsonicOn(dsp), phaseSmooth: isPhaseSmoothOn(dsp) },
    masterBypass: app.masterBypass,
    eqMode: dsp.eqMode,
    eqBands: dsp.eqSplit ? [...dsp.bands, ...dsp.bandsR] : dsp.bands,
    preamp: dsp.preamp,
    quality: dsp.quality,
    irLoaded: dsp.ir !== null,
    multiout: dsp.multiout,
    audio: sys.audioOpts,
    currentSink: dsp.currentSink,
    sinks: dsp.outputSinks,
    roomPoints: useToolsStore.getState().room.points.length,
  };
}

/** A program által ismert nevek, amelyeket a kérdésből is ki kell venni: gépek, készülékek, a szóló szám és a betöltött fájl. */
export function currentPrivateNames(): string[] {
  const app = useAppStore.getState();
  const sys = useSystemStore.getState();
  const names: unknown[] = [
    ...app.targets.flatMap((x) => [x.name, x.host]),
    ...sys.discoveredEngines.flatMap((x) => [x.name, x.host]),
    ...sys.streamers.devices.map((x) => x.name),
    ...(sys.remoteState?.devices ?? []).map((x) => x.name),
    sys.pairRequest?.name,
    sys.audioOpts.netRecvName,
    sys.audioOpts.upnpName,
    sys.upnpState?.name,
    sys.lastStatus?.media?.title,
    sys.lastStatus?.radio?.station,
    useDspStore.getState().ir?.name,
  ];
  return names.filter((n): n is string => typeof n === "string" && n.trim() !== "");
}
