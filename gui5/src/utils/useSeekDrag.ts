import { useEffect, useReducer, useRef, useState } from "react";

/**
 * A tekerősáv húzásának közös logikája (#114). Minden lejátszósáv és „Most szól” nézet ezt használja, hogy a húzott
 * pozíció ne ragadhasson be.
 *
 * Miért kell: a React a letiltott <input>-on eldobja az egéreseményeket (az onMouseUp-ot is). Ha a csúszka a lenyomás
 * és a felengedés között letiltódik (Stop, számváltás, egy pillanatnyi `available:false`), a felengedés nem érkezik
 * meg, és egy helyi „húzás folyamatban” érték a következő számra is átmegy. A húzás ezért magától elengedődik:
 * - ha a csúszka letiltódik;
 * - ha megváltozik a szám (trackKey);
 * - ha a felengedés a letiltott csúszka miatt nem jutott el hozzánk (ablakszintű mouseup / touchend);
 * - ha a húzás megszakad (pointercancel, touchcancel, az ablak elveszti a fókuszt).
 * Elengedéskor nincs tekerés: tekerés csak a rendes felengedéskor (release) megy ki.
 */
export interface SeekDrag {
  /** A húzott pozíció (mp), vagy null, ha nincs húzás. */
  pos: number | null;
  /** A csúszka mozgatása (onChange). */
  move: (pos: number) => void;
  /** Rendes felengedés (onMouseUp / onTouchEnd / onKeyUp): a húzás véget ér, a commit a végső értékkel fut. */
  release: (pos: number) => void;
}

/** A szám azonosítója a húzás érvényességéhez: alkalmazás + cím + előadó + hossz. */
export function seekTrackKey(md: { app?: string; title?: string; artist?: string; duration?: number }): string {
  return `${md.app ?? ""}\n${md.title ?? ""}\n${md.artist ?? ""}\n${md.duration ?? 0}`;
}

/**
 * A lejátszás helye két állapotüzenet között is, 250 ms-onként újrarajzolva (csak lejátszás közben, látható ablakban).
 * Rajzoláskor számol, nem utólag: így a húzás elengedésekor egy pillanatra sem villan fel a régi hely.
 */
export function useMediaPos(
  media: { playing: boolean; live: boolean; position: number; positionAtMs: number; duration: number }, occluded: boolean,
): number {
  const { position, positionAtMs, duration } = media;
  const running = media.playing && !media.live && !occluded && duration > 0;
  const [, redraw] = useReducer((n: number) => n + 1, 0);
  useEffect(() => {
    if (!running) return;
    const id = window.setInterval(() => {
      if (typeof document === "undefined" || !document.hidden) redraw();
    }, 250);
    return () => window.clearInterval(id);
  }, [running, position, positionAtMs, duration]);
  return running ? Math.min(duration, position + Math.max(0, (Date.now() - positionAtMs) / 1000)) : position;
}

export function useSeekDrag(opts: { trackKey: string; enabled: boolean; commit: (pos: number) => void }): SeekDrag {
  const { trackKey, enabled, commit } = opts;
  const [drag, setDrag] = useState<{ pos: number; key: string } | null>(null);
  // A ref szinkron jelzi, hogy van-e húzás: az ablakszintű figyelő a React kezelője után fut ugyanarra az eseményre
  const draggingRef = useRef(false);

  // Letiltás vagy számváltás: a húzás azonnal (még ebben a renderben) érvényét veszti
  const stale = drag !== null && (!enabled || drag.key !== trackKey);
  if (stale) {
    setDrag(null);
  }
  useEffect(() => {
    if (stale) draggingRef.current = false;
  }, [stale]);

  const dragging = drag !== null;
  useEffect(() => {
    if (!dragging) return;
    const cancel = () => {
      if (!draggingRef.current) return;
      draggingRef.current = false;
      setDrag(null);
    };
    // Buborékoló figyelők az ablakon: a csúszka saját (React) kezelője előbb fut, és rendes felengedéskor már törölte
    // a jelzést; ha a felengedés a letiltott csúszka miatt elveszett, itt engedjük el.
    window.addEventListener("mouseup", cancel);
    window.addEventListener("touchend", cancel);
    window.addEventListener("pointercancel", cancel);
    window.addEventListener("touchcancel", cancel);
    window.addEventListener("blur", cancel);
    return () => {
      window.removeEventListener("mouseup", cancel);
      window.removeEventListener("touchend", cancel);
      window.removeEventListener("pointercancel", cancel);
      window.removeEventListener("touchcancel", cancel);
      window.removeEventListener("blur", cancel);
    };
  }, [dragging]);

  return {
    pos: stale || drag === null ? null : drag.pos,
    move: (pos) => {
      if (!enabled) return;
      draggingRef.current = true;
      setDrag({ pos, key: trackKey });
    },
    release: (pos) => {
      const wasDragging = draggingRef.current;
      draggingRef.current = false;
      setDrag(null);
      if (wasDragging && enabled) commit(pos);
    },
  };
}
