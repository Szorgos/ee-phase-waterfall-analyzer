import { useEffect, useRef, useState, type RefObject } from "react";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore, type PlayerMediaSnapshot } from "@/store/playerStore";
import { subscribeSpectrum } from "@/ws/session";
import { AnalogFeedModel, deriveAnalogMedia, type AnalogLevels, type AnalogMediaView } from "./analogFeed";
import { LED_MIN_DB } from "./analogMath";
import { initialMotion, motionNeedsFrames, stepMotion, type AnalogMotionState } from "./analogMotion";

export interface AnalogSample {
  levels: AnalogLevels;
  media: AnalogMediaView;
}

export interface AnalogFeed {
  /** a pillanatnyi bemenet (szint + lejátszás) */
  sample(nowMs: number): AnalogSample;
  /** értesítés új adatról (spectrum vagy media-változás), hogy az álló rajz újrainduljon */
  onActivity(cb: () => void): () => void;
  /** a csúcstartás és a CLIP kézi törlése */
  clearPeakHold(): void;
}

/**
 * A `spectrum` (csatornánkénti szint) és a `status.media` (lejátszás, pozíció) összekötése.
 * React-újrarenderelés nélkül: a spektrumüzenetek nem írnak a store-ba, csak a modellbe.
 */
export function useAnalogFeed(): AnalogFeed {
  const ref = useRef<{ model: AnalogFeedModel; listeners: Set<() => void>; feed: AnalogFeed } | null>(null);
  if (ref.current === null) {
    const model = new AnalogFeedModel();
    const listeners = new Set<() => void>();
    const notify = () => {
      for (const cb of listeners) cb();
    };
    const feed: AnalogFeed = {
      sample(nowMs) {
        const levels = model.levelsAt(nowMs);
        // A `positionAtMs` a playerStore-ban Date.now() alapú (a `nowMs` performance.now()), ezért a pozíció
        // interpolációja a falióra szerint megy; különben a pozíció csak a 2/s `status`-szal lépne.
        const media = deriveAnalogMedia(usePlayerStore.getState().media, Date.now(), model.signalOn(nowMs));
        return { levels, media };
      },
      onActivity(cb) {
        listeners.add(cb);
        return () => {
          listeners.delete(cb);
        };
      },
      clearPeakHold() {
        model.clearPeakHold();
        notify();
      },
    };
    ref.current = { model, listeners, feed };
  }

  useEffect(() => {
    const cur = ref.current!;
    const notify = () => {
      for (const cb of cur.listeners) cb();
    };
    const unsubSpec = subscribeSpectrum((msg) => {
      cur.model.ingestSpectrum(msg, performance.now());
      notify();
    });
    const unsubMedia = usePlayerStore.subscribe((s, prev) => {
      if (mediaChangedForMachines(s.media, prev.media)) notify();
    });
    const unsubConn = useAppStore.subscribe((s, prev) => {
      if (s.connectionPhase !== prev.connectionPhase && s.connectionPhase !== "connected") {
        cur.model.reset();
        notify();
      }
    });
    return () => {
      unsubSpec();
      unsubMedia();
      unsubConn();
    };
  }, []);

  return ref.current.feed;
}

/**
 * A gépek szempontjából változott-e a médiaállapot. A `status` 2/s jön, és minden alkalommal új objektum; szünetben,
 * álló pozíciónál ez nem ok újrarajzolásra (különben álló gépnél is kérnénk képkockát).
 */
export function mediaChangedForMachines(a: PlayerMediaSnapshot, b: PlayerMediaSnapshot): boolean {
  if (a === b) return false;
  return (
    a.available !== b.available ||
    a.playing !== b.playing ||
    a.live !== b.live ||
    a.duration !== b.duration ||
    (a.fmt === null) !== (b.fmt === null) ||
    Math.abs(a.position - b.position) > 0.25
  );
}

/** `prefers-reduced-motion` követése. */
export function useReducedMotion(): boolean {
  const query = "(prefers-reduced-motion: reduce)";
  const [rm, setRm] = useState(() =>
    typeof window !== "undefined" && typeof window.matchMedia === "function" ? window.matchMedia(query).matches : false
  );
  useEffect(() => {
    if (typeof window === "undefined" || typeof window.matchMedia !== "function") return;
    const mq = window.matchMedia(query);
    const on = () => setRm(mq.matches);
    mq.addEventListener?.("change", on);
    return () => mq.removeEventListener?.("change", on);
  }, []);
  return rm;
}

/**
 * Látható-e a fül: a dokumentum nem rejtett, a natív ablak nincs eltakarva, és az elem a nézetablakban van.
 */
export function isStageVisible(hidden: boolean, occluded: boolean, intersecting: boolean): boolean {
  return !hidden && !occluded && intersecting;
}

/**
 * 30 kocka/s-os korlát (V1d). A rajz költsége szinte teljesen a festés, nem a JS. Mérés: WebKitGTK 2.52.6, Xvfb,
 * GPU nélkül, CPU-s raszterezés, 1480×940, x86, a webes folyamat CPU-ideje 10 s alatt (2026-12-09). A képkockánkénti
 * JS-munka átlagosan 0,1–0,2 ms volt; a webes folyamat korlát nélkül 45–98 %, a korláttal 31–79 % CPU-t használt
 * egy magra vetítve (gépenként 14–35 %-kal kevesebbet). A mozgás időalapú (`stepMotion` a valódi `dt`-vel), a
 * sebességek nem változnak.
 * A küszöb a 33,3 ms-nál kicsit kisebb, hogy 60 Hz-es kijelzőn minden második kocka biztosan rajzoljon (a rAF
 * időbélyegének ingadozása ne felezze 20 kocka/s-ra), 30 Hz-en pedig egy se maradjon ki.
 */
export const ANALOG_MAX_FPS = 30;
export const ANALOG_MIN_FRAME_MS = 1000 / ANALOG_MAX_FPS - 4;
/** Alacsony grafika (R22): ~15 kocka/s korlát a festési terhelés csökkentéséhez. */
export const ANALOG_LOW_GFX_FPS = 15;
export const ANALOG_LOW_GFX_MIN_FRAME_MS = 1000 / ANALOG_LOW_GFX_FPS - 4;

/** Rajzoljon-e ez a képkocka: az első mindig, utána csak ha az előző rajzolt kocka óta eltelt a minimális idő. */
export function shouldDrawFrame(lastDrawnMs: number | null, nowMs: number, lowGfx = false): boolean {
  const minMs = lowGfx ? ANALOG_LOW_GFX_MIN_FRAME_MS : ANALOG_MIN_FRAME_MS;
  return lastDrawnMs === null || nowMs - lastDrawnMs >= minMs;
}

/** LED-sáv és kompakt csík: kell-e még képkocka (élő jel, aktív CLIP vagy lecsengő csúcstartás). */
export function ledNeedsFrames(levels: AnalogLevels): boolean {
  if (levels.fresh) return true;
  if (levels.clipL || levels.clipR) return true;
  return levels.peakHoldL >= LED_MIN_DB || levels.peakHoldR >= LED_MIN_DB;
}

/**
 * A képkocka-hurok: csak akkor kér `requestAnimationFrame`-et, ha a fül látszik ÉS mozog valami
 * (szól, lassul, a kar beáll, a tű még visszatér, vagy a LED csúcstartása cseng le). Különben egyetlen statikus kép marad.
 * A `onFrame` legfeljebb 30/s (alacsony grafikánál ~15/s) kapja meg az új mozgásállapotot és a bemenetet;
 * a közbülső kockák nem módosítják a DOM-ot, így nincs festés sem.
 */
export function useAnalogAnimation(
  hostRef: RefObject<Element | null>,
  feed: AnalogFeed,
  reducedMotion: boolean,
  /** változáskor (pl. gépváltás után új rajz) egy képkocka akkor is, ha semmi nem mozog */
  redrawKey: string,
  onFrame: (motion: AnalogMotionState, sample: AnalogSample, nowMs: number) => void,
  /** opcionális többletfeltétel képkocka-igényhez (pl. LED-sáv csúcstartás lecsengése) */
  extraNeedsFrames?: (sample: AnalogSample) => boolean,
  /** Ha igaz (pl. nyitott teljes képernyős réteg alatt), a hurok teljesen áll, nem kér képkockát. */
  paused = false
): void {
  const frameRef = useRef(onFrame);
  frameRef.current = onFrame;
  const extraRef = useRef(extraNeedsFrames);
  extraRef.current = extraNeedsFrames;
  const rmRef = useRef(reducedMotion);
  rmRef.current = reducedMotion;
  const pausedRef = useRef(paused);
  pausedRef.current = paused;
  const kickRef = useRef<() => void>(() => {});
  const stopRef = useRef<() => void>(() => {});

  useEffect(() => {
    let motion = initialMotion();
    let raf: number | null = null;
    let lastT: number | null = null;
    let intersecting = true;

    const visible = () =>
      !pausedRef.current &&
      isStageVisible(typeof document !== "undefined" && document.hidden, useAppStore.getState().occluded, intersecting);

    const stop = () => {
      if (raf !== null) {
        window.cancelAnimationFrame(raf);
        raf = null;
      }
      lastT = null;
    };
    stopRef.current = stop;

    const frame = () => {
      raf = null;
      if (!visible()) {
        lastT = null;
        return;
      }
      const now = performance.now();
      const lowGfx = useAppStore.getState().gfxMode === "low";
      if (!shouldDrawFrame(lastT, now, lowGfx)) {
        raf = window.requestAnimationFrame(frame);
        return;
      }
      const dt = lastT === null ? 0 : (now - lastT) / 1000;
      lastT = now;
      const sample = feed.sample(now);
      // a VU-referenciát a tárból olvassuk képkockánként (nem okoz újrarenderelést)
      const input = { ...sample, reducedMotion: rmRef.current, vuRefDbfs: useDspStore.getState().vuRef };
      motion = stepMotion(motion, input, dt);
      frameRef.current(motion, sample, now);
      if (motionNeedsFrames(motion, input) || extraRef.current?.(sample) === true) {
        raf = window.requestAnimationFrame(frame);
      } else {
        lastT = null;
      }
    };

    const kick = () => {
      if (raf !== null || !visible()) return;
      raf = window.requestAnimationFrame(frame);
    };
    kickRef.current = kick;

    const unsubActivity = feed.onActivity(kick);
    const onVis = () => {
      if (!document.hidden) kick();
    };
    document.addEventListener("visibilitychange", onVis);
    const unsubOccl = useAppStore.subscribe((s, prev) => {
      if (s.occluded !== prev.occluded && !s.occluded) kick();
    });

    const host = hostRef.current;
    const io =
      host && typeof IntersectionObserver !== "undefined"
        ? new IntersectionObserver((entries) => {
            const e = entries[entries.length - 1];
            if (!e) return;
            intersecting = e.isIntersecting;
            if (intersecting) kick();
          })
        : null;
    if (host && io) io.observe(host);

    kick();
    return () => {
      unsubActivity();
      unsubOccl();
      document.removeEventListener("visibilitychange", onVis);
      io?.disconnect();
      stop();
    };
  }, [feed, hostRef]);

  // a kevesebb mozgás átváltása, az új rajz és a szüneteltetés váltása
  useEffect(() => {
    if (paused) stopRef.current();
    else kickRef.current();
  }, [reducedMotion, redrawKey, paused]);
}
