/**
 * „Fotó – élő” lemezjátszó: a tányér peremének mozgó stroboszkóp-pöttyei (React nélkül).
 *
 * Miért nem a valódi fordulattal: 33⅓-nál (200°/s) a 2°-os osztás 30 kép/s mellett képenként 3,3 osztást lépne, ezért a
 * pöttysor villogna, vagy visszafelé látszana forogni. A valódi gépen is a villogó lámpa „lassítja le” a pöttyöket: ha a
 * fordulat hajszállal eltér, a sor lassan vándorol. Itt a sor egy tányérfordulat alatt `STROBE_DRIFT_DOTS` osztást halad
 * a forgás irányába. A szög a tányérszögből jön, ezért a `spin` szerint gyorsul, lassul és áll meg, és mivel egész
 * számú osztás, a tányérszög 360° → 0° váltásánál sincs ugrás.
 *
 * Miért vászon: a pöttyök egy kúpos, függőleges peremen ülnek, ezért az alakjuk a helyükkel változik; egy elforgatott
 * SVG-csoport oldalt eltorzítaná őket. A kitöltés a fotóból számolt pöttyfény-kép, így minden pötty ott olyan színű,
 * amilyen a fotón az a hely (a lámpánál vöröses), és a kép átlátszó része takarja ki a peremet és az oszlopot.
 */
import { PHOTO_TURNTABLE_PLATE_CALIBRATION, type Point2D } from "./photoCalibration";

const BAND = PHOTO_TURNTABLE_PLATE_CALIBRATION.strobeBand;
const RAD = Math.PI / 180;

/** Ennyi osztást halad a pöttysor egy teljes tányérfordulat (1,8 s) alatt; egész szám. */
export const STROBE_DRIFT_DOTS = 5;
/** két szomszédos pötty távolsága egy soron belül (fok) */
export const STROBE_PITCH_DEG = 360 / BAND.dotCount;
/** a sáv látható íve (fok; 0 = jobb szél, 90 = elöl, 180 = bal szél); a többi a lemez mögött van */
export const STROBE_ARC = { from: -20, to: 200 } as const;

/** A tányérszögből (fok) a pöttysor eltolása (fok, 0 ≤ … < osztás); a pöttysor ennyivel eltolva önmagába megy át. */
export function strobePhaseDeg(platterDeg: number): number {
  const p = ((platterDeg / 360) * STROBE_DRIFT_DOTS * STROBE_PITCH_DEG) % STROBE_PITCH_DEG;
  return p < 0 ? p + STROBE_PITCH_DEG : p;
}

/** A sáv egy pontja az alaplapon: `v` a felső (0) és az alsó (1) perem között, `deg` a szög a tányéron. */
export function strobePoint(v: number, deg: number): Point2D {
  const c = Math.cos(deg * RAD);
  const s = Math.sin(deg * RAD);
  const { top: a, bottom: b } = BAND;
  const ax = a.cx + (c < 0 ? a.rxLeft : a.rxRight) * c;
  const bx = b.cx + (c < 0 ? b.rxLeft : b.rxRight) * c;
  const ay = a.cy + a.ry * s;
  const by = b.cy + b.ry * s;
  return { x: ax + (bx - ax) * v, y: ay + (by - ay) * v };
}

/** Egy sor pöttyeinek szögei a látható íven; a középső sor fél osztással eltolva. */
export function strobeRowAngles(row: number, phaseDeg: number): number[] {
  const offset = phaseDeg + (row % 2 === 1 ? STROBE_PITCH_DEG / 2 : 0);
  const out: number[] = [];
  for (let i = Math.ceil((STROBE_ARC.from - offset) / STROBE_PITCH_DEG); ; i++) {
    const deg = i * STROBE_PITCH_DEG + offset;
    if (deg > STROBE_ARC.to) return out;
    out.push(deg);
  }
}

/** a pötty lekerekítése: ennyi marad meg az oldalak feléből (nyolcszög) */
const CORNER = 0.6;
/** egy pötty körvonala a saját −1…1 négyzetében */
const DOT_OUTLINE = [
  [-CORNER, -1],
  [CORNER, -1],
  [1, -CORNER],
  [1, CORNER],
  [CORNER, 1],
  [-CORNER, 1],
  [-1, CORNER],
  [-1, -CORNER],
] as const;

type DotPath = Pick<CanvasRenderingContext2D, "beginPath" | "moveTo" | "lineTo" | "closePath">;

/** A három sor útvonala a vászon koordinátáiban; `grow`: a pötty nagyítása (a lágy szélhez). */
export function traceStrobeDots(ctx: DotPath, phaseDeg: number, grow = 1): void {
  const { x: ox, y: oy } = BAND.rect;
  const hw = BAND.halfWidthDeg * grow;
  ctx.beginPath();
  BAND.rows.forEach(({ v, halfHeight }, row) => {
    const hh = halfHeight * grow;
    for (const deg of strobeRowAngles(row, phaseDeg)) {
      // a pötty kicsi, ezért a közepén vett két irány (sáv mentén, sávra keresztben) elég pontos
      const c = strobePoint(v, deg);
      const along = strobePoint(v, deg + hw);
      const across = strobePoint(v + hh, deg);
      DOT_OUTLINE.forEach(([s, t], i) => {
        const x = c.x + (along.x - c.x) * s + (across.x - c.x) * t - ox;
        const y = c.y + (along.y - c.y) * s + (across.y - c.y) * t - oy;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      ctx.closePath();
    }
  });
}

/**
 * Ennyi előre kirajzolt állás van egy osztáson belül (elöl kb. 0,9 képpont a lépés). A 290 pötty útvonalának kitöltése
 * képkockánként drága, ezért minden állás egyszer, az első használatakor készül el; utána egy képkocka két képmásolás:
 * a két szomszédos állás a köztük lévő arány szerint keverve, így a mozgás a lépések közt is folyamatos.
 */
export const STROBE_PHASE_STEPS = 16;

/** A pöttysor egy vásznon: csak akkor rajzol, ha a kép betöltődött, és a pöttysor elmozdult. */
export interface StrobeRing {
  draw(platterDeg: number): void;
  dispose(): void;
}

export function createStrobeRing(canvas: HTMLCanvasElement, lightUrl: string): StrobeRing {
  const ctx = canvas.getContext("2d");
  const { width, height } = BAND.rect;
  const steps: Array<HTMLCanvasElement | undefined> = [];
  let ready = false;
  let wanted = 0;
  let drawn: number | null = null;
  const img = new Image();

  /** Az `i`. állás képe (az első kéréskor készül el). */
  const step = (i: number): HTMLCanvasElement | undefined => {
    const have = steps[i];
    if (have) return have;
    const c = document.createElement("canvas");
    c.width = width;
    c.height = height;
    const g = c.getContext("2d");
    const light = g?.createPattern(img, "no-repeat");
    if (!g || !light) return undefined;
    const phase = (i / STROBE_PHASE_STEPS) * STROBE_PITCH_DEG;
    g.fillStyle = light;
    // két réteg: halvány, nagyobb folt és a pötty magja; így a széle olyan lágy, mint a fotón
    g.globalAlpha = 0.3;
    traceStrobeDots(g, phase, 1.35);
    g.fill();
    g.globalAlpha = 1;
    traceStrobeDots(g, phase, 0.85);
    g.fill();
    steps[i] = c;
    return c;
  };

  const paintDots = () => {
    // századlépésre kerekítve (elöl 0,01 képpont): álló lemeznél nincs festés
    const pos = (Math.round((wanted / STROBE_PITCH_DEG) * STROBE_PHASE_STEPS * 100) / 100) % STROBE_PHASE_STEPS;
    if (!ctx || !ready || pos === drawn) return;
    const i = Math.floor(pos);
    const t = pos - i;
    const a = step(i);
    const b = t > 0 ? step((i + 1) % STROBE_PHASE_STEPS) : undefined;
    if (!a) return;
    drawn = pos;
    ctx.clearRect(0, 0, width, height);
    ctx.globalAlpha = 1 - t;
    ctx.drawImage(a, 0, 0);
    if (!b) return;
    ctx.globalAlpha = t;
    ctx.globalCompositeOperation = "lighter";
    ctx.drawImage(b, 0, 0);
    ctx.globalCompositeOperation = "source-over";
  };
  img.onload = () => {
    ready = true;
    paintDots();
  };
  img.src = lightUrl;
  return {
    draw(platterDeg) {
      wanted = strobePhaseDeg(platterDeg);
      paintDots();
    },
    dispose() {
      img.onload = null;
      ready = false;
      steps.length = 0;
    },
  };
}
