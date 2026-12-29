import type { EngineStatusMessage } from "@/ws/protocol";

/**
 * A Mintavételezés fül állapotsora és „A hang útja” sora a motor `status` üzenetéből (L11).
 *
 * A mezőnevek a motor üzenetéből valók, nem a felület saját elnevezései:
 *   - `upsample`: `active`, `srcRate`, `targetRate`, `actualDacRate`, `resampleWarning`, `reason`, `clippedSamples`
 *     (`src/pipewire_plugin.cpp`, `windows/engine/aether_engine.cpp`, `macos/app/main.mm`);
 *   - `liveUpsample`: `active`, `ownEngine`, `srcRate`, `targetRate`, `actualDacRate`, `latencyMs`, `reason`,
 *     `converter` ("libsoxr" | "fft64" | "fftdd" | "pipewire" | "none"), Windowson `captureMode`, `captureDevice`;
 *   - `path.playerRate`: a beépített lejátszó kimenő rátája (0: nem szól);
 *   - `loadAdvisor.threads`, `loadAdvisor.coreApplied`.
 * A döntési sorrend a régi felületével azonos (`gui_integrated_system.html`: `upsRenderStatus`, `upsRenderChain`).
 */

export type UpsTone = "ok" | "warn" | "plain";

/** Az állapotsor egy sora: fordítási kulcs a változóival és a sor hangsúlya. */
export interface UpsStatusLine {
  id: string;
  tone: UpsTone;
  key: string;
  vars?: Record<string, string | number>;
}

/** „A hang útja” egy sora számokkal; a szöveget a nézet rakja össze a fordítási kulcsokból. */
export interface UpsChainLine {
  kind: "player" | "live";
  /** a forrás rátája */
  src: number;
  /** „szűrő a DAC rátáján”: a köztes ráta (0: nincs) */
  mid: number;
  /** az átalakító kimenete: ezen a rátán fut a DSP-lánc, és erre megy a DAC felé */
  out: number;
  /** a DAC ténylegesen futó rátája (ha a motor nem közli: `out`) */
  dac: number;
  /** az EQ belső túlmintavételezésének tényleges szorzója a lánc rátáján */
  eqFactor: number;
  /** a forrás és az átalakító kimenete: azonos, egész arányú (szinkron), nem egész arányú, vagy nincs jelzés */
  relation: "same" | "sync" | "async" | "none";
}

type UpsampleSource = Pick<EngineStatusMessage, "upsample" | "liveUpsample" | "path" | "loadAdvisor">;

const pos = (v: unknown): number => (typeof v === "number" && Number.isFinite(v) && v > 0 ? v : 0);

export function formatKhz(hz: number): string {
  const k = hz / 1000;
  return `${k % 1 === 0 ? k.toFixed(0) : k.toFixed(1)} kHz`;
}

/** Szinkron-e az átalakítás: felfelé a cél a forrás egész többszöröse, lefelé a forrás a célé (azonos család). */
export function isSyncRate(src: number, dst: number): boolean {
  return src > 0 && dst > 0 && (dst >= src ? dst % src === 0 : src % dst === 0);
}

/** Az arány kiírva: egész számnál „2”, különben két tizedesre, a felület nyelve szerint („2,18”). */
export function rateRatioText(src: number, dst: number, lang: string): string {
  if (!(src > 0)) return "";
  const k = dst / src;
  if (Number.isInteger(k)) return String(k);
  return new Intl.NumberFormat(lang || "en", { maximumFractionDigits: 2 }).format(Math.round(k * 100) / 100);
}

/**
 * Az EQ Decramp tényleges szorzója a lánc rátáján; ugyanaz, mint a motorban
 * (`src/ee_dsp_lsp.cpp`, `Equalizer::decrampFactor`): a beállítás 44,1 kHz-re vonatkozik, magasabb rátán kisebb.
 */
export function decrampFactor(decramp: number, rate: number): number {
  if (!(rate > 0)) return 1;
  const base = [1, 2, 3, 4, 6, 8][decramp] ?? 1;
  const e = Math.ceil(Math.fround(base * Math.fround(44100 / rate)));
  if (e <= 1) return 1;
  if (e === 5 || e === 7) return e + 1;
  return [2, 3, 4, 6, 8].includes(e) ? e : 8;
}

/** A rendszerhang saját motorjának neve a motor `converter` kódjából ("none": 1:1 átengedés). */
export function liveConverterLabel(converter: string | undefined): string {
  if (converter === "none") return "1:1";
  if (converter === "fftdd") return "Aqulify FFT-DD";
  if (converter === "fft64") return "Aqulify FFT64";
  return "libsoxr";
}

/**
 * A rendszerhang-híd a „Legjobb” fokozat Referencia szűrője helyett a Lineárist futtatja-e. A döntés a motoré
 * (`include/live_quality.hpp`, `liveUsesFastFilter`), és új protokollmező nélkül látszik: bekapcsolt rendszerhang-
 * felmintavételezésnél a `state.quality.notImplemented` csak ilyenkor nem tartalmazza a `live_upsample_cap` elemet.
 * Régebbi motor (nincs `quality`, vagy mindig jelzi az elemet) mellett hamis: a felület nem állít semmit.
 */
export function liveUsesLinearFilter(
  opts: { upsampleSystemAudio?: boolean; upsamplePrecision?: number; upsamplePassbandEnd?: number },
  quality: { notImplemented: string[] } | null | undefined
): boolean {
  if (!quality || !opts.upsampleSystemAudio || quality.notImplemented.includes("live_upsample_cap")) return false;
  return opts.upsamplePrecision === 32 && Math.abs((opts.upsamplePassbandEnd ?? 0) - 0.997) < 1e-4;
}

/**
 * Az állapotsor sorai. Ha a motor nem küld `upsample` mezőt, üres (a felület nem állít semmit).
 * `liveLinear`: liveUsesLinearFilter(); ilyenkor a futó rendszerhang-átalakító alá kiírjuk, hogy ott más szűrő fut.
 */
export function upsampleStatusLines(status: UpsampleSource | null | undefined, liveLinear = false): UpsStatusLine[] {
  const u = status?.upsample;
  if (!u) return [];
  const lu = status?.liveUpsample;
  const lines: UpsStatusLine[] = [];
  const src = pos(u.srcRate);
  const tgt = pos(u.targetRate);
  const actual = pos(u.actualDacRate);

  if (u.resampleWarning) {
    lines.push({ id: "warnResample", tone: "warn", key: "ups.statusWarnResample", vars: { actual: formatKhz(actual || 48000) } });
  } else if (u.active && u.reason === "filter_only") {
    lines.push({ id: "filterOnly", tone: "ok", key: "ups.statusFilterOnly", vars: { src: formatKhz(src), mid: formatKhz(src * 2) } });
  } else if (u.active) {
    lines.push({
      id: "active",
      tone: "ok",
      key: "ups.statusActive",
      vars: { src: formatKhz(src), dst: formatKhz(tgt), actual: formatKhz(actual || tgt) },
    });
  } else if (u.reason === "dac_unsupported") {
    lines.push({ id: "unsupported", tone: "warn", key: "ups.statusUnsupported", vars: { src: formatKhz(src) } });
  } else if (u.reason === "dsd") {
    lines.push({ id: "dsd", tone: "plain", key: "ups.statusDsd" });
  } else if (u.reason === "source_rate") {
    lines.push({ id: "highRate", tone: "plain", key: "ups.statusHighRate" });
  } else if (u.reason === "bypass") {
    lines.push({ id: "bypass", tone: "plain", key: "ups.statusBypass" });
  } else if (!lu?.active) {
    lines.push({ id: "off", tone: "plain", key: "ups.statusOff" });
  }

  if (pos(u.clippedSamples) > 0) {
    lines.push({ id: "clipped", tone: "warn", key: "ups.statusClipped", vars: { count: pos(u.clippedSamples) } });
  }

  // Élő út (rendszerhang): saját motor (libsoxr / Aqulify FFT64 / FFT-DD), 1:1 átengedés vagy a PipeWire átalakítója
  if (lu?.active) {
    const lsrc = formatKhz(pos(lu.srcRate));
    const ldst = formatKhz(pos(lu.actualDacRate) || pos(lu.targetRate));
    if (lu.ownEngine) {
      lines.push({
        id: "liveOwn",
        tone: "ok",
        key: "ups.liveOwnActive",
        vars: { src: lsrc, dst: ldst, engine: liveConverterLabel(lu.converter), ms: Math.round(pos(lu.latencyMs)) },
      });
      if (lu.shortPath) lines.push({ id: "liveShort", tone: "plain", key: "sq.path.short" });
      else if (liveLinear && lu.converter !== "none") lines.push({ id: "liveLinear", tone: "plain", key: "ups.liveBestLinear" });
      // Honnan jön a hang (Windows): a kábel keverése után, vagy kizárólagos lejátszótól a forrás saját rátáján
      if (lu.captureMode) {
        const key =
          lu.captureMode === "exclusive" ? "ups.liveSrcExact" : lu.captureMode === "capture" ? "ups.liveSrcShared" : "ups.liveSrcCable";
        lines.push({ id: "liveSrc", tone: "plain", key, vars: { device: lu.captureDevice ?? "", src: lsrc } });
      }
    } else {
      lines.push({ id: "livePw", tone: "ok", key: "ups.liveActive", vars: { src: lsrc, dst: ldst } });
    }
  } else if (lu?.reason === "no_virtual_device") {
    lines.push({ id: "liveNoVirtual", tone: "warn", key: "ups.liveNoVirtual" });
  } else if (lu?.reason === "no_output_device" || lu?.reason === "loop_prevented") {
    lines.push({ id: "liveNoOutput", tone: "warn", key: "ups.liveNoOutput" });
  } else if (lu?.reason === "dac_unsupported") {
    lines.push({ id: "liveUnsupported", tone: "warn", key: "ups.liveUnsupported", vars: { src: formatKhz(pos(lu.srcRate)) } });
  } else if (lu?.reason === "rate_mismatch") {
    // közvetlen mód: a saját motor most nem alakít
    lines.push({ id: "liveDirect", tone: "warn", key: "ups.liveRateMismatch" });
  } else if (lu?.reason === "device_busy") {
    lines.push({ id: "liveBusy", tone: "warn", key: "ups.liveBusy" });
  } else if (lu?.reason === "rate_mode") {
    lines.push({ id: "liveFixed", tone: "plain", key: "ups.liveFixedRate" });
  }

  const la = status?.loadAdvisor;
  if (la && u.active) {
    if (typeof la.threads === "number") lines.push({ id: "threads", tone: "plain", key: "ups.statusThreads", vars: { n: la.threads } });
    if (typeof la.coreApplied === "number" && la.coreApplied >= 0) {
      lines.push({ id: "core", tone: "plain", key: "ups.statusCore", vars: { n: la.coreApplied + 1 } });
    }
  }
  return lines;
}

function chainRelation(src: number, out: number): UpsChainLine["relation"] {
  if (out === src) return "same";
  return isSyncRate(src, out) ? "sync" : "async";
}

/**
 * „A hang útja”: a beépített lejátszó (ha szól) és a rendszerhang (ha a felmintavételezése aktív) egy-egy sora:
 * forrás → [szűrő] → DSP → DAC. Üres, ha most egyik sem szól.
 */
export function upsampleChainLines(status: UpsampleSource | null | undefined, decramp: number): UpsChainLine[] {
  const u = status?.upsample;
  const lu = status?.liveUpsample;
  const playerRate = pos(status?.path?.playerRate);
  const lines: UpsChainLine[] = [];

  if (u && playerRate > 0) {
    const src = pos(u.srcRate) || playerRate;
    const filterOnly = Boolean(u.active && u.reason === "filter_only");
    const out = u.active && !filterOnly && pos(u.targetRate) > 0 ? pos(u.targetRate) : src;
    const mid = filterOnly ? src * 2 : 0;
    lines.push({
      kind: "player",
      src,
      mid,
      out,
      dac: pos(u.actualDacRate) || out,
      eqFactor: decrampFactor(decramp, out),
      // a „szűrő a DAC rátáján” ×2-re megy és vissza: a sor a köztes rátát mutatja, arányt nem ír mellé
      relation: filterOnly ? "none" : chainRelation(src, out),
    });
  }
  if (lu?.active && pos(lu.srcRate) > 0) {
    const src = pos(lu.srcRate);
    const out = pos(lu.actualDacRate) || pos(lu.targetRate) || src;
    lines.push({ kind: "live", src, mid: 0, out, dac: out, eqFactor: decrampFactor(decramp, out), relation: chainRelation(src, out) });
  }
  return lines;
}
