/**
 * Élő sorok a hibakereső cikkek tetején. Csak abból készülnek, amit a program biztosan tud (a motor utolsó állapotjelzése
 * és a felület tárai); hiányzó vagy ismeretlen értékről nincs sor. Eszköznév, számcím és más szabad szöveg nem kerül bele.
 */
import type { SinkInfo, EngineStatusMessage } from "@/ws/protocol";
import { isV2SuggestionOrInfo } from "@/utils/loadAdvisor";
import { isOutputBluetooth } from "@/utils/sinkUtils";

export interface LiveHelpState {
  phase: string;
  remoteTarget: boolean;
  status: EngineStatusMessage | null;
  /** A zene hálózati lejátszóra megy, nem erre a gépre */
  streaming: boolean;
  bypass: boolean;
  currentSink: string;
  sinks: SinkInfo[];
  liveMs: unknown;
}

export interface LiveLine {
  key: string;
  vars?: Record<string, number>;
}

const num = (v: unknown): number | null => (typeof v === "number" && Number.isFinite(v) ? v : null);
const isActive = (v: unknown): boolean =>
  v === true || (typeof v === "object" && v !== null && (v as { active?: unknown }).active === true);

type Check = (s: LiveHelpState, st: EngineStatusMessage) => LiveLine | null;
const when = (yes: boolean, key: string, vars?: Record<string, number>): LiveLine | null => (yes ? { key, vars } : null);

const streaming: Check = (s) => when(s.streaming, "help.now.streaming");
const bluetooth: Check = (s) => when(!s.streaming && isOutputBluetooth(s.currentSink, s.sinks), "help.now.bluetooth");
const exclusive: Check = (_s, st) => when(isActive(st.path?.exclusive), "help.now.exclusive");
const bypass: Check = (s) => when(s.bypass, "help.now.bypass");

const CHECKS: Record<string, readonly Check[]> = {
  "nem-szol-semmi": [
    (_s, st) => when(st.problem === "permission", "help.now.permission"),
    (_s, st) => when(st.problem === "nosource", "help.now.nosource"),
    (_s, st) => when(st.problem === "device", "help.now.device"),
    streaming,
    // Hálózati lejátszónál a gép saját hangereje nem számít
    (s, st) => when(!s.streaming && st.volume?.muted === true, "help.now.muted"),
    (s, st) => when(!s.streaming && st.volume?.muted !== true && num(st.volume?.level) === 0, "help.now.volumeZero"),
    exclusive,
    (_s, st) => when(st.dspState === "idle", "help.now.idle"),
  ],
  "torz-vagy-recseg": [
    (_s, st) => when(isV2SuggestionOrInfo(st.loadAdvisor) && st.loadAdvisor?.phase === "overload", "help.now.overload"),
    (_s, st) =>
      when(isV2SuggestionOrInfo(st.loadAdvisor) && st.loadAdvisor?.phase === "watch" && st.loadAdvisor.where === "system", "la2.systemText"),
    (_s, st) =>
      when(isV2SuggestionOrInfo(st.loadAdvisor) && st.loadAdvisor?.phase === "watch" && st.loadAdvisor.where === "io", "la2.ioText"),
    (_s, st) => when(Boolean(st.liveUpsample?.safetyOff), "la2.safetyText"),
    (_s, st) => {
      const gr = num(st.gr);
      return when(gr !== null && gr <= -1, "help.now.limiter", { db: Math.round(-(gr ?? 0)) });
    },
    (_s, st) => when(isActive(st.path?.dop), "help.now.dsd"),
    bluetooth,
  ],
  "video-kesik": [
    (s) => {
      const ms = num(s.liveMs);
      return when(!s.streaming && ms !== null && ms >= 1, "help.now.liveMs", { ms: Math.round(ms ?? 0) });
    },
    streaming,
    bluetooth,
  ],
  "mashogy-szol": [streaming, bypass, exclusive, bluetooth],
};

/** A cikkhez most elmondható sorok; üres, ha nincs mit mondani vagy a cikk nem hibakereső. */
export function liveHelpLines(articleId: string, s: LiveHelpState): LiveLine[] {
  const checks = Object.hasOwn(CHECKS, articleId) ? CHECKS[articleId]! : null;
  if (!checks) return [];
  // Kapcsolat nélkül minden más érték régi lenne; kapcsolódás közben még nem tudjuk, van-e motor
  if (s.phase === "disconnected") return [{ key: "help.now.offline" }];
  if (s.phase !== "connected") return [];
  const lines = s.status ? checks.map((c) => c(s, s.status!)).filter((l): l is LiveLine => l !== null) : [];
  return lines.length > 0 && s.remoteTarget ? [{ key: "help.now.remote" }, ...lines] : lines;
}
