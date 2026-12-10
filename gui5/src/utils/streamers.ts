import type { StreamerProtocol } from "@/ws/protocol";

export interface StreamerLabel {
  id: "upnp" | "openhome" | "vendor";
  /** Rögzített (nem fordított) felirat, vagy fordítási kulcs. */
  text?: string;
  key?: string;
}

/** Lehet-e rá lejátszani (a motor jelzi protokollonként). */
export function isControllable(protocols: ReadonlyArray<Pick<StreamerProtocol, "controllable">>): boolean {
  return protocols.some((p) => p.controllable);
}

/** A lejátszó legnagyobb közölt PCM-rátája kHz-ben (pl. "192"); ha ismeretlen, null. */
export function sinkMaxKhz(protocols: ReadonlyArray<Pick<StreamerProtocol, "sink">>): string | null {
  const sink = protocols.find((p) => p.sink)?.sink;
  if (!sink?.known || !sink.maxRate || sink.maxRate <= 0 || sink.rateBasis === "none") return null;
  const khz = sink.maxRate / 1000;
  return khz % 1 === 0 ? khz.toFixed(0) : khz.toFixed(1);
}

/**
 * Protokollcímkék a hálózati lejátszók listájához. A felületen név szerint csak a nyílt szabvány szerepel; minden
 * más (a nem ismert is) egyetlen általános címkét kap, a gépi `kind` nem kerül ki.
 */
export function streamerLabels(protocols: ReadonlyArray<Pick<StreamerProtocol, "kind">>): StreamerLabel[] {
  const kinds = protocols.map((p) => String(p.kind));
  const out: StreamerLabel[] = [];
  if (kinds.includes("upnp-renderer")) out.push({ id: "upnp", text: "UPnP/DLNA" });
  if (kinds.includes("openhome")) out.push({ id: "openhome", text: "OpenHome" });
  if (kinds.some((k) => k !== "upnp-renderer" && k !== "openhome")) {
    out.push({ id: "vendor", key: "ao.streamersVendor" });
  }
  return out;
}
