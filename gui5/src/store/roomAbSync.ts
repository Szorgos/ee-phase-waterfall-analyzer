import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";

/**
 * A szobakorrekció „Eredeti / Korrigált” váltója ugyanazt az A/B-t mutatja, amelyet a motor használ: ha azt más állítja
 * (profilválasztás, a Hangzás „Hallod” váltója), a váltó is követi. A `main.tsx` indítja; külön modul, mert a két tároló
 * egymást is betölti, így a feliratkozás egyikük betöltésekor sem futhat. Visszatérés: leiratkozás.
 */
export function installRoomAbSync(): () => void {
  return useDspStore.subscribe((s, prev) => {
    if (s.ab === prev.ab) return;
    const { room } = useToolsStore.getState();
    const mod = room.appliedDetailed ? "conv" : "eq";
    if (room.applied && s.ab[mod] !== prev.ab[mod] && room.abOriginal !== s.ab[mod])
      useToolsStore.setState({ room: { ...room, abOriginal: s.ab[mod] } });
  });
}
