import type { LangCode } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useBassJointStore } from "@/store/bassJointStore";
import { useArchiveStore } from "@/store/archiveStore";
import { useSubAlignStore } from "@/store/subAlignStore";
import { startDetailedCorrection, useDetailedStore } from "@/store/detailedStore";
import { convolverDisconnected, convolverIngest } from "@/store/roomConvolver";
import { flushPendingDspSends, useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { usePiStore } from "@/store/piStore";
import { quietPausedNow, watchQuiet } from "@/store/quietStore";
import { dropFilmPaging, useFilmStore } from "@/store/filmStore";
import { usePlayerStore } from "@/store/playerStore";
import { takeOpenedFiles } from "@/store/openedFiles";
import { useStreamerStore } from "@/store/streamerStore";
import { forgetAudioOptsRequests, useSystemStore } from "@/store/systemStore";
import { restoreRoomAppliedIfChainMatches, startRoomAppliedPersistence } from "@/store/roomAppliedPersist";
import { useToolsStore } from "@/store/toolsStore";
import { bindNativeVideo, useVideoStore } from "@/store/videoStore";
import { AqulifyWsClient } from "@/ws/client";
import { bindCloseQuestion, bindPageLeaveFlush, onCloseRequested } from "@/ws/closeFlow";
import { pushLanguageIfEngineHasNone, resetLanguagePush } from "@/ws/languageSync";
import { bindNativeLifecycle } from "@/ws/nativeBridge";
import { createSpectrumGate, silentSpectrum, type SpectrumDetail, type SpectrumGate } from "@/ws/spectrumGate";
import type { ClientMessage, EqResponseMessage, SpectrumMessage } from "@/ws/protocol";

type SpectrumListener = (msg: SpectrumMessage) => void;
type EqResponseListener = (msg: EqResponseMessage) => void;

const spectrumListeners = new Set<SpectrumListener>();
const eqResponseListeners = new Set<EqResponseListener>();

let lastSpectrumMsg: SpectrumMessage | null = null;
let lastEqResponseMsg: EqResponseMessage | null = null;

let wsClient: AqulifyWsClient | null = null;
let cleanupLifecycle: (() => void) | null = null;
let cleanupMedia: (() => void) | null = null;
let cleanupEqResponseSub: (() => void) | null = null;

let cleanupSpectrumGate: (() => void) | null = null;
let activeSpectrumGate: SpectrumGate | null = null;
let wantedDetail: SpectrumDetail | null = null;

function publishSpectrum(msg: SpectrumMessage): void {
  lastSpectrumMsg = msg;
  for (const listener of spectrumListeners) {
    listener(msg);
  }
}

/** Részletesebb spektrum kérése (Fényjáték) vagy lemondása (null). */
export function setSpectrumDetail(detail: SpectrumDetail | null): void {
  wantedDetail = detail;
  activeSpectrumGate?.setDetail(detail);
}

/**
 * Egyetlen helyen dől el, mikor nem kell spektrum: rejtett lap, a natív héj takarás-jelzése, vagy az „Audiofil úri
 * huncutság” szünetelteti a grafikonokat.
 */
function startSpectrumGate(): SpectrumGate {
  const gate = createSpectrumGate({
    send: sendEngineMessage,
    isHidden: () =>
      (typeof document !== "undefined" && document.hidden) || useAppStore.getState().occluded || quietPausedNow(),
    onPaused: () => {
      if (lastSpectrumMsg) publishSpectrum(silentSpectrum(lastSpectrumMsg));
    },
  });
  activeSpectrumGate = gate;
  if (wantedDetail) gate.setDetail(wantedDetail);
  const onVisibility = () => gate.update();
  if (typeof document !== "undefined") document.addEventListener("visibilitychange", onVisibility);
  const unsubApp = useAppStore.subscribe((s, prev) => {
    if (s.occluded !== prev.occluded) gate.update();
  });
  const unwatchQuiet = watchQuiet(() => gate.update());
  cleanupSpectrumGate = () => {
    if (typeof document !== "undefined") document.removeEventListener("visibilitychange", onVisibility);
    unsubApp();
    unwatchQuiet();
    gate.dispose();
    if (activeSpectrumGate === gate) activeSpectrumGate = null;
  };
  return gate;
}

/** Feliratkozás a 60 Hz-es spektrum-üzenetekre React újrarenderelés nélkül */
export function subscribeSpectrum(listener: SpectrumListener): () => void {
  spectrumListeners.add(listener);
  return () => {
    spectrumListeners.delete(listener);
  };
}

export function getLastSpectrum(): SpectrumMessage | null {
  return lastSpectrumMsg;
}

/** Feliratkozás a motor eq_response válaszaira (EQ görbe, fázis, csoportkésleltetés) */
export function subscribeEqResponse(listener: EqResponseListener): () => void {
  eqResponseListeners.add(listener);
  if (lastEqResponseMsg) {
    listener(lastEqResponseMsg);
  }
  return () => {
    eqResponseListeners.delete(listener);
  };
}

export function getLastEqResponse(): EqResponseMessage | null {
  return lastEqResponseMsg;
}

let cleanupRoomPersist: (() => void) | null = null;
let cleanupPageLeave: (() => void) | null = null;
let cleanupCloseQuestion: (() => void) | null = null;
let cleanupDetailed: (() => void) | null = null;
let cleanupVideo: (() => void) | null = null;

export function startEngineSession(): () => void {
  if (wsClient) {
    return () => stopEngineSession();
  }

  resetLanguagePush();
  const spectrumGate = startSpectrumGate();
  wsClient = new AqulifyWsClient({
    onPhaseChange: (phase, port) => {
      useAppStore.getState().setConnectionPhase(phase, port);
      if (phase === "connected") spectrumGate.connected();
      else spectrumGate.disconnected();
      // A cél a motoré: kapcsolat nélkül nem tudjuk, ezért nem is mutatjuk.
      if (phase !== "connected") {
        convolverDisconnected();
        forgetAudioOptsRequests();
        useDetailedStore.getState().onDisconnected();
        useSubAlignStore.getState().onDisconnected();
        useArchiveStore.getState().onDisconnected();
        useStreamerStore.getState().reset();
        useVideoStore.getState().onDisconnected();
        usePlayerStore.getState().markAlbumsStale();
        dropFilmPaging();   // akkor is, ha épp nem a Filmek fül van nyitva: a kért lapra már nem jön válasz
        // K2: a kalibrációtár állapota a motoré; újracsatlakozáskor friss listát kérünk (a `state.caps` után)
        useMicStore.getState().reset();
        usePiStore.getState().onDisconnected();
        resetLanguagePush();
      }
      if (phase === "connected") {
        // Csatlakozáskor alapadatok szinkronizálása a lejátszósávhoz és zenetárhoz
        wsClient?.send({ type: "queue_get" });
        wsClient?.send({ type: "library_info" });
        wsClient?.send({ type: "playlist_list" });
        wsClient?.send({ type: "radio_list" });
        wsClient?.send({ type: "get_auto_profile_config" });
        wsClient?.send({ type: "get_remote" });
        // F3: a motorban megtartott mérési pontok új ablakban és újracsatlakozás után is látszanak
        useToolsStore.getState().syncMeasurementPoints();
        useVideoStore.getState().onConnected();
        void takeOpenedFiles();   // „Megnyitás ezzel”: az indításkor kapott fájl
      }
    },
    onMessage: (msg) => {
      if (msg.type === "eq_response") {
        lastEqResponseMsg = msg as EqResponseMessage;
        for (const listener of eqResponseListeners) {
          listener(lastEqResponseMsg);
        }
        return;
      }
      useAppStore.getState().ingestServerMessage(msg);
      useDspStore.getState().ingestServerMessage(msg);
      useSystemStore.getState().ingestServerMessage(msg);
      usePlayerStore.getState().ingestServerMessage(msg);
      useToolsStore.getState().ingestServerMessage(msg);
      useBassJointStore.getState().ingestServerMessage(msg);
      useSubAlignStore.getState().ingestServerMessage(msg);
      useArchiveStore.getState().ingestServerMessage(msg);
      convolverIngest(msg);
      useDetailedStore.getState().ingestServerMessage(msg);
      useMicStore.getState().ingestServerMessage(msg);
      usePiStore.getState().ingestServerMessage(msg);
      useStreamerStore.getState().ingestServerMessage(msg);
      useVideoStore.getState().ingestServerMessage(msg);
      // Utómérés, újratöltés: a fő zóna első állapota után (a dspStore már a motor láncát tartja) a tárolt
      // alkalmazott állapot visszaáll, ha a lánc ugyanaz (egy lapbetöltés alatt egyszer)
      if (msg.type === "state" && !isZoneState(msg)) restoreRoomAppliedIfChainMatches();
      pushLanguageIfEngineHasNone(msg, (m) => wsClient?.send(m));
    },
    onSpectrum: publishSpectrum,
    onBinary: (data) => {
      useToolsStore.getState().ingestBinary(data);
    },
  });
  // Az `eq_response` a meglévő feliratkozó úton jut el a dspStore-hoz (J1: EQ mód váltás utáni igazítás)
  cleanupEqResponseSub = subscribeEqResponse((resp) => {
    useDspStore.getState().onEqResponse(resp);
  });

  cleanupPageLeave = bindPageLeaveFlush();
  cleanupRoomPersist = startRoomAppliedPersistence();
  cleanupDetailed = startDetailedCorrection();
  cleanupVideo = bindNativeVideo();
  wsClient.start();

  cleanupLifecycle = bindNativeLifecycle({
    onOccludedChange: (hidden) => {
      useAppStore.getState().setOccluded(hidden);
    },
    onRequestClose: onCloseRequested,
  });
  cleanupCloseQuestion = bindCloseQuestion();

  if (typeof window !== "undefined" && typeof window.matchMedia === "function") {
    const mq = window.matchMedia("(prefers-color-scheme: light)");
    const onSchemeChange = () => useAppStore.getState().refreshSystemTheme();
    mq.addEventListener?.("change", onSchemeChange);
    cleanupMedia = () => mq.removeEventListener?.("change", onSchemeChange);
  }

  return () => stopEngineSession();
}

export function stopEngineSession(): void {
  if (cleanupSpectrumGate) {
    cleanupSpectrumGate();
    cleanupSpectrumGate = null;
  }
  if (wsClient) {
    wsClient.stop();
    wsClient = null;
  }
  useDspStore.getState().resetEngineState();
  if (cleanupLifecycle) {
    cleanupLifecycle();
    cleanupLifecycle = null;
  }
  if (cleanupMedia) {
    cleanupMedia();
    cleanupMedia = null;
  }
  if (cleanupEqResponseSub) {
    cleanupEqResponseSub();
    cleanupEqResponseSub = null;
  }
  if (cleanupPageLeave) {
    cleanupPageLeave();
    cleanupPageLeave = null;
  }
  if (cleanupCloseQuestion) {
    cleanupCloseQuestion();
    cleanupCloseQuestion = null;
  }
  if (cleanupDetailed) {
    cleanupDetailed();
    cleanupDetailed = null;
  }
  if (cleanupVideo) {
    cleanupVideo();
    cleanupVideo = null;
  }
  if (cleanupRoomPersist) {
    cleanupRoomPersist();
    cleanupRoomPersist = null;
  }
}

/** A zóna-szerkesztés állapota (más lánc sávjai) nem a fő lánc: a visszaállítás nem ebből dönt. */
function isZoneState(msg: { type: string }): boolean {
  const z = (msg as { zone?: unknown }).zone;
  return typeof z === "number" && z !== 0;
}

/** Azonnali WS újracsatlakozás (új üzenettípus nélkül, a meglévő kliens újraindításával) */
export function reconnectEngineNow(): void {
  wsClient?.reconnectNow();
}

export function sendEngineMessage(msg: ClientMessage): boolean {
  return wsClient ? wsClient.send(msg) : false;
}

export function sendEngineBinary(data: ArrayBuffer | Uint8Array): boolean {
  return wsClient ? wsClient.sendBinary(data) : false;
}

export function changeLanguageAndSync(lang: LangCode): void {
  useAppStore.getState().setLang(lang, true);
  sendEngineMessage({ type: "set_language", val: lang });
}

export function changeTargetAndReconnect(targetId: string): void {
  // A függő mentés még a régi célnak szól: a váltás után az új gép profiljába kerülne
  flushPendingDspSends();
  useAppStore.getState().setActiveTargetId(targetId);
  useDspStore.getState().resetEngineState();
  useStreamerStore.getState().reset();
  useFilmStore.getState().forget();   // az előző gép filmcímei ne látszódjanak az újé helyén
  wsClient?.setTarget(targetId);
}
