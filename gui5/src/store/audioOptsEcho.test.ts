/**
 * T1: gyors egymás utáni hangopció-módosításnál egy korábbi kérés válasza nem írja felül a frissebb kattintást, és a régi
 * érték nem megy vissza a motornak (a gui5_audio_live „ébren tartás” lépése ezért akadt el néha).
 */
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage } from "@/ws/protocol";

const { sent, line } = vi.hoisted(() => ({ sent: [] as ClientMessage[], line: { online: true } }));
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    if (line.online) sent.push(msg);
    return line.online;
  },
}));

import { forgetAudioOptsRequests, useSystemStore } from "./systemStore";

afterEach(() => vi.useRealTimers());

describe("T1: a gyors egymás utáni hangopció-módosítás nem vész el", () => {
  type Opts = Record<string, unknown>;
  const sys = () => useSystemStore.getState();
  const requests = () => sent.filter((m) => m.type === "set_audio_opts").map((m) => (m as { opts: Opts }).opts);
  /** A motor szabálya (ws_bridge.hpp): a kérést beírja, és a teljes, akkori állapotot küldi vissza. */
  const engine: Opts = {};
  let answered = 0;
  const answerNext = () => {
    Object.assign(engine, requests()[answered++]);
    sys().ingestServerMessage({ type: "audio_opts", opts: { ...engine } } as never);
  };
  const engineSays = (opts: Opts) =>
    sys().ingestServerMessage({ type: "audio_opts", opts: { ...Object.assign(engine, opts) } } as never);

  beforeEach(() => {
    sent.length = 0;
    forgetAudioOptsRequests();
    answered = 0;
    for (const k of Object.keys(engine)) delete engine[k];
    engineSays({ buffer: 256, rateMode: "follow", keepAwake: true });
  });

  it("mód váltása, ébren tartás ki, puffer: a korábbi kérés válasza közben a kikapcsolás megmarad és eljut a motorig", () => {
    sys().updateAudioOpts({ rateMode: "system" });
    sys().updateAudioOpts({ keepAwake: false });
    answerNext(); // a módváltás válasza: ebben az ébren tartás még be van kapcsolva
    expect(engine.keepAwake).toBe(true);
    expect(sys().audioOpts.keepAwake).toBe(false);
    sys().updateAudioOpts({ buffer: 0 });
    expect(requests()[2]!.keepAwake).toBe(false);
    answerNext();
    answerNext();
    expect(engine).toMatchObject({ rateMode: "system", keepAwake: false, buffer: 0 });
    expect(sys().audioOpts).toMatchObject({ rateMode: "system", keepAwake: false, buffer: 0 });
  });

  it("a saját kérésre adott válasz már a motor szava: a motor által módosított érték látszik", () => {
    sys().updateAudioOpts({ keepAwake: false });
    engineSays({ keepAwake: true });
    expect(sys().audioOpts.keepAwake).toBe(true);
  });

  it("más mezőket a várakozás alatt is a motor állít", () => {
    sys().updateAudioOpts({ rateMode: "system" });
    sys().updateAudioOpts({ keepAwake: false });
    engineSays({ buffer: 1024 });
    expect(sys().audioOpts).toMatchObject({ buffer: 1024, keepAwake: false });
  });

  it("elutasított, el nem küldött vagy megszakadt kérés után a motor állapota az érvényes", () => {
    sys().updateAudioOpts({ keepAwake: false });
    sys().ingestServerMessage({ type: "error", error: "remote" } as never);
    expect(sent.at(-1)).toEqual({ type: "get_audio_opts" });
    engineSays({});
    expect(sys().audioOpts.keepAwake).toBe(true);

    line.online = false;
    sys().updateAudioOpts({ rateMode: "system" });
    sys().updateAudioOpts({ keepAwake: false });
    line.online = true;
    engineSays({});
    expect(sys().audioOpts).toMatchObject({ rateMode: "follow", keepAwake: true });

    sys().updateAudioOpts({ rateMode: "system" });
    sys().updateAudioOpts({ keepAwake: false });
    forgetAudioOptsRequests(); // a session hívja a kapcsolat megszakadásakor
    engineSays({});
    expect(sys().audioOpts).toMatchObject({ rateMode: "follow", keepAwake: true });
  });

  it("elmaradt válasz nem tartja örökre a helyi értéket", () => {
    vi.useFakeTimers();
    sys().updateAudioOpts({ buffer: 64 });
    sys().updateAudioOpts({ keepAwake: false });
    vi.advanceTimersByTime(6000);
    engineSays({});
    expect(sys().audioOpts.keepAwake).toBe(true);
  });
});
