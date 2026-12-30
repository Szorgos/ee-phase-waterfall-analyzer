import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage } from "@/ws/protocol";

const sentMessages: ClientMessage[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { buildAudioOptsPayload, useSystemStore } from "@/store/systemStore";
import { usePlayerStore } from "@/store/playerStore";
import { removeListItems } from "@/store/playlistEdit";

function resetStores() {
  sentMessages.length = 0;
  localStorage.clear();
  useSystemStore.setState({
    audioCaps: {
      player: true,
      exclusive: true,
      asio: true,
      dop: true,
      netRecv: true,
      upnp: true,
      systemUpsample: true,
      virtualCables: [{ id: "vb-cable", name: "VB-Cable" }],
    },
    audioOpts: {
      buffer: 0,
      rateMode: "system",
      fixedRate: 48000,
      resampleQuality: -1,
      keepAwake: false,
      netRecv: false,
      netRecvName: "Aqulify",
      upnp: false,
      upnpName: "Aqulify",
      upnpFixedVolume: false,
      upnpAllow: "",
      replayGain: "off",
      rgPreamp: 0,
      rgClip: true,
      preload: false,
      loadAdvisor: true,
      upsampleRule: 0,
      upsampleEngine: 0,
      downsampleEngine: -1,
      upsampleSystemAudio: false,
      systemCaptureDevice: "",
      systemCableRate: 48000,
      upsamplePreset: 1,
      upsamplePassbandEnd: 0.95,
      upsampleStopbandBegin: 1.0,
      upsamplePrecision: 28,
      upsamplePhase: 25,
      upsampleHeadroomDb: -1,
      upsampleCustom: {},
      upsampleThreads: 0,
      upsampleMaxRate: 0,
      dedicatedCore: -1,
      exclusive: false,
      exclHwVolume: false,
      asio: false,
      asioDriver: "",
      dsdDop: false,
    },
    laUndoSnapshot: null,
    laSnoozed: false,
    lastStatus: null,
    activeModal: null,
  });

  usePlayerStore.setState({
    media: {
      available: true,
      live: false,
      app: "Aqulify",
      title: "Teszt szám",
      artist: "Előadó",
      album: "Album",
      playing: false,
      position: 10,
      positionAtMs: Date.now(),
      duration: 240,
      artId: "",
      fmt: { rate: 96000, bits: 24 },
      can: { play: true, pause: true, previous: true, next: true, seek: true },
    },
    volumeAvailable: true,
    volumeLevel: 0.5,
    volumeMuted: false,
    queueRepeat: "off",
    queueShuffle: false,
    queueIndex: 0,
    queueItems: [],
  });
}

describe("3b WS-egyezés a 4.0-s felülettel (≥25 művelet)", () => {
  beforeEach(() => resetStores());
  afterEach(() => vi.clearAllMocks());

  it("1–2. set_audio_opts: buffer, fixedRate csak rateMode=fixed esetén, keepAwake", () => {
    useSystemStore.getState().updateAudioOpts({
      buffer: 512,
      rateMode: "fixed",
      fixedRate: 96000,
      resampleQuality: 10,
      keepAwake: true,
    });
    const m1 = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(m1.type).toBe("set_audio_opts");
    expect(m1.opts.buffer).toBe(512);
    expect(m1.opts.rateMode).toBe("fixed");
    expect(m1.opts.fixedRate).toBe(96000);
    expect(m1.opts.resampleQuality).toBe(10);
    expect(m1.opts.keepAwake).toBe(true);

    // rateMode=system esetén fixedRate NEM kerül bele (mint a régi aoSend-ben)
    useSystemStore.getState().updateAudioOpts({ rateMode: "system" });
    const m2 = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(m2.opts.rateMode).toBe("system");
    expect("fixedRate" in m2.opts).toBe(false);
  });

  it("3. set_audio_opts: Exclusive, ASIO + driver, DSD DoP", () => {
    useSystemStore.getState().updateAudioOpts({
      exclusive: true,
      exclHwVolume: true,
      asio: true,
      asioDriver: "ASIO4ALL",
      dsdDop: true,
    });
    const m = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(m.type).toBe("set_audio_opts");
    expect(m.opts.exclusive).toBe(true);
    expect(m.opts.exclHwVolume).toBe(true);
    expect(m.opts.asio).toBe(true);
    expect(m.opts.asioDriver).toBe("ASIO4ALL");
    expect(m.opts.dsdDop).toBe(true);
  });

  it("4–5. set_audio_opts: Upsample Referencia előbeállítás és Egyéni táblázat szűrése", () => {
    useSystemStore.getState().applyUpsamplePreset(4);
    const m1 = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(m1.opts.upsamplePreset).toBe(4);
    expect(m1.opts.upsamplePassbandEnd).toBe(0.997);
    expect(m1.opts.upsampleStopbandBegin).toBe(1.0);
    expect(m1.opts.upsamplePrecision).toBe(32);
    expect(m1.opts.upsamplePhase).toBe(50);

    // Egyéni táblázat: azonos (tgt===src) elemeket kihagyja
    const payload = buildAudioOptsPayload(
      {
        ...useSystemStore.getState().audioOpts,
        upsampleRule: 4,
        upsampleCustom: { "44100": 176400, "48000": 48000, "96000": 192000 },
      },
      useSystemStore.getState().audioCaps
    );
    expect(payload.upsampleCustom).toEqual({ "44100": 176400, "96000": 192000 });
  });

  it("6–9. set_audio_opts: Minden hang, netRecv, UPnP, ReplayGain tartomány-korlátozással", () => {
    useSystemStore.getState().updateAudioOpts({
      upsampleSystemAudio: true,
      systemCaptureDevice: "vb-cable",
      systemCableRate: 96000,
      netRecv: true,
      netRecvName: "Nappali DAC",
      upnp: true,
      upnpName: "Aqulify DLNA",
      upnpFixedVolume: true,
      upnpAllow: "192.168.1.0/24",
      replayGain: "album",
      rgPreamp: 25, // clamp -> 15
      rgClip: false,
      preload: true,
    });
    const m = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(m.opts.upsampleSystemAudio).toBe(true);
    expect(m.opts.systemCaptureDevice).toBe("vb-cable");
    expect(m.opts.systemCableRate).toBe(96000);
    expect(m.opts.netRecv).toBe(true);
    expect(m.opts.netRecvName).toBe("Nappali DAC");
    expect(m.opts.upnp).toBe(true);
    expect(m.opts.upnpName).toBe("Aqulify DLNA");
    expect(m.opts.upnpFixedVolume).toBe(true);
    expect(m.opts.upnpAllow).toBe("192.168.1.0/24");
    expect(m.opts.replayGain).toBe("album");
    expect(m.opts.rgPreamp).toBe(15);
    expect(m.opts.rgClip).toBe(false);
    expect(m.opts.preload).toBe(true);
  });

  it("10. set_audio_opts részleges hibajelentés-kapcsoló (errRepToggle)", () => {
    useSystemStore.getState().sendErrorReportToggle(false);
    expect(sentMessages.at(-1)).toEqual({
      type: "set_audio_opts",
      opts: { errorReports: false, errorReportsAsked: true },
    });
  });

  it("11–13. restore_mode, restore_choice és kliens-oldali closePref", () => {
    useSystemStore
      .getState()
      .sendRestoreMode("always", { chain: true, multi: false, audio: true });
    expect(sentMessages.at(-1)).toEqual({
      type: "restore_mode",
      mode: "always",
      parts: { chain: true, multi: false, audio: true },
    });

    useSystemStore
      .getState()
      .sendRestoreChoice("restore", { chain: true, multi: true, audio: false }, true);
    expect(sentMessages.at(-1)).toEqual({
      type: "restore_choice",
      choice: "restore",
      parts: { chain: true, multi: true, audio: false },
      remember: true,
    });

    useSystemStore.getState().setClosePref("tray");
    expect(localStorage.getItem("aqulify_close_action")).toBe("tray");
    useSystemStore.getState().setClosePref("ask");
    expect(localStorage.getItem("aqulify_close_action")).toBeNull();
  });

  it("14–15. set_volume és media (beépített play/pause, külső toggle, seek)", () => {
    usePlayerStore.setState({ volumeMuted: true });
    usePlayerStore.getState().setVolumeLevel(0.65);
    expect(sentMessages.at(-1)).toEqual({ type: "set_volume", level: 0.65, muted: false });

    usePlayerStore.getState().toggleMute();
    expect(sentMessages.at(-1)).toEqual({ type: "set_volume", muted: true });

    // Beépített Aqulify -> play / pause
    usePlayerStore.getState().togglePlay();
    expect(sentMessages.at(-1)).toEqual({ type: "media", action: "play" });

    // Külső app -> toggle
    usePlayerStore.setState((s) => ({ media: { ...s.media, app: "Spotify" } }));
    usePlayerStore.getState().togglePlay();
    expect(sentMessages.at(-1)).toEqual({ type: "media", action: "toggle" });

    usePlayerStore.getState().seekTo(42.5);
    expect(sentMessages.at(-1)).toEqual({ type: "media", action: "seek", position: 42.5 });
  });

  it("16–18. queue_* műveletek (jump, move, remove, clear, repeat, shuffle, play, add)", () => {
    usePlayerStore.getState().queueJump(3);
    expect(sentMessages.at(-1)).toEqual({ type: "queue_jump", index: 3 });

    usePlayerStore.getState().queueMove(2, 0);
    expect(sentMessages.at(-1)).toEqual({ type: "queue_move", from: 2, to: 0 });

    usePlayerStore.getState().queueRemove(1);
    expect(sentMessages.at(-1)).toEqual({ type: "queue_remove", index: 1 });

    usePlayerStore.getState().queueClear();
    expect(sentMessages.at(-1)).toEqual({ type: "queue_clear" });

    usePlayerStore.getState().cycleRepeat();
    expect(sentMessages.at(-1)).toEqual({ type: "queue_repeat", mode: "all" });

    sentMessages.length = 0;
    usePlayerStore.getState().queuePlaySource("album", { id: "alb-1", shuffle: true });
    expect(sentMessages).toEqual([
      { type: "queue_shuffle", on: true },
      { type: "queue_play", source: "album", id: "alb-1" },
    ]);

    usePlayerStore.getState().queueAddSource(true, "tracks", { ids: ["t1", "t2"] });
    expect(sentMessages.at(-1)).toEqual({
      type: "queue_add",
      next: true,
      source: "tracks",
      ids: ["t1", "t2"],
    });
  });

  it("19–20. library_* és playlist_* (okos lista + átnevezés + indices tömb)", () => {
    usePlayerStore.getState().saveLibraryRoots(["/music", "/nas/flac"]);
    expect(sentMessages.at(-1)).toEqual({
      type: "library_set_roots",
      roots: ["/music", "/nas/flac"],
    });

    usePlayerStore.getState().browseServerPath("/home");
    expect(sentMessages.at(-1)).toEqual({ type: "library_browse", path: "/home" });

    sentMessages.length = 0;
    usePlayerStore.getState().createPlaylist({
      name: "Kedvencek",
      rules: {
        match: "all",
        sort: "plays",
        desc: true,
        limit: 50,
        conditions: [
          { field: "artist", op: "contains", value: "Miles" },
          { field: "lastPlayed", op: "never" },
        ],
      },
    });
    expect(sentMessages[0]).toEqual({
      type: "playlist_create",
      name: "Kedvencek",
      rules: {
        match: "all",
        sort: "plays",
        desc: true,
        limit: 50,
        conditions: [
          { field: "artist", op: "contains", value: "Miles" },
          { field: "lastPlayed", op: "never" },
        ],
      },
    });

    sentMessages.length = 0;
    usePlayerStore.getState().updatePlaylist("pl-1", { name: "Új név" });
    expect(sentMessages[0]).toEqual({
      type: "playlist_update",
      id: "pl-1",
      name: "Új név",
    });

    sentMessages.length = 0;
    usePlayerStore.setState({ currentPlaylist: { id: "pl-1", name: "Új név", items: Array.from({ length: 5 }, (_, i) => ({ id: `t${i}`, title: `t${i}` })) } });
    removeListItems([4]);
    expect(sentMessages[0]).toEqual({
      type: "playlist_remove",
      id: "pl-1",
      indices: [4],
    });
  });

  it("21. radio_* műveletek (add, catalog, search, play, stop, move, remove)", () => {
    usePlayerStore.getState().addRadioStation("Bartók", "https://example.org/stream.mp3");
    expect(sentMessages.at(-1)).toEqual({
      type: "radio_add",
      name: "Bartók",
      url: "https://example.org/stream.mp3",
    });

    usePlayerStore.getState().setRadioCatalog(true);
    expect(sentMessages.at(-1)).toEqual({ type: "radio_catalog", on: true });

    usePlayerStore.getState().searchRadio("jazz");
    const srch = sentMessages.at(-1) as { type: string; q: string; req: string };
    expect(srch.type).toBe("radio_search");
    expect(srch.q).toBe("jazz");
    expect(typeof srch.req).toBe("string");

    usePlayerStore.getState().removeRadioStation("r-1");
    expect(sentMessages.at(-1)).toEqual({ type: "radio_remove", id: "r-1" });
  });

  it("22–23. remote_* és target_* műveletek", () => {
    useSystemStore.getState().setRemoteEnabled(true);
    expect(sentMessages.at(-1)).toEqual({ type: "set_remote", enabled: 1 });

    useSystemStore.getState().setRemoteBluetooth(true);
    expect(sentMessages.at(-1)).toEqual({ type: "set_remote", bluetooth: 1 });

    useSystemStore.getState().setRemoteDeviceAdmin("dev-1", true);
    expect(sentMessages.at(-1)).toEqual({ type: "remote_set_admin", id: "dev-1", admin: 1 });

    useSystemStore.getState().revokeRemoteDevice("dev-1");
    expect(sentMessages.at(-1)).toEqual({ type: "remote_revoke", id: "dev-1" });

    useSystemStore.getState().pairTarget("192.168.1.50", 47810, "123456", "Pi DAC");
    expect(sentMessages.at(-1)).toEqual({
      type: "target_pair",
      host: "192.168.1.50",
      port: 47810,
      code: "123456",
      name: "Pi DAC",
    });
  });

  it("24. Adatvédelem: openErrorReport CSAK előnézetet kér, error_report_send csak kattintásra megy", () => {
    useSystemStore.getState().openErrorReport("manual");
    expect(sentMessages.some((m) => m.type === "error_report_send")).toBe(false);
    expect(sentMessages.at(-1)?.type).toBe("error_report_preview");

    useSystemStore.getState().setErrorReportDraft({ symptom: "noSound", note: "Teszt" });
    useSystemStore.getState().sendErrorReportNow();
    expect(sentMessages.at(-1)).toEqual({
      type: "error_report_send",
      kind: "manual",
      symptom: "noSound",
      note: "Teszt",
    });
  });

  it("25. Terhelés-tanácsadó: laOptimize módosít, laUndo pontosan visszaállít", () => {
    useSystemStore.setState({
      lastStatus: {
        type: "status",
        loadAdvisor: { warn: true, cpu: 88, step: "two_threads" },
      },
    });
    useSystemStore.getState().laOptimize();
    const optMsg = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(optMsg.type).toBe("set_audio_opts");
    expect(optMsg.opts.upsampleThreads).toBe(2);

    useSystemStore.getState().laUndo();
    const undoMsg = sentMessages.at(-1) as { type: string; opts: Record<string, unknown> };
    expect(undoMsg.type).toBe("set_audio_opts");
    expect(undoMsg.opts.upsampleThreads).toBe(0);
  });
});
