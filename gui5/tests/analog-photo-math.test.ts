// @vitest-environment node
import { describe, expect, it } from "vitest";
import {
  affineToMatrix,
  applyAffine,
  invertHomography,
  isPointInVuWindow,
  outerTangent2D,
  PHOTO_PLATE_RESOLUTION,
  PHOTO_REEL_CALIBRATION,
  PHOTO_TURNTABLE_PLATE_CALIBRATION,
  PHOTO_VU_CALIBRATION,
  PHOTO_VU_CANONICAL,
  projectPoint,
  REEL_FRONT_HOMOGRAPHY,
  REEL_FRONT_PLANES,
  REEL_REAR_HOMOGRAPHY,
  REEL_REAR_PLANES,
  reelTapeTangents,
  solveHomography,
  vuScalePointScreen,
  type Matrix4x4,
  type Quad2D,
} from "@/analog/photoCalibration";
import { isInlinePhotoPlate } from "../vite.config";

function checkQuadCorners(m: Matrix4x4, srcW: number, srcH: number, quad: Quad2D, tolPx = 0.5): void {
  const src = [
    { x: 0, y: 0 },
    { x: srcW, y: 0 },
    { x: srcW, y: srcH },
    { x: 0, y: srcH },
  ] as const;
  for (let i = 0; i < 4; i++) {
    const p = projectPoint(m, src[i]!.x, src[i]!.y);
    const q = quad[i]!;
    expect(Math.hypot(p.x - q.x, p.y - q.y), `sarok #${i}`).toBeLessThanOrEqual(tolPx);
  }
}

describe("photoCalibration – homográfia (orsós magnó és VU)", () => {
  it("orsós magnó rear és front homográfia a 4 sarkot ±0,5 px-en belül képezi le", () => {
    const { width, height } = PHOTO_REEL_CALIBRATION.canonicalPlane;
    checkQuadCorners(REEL_REAR_HOMOGRAPHY, width, height, PHOTO_REEL_CALIBRATION.rearFaceplateQuad, 0.5);
    checkQuadCorners(REEL_FRONT_HOMOGRAPHY, width, height, PHOTO_REEL_CALIBRATION.frontFaceplateQuad, 0.5);
  });

  it("orsós magnó NAB-agy közepe a front homográfiához ±2 px-en belül illeszkedik", () => {
    const { leftHub, rightHub } = PHOTO_REEL_CALIBRATION.canonicalPlane;
    for (const [side, hub] of [
      ["left", leftHub],
      ["right", rightHub],
    ] as const) {
      const cap = PHOTO_REEL_CALIBRATION.hubCaps[side];
      const capCenter = { x: cap.x + cap.width / 2, y: cap.y + cap.height / 2 };
      const proj = projectPoint(REEL_FRONT_HOMOGRAPHY, hub.x, hub.y);
      expect(Math.hypot(proj.x - capCenter.x, proj.y - capCenter.y), side).toBeLessThanOrEqual(2);
    }
  });

  it("az orsók 2D síkja: a korong közepe az álló agysapka közepén van (±1,5 px), a perem eltérése a pontos vetítéstől < 8 px", () => {
    const { leftHub, rightHub, reelRadius, tapeMinRadius } = PHOTO_REEL_CALIBRATION.canonicalPlane;
    for (const [m, planes] of [
      [REEL_REAR_HOMOGRAPHY, REEL_REAR_PLANES],
      [REEL_FRONT_HOMOGRAPHY, REEL_FRONT_PLANES],
    ] as const) {
      [leftHub, rightHub].forEach((hub, i) => {
        const plane = planes[i]!;
        expect(affineToMatrix(plane)).toMatch(/^matrix\((-?[\d.]+,){5}-?[\d.]+\)$/);
        const maxError = (r: number) => {
          let e = 0;
          for (let k = 0; k < 72; k++) {
            const [u, v] = [r * Math.cos((k * Math.PI) / 36), r * Math.sin((k * Math.PI) / 36)];
            const exact = projectPoint(m, hub.x + u, hub.y + v);
            const drawn = applyAffine(plane, u, v);
            e = Math.max(e, Math.hypot(exact.x - drawn.x, exact.y - drawn.y));
          }
          return e;
        };
        expect(maxError(tapeMinRadius), `agy körüli gyűrű, ${i}`).toBeLessThan(2);
        expect(maxError(reelRadius), `perem, ${i}`).toBeLessThan(8);
      });
    }
    (["left", "right"] as const).forEach((side, i) => {
      const cap = PHOTO_REEL_CALIBRATION.hubCaps[side];
      const c = applyAffine(REEL_FRONT_PLANES[i]!, 0, 0);
      expect(Math.hypot(c.x - cap.x - cap.width / 2, c.y - cap.y - cap.height / 2), side).toBeLessThan(1.5);
    });
  });

  it("homográfia inverze visszaadja az eredeti kanonikus pontot", () => {
    const inv = invertHomography(REEL_REAR_HOMOGRAPHY);
    const p = { x: 312.5, y: 418.25 };
    const scr = projectPoint(REEL_REAR_HOMOGRAPHY, p.x, p.y);
    const back = projectPoint(inv, scr.x, scr.y);
    expect(Math.hypot(back.x - p.x, back.y - p.y)).toBeLessThan(1e-6);
  });

  it("VU mindkét ablak homográfiája a 4 sarkot ±0,5 px-en belül képezi le, és az alsó él vízszintes", () => {
    const { width, height } = PHOTO_VU_CANONICAL;
    for (const side of ["left", "right"] as const) {
      const cfg = PHOTO_VU_CALIBRATION[side];
      checkQuadCorners(cfg.homography, width, height, cfg.windowQuad, 0.5);

      // Az alsó él (v = height) kövesse a 0°-os alsó peremet (< 0,5°), a felső él enyhén lejt (> 3°)
      const tl = projectPoint(cfg.homography, 0, 0);
      const tr = projectPoint(cfg.homography, width, 0);
      const bl = projectPoint(cfg.homography, 0, height);
      const br = projectPoint(cfg.homography, width, height);
      const topTilt = (Math.atan2(tr.y - tl.y, tr.x - tl.x) * 180) / Math.PI;
      const botTilt = (Math.atan2(br.y - bl.y, br.x - bl.x) * 180) / Math.PI;
      expect(Math.abs(botTilt), `${side} alsó perem dőlés`).toBeLessThan(0.5);
      expect(topTilt, `${side} felső perem dőlés`).toBeGreaterThan(3.0);
    }
  });

  it("a VU −20 / 0 / +3 végpontjai mindkét ablakon belül vannak (ív és külső vonás vég is)", () => {
    for (const side of ["left", "right"] as const) {
      for (const vu of [-20, 0, 3]) {
        const arcPt = vuScalePointScreen(side, vu, PHOTO_VU_CANONICAL.arcRadius);
        const tickPt = vuScalePointScreen(side, vu, PHOTO_VU_CANONICAL.tickOuterRadius);
        expect(isPointInVuWindow(side, arcPt, 4), `${side} ${vu} VU ív`).toBe(true);
        expect(isPointInVuWindow(side, tickPt, 4), `${side} ${vu} VU tick`).toBe(true);
      }
    }
  });

  it("szinguláris négyszögre hibát dob", () => {
    const deg: Quad2D = [
      { x: 0, y: 0 },
      { x: 100, y: 0 },
      { x: 100, y: 0 },
      { x: 0, y: 0 },
    ];
    expect(() => solveHomography(100, 100, deg)).toThrow();
  });
});

describe("photoCalibration – orsós magnó szalag-érintők (outerTangent2D)", () => {
  it("p = 0, 0,5, 1 esetén a szalag merőleges a tekercs és a görgő sugarára", () => {
    const { tapeMinRadius, tapeMaxRadius, leftHub, rightHub } = PHOTO_REEL_CALIBRATION.canonicalPlane;
    const rollerR = PHOTO_REEL_CALIBRATION.tapeWaypoints.rollerCanonicalRadius;
    const areaDiff = tapeMaxRadius * tapeMaxRadius - tapeMinRadius * tapeMinRadius;

    for (const p of [0, 0.5, 1]) {
      const r1 = Math.sqrt(tapeMaxRadius * tapeMaxRadius - p * areaDiff);
      const r2 = Math.sqrt(tapeMinRadius * tapeMinRadius + p * areaDiff);
      const t = reelTapeTangents(r1, r2);

      for (const [side, hub, rPack, s] of [
        ["left", leftHub, r1, t.left],
        ["right", rightHub, r2, t.right],
      ] as const) {
        // Sugárhosszok
        expect(Math.hypot(s.packCanonical.x - hub.x, s.packCanonical.y - hub.y), `${side} p=${p} rPack`).toBeCloseTo(
          rPack,
          6
        );
        expect(
          Math.hypot(
            s.rollerCanonical.x - s.rollerCenterCanonical.x,
            s.rollerCanonical.y - s.rollerCenterCanonical.y
          ),
          `${side} p=${p} rRoller`
        ).toBeCloseTo(rollerR, 6);

        // Merőlegesség: érintő vektor · sugárvektor ≈ 0
        const tx = s.rollerCanonical.x - s.packCanonical.x;
        const ty = s.rollerCanonical.y - s.packCanonical.y;
        const tLen = Math.hypot(tx, ty);

        const rxP = s.packCanonical.x - hub.x;
        const ryP = s.packCanonical.y - hub.y;
        const cosP = Math.abs(tx * rxP + ty * ryP) / (tLen * Math.hypot(rxP, ryP));
        expect(cosP, `${side} p=${p} pack cos`).toBeLessThan(1e-6);

        const rxR = s.rollerCanonical.x - s.rollerCenterCanonical.x;
        const ryR = s.rollerCanonical.y - s.rollerCenterCanonical.y;
        const cosR = Math.abs(tx * rxR + ty * ryR) / (tLen * Math.hypot(rxR, ryR));
        expect(cosR, `${side} p=${p} roller cos`).toBeLessThan(1e-6);

        // Képernyőtér határellenőrzés (1600×900)
        for (const sp of [s.packScreen, s.rollerScreen]) {
          expect(sp.x).toBeGreaterThanOrEqual(0);
          expect(sp.x).toBeLessThanOrEqual(PHOTO_PLATE_RESOLUTION.width);
          expect(sp.y).toBeGreaterThanOrEqual(0);
          expect(sp.y).toBeLessThanOrEqual(PHOTO_PLATE_RESOLUTION.height);
        }
      }
    }
  });

  it("egybeeső középpontú körökre hibát dob", () => {
    expect(() => outerTangent2D({ x: 10, y: 10 }, 50, { x: 10, y: 10 }, 20, 1)).toThrow();
  });
});

describe("photoCalibration – lemezjátszó alaplap ellipszisek és letisztult séma", () => {
  it("a mért lemez-, címke- és stroboszkóp-ellipszisek szerepelnek", () => {
    expect(PHOTO_TURNTABLE_PLATE_CALIBRATION.platterVinylEllipse).toEqual({ cx: 711, cy: 338, rx: 400, ry: 111 });
    expect(PHOTO_TURNTABLE_PLATE_CALIBRATION.centerLabelEllipse).toEqual({ cx: 711, cy: 328, rx: 132, ry: 38 });
    expect(PHOTO_TURNTABLE_PLATE_CALIBRATION.spindlePin).toEqual({ x: 711, baseY: 326, topY: 299 });
    expect(PHOTO_TURNTABLE_PLATE_CALIBRATION.strobeBand).toMatchObject({
      top: { cx: 694.5, cy: 373.9, rxLeft: 389.3, rxRight: 422, ry: 117.4 },
      bottom: { cx: 696.7, cy: 396, rxLeft: 408.1, rxRight: 436.4, ry: 125.5 },
      dotCount: 180,
    });
  });

  it("a régi leftReelEllipse / rightReelEllipse és a hangkar (F5) nincs a kalibrációban", () => {
    expect("leftReelEllipse" in PHOTO_REEL_CALIBRATION).toBe(false);
    expect("rightReelEllipse" in PHOTO_REEL_CALIBRATION).toBe(false);
    expect("tonearm" in PHOTO_TURNTABLE_PLATE_CALIBRATION).toBe(false);
  });
});

describe("vite.config – célzott plates/*.webp beágyazási szabály", () => {
  it("csak a src/assets/plates/*.webp fájlokra tér vissza true-val", () => {
    expect(isInlinePhotoPlate("/repo/gui5/src/assets/plates/vu_plate.webp")).toBe(true);
    expect(isInlinePhotoPlate("C:\\AW\\aq-analog-foto-elo\\gui5\\src\\assets\\plates\\reel_hub_left.webp")).toBe(true);
    expect(isInlinePhotoPlate("src/assets/plates/turntable_plate.webp")).toBe(true);

    // Kizárt utak és kiterjesztések
    expect(isInlinePhotoPlate("/repo/gui5/src/assets/images/aqulify_vu_3d_hero.jpg")).toBe(false);
    expect(isInlinePhotoPlate("/repo/gui5/src/assets/plates/preview.jpg")).toBe(false);
    expect(isInlinePhotoPlate("/repo/gui5/src/assets/plates/nested/foo.webp")).toBe(false);
    expect(isInlinePhotoPlate("/repo/gui5/src/assets/other/icon.webp")).toBe(false);
    expect(isInlinePhotoPlate("/repo/gui5/public/plates/vu_plate.webp")).toBe(false);
    expect(isInlinePhotoPlate("/repo/gui5/src/styles/app.css")).toBe(false);
  });
});
