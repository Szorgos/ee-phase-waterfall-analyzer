/**
 * Aqulify 5.0 WebSocket protokoll típusok
 * Forrás: _eszkozok/ui5/ws-protokoll.md (változtatás tilos a motorral való egyeztetés nélkül)
 */

export type ConnectionPhase = "connecting" | "connected" | "disconnected";

export interface TargetInfo {
  id: string;
  name: string;
  host?: string;
  port?: number;
  platform?: string;
  version?: string;
  online?: boolean;
  local?: boolean;
}

export interface EngineStatusMessage {
  type: "status";
  version?: string;
  engine_version?: string;
  sample_rate?: number;
  input_rate?: number;
  output_rate?: number;
  buffer_size?: number;
  cpu_load?: number;
  peak_l?: number;
  peak_r?: number;
  bypass?: boolean;
  active_sink?: string;
  platform?: string;
  [key: string]: unknown;
}

export interface EngineStateMessage {
  type: "state";
  version?: string;
  engine_version?: string;
  app_version?: string;
  platform?: string;
  language?: string;
  master_bypass?: boolean;
  bypass?: boolean;
  sample_rate?: number;
  output_rate?: number;
  [key: string]: unknown;
}

export interface SpectrumMessage {
  type: "spectrum";
  bins?: number[];
  pre?: number[];
  post?: number[];
  [key: string]: unknown;
}

export interface TargetsMessage {
  type: "targets";
  targets?: TargetInfo[];
  active?: string;
  [key: string]: unknown;
}

export interface MultiOutMessage {
  type: "multiout";
  outputs?: unknown[];
  [key: string]: unknown;
}

export interface AudioOptsMessage {
  type: "audio_opts";
  [key: string]: unknown;
}

export interface PlayerStatusMessage {
  type: "player" | "player_status" | "now_playing";
  playing?: boolean;
  paused?: boolean;
  state?: string;
  title?: string;
  artist?: string;
  album?: string;
  duration?: number;
  position?: number;
  volume?: number;
  muted?: boolean;
  [key: string]: unknown;
}

export interface UnknownServerMessage {
  type: string;
  [key: string]: unknown;
}

export type ServerMessage =
  | EngineStatusMessage
  | EngineStateMessage
  | SpectrumMessage
  | TargetsMessage
  | MultiOutMessage
  | AudioOptsMessage
  | PlayerStatusMessage
  | UnknownServerMessage;

// Kliens -> Motor parancsok (2. fázisban használt + alap kézfogás)
export type ClientMessage =
  | {
      type: "hello";
      client: "gui5";
      app_version: string;
      platform: "desktop";
    }
  | { type: "targets" }
  | { type: "get_multiout" }
  | { type: "get_audio_opts" }
  | { type: "set_language"; language: string }
  | { type: "set_bypass"; enabled: boolean }
  | { type: "player_cmd"; cmd: "play" | "pause" | "toggle" | "stop" | "prev" | "next" }
  | { type: "player_seek"; position: number }
  | { type: "player_volume"; volume: number }
  | { type: string; [key: string]: unknown };
