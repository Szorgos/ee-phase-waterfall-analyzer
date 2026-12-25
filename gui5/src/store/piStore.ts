import { create } from "zustand";
import { useAppStore } from "@/store/appStore";
import {
  applyPreset,
  isPiMachine,
  loadPiLayout,
  savePiLayout,
  setElement,
  type PiElement,
  type PiLayout,
  type PiMachine,
  type PiPreset,
} from "@/utils/piLayout";
import type { EngineStateMessage, ServerMessage } from "@/ws/protocol";
import { sendEngineMessage } from "@/ws/session";

/** Ennyi idő után a visszaigazolatlan helyi váltás lejár, hogy egy elveszett válasz ne zárja ki a későbbi frissítéseket. */
const PENDING_TIMEOUT_MS = 1500;

/** A Pi-nézet elrendezése és a motorral való `pi_display` szinkronja. */
interface PiState {
  layout: PiLayout;
  setPreset: (preset: PiPreset) => void;
  setElement: (el: PiElement, on: boolean) => void;
  setMachine: (m: PiMachine, opts?: { fromEngine?: boolean }) => void;
  /** A PiShell megjelenésekor true, eltűnésekor false. Más felület soha nem hívja. */
  setPiActive: (active: boolean) => void;
  /** A motor `state` üzeneteinek feldolgozása (`caps`: pi_display, `display`: {pi, pi_machine}). */
  ingestServerMessage: (msg: ServerMessage) => void;
  /** Kapcsolat bontásakor: újracsatlakozáskor ismét be kell jelentkezni. */
  onDisconnected: () => void;
  /** tesztekhez és a tár újraolvasásához */
  reload: () => void;
}

export const usePiStore = create<PiState>((set, get) => {
  let piActive = false;
  let registered = false;
  let engineSupportsPi = false;
  let pendingMachine: PiMachine | null = null;
  let pendingUntil = 0;
  let lastEnginePi = false;
  let lastEngineMachine: PiMachine | null = null;

  const commit = (layout: PiLayout) => {
    savePiLayout(layout);
    set({ layout });
  };

  const announcePi = () => {
    const machine = get().layout.machine;
    registered = true;
    // Ha a motor még nem pont ezen a gépen és pi:true-n áll, várjuk a saját bejelentkezésünk visszaigazolását
    if (!lastEnginePi || lastEngineMachine !== machine) {
      pendingMachine = machine;
      pendingUntil = Date.now() + PENDING_TIMEOUT_MS;
    } else {
      pendingMachine = null;
      pendingUntil = 0;
    }
    sendEngineMessage({ type: "set_display", pi: true, pi_machine: machine });
  };

  return {
    layout: loadPiLayout(),
    setPreset: (preset) => commit(applyPreset(get().layout, preset)),
    setElement: (el, on) => commit(setElement(get().layout, el, on)),
    setMachine: (m, opts) => {
      const cur = get().layout.machine;
      if (opts?.fromEngine) {
        // Visszhang nincs: a motorból érkező gép nem indít új kérést, azonosnál pedig nincs művelet
        if (m === cur) return;
        commit({ ...get().layout, machine: m });
        return;
      }
      commit({ ...get().layout, machine: m });
      if (piActive && registered && engineSupportsPi && m !== cur) {
        pendingMachine = m;
        pendingUntil = Date.now() + PENDING_TIMEOUT_MS;
        sendEngineMessage({ type: "set_display", pi_machine: m });
      }
    },
    setPiActive: (active) => {
      if (active === piActive) return;
      piActive = active;
      if (!active) {
        if (registered && engineSupportsPi) {
          sendEngineMessage({ type: "set_display", pi: false });
        }
        registered = false;
        pendingMachine = null;
        pendingUntil = 0;
        return;
      }
      const app = useAppStore.getState();
      if (!engineSupportsPi && Array.isArray(app.engineState?.caps)) {
        engineSupportsPi = app.engineState.caps.includes("pi_display");
      }
      if (app.connectionPhase === "connected" && engineSupportsPi && !registered) {
        announcePi();
      }
    },
    ingestServerMessage: (msg) => {
      if (msg.type !== "state") return;
      const s = msg as EngineStateMessage;
      if (Array.isArray(s.caps)) {
        engineSupportsPi = s.caps.includes("pi_display");
      }
      if (!engineSupportsPi) return;

      const disp = s.display && typeof s.display === "object" ? s.display : null;
      const dispPi = Boolean(disp?.pi);
      const dispMachine = disp && isPiMachine(disp.pi_machine) ? disp.pi_machine : null;
      if (disp) {
        lastEnginePi = dispPi;
        lastEngineMachine = dispPi ? dispMachine : null;
      }

      if (!piActive) return;
      if (!registered) {
        // Bejelentkezéskor a Pi saját értéke érvényes: elküldjük, és nem írjuk felül a szerver korábbi gépével
        announcePi();
        return;
      }
      if (!dispPi || !dispMachine) return;
      if (pendingMachine !== null) {
        if (Date.now() > pendingUntil) {
          pendingMachine = null;
          pendingUntil = 0;
        } else if (dispMachine === pendingMachine) {
          pendingMachine = null;
          pendingUntil = 0;
          return;
        } else {
          // Gyors váltás közbeni korábbi válasz: nem ugrunk vissza
          return;
        }
      }
      if (dispMachine !== get().layout.machine) {
        get().setMachine(dispMachine, { fromEngine: true });
      }
    },
    onDisconnected: () => {
      registered = false;
      engineSupportsPi = false;
      pendingMachine = null;
      pendingUntil = 0;
      lastEnginePi = false;
      lastEngineMachine = null;
    },
    reload: () => {
      piActive = false;
      registered = false;
      engineSupportsPi = false;
      pendingMachine = null;
      pendingUntil = 0;
      lastEnginePi = false;
      lastEngineMachine = null;
      set({ layout: loadPiLayout() });
    },
  };
});
