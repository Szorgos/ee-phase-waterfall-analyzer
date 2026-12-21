import { useEffect } from "react";
import { useAppStore } from "@/store/appStore";
import { setNativeFullscreen } from "@/ws/nativeBridge";

/**
 * A linuxos ablak teljes képernyője kövesse a nézetet: az „Asztali” nézet kiléptet, a Pi-nézet visszatesz. A natív
 * oldal ezt csak a Pi-terv teljes képernyőjén (kis kijelző vagy --kiosk) teljesíti (src/aether_gui_linux.cpp,
 * aq_pi_window::fullscreenRequest): asztali monitoron a kézi Pi-nézet nem vált teljes képernyőre, és a --fullscreen
 * kapcsolóval indult ablakot az asztali nézet nem lépteti ki. Induláskor is lefut: ha a felhasználó korábban az
 * Asztali nézetet választotta, a kis kijelzős ablak sem marad teljes képernyőn.
 */
export function useNativeFullscreenSync(): void {
  const displayMode = useAppStore((s) => s.displayMode);
  useEffect(() => {
    setNativeFullscreen(displayMode === "pi");
  }, [displayMode]);
}
