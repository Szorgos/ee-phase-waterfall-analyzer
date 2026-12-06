import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

/**
 * DESIGN.md 2.1: a nézetek (src/views/) külön rétegben vannak a kerettől (src/shell/),
 * egyetlen nézet sem importálhat közvetlenül a src/shell/ mappából.
 */
describe("cserélhető keret rétegzési szerződés (DESIGN.md 2.1)", () => {
  it("egyetlen nézet sem importál a src/shell/ mappából", () => {
    const viewsDir = path.resolve(process.cwd(), "src/views");
    const files = fs.readdirSync(viewsDir).filter((f) => f.endsWith(".tsx") && !f.endsWith(".test.tsx"));
    expect(files.length).toBeGreaterThanOrEqual(5);

    for (const file of files) {
      const content = fs.readFileSync(path.join(viewsDir, file), "utf8");
      expect(content).not.toMatch(/from\s+["'][^"']*shell\//);
    }
  });
});
