import { memo, useLayoutEffect, useRef } from "react";
import type { AnalogMotionState } from "@/analog/analogMotion";
import { PHOTO_PLATE_RESOLUTION, PHOTO_TURNTABLE_ARM_CALIBRATION, PHOTO_TURNTABLE_PLATE_CALIBRATION } from "@/analog/photoCalibration";
import { createStrobeRing, type StrobeRing } from "@/analog/photoStrobe";
import { PHOTO_ARM_FRAME_COUNT, PHOTO_TT_CROP, photoArmFrame, photoArmPhase } from "@/analog/photoTurntable";
import baseUrl from "@/assets/plates/turntable_gimbal_base.webp";
import plateUrl from "@/assets/plates/turntable_plate.webp";
import strobeBandUrl from "@/assets/plates/turntable_strobe_band.webp";
import strobeLightUrl from "@/assets/plates/turntable_strobe_light.webp";
import arm0Url from "@/assets/plates/turntable_tonearm_0.webp";
import arm1Url from "@/assets/plates/turntable_tonearm_1.webp";
import arm2Url from "@/assets/plates/turntable_tonearm_2.webp";
import arm3Url from "@/assets/plates/turntable_tonearm_3.webp";
import arm4Url from "@/assets/plates/turntable_tonearm_4.webp";
import arm5Url from "@/assets/plates/turntable_tonearm_5.webp";
import arm6Url from "@/assets/plates/turntable_tonearm_6.webp";
import arm7Url from "@/assets/plates/turntable_tonearm_7.webp";
import { anFont, paint, v, type DrawingProps, type PartMap } from "./common";
import { shortLabel } from "./geometry";
import { useFitStage, type FitStageOptions } from "./photoStage";
import { fitLabelText, type TurntableLabel } from "./TurntableDrawing";

/**
 * „Fotó – élő” lemezjátszó (F5). Fotóalaplap (a lemez barázdái és a tányér a fotón vannak). Rajta a perem
 * tisztított pöttysávja és a vándorló stroboszkóp-pöttyök egy vásznon (`photoStrobe`), fölötte egy SVG-ben:
 * - a lemezzel forgó címke a valódi borítóval, illetve címmel és előadóval („AQULIFY” csak adat nélkül), a címke
 *   ellipszisére lapítva; fölötte az orsócsap ugyanebből a fotóból (a csap a címke előtt áll);
 * - a forgás jelzőfénye és a fejkagyló árnyéka (`an-fx`);
 * - az álló kardántalp és a hangkar 8 képkockája: a karállás a közös `stepMotion` → `armDeg` értékből jön
 *   (`photoArmFrame`: a legközelebbi képkocka a forgáspont körül a tűhegyig elforgatva, a parkolásnál áttűnés).
 * A barázdák forgásszimmetrikusak, ezért nem forognak. A pöttysor nem a tányér valódi fordulatával megy, hanem úgy,
 * ahogy a stroboszkóp-lámpa alatt látszik: lassan vándorol a forgás irányába, álló lemeznél áll.
 * Gomb és tekerősáv nincs (V0); a forgó csoportban nincs `filter` és `mask`; CSS
 * `transition` és `will-change` nincs, minden mozgás a közös `useAnalogAnimation` hurokból jön (`applyPhotoTtFrame`).
 */

const { width: W, height: H } = PHOTO_PLATE_RESOLUTION;
const ARM = PHOTO_TURNTABLE_ARM_CALIBRATION;
const PLATE = PHOTO_TURNTABLE_PLATE_CALIBRATION;
const LBL = PLATE.centerLabelEllipse;
const ARM_URLS = [arm0Url, arm1Url, arm2Url, arm3Url, arm4Url, arm5Url, arm6Url, arm7Url] as const;

/** A forgó csoport (a címke): ebben nem lehet `mask` és `filter` (a teszt ellenőrzi). */
export const PHOTO_TT_ROTATING_PARTS = ["disc"] as const;
/** A képkockánként változó elemek (a rajz és az AnalogStage közti szerződés). */
export const PHOTO_TT_PARTS = [
  ...PHOTO_TT_ROTATING_PARTS,
  "strobe",
  "arm",
  ...Array.from({ length: PHOTO_ARM_FRAME_COUNT }, (_, i) => `armf${i}`),
  "armshadow",
  "runglow",
] as const;

/** A címke a kör alakú saját koordinátáiban (a lapítás előtt): a gyűrű, a borító és a szöveg sugara. */
const LABEL_R = LBL.rx;
const LABEL_RING = LABEL_R - 7;
const ART_R = LABEL_R - 10;
const TITLE_Y = -46;
const ARTIST_Y = 74;
/** a szöveg legnagyobb szélessége a gyűrűn belül (a húr a betűk felső / alsó szélénél, 6 egység ráhagyással) */
const chord = (dy: number) => Math.round(2 * Math.sqrt(LABEL_RING * LABEL_RING - dy * dy) - 12);
export const PHOTO_LABEL_TITLE_MAX = chord(TITLE_Y - 24);
export const PHOTO_LABEL_ARTIST_MAX = chord(ARTIST_Y + 6);
const LABEL_SQUASH = (LBL.ry / LBL.rx).toFixed(4);

/** a fejkagyló árnyéka a tűhegyhez képest (a fej a hegytől jobbra fölfelé áll) */
const SHADOW_DX = 38;
const SHADOW_DY = 3;

const STROBE_RECT = PLATE.strobeBand.rect;
/** vászon → pöttysor (a rajz hozza létre, a képkocka rajzolja) */
const strobeRings = new WeakMap<Element, StrobeRing>();

const r1 = (n: number) => n.toFixed(1);

function setAttr(el: Element | null | undefined, name: string, value: string): void {
  if (el && el.getAttribute(name) !== value) el.setAttribute(name, value);
}

/**
 * Egy képkocka a „Fotó – élő” lemezjátszón: a címke szöge, a pöttysor, a kar képkockája és állása, az árnyék, a jelzőfény.
 * A `running` (forog-e a tányér) a jelzőfényt kapcsolja.
 */
export function applyPhotoTtFrame(parts: PartMap, m: Pick<AnalogMotionState, "platterDeg" | "armDeg">, running: boolean): void {
  setAttr(parts.disc, "transform", `rotate(${r1(m.platterDeg)})`);
  if (parts.strobe) strobeRings.get(parts.strobe)?.draw(m.platterDeg);
  const f = photoArmFrame(photoArmPhase(m.armDeg));
  for (let i = 0; i < PHOTO_ARM_FRAME_COUNT; i++) {
    const el = parts[`armf${i}`];
    const o = f.opacity[i]!;
    setAttr(el, "visibility", o > 0 ? "visible" : "hidden");
    setAttr(el, "opacity", o >= 1 ? "1" : o.toFixed(3));
  }
  if (f.transform === "") parts.arm?.removeAttribute("transform");
  else setAttr(parts.arm, "transform", f.transform);
  setAttr(parts.armshadow, "transform", `translate(${r1(f.tip.x + SHADOW_DX)} ${r1(f.tip.y + SHADOW_DY)})`);
  // a lemezen fekvő fej árnyéka sötétebb, a parkoló fejé (a lábazaton, magasabban) halványabb
  setAttr(parts.armshadow, "opacity", f.active === 0 ? "0.45" : "1");
  setAttr(parts.runglow, "opacity", running ? "1" : "0");
}

/** A címke: a lemezzel forog. Borító, ha van; különben cím és előadó; „AQULIFY” csak adat nélkül. */
function Label({ idp, label, reg }: { idp: string; label: TurntableLabel; reg: DrawingProps["reg"] }) {
  const hasText = !label.art && (label.title.trim() !== "" || label.artist.trim() !== "");
  const brand = !label.art && !hasText;
  const titleText = shortLabel(label.title, 16);
  const artistText = shortLabel(label.artist, 20);
  const titleRef = useRef<SVGTextElement>(null);
  const artistRef = useRef<SVGTextElement>(null);
  useLayoutEffect(() => {
    if (!hasText) return;
    const fit = () => {
      fitLabelText(titleRef.current, PHOTO_LABEL_TITLE_MAX);
      fitLabelText(artistRef.current, PHOTO_LABEL_ARTIST_MAX);
    };
    fit();
    let alive = true;
    document.fonts?.ready.then(() => alive && fit(), () => undefined);
    return () => {
      alive = false;
    };
  }, [hasText, titleText, artistText]);
  const ink = v("an-photo-tt-ink");
  return (
    <g transform={`translate(${LBL.cx} ${LBL.cy}) scale(1 ${LABEL_SQUASH})`}>
      <g ref={reg("disc")} data-part="disc" transform="rotate(0)">
        {label.art && (
          <image
            data-part="art"
            href={label.art}
            clipPath={`url(#${idp}ttart)`}
            x={-ART_R}
            y={-ART_R}
            width={2 * ART_R}
            height={2 * ART_R}
            preserveAspectRatio="xMidYMid slice"
          />
        )}
        <circle r={LABEL_RING} fill="none" {...paint(undefined, v("an-photo-tt-ring"), 3)} />
        {hasText && (
          <g data-part="labeltext" textAnchor="middle">
            <text ref={titleRef} y={TITLE_Y} style={anFont(30, 700, ink, "cond", { letterSpacing: "0.04em" })}>
              {titleText}
            </text>
            <text ref={artistRef} y={ARTIST_Y} style={anFont(22, 500, ink, "ui")}>
              {artistText}
            </text>
          </g>
        )}
        {brand && (
          <text data-part="labelbrand" y={TITLE_Y} textAnchor="middle" style={anFont(28, 700, ink, "cond", { letterSpacing: "0.27em" })}>
            AQULIFY
          </text>
        )}
      </g>
    </g>
  );
}

interface PhotoTurntableProps extends DrawingProps {
  label: TurntableLabel;
  fitOptions?: FitStageOptions;
}

function PhotoTurntableDrawingBody({ idp, reg, label, fitOptions }: PhotoTurntableProps) {
  const hostRef = useRef<HTMLDivElement | null>(null);
  const stageRef = useRef<HTMLDivElement | null>(null);
  const strobeRef = useRef<HTMLCanvasElement | null>(null);
  useFitStage(hostRef, stageRef, PHOTO_TT_CROP, undefined, fitOptions);
  useLayoutEffect(() => {
    const canvas = strobeRef.current;
    if (!canvas) return;
    const ring = createStrobeRing(canvas, strobeLightUrl);
    strobeRings.set(canvas, ring);
    return () => {
      strobeRings.delete(canvas);
      ring.dispose();
    };
  }, []);
  const regStrobe = reg("strobe");

  const f0 = photoArmFrame(0);
  const pin = ARM.spindlePin;
  const pinD =
    `M${pin.x} ${pin.y + pin.height}V${pin.y + pin.capRadius}` +
    `A${pin.width / 2} ${pin.capRadius} 0 0 1 ${pin.x + pin.width} ${pin.y + pin.capRadius}V${pin.y + pin.height}Z`;
  const fr = ARM.frameRect;
  const br = ARM.baseRect;

  return (
    <div ref={hostRef} className="an-photo-host" aria-hidden="true" data-testid="analog-photo-tt">
      <div ref={stageRef} className="an-photo-stage" style={{ width: W, height: H }}>
        <img src={plateUrl} alt="" draggable={false} className="an-photo-plate" />
        {/* a perem: háttérként a pöttyök nélküli sáv (elfedi a fotó álló pöttyeit), rárajzolva a vándorló pöttyök */}
        <canvas
          ref={(el) => {
            strobeRef.current = el;
            regStrobe(el);
          }}
          data-part="strobe"
          className="an-photo-strobe"
          width={STROBE_RECT.width}
          height={STROBE_RECT.height}
          style={{ left: STROBE_RECT.x, top: STROBE_RECT.y, backgroundImage: `url("${strobeBandUrl}")` }}
        />
        <svg viewBox={`0 0 ${W} ${H}`} className="an-photo-svg" aria-hidden="true" focusable="false">
          <defs>
            <clipPath id={`${idp}ttart`}>
              <circle r={ART_R} />
            </clipPath>
            <clipPath id={`${idp}ttpin`}>
              <path d={pinD} />
            </clipPath>
            <radialGradient id={`${idp}ttshadow`} cx="50%" cy="50%" r="50%">
              <stop offset="0%" style={{ stopColor: v("an-photo-tt-shadow") }} />
              <stop offset="60%" style={{ stopColor: v("an-photo-tt-shadow-mid") }} />
              <stop offset="100%" style={{ stopColor: v("an-photo-tt-shadow-end") }} />
            </radialGradient>
            <radialGradient id={`${idp}ttglow`} cx="50%" cy="50%" r="50%">
              <stop offset="0%" style={{ stopColor: v("an-photo-tt-glow") }} />
              <stop offset="100%" style={{ stopColor: v("an-photo-tt-glow-end") }} />
            </radialGradient>
          </defs>

          <Label idp={idp} label={label} reg={reg} />
          {/* az orsócsap a forgó címke előtt áll: ugyanabból a fotóból, a csap körvonalára vágva */}
          <image data-part="spindle" href={plateUrl} x={0} y={0} width={W} height={H} clipPath={`url(#${idp}ttpin)`} />

          {/* a stroboszkóp-lámpa erősebb fénye forgáskor */}
          <ellipse
            ref={reg("runglow")}
            data-part="runglow"
            className="an-fx"
            cx={660}
            cy={474}
            rx={98}
            ry={22}
            opacity={0}
            fill={`url(#${idp}ttglow)`}
          />
          {/* a fejkagyló árnyéka a lemezen */}
          <g
            ref={reg("armshadow")}
            data-part="armshadow"
            className="an-fx"
            transform={`translate(${r1(f0.tip.x + SHADOW_DX)} ${r1(f0.tip.y + SHADOW_DY)})`}
            opacity={0.45}
          >
            <ellipse rx={54} ry={10} fill={`url(#${idp}ttshadow)`} />
          </g>

          {/* az álló kardántalp a kartámasszal, rajta a hangkar képkockái (egyszerre egy látszik, parkoláskor kettő) */}
          <image href={baseUrl} x={br.x} y={br.y} width={br.width} height={br.height} />
          <g ref={reg("arm")} data-part="arm">
            {ARM_URLS.map((url, i) => (
              <image
                key={i}
                ref={reg(`armf${i}`)}
                data-part={`armf${i}`}
                href={url}
                x={fr.x}
                y={fr.y}
                width={fr.width}
                height={fr.height}
                visibility={f0.opacity[i]! > 0 ? "visible" : "hidden"}
                opacity={f0.opacity[i]! >= 1 ? 1 : f0.opacity[i]}
              />
            ))}
          </g>
        </svg>
      </div>
    </div>
  );
}

export const PhotoTurntableDrawing = memo(PhotoTurntableDrawingBody);
