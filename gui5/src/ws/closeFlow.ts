import { useAppStore } from "@/store/appStore";
import { flushPendingDspSends, nextEqSeq } from "@/store/dspStore";
import { useSubAlignStore } from "@/store/subAlignStore";
import { useSystemStore } from "@/store/systemStore";
import { ackNativeClose, closeNativeWindow } from "@/ws/nativeBridge";
import { sendEngineMessage, subscribeEqResponse } from "@/ws/session";

/** Ennyit vár a zárás legfeljebb arra, hogy a motor minden korábbi üzenetet feldolgozzon. */
export const CLOSE_WAIT_MS = 300;

let closing = false;

/**
 * Az ablak bezárása úgy, hogy az utolsó állítás ne vesszen el: a késleltetett EQ- és profilmentés azonnal kimegy, majd
 * megvárjuk, hogy a motor mindent feldolgozzon. A motor sorrendben dolgozik, ezért a végére tett, saját sorszámú
 * `get_eq_response` válasza jelzi, hogy az összes korábbi üzenet sorra került. Kapcsolat nélkül azonnal, néma motornál
 * CLOSE_WAIT_MS után mindenképp zár. A nyitott bezárás-kérdés ezzel meg van válaszolva.
 */
export function closeWindowSafely(action: "tray" | "quit"): void {
  if (closing) return;
  closing = true;
  if (useSystemStore.getState().activeModal === "close") useSystemStore.getState().closeModal();

  let timer: ReturnType<typeof setTimeout> | null = null;
  let unsubscribe: (() => void) | null = null;
  const finish = () => {
    if (!closing) return;
    closing = false;
    if (timer !== null) clearTimeout(timer);
    unsubscribe?.();
    if (action === "quit") sendEngineMessage({ type: "engine_quit" });
    closeNativeWindow(action);
  };

  try {
    useSubAlignStore.getState().abortActiveMeasurement(false);
    flushPendingDspSends();
  } catch {
    // A mentés hibája miatt az ablak nem maradhat nyitva
  }
  const seq = nextEqSeq();
  unsubscribe = subscribeEqResponse((resp) => {
    if (resp.seq === seq) finish();
  });
  timer = setTimeout(finish, CLOSE_WAIT_MS);
  if (!sendEngineMessage({ type: "get_eq_response", seq })) finish();
}

/** Az ablak bezáró gombja: a megjegyzett választás, vagy a kérdés. Ha a motor nem fut vagy kilép, nincs miről dönteni: bezár. */
export function onCloseRequested(engine?: boolean | "exiting"): void {
  if (closing) return;
  const { closePref, askClose } = useSystemStore.getState();
  const engineGone = engine === "exiting" || (engine === false && useAppStore.getState().connectionPhase !== "connected");
  if (!engineGone && closePref === "ask") {
    askClose();   // a CloseDialog jelez az ablaknak, amikor a kérdés tényleg látszik
    return;
  }
  ackNativeClose();
  closeWindowSafely(engineGone || closePref === "ask" ? "tray" : closePref);
}

/** Ha a bezárás-kérdés válasz nélkül tűnik el (X, Esc, háttér, vagy más ablak nyílt a helyén), az ablak nyitva marad. */
export function bindCloseQuestion(): () => void {
  return useSystemStore.subscribe((s, prev) => {
    if (prev.activeModal === "close" && s.activeModal !== "close" && !closing) closeNativeWindow("cancel");
  });
}

/** Az oldal újratöltésekor vagy elhagyásakor várni nem lehet, de a függő mentések még kimennek. */
export function bindPageLeaveFlush(): () => void {
  if (typeof window === "undefined") return () => {};
  const onPageHide = () => {
    useSubAlignStore.getState().abortActiveMeasurement(false);
    flushPendingDspSends();
  };
  window.addEventListener("pagehide", onPageHide);
  return () => window.removeEventListener("pagehide", onPageHide);
}
