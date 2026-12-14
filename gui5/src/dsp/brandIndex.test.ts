/**
 * Gyártó-heurisztika (`brandIndex.ts`) egységtesztjei (V3 3b-2, alterv 6. és 8a pont).
 */
import { describe, expect, it } from "vitest";
import { buildBrandIndex, extractBrand, filterBrandModels } from "@/dsp/brandIndex";
import type { IndexItemLike } from "@/dsp/rigMap";

describe("brandIndex – gyártó képzése modellnévből és szűrés", () => {
  it("egyszavas és gyakori kétszavas/háromszavas gyártókat pontosan emel ki", () => {
    expect(extractBrand("ModelA Pro 600")).toBe("ModelA");
    expect(extractBrand("Audio-Technica M50x")).toBe("Audio-Technica");
    expect(extractBrand("Audio Technica M40x")).toBe("Audio Technica");
    expect(extractBrand("64 Audio U12t")).toBe("64 Audio");
    expect(extractBrand("Dan Clark Audio Stealth")).toBe("Dan Clark Audio");
    expect(extractBrand("Dan Clark Aeon 2")).toBe("Dan Clark");
    expect(extractBrand("Campfire Audio Andromeda")).toBe("Campfire Audio");
    expect(extractBrand("Bang & Olufsen H95")).toBe("Bang & Olufsen");
    expect(extractBrand("Bowers & Wilkins Px7")).toBe("Bowers & Wilkins");
    expect(extractBrand("Kiwi Ears Cadenza")).toBe("Kiwi Ears");
    expect(extractBrand("Tin HiFi T2")).toBe("Tin HiFi");
    expect(extractBrand("   ")).toBe("");
  });

  it("buildBrandIndex csoportosít, kiszűri a nyers CSV nélküli crinacle forrást, és filterBrandModels szűr", () => {
    const items: IndexItemLike[] = [
      { name: "64 Audio U12t", path: "oratory1990/in-ear/64 Audio U12t", source: "oratory1990" },
      { name: "64 Audio Trio", path: "oratory1990/in-ear/64 Audio Trio", source: "oratory1990" },
      { name: "Beta One", path: "oratory1990/over-ear/Beta One", source: "oratory1990" },
      { name: "Beta Crinacle Only", path: "crinacle/in-ear/Beta Crinacle Only", source: "crinacle" },
    ];

    const groups = buildBrandIndex(items, true);
    expect(groups.map((g) => g.brand)).toEqual(["64 Audio", "Beta"]);
    expect(groups[0]!.items).toHaveLength(2);
    expect(groups[1]!.items.map((x) => x.name)).toEqual(["Beta One"]);

    expect(filterBrandModels(groups, "64 audio", "u12").map((x) => x.name)).toEqual(["64 Audio U12t"]);
    expect(filterBrandModels(groups, "", "beta").map((x) => x.name)).toEqual(["Beta One"]);
  });
});
