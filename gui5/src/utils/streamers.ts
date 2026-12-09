import type { StreamerProtocol } from "@/ws/protocol";

export interface StreamerLabel {
  id: "upnp" | "openhome" | "vendor";
  /** Rögzített (nem fordított) felirat, vagy fordítási kulcs. */
  text?: string;
  key?: string;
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
