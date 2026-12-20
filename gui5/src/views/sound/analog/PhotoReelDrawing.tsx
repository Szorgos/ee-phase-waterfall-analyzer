import { memo, useEffect, useRef, type RefObject } from "react";
import { formatClock, reelRadii } from "@/analog/analogMath";
import type { AnalogMotionState } from "@/analog/analogMotion";
import {
  homographyToCssMatrix3d,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_REEL_CALIBRATION,
  REEL_FRONT_MATRIX3D,
  REEL_REAR_MATRIX3D,
} from "@/analog/photoCalibration";
import { PHOTO_REEL_SPRITE_CANON, photoReelFrame } from "@/analog/photoReel";
import hubLeftUrl from "@/assets/plates/reel_hub_left.webp";
import hubRightUrl from "@/assets/plates/reel_hub_right.webp";
import plateUrl from "@/assets/plates/reel_plate.webp";
import spriteUrl from "@/assets/plates/reel_sprite.webp";
import { anFont, paint, v, type DrawingProps, type PartEl, type PartMap } from "./common";

/**
 * „Fotó – élő” orsós magnó (F4). Fotóalaplap, rajta két projektív sík (CSS `matrix3d`, F2 kalibráció):
 * - hátsó sík: vetett árnyék (`an-fx`), a hátsó perem (forog), álló sötétítő korong, a szalagtekercs;
 * - első sík: az első perem (forog, ugyanazzal a szöggel);
 * - legelöl az álló NAB-agyak, alattuk SVG-ben a szalag útja és a számláló.
 * A mozgás és a szöveg a közös `useAnalogAnimation` hurokból jön (`applyPhotoReelFrame`); saját képkockakérés, gomb és
 * tekerősáv nincs (V0). A forgó elemeken nincs `filter` és `mask`; a `will-change` csak forgás közben él (R7).
 */

/** A forgó elemek (első és hátsó perem, orsónként). */
export const PHOTO_REEL_ROTATING_PARTS = ["rot0", "rot1", "rearrot0", "rearrot1"] as const;
/** A képkockánként változó elemek (a rajz és az AnalogStage közti szerződés). */
export const PHOTO_REEL_PARTS = [...PHOTO_REEL_ROTATING_PARTS, "pack0", "pack1", "tape", "counter"] as const;

const { width: W, height: H } = PHOTO_PLATE_RESOLUTION;
const CAL = PHOTO_REEL_CALIBRATION;
const PLANE = CAL.canonicalPlane;
const REAR_CSS = homographyToCssMatrix3d(REEL_REAR_MATRIX3D);
const FRONT_CSS = homographyToCssMatrix3d(REEL_FRONT_MATRIX3D);
const HUBS = [PLANE.leftHub, PLANE.rightHub] as const;
const SPRITE = PHOTO_REEL_SPRITE_CANON;
const T_MAX = PLANE.tapeMaxRadius;
const FLANGE_R = PLANE.reelRadius;

function setStyle(el: PartEl | null | undefined, prop: "transform" | "willChange", value: string): void {
  if (el && el.style[prop] !== value) el.style[prop] = value;
}

/**
 * Egy képkocka a „Fotó – élő” magnón: orsószög, tekercsméret, szalagút, számláló. A `running` (forog-e az orsó)
 * kapcsolja a `will-change`-et: álló gépen nincs (R7).
 */
export function applyPhotoReelFrame(
  parts: PartMap,
  m: Pick<AnalogMotionState, "reelDeg" | "reelRadius">,
  position: number | null,
  running: boolean
): void {
  const f = photoReelFrame(m);
  const wc = running ? "transform" : "";
  for (const i of [0, 1] as const) {
    for (const name of [`rot${i}`, `rearrot${i}`]) {
      setStyle(parts[name], "transform", f.rotate[i]);
      setStyle(parts[name], "willChange", wc);
    }
    setStyle(parts[`pack${i}`], "transform", f.packScale[i]);
  }
  const tape = parts.tape;
  if (tape && tape.getAttribute("d") !== f.tapeD) tape.setAttribute("d", f.tapeD);
  const hi = parts.tapehi;
  if (hi && hi.getAttribute("d") !== f.tapeD) hi.setAttribute("d", f.tapeD);
  const clock = formatClock(position);
  const counter = parts.counter;
  if (counter && counter.textContent !== clock) counter.textContent = clock;
}

/** A 1600×900-as színpad beillesztése a rendelkezésre álló helyre (arányosan, középre); csak méretváltáskor fut. */
function useFitStage(hostRef: RefObject<HTMLDivElement | null>, stageRef: RefObject<HTMLDivElement | null>) {
  useEffect(() => {
    const host = hostRef.current;
    const stage = stageRef.current;
    if (!host || !stage) return;
    const fit = () => {
      const w = host.clientWidth;
      const h = host.clientHeight;
      if (!(w > 0 && h > 0)) return;
      const s = Math.min(w / W, h / H);
      const tx = (w - W * s) / 2;
      const ty = (h - H * s) / 2;
      stage.style.transform = `translate(${tx.toFixed(1)}px, ${ty.toFixed(1)}px) scale(${s.toFixed(5)})`;
    };
    fit();
    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(fit);
    ro.observe(host);
    return () => ro.disconnect();
  }, [hostRef, stageRef]);
}

function Flange({ i, name, reg, initial }: { i: 0 | 1; name: string; reg: DrawingProps["reg"]; initial: string }) {
  const hub = HUBS[i];
  return (
    <div
      className="an-photo-abs"
      style={{ left: hub.x - SPRITE / 2, top: hub.y - SPRITE / 2, width: SPRITE, height: SPRITE }}
    >
      <div ref={reg(name)} data-part={name} className="an-photo-rot" style={{ transform: initial }}>
        <img src={spriteUrl} alt="" draggable={false} className="an-photo-img" />
      </div>
    </div>
  );
}

function PhotoReelDrawingBody({ idp, reg }: DrawingProps) {
  const hostRef = useRef<HTMLDivElement | null>(null);
  const stageRef = useRef<HTMLDivElement | null>(null);
  useFitStage(hostRef, stageRef);

  const { r1, r2 } = reelRadii(null);
  const f0 = photoReelFrame({ reelDeg: [0, 0], reelRadius: [r1, r2] });
  const cnt = CAL.counterDisplayRect;
  const hubImgs = [
    { url: hubLeftUrl, r: CAL.hubCaps.left },
    { url: hubRightUrl, r: CAL.hubCaps.right },
  ] as const;
  const glowId = `${idp}-pcglow`;

  return (
    <div ref={hostRef} className="an-photo-host" aria-hidden="true" data-testid="analog-photo-reel">
      <div ref={stageRef} className="an-photo-stage" style={{ width: W, height: H }}>
        <img src={plateUrl} alt="" draggable={false} className="an-photo-plate" />

        {/* a szalag útja és a számláló (a valódi pozíció: formatClock) */}
        <svg viewBox={`0 0 ${W} ${H}`} className="an-photo-svg" aria-hidden="true" focusable="false">
          <defs>
            <radialGradient id={glowId} cx="50%" cy="50%" r="55%">
              <stop offset="0%" style={{ stopColor: v("an-photo-counter-glow") }} />
              <stop offset="100%" style={{ stopColor: v("an-photo-counter-glow-end") }} />
            </radialGradient>
          </defs>
          <path
            ref={reg("tape")}
            data-part="tape"
            d={f0.tapeD}
            fill="none"
            strokeLinecap="round"
            strokeLinejoin="round"
            {...paint(undefined, v("an-photo-tape"), 6)}
          />
          <path
            ref={reg("tapehi")}
            data-part="tapehi"
            className="an-fx"
            d={f0.tapeD}
            fill="none"
            strokeLinecap="round"
            strokeLinejoin="round"
            {...paint(undefined, v("an-photo-tape-hi"), 1.4)}
          />
          <rect className="an-fx" x={cnt.x} y={cnt.y} width={cnt.width} height={cnt.height} rx={4} fill={`url(#${glowId})`} />
          <text
            ref={reg("counter")}
            data-part="counter"
            x={cnt.x + cnt.width / 2}
            y={cnt.y + cnt.height / 2 + 7}
            textAnchor="middle"
            style={anFont(20, 600, v("an-photo-counter-ink"), "mono")}
          >
            –:––
          </text>
        </svg>

        {/* hátsó sík: árnyék, hátsó perem, sötétítés (álló), szalagtekercs */}
        <div className="an-photo-plane" style={{ width: PLANE.width, height: PLANE.height, transform: REAR_CSS }}>
          {HUBS.map((hub, i) => (
            <div
              key={`sh${i}`}
              className="an-photo-abs an-photo-cast an-fx"
              style={{ left: hub.x - FLANGE_R * 1.12 - 14, top: hub.y - FLANGE_R * 1.12 + 18, width: FLANGE_R * 2.24, height: FLANGE_R * 2.24 }}
            />
          ))}
          <Flange i={0} name="rearrot0" reg={reg} initial={f0.rotate[0]} />
          <Flange i={1} name="rearrot1" reg={reg} initial={f0.rotate[1]} />
          {HUBS.map((hub, i) => (
            <div
              key={`sd${i}`}
              className="an-photo-abs an-photo-shade"
              style={{ left: hub.x - FLANGE_R, top: hub.y - FLANGE_R, width: FLANGE_R * 2, height: FLANGE_R * 2 }}
            />
          ))}
          {HUBS.map((hub, i) => (
            <div
              key={`pk${i}`}
              ref={reg(`pack${i}`)}
              data-part={`pack${i}`}
              className="an-photo-abs an-photo-pack"
              style={{ left: hub.x - T_MAX, top: hub.y - T_MAX, width: T_MAX * 2, height: T_MAX * 2, transform: f0.packScale[i] }}
            />
          ))}
        </div>

        {/* első sík: az első perem (az előlap normálisa mentén előrébb) */}
        <div className="an-photo-plane" style={{ width: PLANE.width, height: PLANE.height, transform: FRONT_CSS }}>
          <Flange i={0} name="rot0" reg={reg} initial={f0.rotate[0]} />
          <Flange i={1} name="rot1" reg={reg} initial={f0.rotate[1]} />
        </div>

        {/* a valódi, kiálló NAB-agyak (állnak) */}
        {hubImgs.map(({ url, r }, i) => (
          <img
            key={`hub${i}`}
            src={url}
            alt=""
            draggable={false}
            className="an-photo-abs"
            style={{ left: r.x, top: r.y, width: r.width, height: r.height }}
          />
        ))}
      </div>
    </div>
  );
}

export const PhotoReelDrawing = memo(PhotoReelDrawingBody);
