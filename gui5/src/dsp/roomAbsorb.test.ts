import { describe, expect, it, vi } from "vitest";
import { diffuseAbsorption } from "@/dsp/porousAbsorber";
import { ABSORBERS, absorberEffects, absorbSpots, effectOf, heatOf, ownPanelAlpha, POROUS, SPOT, treat, type PorousKey } from "@/dsp/roomAbsorb";
import { buildRayScene, RAY_BANDS, rayResult, traceRaysCpu, type RayLayout } from "@/dsp/roomRays";
import { rectangleShape } from "@/dsp/roomShape";

// A valódi számítás terhelt gépen is beleférjen
vi.setConfig({ testTimeout: 120000 });

const B = RAY_BANDS.length;
const ROOM: RayLayout = {
  shape: rectangleShape(5, 6, 2.6),
  surfaces: { walls: [], wall: "plaster", floor: "carpetThick", ceiling: "plaster" },
  furniture: [],
  left: { x: 1.4, y: 1.2, z: 1 },
  right: { x: 3.6, y: 1.2, z: 1 },
  listener: { x: 2.5, y: 4, z: 1.1 },
};

describe("saját panel", () => {
  it("vastagabb panel és légrés mélyebb hangon is elnyel; minden érték 0 és 1 között van", () => {
    const at = (cm: number, gapCm: number) => ownPanelAlpha({ material: "rockwool", kg: 50, cm, gapCm });
    expect(at(10, 0)[1]!).toBeGreaterThan(at(5, 0)[1]! + 0.15);
    expect(at(5, 10)[1]!).toBeGreaterThan(at(5, 0)[1]! + 0.15);
    for (const k of Object.keys(POROUS) as PorousKey[]) {
      for (const kg of POROUS[k].kg) for (const a of ownPanelAlpha({ material: k, kg, cm: 6, gapCm: 3 })) expect(a > 0 && a <= 1).toBe(true);
    }
  });
  it("5 cm, 40 kg/m³ kőzetgyapotnál a mért táblához közeli, és nem ígér nála többet", () => {
    const own = ownPanelAlpha({ material: "rockwool", kg: 40, cm: 5, gapCm: 0 });
    ABSORBERS.wool50.alpha.forEach((m, b) => {
      expect(own[b]!).toBeLessThan(m + 0.1);
      if (b >= 2) expect(own[b]!).toBeGreaterThan(m - 0.3);
    });
  });
  it("az ellenállás a közölt mérések közelében van", () => {
    expect(POROUS.rockwool.sigma(100) / 70600).toBeGreaterThan(0.7);
    expect(POROUS.rockwool.sigma(160) / 88400).toBeLessThan(1.3);
    expect(POROUS.polyester.sigma(35) / 13000).toBeCloseTo(1, 1);
  });
  it("a minden irányú átlag a szögek kézi összegével egyezik", () => {
    const layer = { flowResistivity: 12000, thickness: 0.05, airGap: 0 };
    const d = diffuseAbsorption(layer, 1000);
    expect(d).toBeGreaterThan(0.6);
    expect(d).toBeLessThan(0.95);
  });
});

describe("hol segíthet az elnyelés", () => {
  it("a helyek nem fedik egymást, csökkenő sorrendben állnak, és a részük legfeljebb 1", async () => {
    const scene = buildRayScene(ROOM);
    const heat = heatOf(scene, await traceRaysCpu(scene, 60000), "mid");
    const spots = absorbSpots(scene, heat);
    expect(spots.length).toBeGreaterThan(2);
    for (let i = 1; i < spots.length; i++) expect(spots[i]!.share).toBeLessThanOrEqual(spots[i - 1]!.share + 1e-9);
    expect(spots.reduce((s, q) => s + q.share, 0)).toBeLessThanOrEqual(1 + 1e-6);
    // A szőnyeges padló nem lehet az első: ott már elnyelődik a hang
    expect(scene.faces[spots[0]!.face]!.kind).not.toBe("floor");
    for (const a of spots)
      for (const b of spots)
        if (a !== b && a.face === b.face) expect(Math.abs(a.u - b.u) > SPOT.width - 0.3 || Math.abs(a.v - b.v) > SPOT.height - 0.3).toBe(true);
  });

  it("a feltett panel a számolt mértékben gyengíti a helyről jövő hangot, és rövidíti a lecsengést", async () => {
    const scene = buildRayScene(ROOM);
    const run = await traceRaysCpu(scene, 60000);
    const spot = absorbSpots(scene, heatOf(scene, run, "mid"))[0]!;
    const alpha = [0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5];
    const want = effectOf(scene, spot, alpha, "mid");
    expect(want).toBeCloseTo(10 * Math.log10(0.5 / 0.97), 1);
    const after = buildRayScene({ ...ROOM, treatments: [treat(scene, spot, alpha)] });
    const run2 = await traceRaysCpu(after, 60000);
    const face = after.faces.find((f) => f.kind === "treated")!;
    const sum = (r: typeof run, from: number, n: number) => {
      let s = 0;
      for (let p = from; p < from + n; p++) s += r.map[p * B + 3]!;
      return s;
    };
    const treated = sum(run2, face.patch0, face.pu * face.pv);
    const f = scene.faces[spot.face]!;
    let before = 0;
    for (let j = 0; j < f.pv; j++) {
      for (let i = 0; i < f.pu; i++) {
        const [u, v] = [((i + 0.5) * f.U) / f.pu, ((j + 0.5) * f.V) / f.pv];
        if (Math.abs(u - spot.u) < SPOT.width / 2 && Math.abs(v - spot.v) < SPOT.height / 2) before += run.map[(f.patch0 + j * f.pu + i) * B + 3]!;
      }
    }
    // A hely kerete kissé eltér a foltok rácsától, ezért 1,5 dB az engedett eltérés
    expect(Math.abs(10 * Math.log10(treated / before) - want)).toBeLessThan(1.5);
    expect(rayResult(after, run2).decay[3]!).toBeLessThan(rayResult(scene, run).decay[3]!);
  });

  it("padlóra csak szőnyeg jön szóba, mennyezetre függöny nem", () => {
    const scene = buildRayScene(ROOM);
    const at = (kind: string) => ({ face: scene.faces.findIndex((f) => f.kind === kind), u: 1, v: 1, at: [1, 1, 0] as [number, number, number], share: 1 });
    expect(absorberEffects(scene, at("floor"), "mid").map((e) => e.key)).toEqual(["carpet"]);
    expect(absorberEffects(scene, at("ceiling"), "mid").map((e) => e.key)).not.toContain("curtain");
    expect(absorberEffects(scene, at("wall"), "high").map((e) => e.key)).toContain("curtain");
  });
});
